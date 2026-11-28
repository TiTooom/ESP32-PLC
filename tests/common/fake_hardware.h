// Fake implementations of the board hardware (<plc/hardware.h>).
#pragma once

#include <plc/hardware.h>

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

// Every call that changes or reads the hardware is added to a shared log, so that tests
// can check the order of the operations of several devices.
using HardwareLog = std::vector<std::string>;

class FakePins : public plc::DigitalPins {
public:
    explicit FakePins(HardwareLog* log = nullptr) : log_(log) {}

    std::map<int, bool> levels;           // electrical level of each pin
    std::map<int, plc::BoardPull> inputs;  // configured inputs
    std::set<int> outputs;                 // configured outputs
    std::set<int> failConfigure;
    std::set<int> failWrite;
    uint32_t reads = 0;
    uint32_t writes = 0;
    bool misused = false;  // read of a non-input or write of a non-output

    bool configureInput(uint8_t pin, plc::BoardPull pull) override
    {
        note("in " + std::to_string(pin));
        if (failConfigure.count(pin) != 0u) return false;
        inputs[pin] = pull;
        return true;
    }

    bool configureOutput(uint8_t pin, bool level) override
    {
        note("out " + std::to_string(pin) + (level ? " 1" : " 0"));
        if (failConfigure.count(pin) != 0u) return false;
        outputs.insert(pin);
        levels[pin] = level;
        return true;
    }

    bool read(uint8_t pin) override
    {
        ++reads;
        if (inputs.count(pin) == 0u) misused = true;
        return levels[pin];
    }

    bool write(uint8_t pin, bool level) override
    {
        ++writes;
        note("set " + std::to_string(pin) + (level ? " 1" : " 0"));
        if (failWrite.count(pin) != 0u) return false;
        // A pin whose configuration failed may still accept a level.
        if (outputs.count(pin) == 0u && failConfigure.count(pin) == 0u) misused = true;
        levels[pin] = level;
        return true;
    }

private:
    void note(const std::string& line)
    {
        if (log_ != nullptr) log_->push_back(line);
    }

    HardwareLog* log_;
};

// TCA9554 registers of each present address, with their power-on values.
class FakeI2c : public plc::I2cBus {
public:
    static constexpr uint32_t kForever = 0xFFFFFFFFu;

    struct Chip {
        uint8_t reg[4] = {0x00, 0xFF, 0x00, 0xFF};  // input, output, polarity, direction
        bool present = true;
        bool stuck = false;  // acknowledges writes but keeps its registers

        // Level driven on a channel, or -1 when the channel is an input.
        int driven(int channel) const
        {
            if ((reg[3] >> channel) & 1) return -1;
            return (reg[1] >> channel) & 1;
        }
        void powerCycle()
        {
            reg[1] = 0xFF;
            reg[3] = 0xFF;
        }
    };

    explicit FakeI2c(HardwareLog* log = nullptr, std::string name = "i2c")
        : log_(log), name_(std::move(name))
    {
    }

    std::map<int, Chip> chips;
    uint32_t failTransactions = 0;  // number of coming calls that fail
    uint32_t transactions = 0;
    HardwareLog own;  // every transaction of this bus
    // Called at the end of each transaction, to give it a duration.
    std::function<void(bool ok)> onTransaction;

    bool writeRegister(uint8_t address, uint8_t reg, uint8_t value) override
    {
        if (!transact("w " + std::to_string(address) + " " + std::to_string(reg) + " " +
                          std::to_string(value),
                      address, reg)) {
            return false;
        }
        Chip& chip = chips[address];
        if (!chip.stuck) chip.reg[reg] = value;
        return true;
    }

    bool readRegister(uint8_t address, uint8_t reg, uint8_t& value) override
    {
        if (!transact("r " + std::to_string(address) + " " + std::to_string(reg), address, reg)) {
            return false;
        }
        value = chips[address].reg[reg];
        return true;
    }

private:
    bool transact(const std::string& line, uint8_t address, uint8_t reg)
    {
        ++transactions;
        own.push_back(line);
        if (log_ != nullptr) log_->push_back(name_ + " " + line);
        bool ok = false;
        if (failTransactions != 0u) {
            if (failTransactions != kForever) --failTransactions;
        } else {
            const auto chip = chips.find(address);
            ok = chip != chips.end() && chip->second.present && reg < 4;
        }
        if (onTransaction) onTransaction(ok);
        return ok;
    }

    HardwareLog* log_;
    std::string name_;
};
