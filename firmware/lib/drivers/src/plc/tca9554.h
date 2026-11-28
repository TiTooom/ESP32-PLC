// TCA9554 and TCA9554A 8-bit I2C expanders, used as outputs.
//
// The chip keeps its outputs while the processor restarts, and starts with every
// channel as an input. Output levels are always written before a channel is enabled.
#pragma once

#include <cstdint>

#include <plc/hardware.h>

namespace plc {

class Tca9554 {
public:
    static constexpr uint32_t kRefreshMs = 1000;  // everything is written again
    static constexpr uint32_t kRetryMs = 1000;    // pause of a chip that does not answer
    static constexpr uint8_t kFailureLimit = 3;   // failures in a row before the pause
    static constexpr uint8_t kOutputRegister = 0x01;

    // outputs: one bit per channel driven; the others stay inputs. rest: their levels at
    // start. "bus" must outlive this object.
    void configure(I2cBus& bus, uint8_t address, uint8_t outputs, uint8_t rest);

    // Sets the chip up with the rest levels and reads it back, trying up to
    // kFailureLimit times.
    bool begin(uint32_t nowMs);

    // levels: electrical level of each channel. False when the chip may not drive them,
    // and once when it is found to have restarted. Writes and reads back what changed,
    // and everything after a failure and every kRefreshMs. A failing call ends at its
    // first failed transaction. While paused, fails without any transaction.
    // longWork false puts off the periodic write and the end of a pause.
    bool write(uint8_t levels, uint32_t nowMs, bool longWork = true);

    // The next write would set the chip up, or write everything again.
    bool longWorkDue(uint32_t nowMs) const;

    uint32_t failures() const { return failures_; }  // failed calls
    uint32_t restarts() const { return restarts_; }  // chip found not set up any more

private:
    bool start(uint8_t levels, uint32_t nowMs);
    bool setUp(uint8_t levels);
    bool refresh(uint8_t levels, bool& restarted);
    bool writeLevels(uint8_t levels);
    uint8_t direction() const { return static_cast<uint8_t>(~outputs_); }

    I2cBus* bus_ = nullptr;
    uint8_t address_ = 0;
    uint8_t outputs_ = 0;
    uint8_t rest_ = 0;
    uint8_t written_ = 0;
    uint8_t failedInARow_ = 0;
    bool running_ = false;  // set up and not paused
    uint32_t refreshedMs_ = 0;
    uint32_t pausedMs_ = 0;
    uint32_t failures_ = 0;
    uint32_t restarts_ = 0;
};

}  // namespace plc
