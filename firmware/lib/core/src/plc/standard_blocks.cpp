#include <plc/standard_blocks.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <type_traits>

namespace plc {

namespace {

// The all-zero state of an instance is its initial state.
template <typename S>
S loadState(const void* buffer)
{
    static_assert(std::is_trivially_copyable<S>::value, "the state is copied as bytes");
    static_assert(sizeof(S) <= kBlockStateSize, "the state does not fit");
    S state;
    std::memcpy(&state, buffer, sizeof(state));
    return state;
}

template <typename S>
void saveState(void* buffer, const S& state)
{
    std::memcpy(buffer, &state, sizeof(state));
}

// ---- timers

constexpr size_t kTimerIn = 0;
constexpr size_t kTimerPt = 1;
constexpr size_t kTimerQ = 2;
constexpr size_t kTimerEt = 3;

enum class TimerPhase : uint8_t {
    kIdle,
    kArmed,  // TOF only: IN is true
    kTiming,
    kDone,
};

struct TimerState {
    uint32_t startMs;
    TimerPhase phase;
    uint8_t previousIn;  // TP only
};

uint32_t presetOf(const int32_t* pins)
{
    return pins[kTimerPt] > 0 ? static_cast<uint32_t>(pins[kTimerPt]) : 0u;
}

// Ends an expired delay and returns the elapsed time, never above the preset. The
// elapsed time is an unsigned difference, so the millisecond counter may wrap. A done
// delay stays done whatever the counter does afterwards.
uint32_t advance(TimerState& state, uint32_t preset, uint32_t nowMs)
{
    if (state.phase == TimerPhase::kTiming) {
        const uint32_t elapsed = nowMs - state.startMs;
        if (elapsed < preset) return elapsed;
        state.phase = TimerPhase::kDone;
    }
    return state.phase == TimerPhase::kDone ? preset : 0u;
}

void startTiming(TimerState& state, uint32_t nowMs)
{
    state.phase = TimerPhase::kTiming;
    state.startMs = nowMs;
}

void setTimerOutputs(int32_t* pins, bool q, uint32_t elapsed)
{
    pins[kTimerQ] = q ? 1 : 0;
    pins[kTimerEt] = static_cast<int32_t>(elapsed);  // at most INT32_MAX
}

void tonStep(void* buffer, int32_t* pins, uint32_t nowMs)
{
    TimerState state = loadState<TimerState>(buffer);
    if (pins[kTimerIn] == 0) {
        state.phase = TimerPhase::kIdle;
    } else if (state.phase == TimerPhase::kIdle) {
        startTiming(state, nowMs);
    }
    const uint32_t elapsed = advance(state, presetOf(pins), nowMs);
    setTimerOutputs(pins, state.phase == TimerPhase::kDone, elapsed);
    saveState(buffer, state);
}

void tofStep(void* buffer, int32_t* pins, uint32_t nowMs)
{
    TimerState state = loadState<TimerState>(buffer);
    if (pins[kTimerIn] != 0) {
        state.phase = TimerPhase::kArmed;
    } else if (state.phase == TimerPhase::kArmed) {
        startTiming(state, nowMs);  // falling edge
    }
    const uint32_t elapsed = advance(state, presetOf(pins), nowMs);
    const bool q = state.phase == TimerPhase::kArmed || state.phase == TimerPhase::kTiming;
    setTimerOutputs(pins, q, elapsed);
    saveState(buffer, state);
}

void tpStep(void* buffer, int32_t* pins, uint32_t nowMs)
{
    TimerState state = loadState<TimerState>(buffer);
    const uint32_t preset = presetOf(pins);
    const bool in = pins[kTimerIn] != 0;
    const bool rising = in && state.previousIn == 0;
    state.previousIn = in ? 1 : 0;

    // An expired pulse ends first, so an edge seen on that scan starts the next one.
    uint32_t elapsed = advance(state, preset, nowMs);
    if (rising && state.phase != TimerPhase::kTiming) {
        startTiming(state, nowMs);
        elapsed = advance(state, preset, nowMs);  // PT = 0: done at once
    }
    if (!in && state.phase == TimerPhase::kDone) {
        state.phase = TimerPhase::kIdle;
        elapsed = 0;
    }
    setTimerOutputs(pins, state.phase == TimerPhase::kTiming, elapsed);
    saveState(buffer, state);
}

// ---- counters

constexpr size_t kCounterCount = 0;    // CU or CD
constexpr size_t kCounterControl = 1;  // R or LD
constexpr size_t kCounterPv = 2;
constexpr size_t kCounterQ = 3;
constexpr size_t kCounterCv = 4;

struct CounterState {
    int32_t value;
    uint8_t previousCount;
};

// True on a rising edge of CU or CD. An edge seen while R or LD is true is consumed.
bool countEdge(CounterState& state, const int32_t* pins)
{
    const bool count = pins[kCounterCount] != 0;
    const bool rising = count && state.previousCount == 0;
    state.previousCount = count ? 1 : 0;
    return rising;
}

void ctuStep(void* buffer, int32_t* pins, uint32_t)
{
    CounterState state = loadState<CounterState>(buffer);
    const bool rising = countEdge(state, pins);
    if (pins[kCounterControl] != 0) {
        state.value = 0;
    } else if (rising && state.value < INT32_MAX) {
        ++state.value;
    }
    pins[kCounterQ] = state.value >= pins[kCounterPv] ? 1 : 0;
    pins[kCounterCv] = state.value;
    saveState(buffer, state);
}

void ctdStep(void* buffer, int32_t* pins, uint32_t)
{
    CounterState state = loadState<CounterState>(buffer);
    const bool rising = countEdge(state, pins);
    if (pins[kCounterControl] != 0) {
        state.value = pins[kCounterPv];
    } else if (rising && state.value > INT32_MIN) {
        --state.value;
    }
    pins[kCounterQ] = state.value <= 0 ? 1 : 0;
    pins[kCounterCv] = state.value;
    saveState(buffer, state);
}

// ---- edge detectors: CLK is pin 0, Q is pin 1

struct EdgeState {
    uint8_t previousClk;
};

// The previous CLK starts false: no falling edge before CLK has been true.
void edgeStep(void* buffer, int32_t* pins, bool falling)
{
    EdgeState state = loadState<EdgeState>(buffer);
    const bool clk = pins[0] != 0;
    const bool previous = state.previousClk != 0;
    pins[1] = (clk != previous && clk != falling) ? 1 : 0;
    state.previousClk = clk ? 1 : 0;
    saveState(buffer, state);
}

void rTrigStep(void* buffer, int32_t* pins, uint32_t) { edgeStep(buffer, pins, false); }
void fTrigStep(void* buffer, int32_t* pins, uint32_t) { edgeStep(buffer, pins, true); }

// ---- latches: set is pin 0, reset is pin 1, Q1 is pin 2

struct LatchState {
    uint8_t q;
};

void latchStep(void* buffer, int32_t* pins, bool setDominant)
{
    LatchState state = loadState<LatchState>(buffer);
    const bool set = pins[0] != 0;
    const bool reset = pins[1] != 0;
    const bool held = state.q != 0;
    const bool q = setDominant ? (set || (!reset && held)) : (!reset && (set || held));
    state.q = q ? 1 : 0;
    pins[2] = q ? 1 : 0;
    saveState(buffer, state);
}

void srStep(void* buffer, int32_t* pins, uint32_t) { latchStep(buffer, pins, true); }
void rsStep(void* buffer, int32_t* pins, uint32_t) { latchStep(buffer, pins, false); }

// ---- descriptors, inputs first

constexpr PinInfo input(const char* name, ValueType type)
{
    return {name, type, PinDirection::kInput};
}

constexpr PinInfo output(const char* name, ValueType type)
{
    return {name, type, PinDirection::kOutput};
}

constexpr PinInfo kTimerPins[] = {
    input("IN", ValueType::kBool),
    input("PT", ValueType::kTime),
    output("Q", ValueType::kBool),
    output("ET", ValueType::kTime),
};
constexpr PinInfo kCtuPins[] = {
    input("CU", ValueType::kBool),   input("R", ValueType::kBool),
    input("PV", ValueType::kDint),   output("Q", ValueType::kBool),
    output("CV", ValueType::kDint),
};
constexpr PinInfo kCtdPins[] = {
    input("CD", ValueType::kBool),   input("LD", ValueType::kBool),
    input("PV", ValueType::kDint),   output("Q", ValueType::kBool),
    output("CV", ValueType::kDint),
};
constexpr PinInfo kEdgePins[] = {
    input("CLK", ValueType::kBool),
    output("Q", ValueType::kBool),
};
constexpr PinInfo kSrPins[] = {
    input("S1", ValueType::kBool),
    input("R", ValueType::kBool),
    output("Q1", ValueType::kBool),
};
constexpr PinInfo kRsPins[] = {
    input("S", ValueType::kBool),
    input("R1", ValueType::kBool),
    output("Q1", ValueType::kBool),
};

// A version 1 block whose state is an S.
template <typename S, size_t N>
constexpr BlockType describe(uint32_t key, const char* name, const PinInfo (&pins)[N],
                             void (*step)(void*, int32_t*, uint32_t))
{
    static_assert(N <= kMaxPins, "too many pins");
    return {key,
            1,
            name,
            pins,
            static_cast<uint8_t>(N),
            static_cast<uint16_t>(sizeof(S)),
            step,
            kCyclesStandardBlock};
}

constexpr BlockType kStandardBlocks[] = {
    describe<TimerState>(1, "TON", kTimerPins, &tonStep),
    describe<TimerState>(2, "TOF", kTimerPins, &tofStep),
    describe<TimerState>(3, "TP", kTimerPins, &tpStep),
    describe<CounterState>(4, "CTU", kCtuPins, &ctuStep),
    describe<CounterState>(5, "CTD", kCtdPins, &ctdStep),
    describe<EdgeState>(6, "R_TRIG", kEdgePins, &rTrigStep),
    describe<EdgeState>(7, "F_TRIG", kEdgePins, &fTrigStep),
    describe<LatchState>(8, "SR", kSrPins, &srStep),
    describe<LatchState>(9, "RS", kRsPins, &rsStep),
};
static_assert(std::size(kStandardBlocks) <= kMaxBlockTypes, "the registry is too small");

}  // namespace

bool registerStandardBlocks(BlockRegistry& registry)
{
    bool added = true;
    for (const BlockType& type : kStandardBlocks) {
        added = registry.add(type) && added;
    }
    return added;
}

}  // namespace plc
