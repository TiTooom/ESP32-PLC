// A simulated component driven by the test: results, outputs, call durations (through the
// fake clock) and a log of the calls.
#pragma once

#include <plc/component.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "fake_ports.h"

namespace sim {

inline plc::PinInfo in(const char* name, plc::ValueType type = plc::ValueType::kDint)
{
    return {name, type, plc::PinDirection::kInput};
}
inline plc::PinInfo out(const char* name, plc::ValueType type = plc::ValueType::kDint)
{
    return {name, type, plc::PinDirection::kOutput};
}

struct Spec {
    std::string type = "Sim";
    uint16_t version = 1;
    std::vector<plc::PinInfo> inputs;
    std::vector<plc::PinInfo> outputs;
    uint32_t periodMs = 10;
    uint32_t maxCallMs = 0;
    uint32_t commandTimeoutMs = 0;
    bool command = false;
    bool critical = false;
    bool updatesWhenStopped = false;
};

enum class Call { kBegin, kUpdate, kSafeState };

struct Record {
    Call call;
    uint32_t atMs;                // time at the start of the call
    bool start;                   // update only
    std::vector<int32_t> inputs;  // update only: own inputs as received
};

class SimComponent final : public plc::Component {
public:
    SimComponent(FakeClock& clock, Spec setup) : spec(std::move(setup)), clock_(clock)
    {
        pins = spec.inputs;
        pins.insert(pins.end(), spec.outputs.begin(), spec.outputs.end());
        outputs.assign(spec.outputs.size(), 0);
        desc.type = spec.type.c_str();
        desc.version = spec.version;
        desc.pins = pins.empty() ? nullptr : pins.data();
        desc.pinCount = static_cast<uint8_t>(pins.size());
        desc.periodMs = spec.periodMs;
        desc.maxCallMs = spec.maxCallMs;
        desc.commandTimeoutMs = spec.commandTimeoutMs;
        desc.hasCommand = spec.command;
        desc.critical = spec.critical;
        desc.updatesWhenStopped = spec.updatesWhenStopped;
    }
    SimComponent(const SimComponent&) = delete;
    SimComponent& operator=(const SimComponent&) = delete;

    const plc::ComponentDescriptor& descriptor() const override { return desc; }

    bool begin() override
    {
        log.push_back({Call::kBegin, clock_.FakeClock::nowMs(), false, {}});
        if (onBegin) onBegin();
        clock_.advanceUs(beginUs);
        return beginOk;
    }

    plc::UpdateStatus update(const int32_t* inputs, int32_t* results, bool start) override
    {
        Record record{Call::kUpdate, clock_.FakeClock::nowMs(), start, {}};
        record.inputs.assign(inputs, inputs + spec.inputs.size());
        log.push_back(record);
        // The hook runs while the inputs are still being used.
        if (onUpdate) onUpdate(inputs, results, start);
        if (writes) {
            for (size_t i = 0; i < outputs.size(); ++i) results[i] = outputs[i];
        }
        clock_.advanceUs(updateUs);
        if (!next.empty()) {
            const plc::UpdateStatus result = next.front();
            next.pop_front();
            return result;
        }
        return status;
    }

    void safeState() override
    {
        log.push_back({Call::kSafeState, clock_.FakeClock::nowMs(), false, {}});
        if (onSafeState) onSafeState();
    }

    // ---- log

    size_t count(Call call) const
    {
        size_t total = 0;
        for (const Record& record : log) total += record.call == call ? 1u : 0u;
        return total;
    }
    size_t begins() const { return count(Call::kBegin); }
    size_t updates() const { return count(Call::kUpdate); }
    size_t safeStates() const { return count(Call::kSafeState); }
    size_t starts() const
    {
        size_t total = 0;
        for (const Record& record : log) total += record.start ? 1u : 0u;
        return total;
    }
    // Index in the log of the first record of this kind at or after `from`; -1 if none.
    int indexOf(Call call, size_t from = 0) const
    {
        for (size_t i = from; i < log.size(); ++i) {
            if (log[i].call == call) return static_cast<int>(i);
        }
        return -1;
    }
    int indexOfStart() const
    {
        for (size_t i = 0; i < log.size(); ++i) {
            if (log[i].start) return static_cast<int>(i);
        }
        return -1;
    }
    // The latest update; the test must know that there is one.
    const Record& lastUpdate() const
    {
        size_t i = log.size();
        while (i > 0 && log[i - 1].call != Call::kUpdate) --i;
        return log.at(i - 1);
    }
    void clearLog() { log.clear(); }

    const Spec spec;
    // Public so that a test can break it before ComponentHost::add.
    plc::ComponentDescriptor desc{};
    std::vector<plc::PinInfo> pins;  // own pins: inputs then outputs

    // ---- behaviour

    bool beginOk = true;
    uint64_t beginUs = 0;
    uint64_t updateUs = 0;
    plc::UpdateStatus status = plc::UpdateStatus::kOk;
    std::deque<plc::UpdateStatus> next;  // results of the coming updates, before `status`
    std::vector<int32_t> outputs;        // written by every update
    bool writes = true;                  // false: the update leaves its outputs untouched

    std::function<void()> onBegin;
    std::function<void(const int32_t*, int32_t*, bool)> onUpdate;
    std::function<void()> onSafeState;

    std::vector<Record> log;

private:
    FakeClock& clock_;
};

}  // namespace sim
