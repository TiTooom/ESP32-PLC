// A component: a piece of hardware or a communication, seen by a program as a block.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/block.h>
#include <plc/types.h>

namespace plc {

// Static description. The strings must outlive the component host.
struct ComponentDescriptor {
    const char* type;
    uint16_t version;
    const PinInfo* pins;  // own pins: inputs then outputs, kMaxTextPins STRING each way
    uint8_t pinCount;
    uint32_t periodMs;          // between two updates; 0 means 1
    uint32_t maxCallMs;         // longest begin or update; 0 means kDefaultMaxCallMs
    uint32_t commandTimeoutMs;  // longer cycle silence: safe state and error; 0: never
    bool hasCommand;            // adds the execute, busy and done pins
    bool critical;              // its failure is a controller fault
    bool updatesWhenStopped;
};

enum class UpdateStatus : uint8_t { kOk, kBusy, kError };

// Value of the "error" pin.
enum class ComponentError : uint8_t {
    kNone,
    kBeginFailed,
    kUpdateFailed,
    kTimeout,    // call too long, or component no longer served
    kNoCommand,  // the scan cycle is silent
};

// The calls come from the service task, never from the scan cycle. Each one must return
// within a bounded time, and nothing may be allocated after begin. descriptor is read
// once, when the component is added.
class Component {
public:
    virtual const ComponentDescriptor& descriptor() const = 0;
    // Prepares the component, again after a failure. False on failure.
    virtual bool begin() = 0;
    // Own pins only, in the order of the descriptor. The inputs are zero out of RUN. The
    // outputs hold the latest accepted values and may be left unchanged.
    // start: a new command begins; the component keeps the inputs it needs to finish it.
    // During a command, kBusy: it goes on; kOk: it is done. Otherwise both mean success.
    virtual UpdateStatus update(const int32_t* inputs, int32_t* outputs, bool start) = 0;
    // The STRING pins, in the order of the descriptor, for those who have some. Their
    // cells in "inputs" and "outputs" are not used. textInputs comes just before update
    // (empty texts out of RUN; the capacity is that of the bound variable in RUN, else
    // kMaxStringCapacity), textOutputs just after a successful one: it gets the
    // latest texts, may change them, and keeps each one terminated within
    // kMaxStringCapacity. Both count in the time of the call.
    virtual void textInputs(const StringSlot* texts, size_t count)
    {
        static_cast<void>(texts);
        static_cast<void>(count);
    }
    virtual void textOutputs(StringSlot* texts, size_t count)
    {
        static_cast<void>(texts);
        static_cast<void>(count);
    }
    // Puts the hardware at rest and abandons any command. Must be safe on a component
    // that is not prepared: it follows every failed begin. A prepared component stays
    // prepared: update may follow without a new begin.
    // Must be short and bounded: it delays the safe state of other components.
    virtual void safeState() = 0;

protected:
    virtual ~Component() = default;
};

// Key of a component type in a program: CRC-32 of its name. 0 for nullptr.
uint32_t componentTypeKey(const char* type);

}  // namespace plc
