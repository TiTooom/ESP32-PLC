#include <plc/component_host.h>

#include <cstring>

#include <plc/crc32.h>

namespace plc {

namespace {

// A component is never called by the virtual machine; its block type still has a step.
void noStep(void*, int32_t*, uint32_t) {}

// A text of capacity "capacity", with a length within it and terminated.
void copyText(StringSlot& to, const StringSlot& from, size_t capacity)
{
    if (capacity > kMaxStringCapacity) capacity = kMaxStringCapacity;
    size_t length = from.length;
    if (length > capacity) length = capacity;
    std::memmove(to.text, from.text, length);
    to.text[length] = '\0';
    to.length = static_cast<uint8_t>(length);
    to.capacity = static_cast<uint8_t>(capacity);
}

bool tooLong(uint32_t elapsedUs, uint32_t maxCallMs)
{
    // In 64 bits: a large limit does not fit in 32 bits once in microseconds.
    return elapsedUs > static_cast<uint64_t>(maxCallMs) * 1000u;
}

}  // namespace

uint32_t componentTypeKey(const char* type)
{
    return type == nullptr ? 0 : crc32(type, std::strlen(type));
}

// ---- before the start

bool ComponentHost::descriptorFits(const ComponentDescriptor& descriptor)
{
    if (descriptor.type == nullptr || descriptor.type[0] == '\0') return false;
    const size_t added = kStatusPins + (descriptor.hasCommand ? kCommandPins : 0);
    if (descriptor.pinCount > kMaxPins - added) return false;
    if (descriptor.pinCount != 0 && descriptor.pins == nullptr) return false;

    bool outputSeen = false;
    size_t textInputs = 0;
    size_t textOutputs = 0;
    for (size_t i = 0; i < descriptor.pinCount; ++i) {
        const PinInfo& pin = descriptor.pins[i];
        // STRING is the last type: unknown codes are above it.
        if (pin.name == nullptr || pin.type > ValueType::kString) return false;
        const size_t text = pin.type == ValueType::kString ? 1 : 0;
        if (pin.direction == PinDirection::kOutput) {
            outputSeen = true;
            textOutputs += text;
        } else if (pin.direction != PinDirection::kInput || outputSeen) {
            return false;
        } else {
            textInputs += text;
        }
    }
    return textInputs <= kMaxTextPins && textOutputs <= kMaxTextPins;
}

// Copies the descriptor and builds the block type: own inputs, execute, own outputs,
// busy, done, valid, error.
void ComponentHost::describe(Slot& slot, const ComponentDescriptor& descriptor)
{
    slot.hasCommand = descriptor.hasCommand;
    slot.critical = descriptor.critical;
    slot.updatesWhenStopped = descriptor.updatesWhenStopped;
    slot.periodMs = descriptor.periodMs != 0 ? descriptor.periodMs : 1;
    slot.maxCallMs = descriptor.maxCallMs != 0 ? descriptor.maxCallMs : kDefaultMaxCallMs;
    slot.commandTimeoutMs = descriptor.commandTimeoutMs;

    uint8_t inputs = 0;
    while (inputs < descriptor.pinCount &&
           descriptor.pins[inputs].direction == PinDirection::kInput) {
        ++inputs;
    }
    slot.inputs = inputs;
    slot.outputs = static_cast<uint8_t>(descriptor.pinCount - inputs);
    slot.textInputs = 0;
    slot.textOutputs = 0;
    for (size_t i = 0; i < descriptor.pinCount; ++i) {
        if (descriptor.pins[i].type != ValueType::kString) continue;
        ++(i < inputs ? slot.textInputs : slot.textOutputs);
    }

    uint8_t total = 0;
    const auto append = [&slot, &total](const PinInfo& pin) { slot.pins[total++] = pin; };
    for (size_t i = 0; i < inputs; ++i) append(descriptor.pins[i]);
    if (slot.hasCommand) append({"execute", ValueType::kBool, PinDirection::kInput});
    for (size_t i = inputs; i < descriptor.pinCount; ++i) append(descriptor.pins[i]);
    if (slot.hasCommand) {
        append({"busy", ValueType::kBool, PinDirection::kOutput});
        append({"done", ValueType::kBool, PinDirection::kOutput});
    }
    append({"valid", ValueType::kBool, PinDirection::kOutput});
    append({"error", ValueType::kInt, PinDirection::kOutput});

    slot.type = {componentTypeKey(descriptor.type),
                 descriptor.version,
                 descriptor.type,
                 slot.pins,
                 total,
                 0,
                 &noStep,
                 0};
}

bool ComponentHost::add(const char* name, Component& component)
{
    if (used_.load(std::memory_order_relaxed) != 0) return false;
    if (count_ >= kMaxComponents || name == nullptr) return false;
    size_t length = 0;
    while (length <= kMaxNameLength && name[length] != '\0') ++length;
    if (length == 0 || length > kMaxNameLength) return false;
    for (size_t i = 0; i < count_; ++i) {
        const Slot& other = slots_[i];
        if (other.component == &component ||
            (other.nameLength == length && std::memcmp(other.name, name, length) == 0)) {
            return false;
        }
    }
    const ComponentDescriptor& descriptor = component.descriptor();
    if (!descriptorFits(descriptor)) return false;

    Slot& slot = slots_[count_];
    describe(slot, descriptor);
    std::memcpy(slot.name, name, length);
    slot.nameLength = static_cast<uint8_t>(length);
    slot.component = &component;
    ++count_;
    assignGroup(slot);
    return true;
}

// Puts the component in its group, and gives each member of that group the time the cycle
// waits for a sign of life: the task may first make the calls of all the others.
void ComponentHost::assignGroup(Slot& slot)
{
    const bool alone = layout_ == ServiceLayout::kSplit &&
                       (slot.critical || slot.maxCallMs > kSlowCallMs);
    if (alone) {
        slot.group = static_cast<uint8_t>(groups_++);
    } else {
        if (sharedGroup_ < 0) sharedGroup_ = static_cast<int>(groups_++);
        slot.group = static_cast<uint8_t>(sharedGroup_);
    }

    uint64_t calls = 0;
    for (size_t i = 0; i < count_; ++i) {
        if (slots_[i].group == slot.group) calls += slots_[i].maxCallMs;
    }
    for (size_t i = 0; i < count_; ++i) {
        Slot& member = slots_[i];
        if (member.group != slot.group) continue;
        // Summed in 64 bits and saturated: a saturated limit is never exceeded.
        const uint64_t limitMs =
            2 * static_cast<uint64_t>(member.periodMs) + calls + kServiceSilenceMs;
        member.silenceLimitMs =
            limitMs < UINT32_MAX ? static_cast<uint32_t>(limitMs) : UINT32_MAX;
    }
}

uint32_t ComponentHost::groupCallMs(size_t group) const
{
    uint64_t calls = 0;
    for (size_t i = 0; i < count_; ++i) {
        if (slots_[i].group == group) calls += slots_[i].maxCallMs;
    }
    return calls < UINT32_MAX ? static_cast<uint32_t>(calls) : UINT32_MAX;
}

size_t ComponentHost::firstShortCommandTimeout(uint32_t cyclePeriodMs) const
{
    for (size_t i = 0; i < count_; ++i) {
        const Slot& slot = slots_[i];
        const uint64_t shortest = 2 * static_cast<uint64_t>(cyclePeriodMs) + slot.periodMs;
        if (slot.commandTimeoutMs != 0 && slot.commandTimeoutMs <= shortest) return i;
    }
    return count_;
}

// ---- cycle side

const BlockType* ComponentHost::find(uint32_t typeKey, const char* name,
                                     size_t nameLength) const
{
    for (size_t i = 0; i < count_; ++i) {
        const Slot& slot = slots_[i];
        if (slot.type.typeKey == typeKey && slot.nameLength == nameLength &&
            std::memcmp(slot.name, name, nameLength) == 0) {
            return &slot.type;
        }
    }
    return nullptr;
}

void ComponentHost::bind(const Program& program)
{
    markUsed();
    for (size_t i = 0; i < count_; ++i) {
        Slot& slot = slots_[i];
        slot.cycle.instance = -1;
        // blockCount is at most kMaxBlocks: the instance indexes the pins safely.
        for (size_t instance = 0; instance < program.blockCount(); ++instance) {
            if (program.blockType(instance) == &slot.type) {
                slot.cycle.instance = static_cast<int16_t>(instance);
            }
        }
        size_t from = 0;
        size_t to = 0;
        for (size_t k = 0; k < kMaxTextPins; ++k) {
            slot.cycle.textFrom[k] = -1;
            slot.cycle.textTo[k] = -1;
        }
        if (slot.cycle.instance < 0) continue;
        for (size_t pin = 0; pin < slot.type.pinCount; ++pin) {
            if (slot.pins[pin].type != ValueType::kString) continue;
            const int bound =
                program.boundString(static_cast<size_t>(slot.cycle.instance), pin);
            if (slot.pins[pin].direction == PinDirection::kInput) {
                slot.cycle.textFrom[from++] = static_cast<int16_t>(bound);
            } else {
                slot.cycle.textTo[to++] = static_cast<int16_t>(bound);
            }
        }
    }
}

// One look per cycle at the sign of life of the service. It travels in the status, so the
// triple buffer orders it with the rest. nowMs was read before the status.
void ComponentHost::watchService(Slot& slot, const Status& status, uint32_t nowMs)
{
    CycleSide& cycle = slot.cycle;
    if (!cycle.watching || status.beats != cycle.beats) {
        cycle.watching = true;
        cycle.beats = status.beats;
        // Read again, after the status: the time without news is never overestimated.
        cycle.beatMs = clock_.nowMs();
        cycle.silent = false;
    } else if (!cycle.silent) {
        // Unsigned difference: correct when the counter wraps. Only a new sign of life
        // ends a silence.
        cycle.silent = nowMs - cycle.beatMs > slot.silenceLimitMs;
    }
}

// Own outputs and status pins of a bound instance.
void ComponentHost::writePins(Slot& slot, const Status& status, Memory& memory)
{
    CycleSide& cycle = slot.cycle;
    int32_t* pins = memory.pins[cycle.instance];
    for (size_t k = 0; k < slot.textOutputs; ++k) {
        const int16_t bound = cycle.textTo[k];
        if (bound < 0 || bound >= static_cast<int16_t>(kMaxStrings)) continue;
        StringSlot& variable = memory.strings[bound];
        copyText(variable, status.texts[k], variable.capacity);
    }
    size_t at = slot.inputs + (slot.hasCommand ? 1u : 0u);
    std::memcpy(pins + at, status.outputs, slot.outputs * sizeof(int32_t));
    at += slot.outputs;
    if (slot.hasCommand) {
        bool busy = false;
        bool done = false;
        // Nothing of an earlier run is shown, not even in the first cycle of a new one.
        if (cycle.running) {
            if (cycle.command != status.command && cycle.commandExits == cycle.exits) {
                busy = true;  // asked, not yet taken by the service
            } else if (status.exits == cycle.exits) {
                busy = status.busy;
                done = status.done;
            }
        }
        cycle.commandOpen = busy;
        cycle.shownBusy = busy && !cycle.silent;
        pins[at++] = cycle.shownBusy ? 1 : 0;
        pins[at++] = done && !cycle.silent && !cycle.doneStale ? 1 : 0;
    }
    // The status of a component that is no longer served is out of date.
    pins[at++] = status.valid && !cycle.silent ? 1 : 0;
    pins[at] = static_cast<int32_t>(cycle.silent ? ComponentError::kTimeout : status.error);
}

void ComponentHost::beginScan(Memory& memory)
{
    markUsed();
    looked_ = true;
    const uint32_t nowMs = clock_.nowMs();
    bool critical = false;
    for (size_t i = 0; i < count_; ++i) {
        Slot& slot = slots_[i];
        // One snapshot for the failure check and the pins.
        const Status& status = slot.status.read();
        watchService(slot, status, nowMs);
        if (slot.critical) {
            // Out of RUN, past failures are forgotten. In RUN, a new one counts even if
            // the component has recovered since.
            if (!running_) slot.cycle.failureMark = status.failures;
            critical = critical || slot.cycle.silent ||
                       status.error != ComponentError::kNone ||
                       status.failures != slot.cycle.failureMark;
        }
        if (slot.cycle.instance >= 0) {
            writePins(slot, status, memory);
        }
    }
    criticalFailure_ = critical;
}

// Inputs of a driven component, and the rising edge of execute.
void ComponentHost::readPins(Slot& slot, const Memory& memory, Orders& orders)
{
    CycleSide& cycle = slot.cycle;
    const int32_t* pins = memory.pins[cycle.instance];
    for (size_t k = 0; k < slot.textInputs; ++k) {
        const int16_t bound = cycle.textFrom[k];
        if (bound < 0 || bound >= static_cast<int16_t>(kMaxStrings)) continue;
        const StringSlot& variable = memory.strings[bound];
        copyText(orders.texts[k], variable, variable.capacity);
    }
    std::memcpy(orders.inputs, pins, slot.inputs * sizeof(int32_t));
    if (!slot.hasCommand) return;
    const bool execute = pins[slot.inputs] != 0;
    // Accepted or ignored according to the busy that the program has seen in this cycle.
    if (execute && !cycle.execute && !cycle.shownBusy) {
        if (!cycle.silent) {
            ++cycle.command;
            cycle.commandExits = cycle.exits;
            cycle.doneStale = false;
        } else if (!cycle.commandOpen) {
            // Lost. A command still open reports its own result.
            cycle.doneStale = true;
        }
    }
    cycle.execute = execute;
}

void ComponentHost::endScan(const Memory& memory, bool running)
{
    markUsed();
    ++cycles_;
    // Read before the publications: the age of the orders is never underestimated.
    const uint32_t nowMs = clock_.nowMs();
    for (size_t i = 0; i < count_; ++i) {
        Slot& slot = slots_[i];
        CycleSide& cycle = slot.cycle;
        // A cycle without beginScan looks here. Otherwise the verdict stays the one the
        // program has seen.
        if (!looked_) watchService(slot, slot.status.read(), nowMs);
        const bool driven = running && cycle.instance >= 0;
        if (cycle.running && !driven) ++cycle.exits;

        Orders& orders = slot.orders.writeSlot();
        orders = Orders{};
        if (driven) {
            readPins(slot, memory, orders);
        } else {
            cycle.execute = false;
            cycle.doneStale = false;
        }
        cycle.running = driven;
        orders.timeMs = nowMs;
        orders.cycle = cycles_;
        orders.exits = cycle.exits;
        orders.command = cycle.command;
        orders.commandExits = cycle.commandExits;
        orders.running = driven;
        slot.orders.publish();
    }
    running_ = running;
    looked_ = false;
}

// ---- service side

void ComponentHost::abandonCommand(Status& status)
{
    status.busy = false;
    status.done = false;
}

// The component has to be prepared again.
void ComponentHost::fail(Slot& slot, ComponentError error)
{
    ServiceSide& state = slot.service;
    state.prepared = false;
    state.waiting = true;
    state.status.error = error;
    state.status.valid = false;
    ++state.status.failures;
    abandonCommand(state.status);
}

bool ComponentHost::cycleSilent(const Slot& slot, const Orders& orders, uint32_t nowMs)
{
    if (!orders.running || slot.commandTimeoutMs == 0) return false;
    // Only a new cycle ends a silence, even after the clock has wrapped.
    if (slot.service.silent && orders.cycle == slot.service.silentCycle) return true;
    // Unsigned difference: correct when the counter wraps.
    return nowMs - orders.timeMs > slot.commandTimeoutMs;
}

void ComponentHost::prepare(Slot& slot, bool driven)
{
    const uint32_t startUs = clock_.nowUs();
    const bool ok = slot.component->begin();
    const bool late = tooLong(clock_.nowUs() - startUs, slot.maxCallMs);
    const bool failed = late || !ok;
    if (failed) {
        fail(slot, late ? ComponentError::kTimeout : ComponentError::kBeginFailed);
    } else {
        slot.service.prepared = true;
        slot.service.waiting = false;
        slot.service.status.error = ComponentError::kNone;
        // A command asked while the component was not ready, during begin too, is lost.
        slot.service.status.command = slot.orders.read().command;
    }
    // At rest after a failure, and after a success when nothing drives the component.
    if (failed) {
        slot.component->safeState();
    } else if (!driven) {
        restInTime(slot);
    }
    slot.service.anchorMs = clock_.nowMs();
}

// safeState delays the rest of the other components: too long a call is a failure.
void ComponentHost::restInTime(Slot& slot)
{
    const uint32_t startUs = clock_.nowUs();
    slot.component->safeState();
    if (!tooLong(clock_.nowUs() - startUs, slot.maxCallMs)) return;
    fail(slot, ComponentError::kTimeout);
    slot.service.anchorMs = clock_.nowMs();
}

void ComponentHost::update(Slot& slot, const Orders& orders, uint32_t nowMs)
{
    Status& status = slot.service.status;
    // Commands that cannot start have been dropped: a pending one starts now.
    const bool start = orders.command != status.command;
    if (start) {
        status.command = orders.command;
        status.busy = true;
        status.done = false;
    }
    int32_t inputs[kMaxOwnPins] = {};
    if (orders.running) std::memcpy(inputs, orders.inputs, sizeof(inputs));
    // A copy: what a refused call writes is never published.
    int32_t outputs[kMaxOwnPins];
    std::memcpy(outputs, status.outputs, sizeof(outputs));

    StringSlot textIn[kMaxTextPins] = {};
    if (orders.running) std::memcpy(textIn, orders.texts, sizeof(textIn));
    for (StringSlot& text : textIn) {
        if (!orders.running) text.capacity = kMaxStringCapacity;
    }
    StringSlot textOut[kMaxTextPins];
    std::memcpy(textOut, status.texts, sizeof(textOut));
    for (StringSlot& text : textOut) text.capacity = kMaxStringCapacity;

    slot.service.anchorMs = nowMs;
    const uint32_t startUs = clock_.nowUs();
    if (slot.textInputs != 0) slot.component->textInputs(textIn, slot.textInputs);
    const UpdateStatus result = slot.component->update(inputs, outputs, start);
    const bool succeeded = result == UpdateStatus::kOk || result == UpdateStatus::kBusy;
    if (succeeded && slot.textOutputs != 0) {
        slot.component->textOutputs(textOut, slot.textOutputs);
    }
    const bool late = tooLong(clock_.nowUs() - startUs, slot.maxCallMs);

    if (late || !succeeded) {
        fail(slot, late ? ComponentError::kTimeout : ComponentError::kUpdateFailed);
        slot.component->safeState();
        return;
    }
    std::memcpy(status.outputs, outputs, sizeof(outputs));
    for (size_t k = 0; k < kMaxTextPins; ++k) {
        copyText(status.texts[k], textOut[k], kMaxStringCapacity);
    }
    status.valid = true;
    status.error = ComponentError::kNone;
    if (status.busy && result == UpdateStatus::kOk) {
        status.busy = false;
        status.done = true;
    }
}

void ComponentHost::publish(Slot& slot)
{
    slot.status.writeSlot() = slot.service.status;
    slot.status.publish();
}

// What the orders impose before any begin or update: rest when the component stops being
// driven or the cycle falls silent, and the loss of a command that cannot start. atRest:
// safeState was already called in this pass. True if it is called here.
bool ComponentHost::rest(Slot& slot, const Orders& orders, uint32_t nowMs, bool atRest)
{
    ServiceSide& state = slot.service;
    Status& status = state.status;
    // The component stopped being driven, perhaps only between two calls.
    const bool left = orders.exits != status.exits;
    const bool silent = cycleSilent(slot, orders, nowMs);
    // Also when a cycle later than the previous silent one is silent too.
    const bool fell = silent && (!state.silent || orders.cycle != state.silentCycle);
    state.silent = silent;
    if (silent) state.silentCycle = orders.cycle;

    if (left) status.exits = orders.exits;
    if (left || fell) abandonCommand(status);
    // The component stays prepared, but the cycle has to learn of its silence.
    if (fell && state.prepared) {
        status.error = ComponentError::kNoCommand;
        status.valid = false;
        ++status.failures;
    }
    // A command starts only on a prepared component, driven in the run that asked it.
    const bool driven = orders.running && !silent;
    if (orders.command != status.command &&
        (!state.prepared || !driven || orders.commandExits != orders.exits)) {
        status.command = orders.command;
        abandonCommand(status);
    }

    const bool due = (left || fell) && state.prepared && !atRest;
    if (due) restInTime(slot);
    return due;
}

void ComponentHost::serve(Slot& slot, bool atRest)
{
    ServiceSide& state = slot.service;
    Status& status = state.status;
    const uint32_t failures = status.failures;
    // The orders are read before the clock, so their age is never negative. They stay
    // unchanged until the next read, which only prepare does, after using them.
    const Orders& orders = slot.orders.read();
    uint32_t nowMs = clock_.nowMs();
    // A rest takes time, and may fail the component.
    if (rest(slot, orders, nowMs, atRest)) nowMs = clock_.nowMs();

    // A cycle which does not drive the component is back after a silence: the error is
    // over, and a component that updates when stopped does so at once.
    const bool recovering = !orders.running && status.error == ComponentError::kNoCommand;
    if (recovering) status.error = ComponentError::kNone;

    // Unsigned differences: correct when the counter wraps.
    if (!state.prepared) {
        if (!state.waiting || nowMs - state.anchorMs >= kBeginRetryMs) {
            prepare(slot, orders.running && !state.silent);
        }
    } else if (!state.silent && (orders.running || slot.updatesWhenStopped) &&
               (recovering || nowMs - state.anchorMs >= slot.periodMs)) {
        update(slot, orders, nowMs);
    }

    ++status.beats;
    publish(slot);
    // The pause before the next begin starts once the cycle can see the failure.
    if (!state.prepared && status.failures != failures) state.anchorMs = clock_.nowMs();
}

void ComponentHost::service(size_t index)
{
    markUsed();
    if (index < count_) serve(slots_[index], false);
}

void ComponentHost::serviceAll()
{
    markUsed();
    serveMembers(UINT32_MAX);
}

void ComponentHost::serviceGroup(size_t group)
{
    markUsed();
    uint32_t members = 0;
    for (size_t i = 0; i < count_; ++i) {
        if (slots_[i].group == group) members |= 1u << i;
    }
    serveMembers(members);
}

void ComponentHost::serveMembers(uint32_t members)
{
    static_assert(kMaxComponents <= 32, "one bit per component");
    // No begin nor update, however long, delays the rest of another component.
    uint32_t rested = 0;
    for (size_t i = 0; i < count_; ++i) {
        if ((members & (1u << i)) == 0) continue;
        Slot& slot = slots_[i];
        const Orders& orders = slot.orders.read();
        if (rest(slot, orders, clock_.nowMs(), false)) rested |= 1u << i;
        publish(slot);  // not a sign of life: the component is served below
    }
    // Each one reads its orders again: a cycle may have run meanwhile.
    for (size_t i = 0; i < count_; ++i) {
        if ((members & (1u << i)) != 0) serve(slots_[i], (rested & (1u << i)) != 0);
    }
}

}  // namespace plc
