// The components of a board and their exchanges with the scan cycle.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <plc/component.h>
#include <plc/config.h>
#include <plc/memory.h>
#include <plc/port_interfaces.h>
#include <plc/program.h>
#include <plc/triple_buffer.h>

namespace plc {

// The components as the controller sees them. Only the cycle task calls these functions,
// and none of them may block.
class ComponentLink : public ComponentResolver {
public:
    // After a successful load: places the instances of the program.
    virtual void bind(const Program& program) = 0;
    // Before the program: component outputs to pins.
    virtual void beginScan(Memory& memory) = 0;
    // After the decisions of a cycle: pins to components. running: the cycle drives them,
    // that is, it ends in RUN and is not the first one.
    virtual void endScan(const Memory& memory, bool running) = 0;
    // As seen by the latest beginScan.
    virtual bool criticalFailure() const = 0;

protected:
    ~ComponentLink() = default;
};

// How the components are shared between service tasks, called groups.
enum class ServiceLayout : uint8_t {
    kSingleTask,  // one group: serviceAll
    kSplit,  // one group per critical or slow component, one for the others: serviceGroup
};

// Two sides which may run on different cores. The cycle side (find and the ComponentLink
// functions) never calls a component. The service side (service, serviceAll) is the only
// one that does. After the start they share only triple buffers, the flag that closes add,
// and what add has written, which no longer changes.
// All components are added before either side starts. A given component is served by one
// task at a time.
// Each side watches the other: the service a silent cycle (commandTimeoutMs), the cycle a
// component that is no longer served.
// Large object (several KB), meant for static storage in internal RAM.
class ComponentHost : public ComponentLink {
public:
    explicit ComponentHost(Clock& clock, ServiceLayout layout = ServiceLayout::kSingleTask)
        : clock_(clock), layout_(layout)
    {
    }
    ComponentHost(const ComponentHost&) = delete;
    ComponentHost& operator=(const ComponentHost&) = delete;

    // The component must outlive the host; the name is copied. False if the host is full or
    // already used (bind, beginScan, endScan, service or serviceAll), the name is empty,
    // too long or taken, the component is already there, or its descriptor is out of
    // limits.
    bool add(const char* name, Component& component);
    size_t count() const { return count_; }
    // A component as a program sees it: written by add, then readable by any task.
    // nullptr out of range.
    const char* instanceName(size_t index) const
    {
        return index < count_ ? slots_[index].name : nullptr;
    }
    const BlockType* instanceType(size_t index) const
    {
        return index < count_ ? &slots_[index].type : nullptr;
    }

    const BlockType* find(uint32_t typeKey, const char* name,
                          size_t nameLength) const override;
    void bind(const Program& program) override;
    void beginScan(Memory& memory) override;
    void endScan(const Memory& memory, bool running) override;
    bool criticalFailure() const override { return criticalFailure_; }

    // At most one begin or update of this component, and safeState when due. Each call is
    // a sign of life for the cycle. No component is served if the index is out of range.
    void service(size_t index);
    // First puts at rest every component that has to be, then serves each of them.
    void serviceAll();
    // The same for the components of one group. Each group belongs to one task.
    void serviceGroup(size_t group);
    // Groups in use, and the longest time the calls of one of them may take in a pass.
    size_t groupCount() const { return groups_; }
    uint32_t groupCallMs(size_t group) const;
    // Index of the first component whose commandTimeoutMs does not exceed two cycle
    // periods and its own period, so that it would see silences which are not; count()
    // if every timeout is long enough.
    size_t firstShortCommandTimeout(uint32_t cyclePeriodMs) const;

private:
    static constexpr size_t kStatusPins = 2;   // valid, error
    static constexpr size_t kCommandPins = 3;  // execute, busy, done
    static constexpr size_t kMaxOwnPins = kMaxPins - kStatusPins;

    // From the cycle to the service.
    struct Orders {
        int32_t inputs[kMaxOwnPins];
        StringSlot texts[kMaxTextPins];  // STRING inputs
        uint32_t timeMs;        // end of the cycle that gave them
        uint32_t cycle;         // number of that cycle
        uint32_t exits;         // times the component stopped being driven
        uint32_t command;       // number of the latest command asked
        uint32_t commandExits;  // value of exits when it was asked
        bool running;           // in RUN and used by the program
    };

    // From the service to the cycle.
    struct Status {
        int32_t outputs[kMaxOwnPins];
        StringSlot texts[kMaxTextPins];  // STRING outputs
        uint32_t exits;     // latest value handled
        uint32_t command;   // latest command started or dropped
        uint32_t failures;  // since the start, wraps
        uint32_t beats;     // service calls, wraps: the sign of life
        ComponentError error;
        bool valid;
        bool busy;  // a command is in progress
        bool done;
    };

    struct CycleSide {
        int16_t instance = -1;  // in the bound program; -1 if absent
        // String variables of the STRING pins in that program.
        int16_t textFrom[kMaxTextPins] = {};
        int16_t textTo[kMaxTextPins] = {};
        uint32_t exits = 0;
        uint32_t command = 0;
        uint32_t commandExits = 0;
        uint32_t failureMark = 0;  // failures that do not count for this run
        uint32_t beats = 0;        // latest sign of life seen
        uint32_t beatMs = 0;       // when it was first seen
        bool watching = false;     // a first look has started the delay
        bool silent = false;       // no new sign of life for too long
        bool running = false;      // driven at the latest endScan
        bool execute = false;      // as left by that cycle
        bool shownBusy = false;    // as given to the program by the latest beginScan
        bool commandOpen = false;  // pending or in progress at that time, shown or not
        bool doneStale = false;    // a command was lost: an earlier done must not answer it
    };

    struct ServiceSide {
        Status status = {};  // the value to publish
        uint32_t silentCycle = 0;
        uint32_t anchorMs = 0;  // start of the latest update, end of begin, or failure
        bool prepared = false;
        bool waiting = false;  // a failure delays the next begin
        bool silent = false;
    };

    struct Slot {
        // Written by add, then only read.
        Component* component = nullptr;
        char name[kMaxNameLength + 1] = {};
        uint8_t nameLength = 0;
        uint8_t inputs = 0;  // own pins
        uint8_t outputs = 0;
        uint8_t textInputs = 0;  // STRING pins among them
        uint8_t textOutputs = 0;
        bool hasCommand = false;
        bool critical = false;
        bool updatesWhenStopped = false;
        uint32_t periodMs = 1;
        uint32_t maxCallMs = 0;
        uint32_t commandTimeoutMs = 0;
        uint32_t silenceLimitMs = 0;  // longest time without a sign of life of the service
        uint8_t group = 0;
        PinInfo pins[kMaxPins] = {};  // as seen by a program
        BlockType type = {};

        TripleBuffer<Orders> orders;  // produced by the cycle
        TripleBuffer<Status> status;  // produced by the service

        CycleSide cycle;      // cycle side only
        ServiceSide service;  // service side only
    };

    static bool descriptorFits(const ComponentDescriptor& descriptor);
    static void describe(Slot& slot, const ComponentDescriptor& descriptor);
    void watchService(Slot& slot, const Status& status, uint32_t nowMs);
    static void writePins(Slot& slot, const Status& status, Memory& memory);
    static void readPins(Slot& slot, const Memory& memory, Orders& orders);
    static void abandonCommand(Status& status);
    static void fail(Slot& slot, ComponentError error);
    static bool cycleSilent(const Slot& slot, const Orders& orders, uint32_t nowMs);
    static void publish(Slot& slot);
    void markUsed() { used_.store(1, std::memory_order_relaxed); }
    bool rest(Slot& slot, const Orders& orders, uint32_t nowMs, bool atRest);
    void serve(Slot& slot, bool atRest);
    void serveMembers(uint32_t members);  // one bit per slot
    void restInTime(Slot& slot);
    void assignGroup(Slot& slot);
    void prepare(Slot& slot, bool driven);
    void update(Slot& slot, const Orders& orders, uint32_t nowMs);

    Clock& clock_;
    const ServiceLayout layout_;
    size_t count_ = 0;
    size_t groups_ = 0;        // written by add, then only read
    int sharedGroup_ = -1;     // written by add: group of the components without their own
    // Set by both sides, read by add. It only refuses an add made after a use that the
    // caller has already ordered before it: no data depends on it, so relaxed is enough.
    std::atomic<uint32_t> used_{0};
    uint32_t cycles_ = 0;           // cycle side only
    bool looked_ = false;           // cycle side only: beginScan called in this cycle
    bool running_ = false;          // cycle side only: state at the latest endScan
    bool criticalFailure_ = false;  // cycle side only
    Slot slots_[kMaxComponents];
};

}  // namespace plc
