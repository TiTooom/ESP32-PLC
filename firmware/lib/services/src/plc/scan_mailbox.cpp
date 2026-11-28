#include <plc/scan_mailbox.h>

namespace plc {

bool ScanMailbox::call(ScanJob& job)
{
    if (state_.load(std::memory_order_acquire) != kIdle) return false;
    job_ = &job;
    state_.store(kPosted, std::memory_order_release);
    const uint32_t start = clock_.nowMs();
    for (;;) {
        const uint32_t state = state_.load(std::memory_order_acquire);
        if (state == kDone) {
            state_.store(kIdle, std::memory_order_release);
            return true;
        }
        if (state == kPosted && clock_.nowMs() - start >= replyMs_) {
            // Taken back, unless the scan task takes it at this very moment.
            uint32_t expected = kPosted;
            if (state_.compare_exchange_strong(expected, kIdle, std::memory_order_acq_rel)) {
                return false;
            }
        }
        pause_.pause();
    }
}

bool ScanMailbox::serve(bool running)
{
    uint32_t expected = kPosted;
    if (!state_.compare_exchange_strong(expected, kTaken, std::memory_order_acq_rel)) {
        return false;
    }
    const bool held = job_->run(running);
    state_.store(kDone, std::memory_order_release);
    return held;
}

}  // namespace plc
