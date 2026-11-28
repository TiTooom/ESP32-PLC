// Block types defined by the tests, and a fake component resolver.
#pragma once

#include <plc/block.h>
#include <plc/program.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "program_builder.h"

namespace fx {

constexpr plc::ValueType valueType(uint8_t code) { return static_cast<plc::ValueType>(code); }
constexpr plc::PinDirection kIn = plc::PinDirection::kInput;
constexpr plc::PinDirection kOut = plc::PinDirection::kOutput;

inline int32_t wrappingAdd(int32_t x, int32_t y)
{
    return static_cast<int32_t>(static_cast<uint32_t>(x) + static_cast<uint32_t>(y));
}

// PROBE: SUM = VALUE + ENABLE, CALLS = number of calls (kept in state), NOW = scan time.
constexpr uint32_t kProbeKey = 0x100;
constexpr uint16_t kProbeVersion = 3;
constexpr uint8_t kProbeValue = 0, kProbeEnable = 1, kProbeSum = 2, kProbeCalls = 3,
                  kProbeNow = 4, kProbePinCount = 5;

inline void probeStep(void* state, int32_t* pins, uint32_t nowMs)
{
    uint32_t calls = 0;
    std::memcpy(&calls, state, sizeof(calls));
    ++calls;
    std::memcpy(state, &calls, sizeof(calls));
    pins[kProbeSum] = wrappingAdd(pins[kProbeValue], pins[kProbeEnable]);
    pins[kProbeCalls] = static_cast<int32_t>(calls);
    pins[kProbeNow] = static_cast<int32_t>(nowMs);
}

inline const plc::PinInfo kProbePins[] = {
    {"VALUE", valueType(pb::kDint), kIn}, {"ENABLE", valueType(pb::kBool), kIn},
    {"SUM", valueType(pb::kDint), kOut},  {"CALLS", valueType(pb::kDint), kOut},
    {"NOW", valueType(pb::kTime), kOut},
};
inline const plc::BlockType kProbe = {kProbeKey,  kProbeVersion,   "PROBE", kProbePins,
                                      kProbePinCount, sizeof(uint32_t), &probeStep, 0};

// FULL: 8 pins and the largest state (32 bytes). Every call increments all state
// bytes. COUNT = first byte, CONSISTENT = all bytes were equal, ALIGNED = state address
// is a multiple of 8, TOTAL = sum of the four inputs.
constexpr uint32_t kFullKey = 0x101;
constexpr uint8_t kFullCount = 4, kFullConsistent = 5, kFullAligned = 6, kFullTotal = 7;

inline void fullStep(void* state, int32_t* pins, uint32_t)
{
    uint8_t* bytes = static_cast<uint8_t*>(state);
    bool consistent = true;
    for (int i = 0; i < 32; ++i) {
        consistent = consistent && bytes[i] == bytes[0];
    }
    for (int i = 0; i < 32; ++i) {
        bytes[i] = static_cast<uint8_t>(bytes[i] + 1);
    }
    pins[kFullCount] = bytes[0];
    pins[kFullConsistent] = consistent ? 1 : 0;
    pins[kFullAligned] = reinterpret_cast<uintptr_t>(state) % 8 == 0 ? 1 : 0;
    pins[kFullTotal] = wrappingAdd(wrappingAdd(pins[0], pins[1]), wrappingAdd(pins[2], pins[3]));
}

inline const plc::PinInfo kFullPins[] = {
    {"A", valueType(pb::kDint), kIn},      {"B", valueType(pb::kDint), kIn},
    {"C", valueType(pb::kDint), kIn},      {"D", valueType(pb::kDint), kIn},
    {"COUNT", valueType(pb::kDint), kOut}, {"CONSISTENT", valueType(pb::kBool), kOut},
    {"ALIGNED", valueType(pb::kBool), kOut}, {"TOTAL", valueType(pb::kDint), kOut},
};
inline const plc::BlockType kFull = {kFullKey, 1, "FULL", kFullPins, 8, 32, &fullStep, 0};

// A component type "Motor". The virtual machine must never call its step function.
constexpr uint16_t kMotorVersion = 2;
constexpr uint8_t kMotorSpeed = 0, kMotorActual = 1;

inline int componentSteps = 0;
inline void motorStep(void*, int32_t*, uint32_t) { ++componentSteps; }

inline uint32_t motorKey()
{
    return pb::crc32(reinterpret_cast<const uint8_t*>("Motor"), 5);
}

inline const plc::PinInfo kMotorPins[] = {
    {"SPEED", valueType(pb::kDint), kIn},
    {"ACTUAL", valueType(pb::kDint), kOut},
};
inline const plc::BlockType kMotor = {motorKey(), kMotorVersion, "Motor", kMotorPins,
                                      2,          8,             &motorStep, 0};

// TYPED: one input pin of every value type, to check what SETPIN stores.
constexpr uint32_t kTypedKey = 0x102;
constexpr uint8_t kTypedBool = 0, kTypedInt = 1, kTypedDint = 2, kTypedReal = 3, kTypedTime = 4;

inline void typedStep(void*, int32_t*, uint32_t) {}

inline const plc::PinInfo kTypedPins[] = {
    {"B", valueType(pb::kBool), kIn}, {"I", valueType(pb::kInt), kIn},
    {"D", valueType(pb::kDint), kIn}, {"R", valueType(pb::kReal), kIn},
    {"T", valueType(pb::kTime), kIn},
};
inline const plc::BlockType kTyped = {kTypedKey, 1, "TYPED", kTypedPins, 5, 0, &typedStep, 0};
// The same pins offered as a component (resolver.type).
inline const plc::BlockType kTypedComponent = {
    motorKey(), kMotorVersion, "Motor", kTypedPins, 5, 0, &motorStep, 0};

// Knows one component instance, or every name when anyName is set.
class FakeResolver : public plc::ComponentResolver {
public:
    const plc::BlockType* type = &kMotor;
    std::string instance = "motor1";
    bool anyName = false;
    mutable int calls = 0;
    mutable uint32_t lastKey = 0;
    mutable std::string lastName;

    const plc::BlockType* find(uint32_t typeKey, const char* name,
                               size_t nameLength) const override
    {
        ++calls;
        lastKey = typeKey;
        lastName.assign(name, nameLength);
        return typeKey == type->typeKey && (anyName || lastName == instance) ? type : nullptr;
    }
};

inline pb::BlockEntry probeEntry() { return {kProbeKey, kProbeVersion, ""}; }
inline pb::BlockEntry fullEntry() { return {kFullKey, 1, ""}; }
inline pb::BlockEntry typedEntry() { return {kTypedKey, 1, ""}; }
inline pb::BlockEntry motorEntry(const std::string& instance = "motor1")
{
    return {motorKey(), kMotorVersion, instance};
}

// Program accessors may return a pointer or a reference.
inline const plc::BlockType* asPointer(const plc::BlockType* type) { return type; }
inline const plc::BlockType* asPointer(const plc::BlockType& type) { return &type; }

}  // namespace fx
