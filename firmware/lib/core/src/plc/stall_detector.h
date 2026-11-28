// Tells that a counter which should keep moving has stopped.
#pragma once

#include <cstdint>

namespace plc {

class StallDetector {
public:
    explicit StallDetector(uint32_t limitMs) : limitMs_(limitMs) {}

    // True once the counter has not changed for more than the limit. The first look
    // starts the delay. nowMs is a free running counter of milliseconds.
    bool stalled(uint32_t beats, uint32_t nowMs)
    {
        if (!watching_ || beats != beats_) {
            watching_ = true;
            beats_ = beats;
            sinceMs_ = nowMs;
            return false;
        }
        // Unsigned difference: correct when the counter wraps.
        return nowMs - sinceMs_ > limitMs_;
    }

private:
    const uint32_t limitMs_;
    uint32_t beats_ = 0;
    uint32_t sinceMs_ = 0;
    bool watching_ = false;
};

}  // namespace plc
