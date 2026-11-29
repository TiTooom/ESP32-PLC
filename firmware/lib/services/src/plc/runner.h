// A whole station: what happens at start-up and around each scan.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <plc/controller.h>
#include <plc/crash_guard.h>
#include <plc/exchange.h>
#include <plc/live_values.h>
#include <plc/port_interfaces.h>
#include <plc/program.h>
#include <plc/program_store.h>
#include <plc/retain_keeper.h>
#include <plc/scan_mailbox.h>
#include <plc/system.h>

namespace plc {

inline constexpr uint32_t kStableMs = 60000;       // a run that long clears the crashes
inline constexpr uint32_t kPersistRetryMs = 5000;  // pause after a failed flash write

enum class ProgramSource : uint8_t { kNone, kStored, kPrevious, kBuiltIn };

struct StartReport {
    ProgramSource source = ProgramSource::kNone;
    FaultCode fault = FaultCode::kNone;     // cause of the restart
    LoadError refused = LoadError::kNone;   // why a stored program was not used
    bool damagedStore = false;              // the choice of programs could not be read
    bool tooManyCrashes = false;
};

// start, then cycle for ever, from one task at a time. beats, writingFlash, stalled and
// persistFailures may be called from another task.
class Runner final : public ScanLoop {
public:
    // Everything must outlive the runner. The controller must use the keeper as its
    // retain link. Without a mailbox, no other task can hand work to the cycle; the
    // observer sees the memory after each scan; the exchange serves a network service
    // around it.
    Runner(Controller& controller, ProgramStore& store, RetainKeeper& retain,
           CrashGuard& guard, Clock& clock, ScanMailbox* mailbox = nullptr,
           ScanObserver* observer = nullptr, ScanExchange* exchange = nullptr)
        : controller_(controller),
          store_(store),
          retain_(retain),
          guard_(guard),
          clock_(clock),
          mailbox_(mailbox),
          observer_(observer),
          exchange_(exchange)
    {
    }

    // Once, before the first cycle: reads the stored program and loads it. After a crash
    // or a watchdog restart, the controller starts in FAULT. After kCrashLimit of them in
    // a row, the previous program is used, or none. The built-in program serves only
    // when no program was ever saved: give none if the storage cannot be used. Writes the
    // retained values that a restart kept to flash.
    StartReport start(ResetCause cause, const uint8_t* builtIn = nullptr, size_t size = 0);

    // One scan. Then, between two cycles: when a run has ended, writes the retained
    // values to flash, and does the job another task handed over. True if that held the
    // cycle up.
    bool cycle() override;
    uint32_t beats() const override { return beats_.load(std::memory_order_acquire); }
    bool writingFlash() const override { return writing_.load(std::memory_order_acquire); }
    void stalled() override { guard_.announceStall(); }

    // Failed writes of the retained values to flash.
    uint32_t persistFailures() const { return persistFailures_.load(std::memory_order_relaxed); }

private:
    bool loadStored(ProgramStore::Which which, StartReport& report);
    // Writes the retained values to flash. True if a write was tried.
    bool persist(uint32_t nowMs);

    Controller& controller_;
    ProgramStore& store_;
    RetainKeeper& retain_;
    CrashGuard& guard_;
    Clock& clock_;
    ScanMailbox* const mailbox_;
    ScanObserver* const observer_;
    ScanExchange* const exchange_;

    std::atomic<uint32_t> beats_{0};
    uint32_t startedMs_ = 0;
    uint32_t failedMs_ = 0;
    std::atomic<uint32_t> persistFailures_{0};
    std::atomic<bool> writing_{false};
    bool stable_ = false;
    bool persistDue_ = false;
    bool persistFailed_ = false;  // the latest attempt
};

}  // namespace plc
