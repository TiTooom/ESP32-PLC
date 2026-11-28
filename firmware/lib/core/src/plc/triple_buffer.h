// Latest value passed from one producer to one consumer, without lock nor wait.
#pragma once

#include <atomic>
#include <cstdint>

namespace plc {

// Three slots: one owned by the producer, one by the consumer, one shared. A side trades
// its slot against the shared one in a single exchange, so a slot never has two owners.
// On ESP32-S3 keep the object in internal RAM: the exchange uses compare-and-swap there,
// and a spinlock in external RAM.
template <class T>
class TripleBuffer {
public:
    // Producer. Holds an old value: write it whole before publishing.
    T& writeSlot() { return slots_[back_]; }

    // Producer. Release: the consumer that takes the slot sees its content. Acquire: the
    // slot received is written only after the consumer's last reads of it.
    void publish()
    {
        back_ = shared_.exchange(back_ | kFresh, std::memory_order_acq_rel) & kIndexMask;
    }

    // Consumer. The latest published value, unchanged until the next call; all zeros
    // before the first publication.
    const T& read()
    {
        // Relaxed is enough for the test: only this side clears kFresh, so it is still
        // set at the exchange, which sees the content of the publication (acquire) and
        // hands the old slot back after the reads of it (release).
        if ((shared_.load(std::memory_order_relaxed) & kFresh) != 0) {
            front_ = shared_.exchange(front_, std::memory_order_acq_rel) & kIndexMask;
        }
        return slots_[front_];
    }

private:
    static constexpr uint32_t kIndexMask = 3;
    static constexpr uint32_t kFresh = 4;  // the shared slot holds an unread publication

    T slots_[3] = {};
    std::atomic<uint32_t> shared_{1};  // index of the shared slot, and kFresh
    uint32_t back_ = 0;                // producer only
    uint32_t front_ = 2;               // consumer only
};

}  // namespace plc
