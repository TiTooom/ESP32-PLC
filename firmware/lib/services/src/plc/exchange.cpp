#include <plc/exchange.h>

#include <cstring>

namespace plc {
namespace {

static_assert((uint64_t{1} << 32) % kMaxPendingWrites == 0,
              "the places of the ring must follow on when the counters wrap");
static_assert(kMaxPendingWrites <= 32, "one bit of refusedRecent per write of one cycle");

bool listed(const SymbolInfo& info)
{
    return info.access != Access::kInternal && info.type != ValueType::kString;
}

int32_t valueOf(const Memory& memory, const SymbolInfo& info)
{
    switch (info.area) {
        case Area::kI: return memory.input.bits[info.index];
        case Area::kQ: return memory.output.bits[info.index];
        case Area::kM: return memory.memoryBits[info.index];
        case Area::kIW: return memory.input.words[info.index];
        case Area::kQW: return memory.output.words[info.index];
        case Area::kD: return memory.data[info.index];
        case Area::kS: break;  // not listed
    }
    return 0;
}

}  // namespace

WriteOutcome outcomeOf(const ExchangeValues& values, uint32_t ticket)
{
    // Unsigned differences: correct when the counters wrap.
    const uint32_t before = values.handled - ticket;  // taken since it, itself included
    if (before == 0 || before > UINT32_MAX / 2) return WriteOutcome::kWaiting;
    if (before > 32) return WriteOutcome::kForgotten;
    return (values.refusedRecent >> (before - 1)) & 1u ? WriteOutcome::kRefused
                                                       : WriteOutcome::kApplied;
}

void Exchange::enable(bool on)
{
    const uint32_t session = session_.load(std::memory_order_relaxed);
    if (on == (session != 0)) return;
    if (on && ++sessions_ == 0) sessions_ = 1;
    session_.store(on ? sessions_ : 0, std::memory_order_release);
}

const ExchangeValues* Exchange::values()
{
    const ExchangeValues& latest = values_.read();
    return latest.number != 0 ? &latest : nullptr;
}

void Exchange::requestDirectory()
{
    // Asked already: the scan owns the directory.
    if (request_.load(std::memory_order_acquire) == Request::kAsked) return;
    request_.store(Request::kAsked, std::memory_order_release);
}

const ExchangeDirectory* Exchange::directory() const
{
    return request_.load(std::memory_order_acquire) == Request::kAnswered ? &directory_
                                                                          : nullptr;
}

bool Exchange::write(uint32_t crc, uint16_t symbol, int32_t value, uint32_t* ticket)
{
    const uint32_t session = session_.load(std::memory_order_relaxed);
    if (session == 0) return false;
    const uint32_t tail = tail_.load(std::memory_order_relaxed);
    // Acquire: the place is free once the scan has finished reading it.
    if (tail - head_.load(std::memory_order_acquire) >= kMaxPendingWrites) return false;
    writes_[tail % kMaxPendingWrites] = {session, crc, symbol, value};
    tail_.store(tail + 1, std::memory_order_release);
    if (ticket != nullptr) *ticket = tail;
    return true;
}

void Exchange::beforeScan(Controller& controller)
{
    // Those that wait now: at most the whole ring.
    const uint32_t tail = tail_.load(std::memory_order_acquire);
    uint32_t head = head_.load(std::memory_order_relaxed);
    if (head == tail) return;
    // After the tail: a write seen was asked in this session or in an earlier one.
    const uint32_t session = session_.load(std::memory_order_acquire);
    const uint32_t crc = controller.programCrc();
    for (; head != tail; ++head) {
        const Write& write = writes_[head % kMaxPendingWrites];
        const bool taken = write.session == session && write.crc == crc &&
                           controller.writeSymbol(write.symbol, write.value);
        refusedRecent_ = (refusedRecent_ << 1) | (taken ? 0u : 1u);
        if (!taken && refused_ != UINT32_MAX) ++refused_;
    }
    head_.store(head, std::memory_order_release);
}

void Exchange::afterScan(const Controller& controller, uint32_t nowMs)
{
    // The directory is long to fill: for one program, once per period at most.
    if (request_.load(std::memory_order_acquire) == Request::kAsked &&
        (!filled_ || controller.programCrc() != filledCrc_ ||
         nowMs - filledMs_ >= kExchangePeriodMs)) {
        fillDirectory(controller.program());
        filled_ = true;
        filledCrc_ = controller.programCrc();
        filledMs_ = nowMs;
        request_.store(Request::kAnswered, std::memory_order_release);
    }
    if (session_.load(std::memory_order_acquire) == 0) {
        published_ = false;
        return;
    }
    // Unsigned difference: correct when the counter wraps.
    const bool due = !published_ || nowMs - publishedMs_ >= kExchangePeriodMs ||
                     controller.programCrc() != publishedCrc_ ||
                     head_.load(std::memory_order_relaxed) != publishedHandled_ ||
                     (controller.state() == State::kRun) != publishedRunning_;
    if (due) publish(controller, nowMs);
}

void Exchange::fillDirectory(const Program& program)
{
    directory_.crc = program.valid() ? program.crc() : 0;
    uint16_t count = 0;
    for (size_t i = 0; i < program.symbolCount(); ++i) {
        const SymbolInfo info = program.symbol(i);
        if (!listed(info)) continue;
        ExchangeEntry& entry = directory_.entries[count++];
        entry.symbol = static_cast<uint16_t>(i);
        entry.area = info.area;
        entry.type = info.type;
        entry.writable = info.access == Access::kReadWrite;
        // The load refused a longer name.
        entry.nameLength = info.nameLength;
        std::memcpy(entry.name, info.name, info.nameLength);
        entry.name[info.nameLength] = '\0';
    }
    directory_.count = count;
}

void Exchange::publish(const Controller& controller, uint32_t nowMs)
{
    const Program& program = controller.program();
    ExchangeValues& values = values_.writeSlot();
    values.crc = controller.programCrc();
    values.number = ++number_ != 0 ? number_ : ++number_;
    values.ms = nowMs;
    values.refused = refused_;
    values.handled = head_.load(std::memory_order_relaxed);
    values.refusedRecent = refusedRecent_;
    values.running = controller.state() == State::kRun;
    uint16_t count = 0;
    for (size_t i = 0; i < program.symbolCount(); ++i) {
        const SymbolInfo info = program.symbol(i);
        if (listed(info)) values.values[count++] = valueOf(controller.memory(), info);
    }
    values.count = count;
    publishedCrc_ = values.crc;
    publishedHandled_ = values.handled;
    publishedRunning_ = values.running;
    publishedMs_ = nowMs;
    published_ = true;
    values_.publish();
}

}  // namespace plc
