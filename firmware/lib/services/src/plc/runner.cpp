#include <plc/runner.h>

#include <plc/config.h>

namespace plc {

StartReport Runner::start(ResetCause cause, const uint8_t* builtIn, size_t size)
{
    StartReport report;
    const BootVerdict verdict = guard_.start(cause);
    report.fault = verdict.fault;
    report.tooManyCrashes = verdict.tooMany;
    const StoreState stored = store_.open();
    report.damagedStore = stored == StoreState::kCorrupt;
    retain_.open();

    // The program that was running must not run again after too many crashes.
    bool reverted = false;
    bool allowed = true;
    if (verdict.tooMany) {
        if (store_.hasPrevious()) {
            reverted = store_.revert();
            allowed = reverted;
        } else {
            store_.discard();
            allowed = false;
        }
    }

    if (allowed) {
        if (loadStored(ProgramStore::Which::kActive, report)) {
            report.source = reverted ? ProgramSource::kPrevious : ProgramSource::kStored;
        } else if (loadStored(ProgramStore::Which::kPrevious, report)) {
            store_.revert();
            report.source = ProgramSource::kPrevious;
        } else if (stored == StoreState::kEmpty && builtIn != nullptr &&
                   controller_.load(builtIn, size).ok()) {
            report.source = ProgramSource::kBuiltIn;
        }
    }

    if (report.fault != FaultCode::kNone) controller_.reportFault(report.fault);
    startedMs_ = clock_.nowMs();
    // Values that only the kept memory holds would be lost by a power cut: no run yet,
    // so they can be written now.
    persistDue_ = true;
    persist(startedMs_);
    return report;
}

bool Runner::loadStored(ProgramStore::Which which, StartReport& report)
{
    const bool present = which == ProgramStore::Which::kActive ? store_.hasActive()
                                                               : store_.hasPrevious();
    if (!present) return false;
    uint8_t* buffer = controller_.loadBuffer();
    if (buffer == nullptr) return false;
    // A program that cannot be read is refused by the load, as an empty one.
    const size_t size = store_.read(which, buffer, kMaxProgramSize);
    const LoadResult result = controller_.load(buffer, size);
    if (!result.ok()) report.refused = result.error;
    return result.ok();
}

bool Runner::cycle()
{
    const State before = controller_.state();
    if (exchange_ != nullptr) exchange_->beforeScan(controller_);
    controller_.scan();
    beats_.fetch_add(1, std::memory_order_relaxed);
    const bool running = controller_.state() == State::kRun;
    if (before == State::kRun && !running) persistDue_ = true;

    const uint32_t nowMs = clock_.nowMs();
    if (observer_ != nullptr) observer_->observe(controller_.memory(), nowMs);
    if (exchange_ != nullptr) exchange_->afterScan(controller_, nowMs);
    // Unsigned differences: correct when the counter wraps.
    const bool due = persistDue_ && !running &&
                     (!persistFailed_ || nowMs - failedMs_ >= kPersistRetryMs);
    bool held = due && persist(nowMs);
    if (mailbox_ != nullptr && mailbox_->pending()) {
        writing_.store(true, std::memory_order_release);
        if (mailbox_->serve(controller_.state() == State::kRun)) {
            held = true;
            // As after a write of the retained values.
            beats_.fetch_add(1, std::memory_order_release);
        }
        writing_.store(false, std::memory_order_release);
    }
    if (!stable_ && nowMs - startedMs_ >= kStableMs) {
        guard_.stable();
        stable_ = true;
    }
    return held;
}

bool Runner::persist(uint32_t nowMs)
{
    writing_.store(true, std::memory_order_release);
    const PersistResult result = retain_.persist();
    persistFailed_ = result == PersistResult::kFailed;
    if (persistFailed_) {
        failedMs_ = nowMs;
        persistFailures_.fetch_add(1, std::memory_order_relaxed);
    } else {
        persistDue_ = false;
    }
    const bool tried = result != PersistResult::kUnchanged;
    // A new sign of life before the end of the write is told: the time it took is not
    // taken for a stopped scan.
    if (tried) beats_.fetch_add(1, std::memory_order_release);
    writing_.store(false, std::memory_order_release);
    return tried;
}

}  // namespace plc
