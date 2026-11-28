// Work that only the scan task may do, handed to it between two cycles.
#pragma once

#include <atomic>
#include <cstdint>

#include <plc/port_interfaces.h>
#include <plc/system.h>

namespace plc {

// Longest wait for the scan to take a job, on top of two of its periods.
inline constexpr uint32_t kScanReplyMs = 1000;

class ScanJob {
public:
    // By the scan task, between two cycles. running: a program runs, so nothing may be
    // written to flash. True if the work held the cycle up.
    virtual bool run(bool running) = 0;

protected:
    ~ScanJob() = default;
};

// One job at a time, from one other task.
class ScanMailbox {
public:
    // The clock and the pause must outlive the mailbox. periodMs: of the scan.
    ScanMailbox(Clock& clock, Pause& pause, uint32_t periodMs = 10)
        : clock_(clock), pause_(pause), replyMs_(kScanReplyMs + 2 * periodMs)
    {
    }

    // Hands the job over and waits until it is done. False if the scan task did not take
    // it in time: it will then never run. A job taken is waited for to its end,
    // since it works on what the caller owns. Never from the scan task.
    bool call(ScanJob& job);

    // Scan task only.
    bool pending() const { return state_.load(std::memory_order_relaxed) == kPosted; }
    // Runs the job posted, if any. True if it held the cycle up.
    bool serve(bool running);

private:
    static constexpr uint32_t kIdle = 0;
    static constexpr uint32_t kPosted = 1;
    static constexpr uint32_t kTaken = 2;
    static constexpr uint32_t kDone = 3;

    Clock& clock_;
    Pause& pause_;
    const uint32_t replyMs_;
    std::atomic<uint32_t> state_{kIdle};
    ScanJob* job_ = nullptr;  // written before kPosted, read after kTaken
};

}  // namespace plc
