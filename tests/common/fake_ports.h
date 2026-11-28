// Fake implementations of the engine ports (<plc/ports.h>).
#pragma once

#include <plc/ports.h>

#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

// One 64-bit microsecond time base; both counters are its truncation, so they wrap
// like millis() and micros() on the target. Time only moves when a test moves it.
class FakeClock : public plc::Clock {
public:
    uint32_t nowMs() override { return static_cast<uint32_t>(timeUs / 1000u); }
    uint32_t nowUs() override { return static_cast<uint32_t>(timeUs); }

    void advanceUs(uint64_t us) { timeUs += us; }
    void advanceMs(uint64_t ms) { timeUs += ms * 1000u; }
    void setUs(uint64_t us) { timeUs = us; }
    void setMs(uint64_t ms) { timeUs = ms * 1000u; }

    uint64_t timeUs = 0;
};

class FakeIo : public plc::IoDriver {
public:
    static constexpr uint32_t kForever = 0xFFFFFFFFu;

    struct Write {
        plc::OutputImage image;
        bool ok;
    };

    explicit FakeIo(FakeClock& clock) : clock_(clock) {}

    // What the field shows; copied to the engine by a successful read.
    plc::InputImage inputs = {};
    // The physical outputs: the last image written successfully.
    plc::OutputImage outputs = {};

    // Number of coming calls that fail.
    uint32_t failReads = 0;
    uint32_t failWrites = 0;
    // A failing driver may leave a partly written image behind.
    bool scribbleOnFailedRead = true;
    // Simulated duration of one call.
    uint32_t readUs = 0;
    uint32_t writeUs = 0;

    uint32_t reads = 0;
    uint32_t writes = 0;
    std::vector<Write> log;  // write attempts since clearLog()

    // Called at the start of each call.
    std::function<void()> onRead;
    std::function<void()> onWrite;

    bool readInputs(plc::InputImage& image) override
    {
        ++reads;
        if (onRead) onRead();
        clock_.advanceUs(readUs);
        if (failReads != 0u) {
            consume(failReads);
            if (scribbleOnFailedRead) std::memset(&image, 0x5A, sizeof(image));
            return false;
        }
        std::memcpy(&image, &inputs, sizeof(image));
        return true;
    }

    bool writeOutputs(const plc::OutputImage& image) override
    {
        ++writes;
        if (onWrite) onWrite();
        clock_.advanceUs(writeUs);
        const bool ok = failWrites == 0u;
        if (!ok) consume(failWrites);
        Write entry;
        std::memcpy(&entry.image, &image, sizeof(image));
        entry.ok = ok;
        log.push_back(entry);
        if (ok) std::memcpy(&outputs, &image, sizeof(image));
        return ok;
    }

    void clearLog() { log.clear(); }

private:
    static void consume(uint32_t& count)
    {
        if (count != kForever) --count;
    }

    FakeClock& clock_;
};

class FakeWatchdog : public plc::Watchdog {
public:
    uint32_t feeds = 0;
    std::function<void()> onFeed;

    void feed() override
    {
        ++feeds;
        if (onFeed) onFeed();
    }
};
