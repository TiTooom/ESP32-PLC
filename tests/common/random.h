// Reproducible random numbers (xorshift32). The seed can be set with PLC_TEST_SEED.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>

struct Rng {
    uint32_t state;

    explicit Rng(uint32_t seed) : state(seed != 0u ? seed : 1u) {}

    uint32_t next()
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
    // 0 to limit - 1; limit must not be 0.
    uint32_t below(uint32_t limit) { return next() % limit; }
    bool percent(uint32_t chance) { return below(100) < chance; }
    uint8_t byte() { return static_cast<uint8_t>(next() >> 11); }
};

// Returns the seed to use and prints it.
inline uint32_t testSeed(uint32_t fallback)
{
    uint32_t seed = fallback;
    const char* text = std::getenv("PLC_TEST_SEED");
    if (text != nullptr && *text != '\0') {
        seed = static_cast<uint32_t>(std::strtoul(text, nullptr, 0));
    }
    std::printf("random seed = 0x%08lX (override with PLC_TEST_SEED)\n",
                static_cast<unsigned long>(seed));
    std::fflush(stdout);
    return seed;
}
