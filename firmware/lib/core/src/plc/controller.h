// Scan cycle, states and faults of the controller.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <plc/block.h>
#include <plc/config.h>
#include <plc/memory.h>
#include <plc/port_interfaces.h>
#include <plc/program.h>
#include <plc/retain_link.h>
#include <plc/triple_buffer.h>
#include <plc/types.h>

namespace plc {

class ComponentLink;  // <plc/component_host.h>

enum class State : uint8_t { kStarting, kStop, kRun, kFault };

enum class FaultCode : uint8_t {
    kNone,
    kScanOverrun,
    kDivisionByZero,
    kInvalidReal,
    kInputFailure,
    kOutputFailure,
    kInternal,
    kComponentCritical,
    kWatchdog,
    kCrash,
    kLoopLimit,
};

struct ControllerConfig {
    uint32_t periodMs = 10;      // bounded to 1..1000
    uint8_t overrunLimit = 3;    // consecutive overruns before a fault; 0 means 1
    uint8_t ioFailureLimit = 3;  // consecutive failed reads or writes; 0 means 1
    bool autoStart = false;
    OutputImage safeOutputs{};  // written whenever the program does not drive the outputs
    uint16_t cpuMhz = 240;      // 0 means 1
    // Largest share of the period for the worst case of a program; 0 means no limit,
    // above 100 means 100.
    uint8_t maxLoadPercent = 50;
};

struct ScanStats {
    uint32_t lastUs = 0;
    uint32_t minUs = 0;
    uint32_t maxUs = 0;
    uint32_t scans = 0;          // saturates
    uint32_t overruns = 0;       // counted in RUN, saturates
    uint32_t maxIntervalUs = 0;  // longest time between the starts of two cycles
    uint32_t lateScans = 0;      // intervals above two periods, saturates
};

// Failed calls of the driver since the controller exists. Both saturate.
struct IoStats {
    uint32_t readFailures = 0;
    uint32_t writeFailures = 0;
};

struct Fault {
    FaultCode code = FaultCode::kNone;
    uint16_t instruction = 0;  // execution faults only, else 0
};

// What other tasks may know of the controller, as of the end of a cycle.
struct ControllerStatus {
    State state;
    Fault fault;
    Fault lastFault;
    uint32_t faultCount;
    bool hasProgram;
    uint32_t programCrc;  // of the current program, 0 without one
    ScanStats stats;
    IoStats io;
    uint8_t inputs[kMaxBits];   // as read
    uint8_t outputs[kMaxBits];  // as last written
};

const char* toString(FaultCode code);

// Only the request functions and status may be called from another task or core.
// Everything else, load included, belongs to the task that calls scan, between two
// cycles.
// Very large object (two program buffers), meant for static storage in internal RAM:
// on ESP32-S3 the atomic operations on the requests use compare-and-swap there, and a
// spinlock if the object is in external RAM.
class Controller {
public:
    // The ports, the registry and the links must outlive the controller. The
    // configuration is copied. Without a component link, programs that use components
    // are refused; without a retain link, no variable is retained.
    Controller(Clock& clock, IoDriver& io, Watchdog& watchdog, const BlockRegistry& blocks,
               const ControllerConfig& config, ComponentLink* components = nullptr,
               RetainLink* retain = nullptr);
    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;

    // Accepted in STARTING and STOP, else kBusy. The binary is copied: the buffer is free
    // as soon as the call returns. A program whose worst case exceeds its share of the
    // period is refused with kTooSlow. A refused load changes nothing; an accepted one
    // resets the program memory, inputs excepted, and drops a pending run request. The
    // duration grows with the size of the binary.
    LoadResult load(const uint8_t* data, size_t size);

    // The free program buffer, of kMaxProgramSize bytes, so that a program can be read
    // there and loaded from there without another buffer. nullptr when load would be
    // refused as busy. Its content lasts until the next load. Same task as scan.
    uint8_t* loadBuffer()
    {
        return state_ == State::kStarting || state_ == State::kStop ? binaries_[spare()]
                                                                    : nullptr;
    }

    // Taken by the next cycle that reads the requests, then forgotten.
    void requestRun() { post(kRunRequest); }
    void requestStop() { post(kStopRequest); }  // wins over a run request
    // Applies only to the fault already raised at the time of the call.
    void requestAcknowledge();

    // One cycle.
    void scan();

    // A fault found outside the cycle, such as the cause of a restart. Same task as scan.
    // The rest values are written by the next cycle.
    void reportFault(FaultCode code) { raise(code); }

    // The latest status, unchanged until the next call. For one other task only.
    const ControllerStatus& status() { return status_.read(); }

    State state() const { return state_; }
    Fault fault() const { return fault_; }
    const ScanStats& stats() const { return stats_; }
    const IoStats& ioStats() const { return ioStats_; }
    // History, kept by an acknowledge: number of faults raised (saturates) and the latest.
    uint32_t faultCount() const { return faultCount_; }
    Fault lastFault() const { return lastFault_; }
    const Memory& memory() const { return memory_; }
    // The current program, invalid without one. Same task as scan.
    const Program& program() const { return programs_[active_]; }
    bool hasProgram() const { return programs_[active_].valid(); }
    // Writes a variable that its symbol opens to outside writing, during a run. False,
    // with nothing changed, for any other symbol, a value that does not fit its type, or
    // out of run: a start would erase it. Same task as scan, between two cycles.
    bool writeSymbol(size_t symbol, int32_t value);
    // The check of the binary of the current program; 0 without one. Same task as scan.
    uint32_t programCrc() const { return hasProgram() ? programs_[active_].crc() : 0; }
    // Worst-case duration of one run of the current program; 0 without a program.
    uint32_t worstCaseUs() const { return worstCaseUs(programs_[active_]); }

private:
    // Layout of the request word, from bit 0: one bit per pending request, the fault
    // number noted by the latest acknowledge, the number published by the latest fault.
    static constexpr uint32_t kRunRequest = 1u << 0;
    static constexpr uint32_t kStopRequest = 1u << 1;
    static constexpr uint32_t kAcknowledgeRequest = 1u << 2;
    static constexpr uint32_t kNumberBits = 14;
    static constexpr uint32_t kNumberMask = (1u << kNumberBits) - 1u;
    static constexpr uint32_t kNotedShift = 3;
    static constexpr uint32_t kPublishedShift = 32 - kNumberBits;  // top: wraps alone
    static constexpr uint32_t kNotedField = kNumberMask << kNotedShift;
    static constexpr uint32_t kPublishedField = kNumberMask << kPublishedShift;
    static_assert(kNotedShift + kNumberBits <= kPublishedShift, "the fields overlap");

    static constexpr size_t kSlots = 2;  // the current program and the one being loaded

    uint8_t spare() const { return active_ == 0 ? 1 : 0; }
    void post(uint32_t request) { requests_.fetch_or(request, std::memory_order_release); }
    static bool acknowledgesCurrentFault(uint32_t requests);
    uint32_t worstCaseUs(const Program& program) const;
    bool tooSlow(const Program& program) const;
    void recordInterval(uint32_t startUs);
    void readInputs();
    void applyRequests(uint32_t requests);
    void enterRun();
    void acknowledge();
    void exchangeBeforeRun(bool booting);
    void execute(uint32_t nowMs);
    void writeOutputs(const OutputImage& image);
    void checkIo(bool ok, uint8_t& failures, uint32_t& total, FaultCode code);
    bool overrunFaults(uint32_t durationUs) const;
    void checkEarlyOverrun(uint32_t elapsedUs);
    void checkOverrun(uint32_t durationUs);
    void record(uint32_t durationUs);
    void publishStatus(const OutputImage& written);
    // Enters FAULT; the first fault is kept.
    void raise(FaultCode code, uint16_t instruction = 0);

    Clock& clock_;
    IoDriver& io_;
    Watchdog& watchdog_;
    const BlockRegistry& blocks_;
    ControllerConfig config_;
    ComponentLink* const components_;
    RetainLink* const retain_;

    // One word, so that the requests and both fault numbers change in a single order on
    // every core.
    std::atomic<uint32_t> requests_{0};
    State state_ = State::kStarting;
    Fault fault_;
    Fault lastFault_;
    uint32_t faultCount_ = 0;
    ScanStats stats_;
    IoStats ioStats_;
    uint32_t previousStartUs_ = 0;
    uint8_t inputFailures_ = 0;
    uint8_t outputFailures_ = 0;
    uint8_t overrunStreak_ = 0;
    uint8_t active_ = 0;  // slot of the current program
    bool booted_ = false;  // a first cycle has run

    InputImage readBuffer_ = {};  // a failed read must not touch the program inputs
    Memory memory_;
    TripleBuffer<ControllerStatus> status_;
    Program programs_[kSlots];
    uint8_t binaries_[kSlots][kMaxProgramSize] = {};
};

}  // namespace plc
