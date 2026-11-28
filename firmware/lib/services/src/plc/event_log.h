// The latest events of the station, kept in memory.
#pragma once

#include <cstddef>
#include <cstdint>

namespace plc {

inline constexpr size_t kMaxEvents = 32;

enum class EventKind : uint8_t {
    kState,         // detail: the new state
    kFault,         // detail: the fault code
    kProgram,       // a new program
    kProject,       // a new project
    kNetwork,       // new network settings
    kPassword,      // created or changed
    kLoginRefused,  // detail: the network it came from
    kReset,         // by the button; detail: 1 if complete
    kConfirmation,  // of a link; detail: 1 saved, 0 not
    kStation,       // new station settings; detail: 1 with automatic start
};

struct Event {
    uint32_t ms;  // since the start, wraps
    EventKind kind;
    uint8_t detail;
};

// The oldest event makes room for a new one. Used by one task.
class EventLog {
public:
    void add(uint32_t nowMs, EventKind kind, uint8_t detail = 0)
    {
        events_[(first_ + count_) % kMaxEvents] = {nowMs, kind, detail};
        if (count_ < kMaxEvents) {
            ++count_;
        } else {
            first_ = (first_ + 1) % kMaxEvents;
        }
    }
    size_t count() const { return count_; }
    const Event& at(size_t index) const { return events_[(first_ + index) % kMaxEvents]; }

private:
    Event events_[kMaxEvents] = {};
    size_t first_ = 0;
    size_t count_ = 0;
};

}  // namespace plc
