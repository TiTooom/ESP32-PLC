// The variables of the program open to a network service: published by the scan, written
// between two cycles.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <plc/config.h>
#include <plc/controller.h>
#include <plc/triple_buffer.h>
#include <plc/types.h>

namespace plc {

inline constexpr uint32_t kExchangePeriodMs = 50;  // between two sets of values
inline constexpr size_t kMaxPendingWrites = 32;    // until the next cycle

// One variable open to the outside. Texts are left out.
struct ExchangeEntry {
    uint16_t symbol;  // of the program: what a write names
    Area area;
    ValueType type;
    bool writable;
    uint8_t nameLength;
    char name[kMaxNameLength + 1];  // ends with a zero
};

// The variables of one program. Large, and used by one side at a time: it may live in
// external memory.
struct ExchangeDirectory {
    uint32_t crc;  // of the program, 0 without one
    uint16_t count;
    ExchangeEntry entries[kMaxSymbols];
};

// Their values after one cycle, in the order of the directory of the same program.
struct ExchangeValues {
    uint32_t crc;
    uint32_t number;   // of the set, from 1
    uint32_t ms;
    uint32_t refused;  // writes refused since the start
    uint32_t handled;  // writes taken since the start, refused ones included
    uint32_t refusedRecent;  // bit n: the write taken n before the latest was refused
    bool running;
    uint16_t count;
    int32_t values[kMaxSymbols];  // as in the memory: a REAL holds its bits
};

enum class WriteOutcome : uint8_t {
    kWaiting,    // not taken yet
    kApplied,
    kRefused,
    kForgotten,  // taken, but too many writes ago to be told
};

// What became of the write that was given this ticket, as these values know it.
WriteOutcome outcomeOf(const ExchangeValues& values, uint32_t ticket);

// Serves the exchange around each scan, from the scan task. Must return at once.
class ScanExchange {
public:
    virtual void beforeScan(Controller& controller) = 0;
    virtual void afterScan(const Controller& controller, uint32_t nowMs) = 0;

protected:
    ~ScanExchange() = default;
};

// The scan task calls beforeScan and afterScan; one other task calls the rest, from one
// place: what values and directory give is shared with the scan again at their next call.
// They exchange without lock nor wait: if the scan stops, no answer comes and the values
// stay as they are, so the other task watches their number and bounds its waits.
// Large object: keep it in internal RAM.
class Exchange final : public ScanExchange {
public:
    // The directory must outlive the exchange.
    explicit Exchange(ExchangeDirectory& directory) : directory_(directory) {}
    Exchange(const Exchange&) = delete;
    Exchange& operator=(const Exchange&) = delete;

    // Off at first. Off, nothing is published and no write is taken; a write that waited
    // when the exchange was turned off is refused, even if it is on again.
    void enable(bool on);
    // The latest values, unchanged until the next call; nullptr before the first ones.
    const ExchangeValues* values();
    // Asks for the variables of the program in use. What directory gave is given up.
    void requestDirectory();
    // The answer, once there: unchanged until the next request. For the same program it
    // comes at most once per period.
    const ExchangeDirectory* directory() const;
    // Asks to write a symbol of the program named by its CRC before the next cycle. False
    // if the exchange is off or too many writes wait. True only says that it waits: the
    // next values tell, by its ticket, whether the controller took it.
    bool write(uint32_t crc, uint16_t symbol, int32_t value, uint32_t* ticket = nullptr);

    void beforeScan(Controller& controller) override;
    void afterScan(const Controller& controller, uint32_t nowMs) override;

private:
    struct Write {
        uint32_t session;  // in which it was asked
        uint32_t crc;
        uint16_t symbol;
        int32_t value;
    };

    enum class Request : uint8_t { kNone, kAsked, kAnswered };

    void fillDirectory(const Program& program);
    void publish(const Controller& controller, uint32_t nowMs);

    ExchangeDirectory& directory_;
    // 0 while off, else the number of the time the exchange was turned on.
    std::atomic<uint32_t> session_{0};
    uint32_t sessions_ = 0;  // other task
    // Owns the directory: the scan while asked, else the other task.
    std::atomic<Request> request_{Request::kNone};
    TripleBuffer<ExchangeValues> values_;
    // A ring: the other task adds at tail_, the scan takes at head_. Both only grow.
    Write writes_[kMaxPendingWrites] = {};
    std::atomic<uint32_t> head_{0};
    std::atomic<uint32_t> tail_{0};
    // Scan side.
    uint32_t number_ = 0;
    uint32_t refused_ = 0;
    uint32_t refusedRecent_ = 0;
    uint32_t publishedHandled_ = 0;
    uint32_t filledMs_ = 0;
    uint32_t filledCrc_ = 0;
    bool filled_ = false;
    uint32_t publishedMs_ = 0;
    uint32_t publishedCrc_ = 0;
    bool publishedRunning_ = false;
    bool published_ = false;  // since the exchange was turned on
};

}  // namespace plc
