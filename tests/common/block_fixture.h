// Runs standard blocks through a program and the virtual machine.
#pragma once

#include <plc/block.h>
#include <plc/memory.h>
#include <plc/program.h>
#include <plc/standard_blocks.h>
#include <plc/vm.h>
#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

#include "program_builder.h"

namespace bt {

// "Standard blocks, version 1" in docs/program-format.md. Inputs first.
enum Key : uint32_t {
    kTon = 1, kTof = 2, kTp = 3, kCtu = 4, kCtd = 5, kRTrig = 6, kFTrig = 7, kSr = 8, kRs = 9
};

struct PinSpec {
    const char* name;
    uint8_t type;
    bool output;
};

struct BlockSpec {
    uint32_t key;
    const char* name;
    int pinCount;
    PinSpec pins[5];
};

constexpr BlockSpec kSpecs[] = {
    {kTon, "TON", 4, {{"IN", pb::kBool, false}, {"PT", pb::kTime, false},
                      {"Q", pb::kBool, true}, {"ET", pb::kTime, true}}},
    {kTof, "TOF", 4, {{"IN", pb::kBool, false}, {"PT", pb::kTime, false},
                      {"Q", pb::kBool, true}, {"ET", pb::kTime, true}}},
    {kTp, "TP", 4, {{"IN", pb::kBool, false}, {"PT", pb::kTime, false},
                    {"Q", pb::kBool, true}, {"ET", pb::kTime, true}}},
    {kCtu, "CTU", 5, {{"CU", pb::kBool, false}, {"R", pb::kBool, false},
                      {"PV", pb::kDint, false}, {"Q", pb::kBool, true},
                      {"CV", pb::kDint, true}}},
    {kCtd, "CTD", 5, {{"CD", pb::kBool, false}, {"LD", pb::kBool, false},
                      {"PV", pb::kDint, false}, {"Q", pb::kBool, true},
                      {"CV", pb::kDint, true}}},
    {kRTrig, "R_TRIG", 2, {{"CLK", pb::kBool, false}, {"Q", pb::kBool, true}}},
    {kFTrig, "F_TRIG", 2, {{"CLK", pb::kBool, false}, {"Q", pb::kBool, true}}},
    {kSr, "SR", 3, {{"S1", pb::kBool, false}, {"R", pb::kBool, false},
                    {"Q1", pb::kBool, true}}},
    {kRs, "RS", 3, {{"S", pb::kBool, false}, {"R1", pb::kBool, false},
                    {"Q1", pb::kBool, true}}},
};
constexpr int kBlockCount = 9;

inline const BlockSpec& specOf(uint32_t key) { return kSpecs[key - 1]; }

// One instance per key. Pin p of instance i is wired to data cell i * 8 + p: inputs are
// read from it before the CALL, outputs are written to it after.
class Harness {
public:
    plc::BlockRegistry blocks;
    plc::Program program;
    plc::Memory memory;

    void build(const std::vector<uint32_t>& keys, int line)
    {
        namespace op = pb::op;
        pb::ProgramBuilder builder;
        for (size_t i = 0; i < keys.size(); ++i) {
            const BlockSpec& spec = specOf(keys[i]);
            const uint16_t instance = static_cast<uint16_t>(i);
            builder.blocks.push_back({keys[i], 1, ""});
            for (int pin = 0; pin < spec.pinCount; ++pin) {
                if (spec.pins[pin].output) continue;
                builder.code.push_back(pb::load(pb::kD, cell(i, pin)));
                builder.code.push_back(pb::setPin(static_cast<uint8_t>(pin), instance));
            }
            builder.code.push_back(pb::call(instance));
            for (int pin = 0; pin < spec.pinCount; ++pin) {
                if (!spec.pins[pin].output) continue;
                builder.code.push_back(pb::getPin(static_cast<uint8_t>(pin), instance));
                builder.code.push_back(pb::store(pb::kD, cell(i, pin)));
            }
        }
        builder.code.push_back(pb::end());
        builder.data.assign(keys.size() * 8, 0);
        bytes_ = builder.build().bytes;

        UNITY_TEST_ASSERT(registered_ || (registered_ = plc::registerStandardBlocks(blocks)),
                          static_cast<UNITY_LINE_TYPE>(line), "registerStandardBlocks failed");
        const plc::LoadResult result = program.load(bytes_.data(), bytes_.size(), blocks);
        char message[96];
        std::snprintf(message, sizeof(message), "program refused: error %d at position %lu",
                      static_cast<int>(result.error),
                      static_cast<unsigned long>(result.position));
        UNITY_TEST_ASSERT(result.ok(), static_cast<UNITY_LINE_TYPE>(line), message);
        memory.reset(program);
    }

    void set(int pin, int32_t value, size_t instance = 0)
    {
        memory.data[cell(instance, pin)] = value;
    }
    int32_t get(int pin, size_t instance = 0) const { return memory.data[cell(instance, pin)]; }

    void scan(uint32_t nowMs, int line)
    {
        const plc::ExecResult result = plc::run(program, memory, nowMs);
        UNITY_TEST_ASSERT(result.ok(), static_cast<UNITY_LINE_TYPE>(line), "execution fault");
    }

private:
    static uint16_t cell(size_t instance, int pin)
    {
        return static_cast<uint16_t>(instance * 8 + static_cast<size_t>(pin));
    }

    std::vector<uint8_t> bytes_;  // read by the program
    bool registered_ = false;
};

inline std::unique_ptr<Harness>& slot()
{
    static std::unique_ptr<Harness> instance;
    return instance;
}

inline Harness& harness() { return *slot(); }

inline Harness& start(const std::vector<uint32_t>& keys, int line)
{
    slot().reset(new Harness);
    slot()->build(keys, line);
    return *slot();
}

// ---- single instance helpers

// Timers: one scan with IN and PT, then check Q and ET.
inline void timer(uint32_t now, int32_t in, int32_t pt, int32_t q, int32_t et, int line)
{
    harness().set(0, in);
    harness().set(1, pt);
    harness().scan(now, line);
    char message[160];
    std::snprintf(message, sizeof(message),
                  "now=%lu IN=%ld PT=%ld: expected Q=%ld ET=%ld, got Q=%ld ET=%ld",
                  static_cast<unsigned long>(now), static_cast<long>(in), static_cast<long>(pt),
                  static_cast<long>(q), static_cast<long>(et),
                  static_cast<long>(harness().get(2)), static_cast<long>(harness().get(3)));
    UNITY_TEST_ASSERT(harness().get(2) == q && harness().get(3) == et,
                      static_cast<UNITY_LINE_TYPE>(line), message);
}

// Counters: count input, R or LD, PV; then check Q and CV.
inline void counter(int32_t count, int32_t control, int32_t pv, int32_t q, int32_t cv, int line)
{
    harness().set(0, count);
    harness().set(1, control);
    harness().set(2, pv);
    harness().scan(0, line);
    char message[160];
    std::snprintf(message, sizeof(message),
                  "count=%ld control=%ld PV=%ld: expected Q=%ld CV=%ld, got Q=%ld CV=%ld",
                  static_cast<long>(count), static_cast<long>(control), static_cast<long>(pv),
                  static_cast<long>(q), static_cast<long>(cv),
                  static_cast<long>(harness().get(3)), static_cast<long>(harness().get(4)));
    UNITY_TEST_ASSERT(harness().get(3) == q && harness().get(4) == cv,
                      static_cast<UNITY_LINE_TYPE>(line), message);
}

}  // namespace bt

#define TIMER(now, in, pt, q, et) bt::timer((now), (in), (pt), (q), (et), __LINE__)
#define COUNTER(count, control, pv, q, cv) \
    bt::counter((count), (control), (pv), (q), (cv), __LINE__)
