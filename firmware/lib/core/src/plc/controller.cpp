#include <plc/controller.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include <plc/component_host.h>
#include <plc/vm.h>

namespace plc {

namespace {

constexpr uint32_t kMinPeriodMs = 1;
constexpr uint32_t kMaxPeriodMs = 1000;
constexpr uint32_t kUsPerMs = 1000;
constexpr uint8_t kMaxPercent = 100;

void saturatingIncrement(uint32_t& count)
{
    if (count != UINT32_MAX) ++count;
}

// True if the cell of a variable of this type may hold the value.
bool fits(ValueType type, int32_t value)
{
    switch (type) {
        case ValueType::kBool: return value == 0 || value == 1;
        case ValueType::kInt: return value >= INT16_MIN && value <= INT16_MAX;
        case ValueType::kDint: return true;
        case ValueType::kReal: {
            float real = 0.0f;
            std::memcpy(&real, &value, sizeof(real));
            return std::isfinite(real);
        }
        case ValueType::kTime: return value >= 0;
        case ValueType::kString: break;  // a text has no cell
    }
    return false;
}

}  // namespace

const char* toString(FaultCode code)
{
    switch (code) {
        case FaultCode::kNone: return "no fault";
        case FaultCode::kScanOverrun: return "scan time exceeded";
        case FaultCode::kDivisionByZero: return "division by zero";
        case FaultCode::kInvalidReal: return "invalid REAL value";
        case FaultCode::kInputFailure: return "input failure";
        case FaultCode::kOutputFailure: return "output failure";
        case FaultCode::kInternal: return "internal error";
        case FaultCode::kComponentCritical: return "critical component failure";
        case FaultCode::kWatchdog: return "watchdog reset";
        case FaultCode::kCrash: return "crash restart";
        case FaultCode::kLoopLimit: return "loop limit exceeded";
    }
    return "unknown fault";
}

Controller::Controller(Clock& clock, IoDriver& io, Watchdog& watchdog,
                       const BlockRegistry& blocks, const ControllerConfig& config,
                       ComponentLink* components, RetainLink* retain)
    : clock_(clock),
      io_(io),
      watchdog_(watchdog),
      blocks_(blocks),
      config_(config),
      components_(components),
      retain_(retain)
{
    config_.periodMs = std::clamp(config_.periodMs, kMinPeriodMs, kMaxPeriodMs);
    config_.overrunLimit = std::max<uint8_t>(config_.overrunLimit, 1);
    config_.ioFailureLimit = std::max<uint8_t>(config_.ioFailureLimit, 1);
    config_.cpuMhz = std::max<uint16_t>(config_.cpuMhz, 1);
    config_.maxLoadPercent = std::min(config_.maxLoadPercent, kMaxPercent);
}

LoadResult Controller::load(const uint8_t* data, size_t size)
{
    if (state_ != State::kStarting && state_ != State::kStop) return {LoadError::kBusy, 0};
    if (size > kMaxProgramSize) return {LoadError::kTooLarge, 0};
    if (data == nullptr) return {LoadError::kTruncated, 0};

    // The copy is validated, so later changes of the caller's buffer have no effect.
    const uint8_t target = spare();
    if (data != binaries_[target]) std::memmove(binaries_[target], data, size);
    const LoadResult result =
        programs_[target].load(binaries_[target], size, blocks_, components_);
    if (!result.ok()) return result;
    if (tooSlow(programs_[target])) return {LoadError::kTooSlow, 0};

    active_ = target;
    memory_.reset(programs_[active_]);
    if (retain_ != nullptr) retain_->restore(programs_[active_], memory_);
    if (components_ != nullptr) components_->bind(programs_[active_]);
    // A run asked before this point was not meant for this program.
    requests_.fetch_and(~kRunRequest, std::memory_order_acq_rel);
    return result;
}

bool Controller::writeSymbol(size_t symbol, int32_t value)
{
    const Program& program = programs_[active_];
    if (state_ != State::kRun || symbol >= program.symbolCount()) return false;
    // The load checked the area, the type and the index of every symbol.
    const SymbolInfo info = program.symbol(symbol);
    if (info.access != Access::kReadWrite || !fits(info.type, value)) return false;
    switch (info.area) {
        case Area::kQ: memory_.output.bits[info.index] = static_cast<uint8_t>(value); break;
        case Area::kM: memory_.memoryBits[info.index] = static_cast<uint8_t>(value); break;
        case Area::kQW: memory_.output.words[info.index] = static_cast<int16_t>(value); break;
        case Area::kD: memory_.data[info.index] = value; break;
        case Area::kI:
        case Area::kIW:
        case Area::kS: return false;
    }
    return true;
}

// The run of the program and, with retained variables, their copy.
uint32_t Controller::worstCaseUs(const Program& program) const
{
    uint64_t cycles = program.worstCaseCycles();
    const uint32_t kept =
        program.retainedBitCount() + program.retainedDataCount() * sizeof(int32_t);
    if (retain_ != nullptr && kept != 0) {
        cycles += kCyclesRetainBase + static_cast<uint64_t>(kCyclesPerRetainedByte) * kept;
    }
    const uint64_t us = cycles / config_.cpuMhz;
    return us < UINT32_MAX ? static_cast<uint32_t>(us) : UINT32_MAX;
}

bool Controller::tooSlow(const Program& program) const
{
    if (config_.maxLoadPercent == 0) return false;
    // At most 10^8 before the division: no overflow.
    const uint32_t budgetUs =
        config_.periodMs * kUsPerMs * config_.maxLoadPercent / kMaxPercent;
    return worstCaseUs(program) > budgetUs;
}

// The published number is copied and the request posted in one atomic step. Before the
// publication of a fault in the order of the word, the request carries an older number
// and is dropped; after it, it names that fault. The latest acknowledge wins. The low
// bits of the number are enough: leaving FAULT consumes the requests, so at most one
// fault is raised while a request is pending. The loop retries only if the word changed
// meanwhile.
void Controller::requestAcknowledge()
{
    uint32_t seen = requests_.load(std::memory_order_relaxed);
    uint32_t wanted = 0;
    do {
        const uint32_t number = seen >> kPublishedShift;
        wanted = (seen & ~kNotedField) | (number << kNotedShift) | kAcknowledgeRequest;
    } while (!requests_.compare_exchange_weak(seen, wanted, std::memory_order_release,
                                              std::memory_order_relaxed));
}

bool Controller::acknowledgesCurrentFault(uint32_t requests)
{
    return (requests & kAcknowledgeRequest) != 0 &&
           ((requests & kNotedField) >> kNotedShift) == (requests >> kPublishedShift);
}

void Controller::scan()
{
    const uint32_t startUs = clock_.nowUs();
    const uint32_t startMs = clock_.nowMs();  // the time seen by the whole program
    watchdog_.feed();

    // The first cycle only puts the outputs at rest.
    const bool booting = !booted_;
    booted_ = true;
    // Before the requests: entering RUN restarts the statistics and drops this interval.
    if (!booting) recordInterval(startUs);
    previousStartUs_ = startUs;

    readInputs();
    // Takes the requests and leaves the published fault number.
    applyRequests(requests_.fetch_and(kPublishedField, std::memory_order_acq_rel));
    exchangeBeforeRun(booting);
    if (state_ == State::kRun && !booting) execute(startMs);
    if (state_ == State::kRun && !booting) checkEarlyOverrun(clock_.nowUs() - startUs);

    const bool driven = state_ == State::kRun && !booting;
    const bool faultedBeforeWrite = state_ == State::kFault;
    const OutputImage* written = driven ? &memory_.output : &config_.safeOutputs;
    writeOutputs(*written);
    // Fault found by this write: rest values in the same cycle.
    if (state_ == State::kFault && !faultedBeforeWrite) {
        written = &config_.safeOutputs;
        writeOutputs(*written);
    }
    // After every decision: the components hear of a stop or a fault in this cycle.
    // The first cycle drives nothing, even when it ends in RUN.
    const bool told = state_ == State::kRun && !booting;
    if (components_ != nullptr) components_->endScan(memory_, told);

    // Unsigned difference: correct when the counter wraps. The end of the exchange with
    // the components is part of the cycle.
    const uint32_t durationUs = clock_.nowUs() - startUs;
    if (told) checkOverrun(durationUs);
    // Fault found by the timing: rest values, and the components are told again.
    if (told && state_ == State::kFault) {
        written = &config_.safeOutputs;
        writeOutputs(*written);
        if (components_ != nullptr) components_->endScan(memory_, false);
    }
    record(durationUs);
    publishStatus(*written);
}

void Controller::publishStatus(const OutputImage& written)
{
    ControllerStatus& status = status_.writeSlot();
    status.state = state_;
    status.fault = fault_;
    status.lastFault = lastFault_;
    status.faultCount = faultCount_;
    status.hasProgram = hasProgram();
    status.programCrc = programCrc();
    status.stats = stats_;
    status.io = ioStats_;
    std::memcpy(status.inputs, memory_.input.bits, sizeof(status.inputs));
    std::memcpy(status.outputs, written.bits, sizeof(status.outputs));
    status_.publish();
}

// Shows the components to the program, in every state, and faults a run before the
// program if a critical component has failed.
void Controller::exchangeBeforeRun(bool booting)
{
    if (components_ == nullptr || !hasProgram()) return;
    components_->beginScan(memory_);
    if (state_ == State::kRun && !booting && components_->criticalFailure()) {
        raise(FaultCode::kComponentCritical);
    }
}

void Controller::recordInterval(uint32_t startUs)
{
    // Unsigned difference: correct when the counter wraps.
    const uint32_t intervalUs = startUs - previousStartUs_;
    stats_.maxIntervalUs = std::max(stats_.maxIntervalUs, intervalUs);
    if (intervalUs > 2 * config_.periodMs * kUsPerMs) saturatingIncrement(stats_.lateScans);
}

// A failed read keeps the last inputs.
void Controller::readInputs()
{
    readBuffer_ = InputImage{};
    const bool ok = io_.readInputs(readBuffer_);
    if (ok) memory_.input = readBuffer_;
    checkIo(ok, inputFailures_, ioStats_.readFailures, FaultCode::kInputFailure);
}

// Requests that do not apply to the current state are dropped.
void Controller::applyRequests(uint32_t requests)
{
    const bool run = (requests & kRunRequest) != 0;
    const bool stop = (requests & kStopRequest) != 0;
    switch (state_) {
        case State::kStarting:
            state_ = State::kStop;
            if (config_.autoStart && !stop) enterRun();
            break;
        case State::kStop:
            if (run && !stop) enterRun();
            break;
        case State::kRun:
            if (stop) state_ = State::kStop;
            break;
        case State::kFault:
            if (acknowledgesCurrentFault(requests)) acknowledge();
            break;
    }
}

void Controller::enterRun()
{
    const Program& program = programs_[active_];
    if (!program.valid()) return;
    memory_.reset(program);
    if (retain_ != nullptr) retain_->restore(program, memory_);
    stats_ = ScanStats{};
    overrunStreak_ = 0;
    state_ = State::kRun;
}

void Controller::acknowledge()
{
    fault_ = Fault{};
    inputFailures_ = 0;
    outputFailures_ = 0;
    state_ = State::kStop;
}

void Controller::execute(uint32_t nowMs)
{
    const ExecResult result = run(programs_[active_], memory_, nowMs);
    switch (result.error) {
        case ExecError::kNone:
            if (retain_ != nullptr) retain_->capture(programs_[active_], memory_);
            return;
        case ExecError::kDivisionByZero:
            raise(FaultCode::kDivisionByZero, result.instruction);
            return;
        case ExecError::kInvalidReal:
            raise(FaultCode::kInvalidReal, result.instruction);
            return;
        case ExecError::kLoopLimit:
            raise(FaultCode::kLoopLimit, result.instruction);
            return;
        case ExecError::kInternal:
            break;
    }
    raise(FaultCode::kInternal, result.instruction);
}

void Controller::writeOutputs(const OutputImage& image)
{
    const bool ok = io_.writeOutputs(image);
    checkIo(ok, outputFailures_, ioStats_.writeFailures, FaultCode::kOutputFailure);
}

// Counts consecutive failures, up to the limit, and all of them in the total.
void Controller::checkIo(bool ok, uint8_t& failures, uint32_t& total, FaultCode code)
{
    if (ok) {
        failures = 0;
        return;
    }
    saturatingIncrement(total);
    if (failures < config_.ioFailureLimit) ++failures;
    if (failures >= config_.ioFailureLimit) raise(code);
}

// True if a cycle of this duration ends in a fault: far too long, or one overrun too
// many in a row.
bool Controller::overrunFaults(uint32_t durationUs) const
{
    const uint32_t periodUs = config_.periodMs * kUsPerMs;
    return durationUs > 2 * periodUs ||
           (durationUs > periodUs && overrunStreak_ + 1 >= config_.overrunLimit);
}

// Before the write: if the fault is already certain, the program outputs must not leave.
void Controller::checkEarlyOverrun(uint32_t elapsedUs)
{
    if (!overrunFaults(elapsedUs)) return;
    saturatingIncrement(stats_.overruns);
    raise(FaultCode::kScanOverrun);
}

// After the write, on the whole cycle.
void Controller::checkOverrun(uint32_t durationUs)
{
    if (durationUs <= config_.periodMs * kUsPerMs) {
        overrunStreak_ = 0;
        return;
    }
    saturatingIncrement(stats_.overruns);
    if (overrunFaults(durationUs)) {
        raise(FaultCode::kScanOverrun);
    } else {
        ++overrunStreak_;  // stays below the limit
    }
}

void Controller::record(uint32_t durationUs)
{
    if (stats_.scans == 0 || durationUs < stats_.minUs) stats_.minUs = durationUs;
    stats_.maxUs = std::max(stats_.maxUs, durationUs);
    stats_.lastUs = durationUs;
    saturatingIncrement(stats_.scans);
}

void Controller::raise(FaultCode code, uint16_t instruction)
{
    if (state_ == State::kFault) return;
    fault_ = {code, instruction};
    lastFault_ = fault_;
    saturatingIncrement(faultCount_);
    state_ = State::kFault;
    // Published before any later write of the outputs.
    requests_.fetch_add(1u << kPublishedShift, std::memory_order_acq_rel);
}

}  // namespace plc
