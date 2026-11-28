// Assertions on Program::load. The binary is always read from a guarded buffer.
#pragma once

#include <plc/block.h>
#include <plc/program.h>
#include <unity.h>

#include <cstdio>
#include <initializer_list>

#include "guarded_buffer.h"
#include "program_builder.h"
#include "test_blocks.h"

namespace check {

inline const char* errorName(plc::LoadError error)
{
    using E = plc::LoadError;
    switch (error) {
        case E::kNone: return "kNone";
        case E::kTooLarge: return "kTooLarge";
        case E::kTruncated: return "kTruncated";
        case E::kBadMagic: return "kBadMagic";
        case E::kBadVersion: return "kBadVersion";
        case E::kBadHeader: return "kBadHeader";
        case E::kBadSize: return "kBadSize";
        case E::kBadCrc: return "kBadCrc";
        case E::kReserved: return "kReserved";
        case E::kLimit: return "kLimit";
        case E::kBadName: return "kBadName";
        case E::kBadString: return "kBadString";
        case E::kBadSymbol: return "kBadSymbol";
        case E::kUnknownBlock: return "kUnknownBlock";
        case E::kBlockVersion: return "kBlockVersion";
        case E::kBadOpcode: return "kBadOpcode";
        case E::kBadOperand: return "kBadOperand";
        case E::kBadJump: return "kBadJump";
        case E::kMissingEnd: return "kMissingEnd";
        case E::kUnreachable: return "kUnreachable";
        case E::kStackUnderflow: return "kStackUnderflow";
        case E::kStackOverflow: return "kStackOverflow";
        case E::kStackMismatch: return "kStackMismatch";
        case E::kBusy: return "kBusy";
        case E::kTooSlow: return "kTooSlow";
    }
    return "?";
}

struct Loader {
    plc::BlockRegistry blocks;
    fx::FakeResolver resolver;
    plc::Program program;
    GuardedBuffer buffer;
    pb::Binary previous = pb::minimalProgram().build();

    Loader()
    {
        blocks.add(fx::kProbe);
        blocks.add(fx::kFull);
    }

    // Loads into a program that already holds a valid binary, so that a refusal must
    // also invalidate it.
    plc::LoadResult load(const std::vector<uint8_t>& bytes, int line)
    {
        const plc::LoadResult first =
            program.load(previous.bytes.data(), previous.size(), blocks, &resolver);
        UNITY_TEST_ASSERT(first.ok(), static_cast<UNITY_LINE_TYPE>(line),
                          "the minimal program was refused");
        const uint8_t* data = buffer.assign(bytes.data(), bytes.size());
        return program.load(data, bytes.size(), blocks, &resolver);
    }
};

inline Loader& loader()
{
    static Loader instance;
    return instance;
}

inline void expectOneOf(const pb::Binary& binary, std::initializer_list<plc::LoadError> expected,
                        const char* what, int line)
{
    const plc::LoadResult result = loader().load(binary.bytes, line);
    bool matched = false;
    for (plc::LoadError error : expected) {
        matched = matched || result.error == error;
    }
    char message[200];
    std::snprintf(message, sizeof(message), "%s: expected %s%s, got %s at position %lu", what,
                  errorName(*expected.begin()), expected.size() > 1 ? " (or equivalent)" : "",
                  errorName(result.error), static_cast<unsigned long>(result.position));
    UNITY_TEST_ASSERT(matched, static_cast<UNITY_LINE_TYPE>(line), message);
    const bool accepted = result.error == plc::LoadError::kNone;
    UNITY_TEST_ASSERT(result.ok() == accepted, static_cast<UNITY_LINE_TYPE>(line),
                      "LoadResult::ok() disagrees with the error");
    UNITY_TEST_ASSERT(loader().program.valid() == accepted, static_cast<UNITY_LINE_TYPE>(line),
                      "Program::valid() disagrees with the result");
}

inline void expectError(const pb::Binary& binary, plc::LoadError expected, const char* what,
                        int line)
{
    expectOneOf(binary, {expected}, what, line);
}

inline void expectAccepted(const pb::Binary& binary, const char* what, int line)
{
    expectOneOf(binary, {plc::LoadError::kNone}, what, line);
}

// Refusal with an instruction index as position.
inline void expectErrorAt(const pb::Binary& binary, plc::LoadError expected, uint32_t position,
                          const char* what, int line)
{
    expectError(binary, expected, what, line);
    const plc::LoadResult result = loader().load(binary.bytes, line);
    char message[160];
    std::snprintf(message, sizeof(message), "%s: expected instruction %lu, got position %lu",
                  what, static_cast<unsigned long>(position),
                  static_cast<unsigned long>(result.position));
    UNITY_TEST_ASSERT(result.position == position, static_cast<UNITY_LINE_TYPE>(line), message);
}

}  // namespace check

#define EXPECT_ACCEPTED(binary, what) check::expectAccepted((binary), (what), __LINE__)
#define EXPECT_ERROR(binary, error, what) \
    check::expectError((binary), plc::LoadError::error, (what), __LINE__)
#define EXPECT_ERROR_AT(binary, error, position, what) \
    check::expectErrorAt((binary), plc::LoadError::error, (position), (what), __LINE__)
