// Values of the program memory shown live: sampled by the scan, read by the web task.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include <plc/memory.h>
#include <plc/triple_buffer.h>
#include <plc/types.h>

namespace plc {

inline constexpr size_t kMaxWatched = 64;
inline constexpr uint32_t kLivePeriodMs = 100;  // between two frames, at least

// Looks at the memory after each scan, from the scan task. Must return at once.
class ScanObserver {
public:
    virtual void observe(const Memory& memory, uint32_t nowMs) = 0;

protected:
    ~ScanObserver() = default;
};

struct WatchItem {
    Area area;
    uint16_t index;
};

struct LiveFrame {
    uint32_t view;    // of the list it answers
    uint32_t number;  // of the frame
    uint32_t ms;
    uint16_t count;
    int32_t values[kMaxWatched];  // in the order of the list
};

// Reads addresses separated by spaces, such as "I0 Q3 M12": areas I, Q, M, IW, QW and D.
// Returns their number, or 0 if the text holds none, too many or one that cannot be.
size_t parseWatch(std::string_view text, WatchItem (&items)[kMaxWatched]);

// The scan task calls observe; one other task calls the rest. They exchange without lock
// nor wait: a frame not read in time is replaced by the next one.
class LiveValues final : public ScanObserver {
public:
    // Replaces the list watched. Returns the number of the new view, or 0 if the list is
    // empty, too long or names a cell out of the memory.
    uint32_t watch(const WatchItem* items, size_t count);
    void stop();
    // A frame of the current view not returned before, else nullptr. It stays unchanged
    // until the next call.
    const LiveFrame* next();

    void observe(const Memory& memory, uint32_t nowMs) override;

private:
    struct List {
        uint32_t view;
        uint16_t count;
        WatchItem items[kMaxWatched];
    };

    TripleBuffer<List> lists_;
    TripleBuffer<LiveFrame> frames_;
    // Web side.
    uint32_t views_ = 0;
    uint32_t view_ = 0;  // 0: none
    uint32_t read_ = 0;  // number of the latest frame returned
    // Scan side.
    uint32_t frameCount_ = 0;
    uint32_t sampledMs_ = 0;
    bool sampled_ = false;
};

}  // namespace plc
