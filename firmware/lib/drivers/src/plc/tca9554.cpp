#include <plc/tca9554.h>

namespace plc {
namespace {

constexpr uint8_t kOutputRegister = 0x01;
constexpr uint8_t kDirectionRegister = 0x03;  // 1: input

void count(uint32_t& total)
{
    if (total != UINT32_MAX) ++total;
}

}  // namespace

void Tca9554::configure(I2cBus& bus, uint8_t address, uint8_t outputs, uint8_t rest)
{
    bus_ = &bus;
    address_ = address;
    outputs_ = outputs;
    rest_ = rest & outputs;
    running_ = false;
}

bool Tca9554::begin(uint32_t nowMs)
{
    if (bus_ == nullptr) return false;
    // A chip which kept its outputs through a restart should not wait for a pause.
    for (uint8_t attempt = 0; attempt < kFailureLimit; ++attempt) {
        if (start(rest_, nowMs)) return true;
    }
    return false;
}

bool Tca9554::longWorkDue(uint32_t nowMs) const
{
    if (bus_ == nullptr) return false;
    // Unsigned differences: correct when the counter wraps.
    return running_ ? nowMs - refreshedMs_ >= kRefreshMs : nowMs - pausedMs_ >= kRetryMs;
}

bool Tca9554::write(uint8_t levels, uint32_t nowMs, bool longWork)
{
    if (bus_ == nullptr) return false;
    levels &= outputs_;
    if (!running_) {
        if (!longWork || !longWorkDue(nowMs)) return false;
        return start(levels, nowMs);
    }

    bool ok = true;
    bool restarted = false;
    if (failedInARow_ != 0 || (longWork && longWorkDue(nowMs))) {
        ok = refresh(levels, restarted);
        if (ok) refreshedMs_ = nowMs;
    } else if (levels != written_) {
        ok = writeLevels(levels);
    }

    if (ok) {
        written_ = levels;
        failedInARow_ = 0;
        return !restarted;
    }
    count(failures_);
    if (++failedInARow_ >= kFailureLimit) {
        running_ = false;
        pausedMs_ = nowMs;
    }
    return false;
}

bool Tca9554::start(uint8_t levels, uint32_t nowMs)
{
    running_ = setUp(levels);
    if (!running_) {
        count(failures_);
        pausedMs_ = nowMs;
        return false;
    }
    written_ = levels;
    failedInARow_ = 0;
    refreshedMs_ = nowMs;
    return true;
}

bool Tca9554::setUp(uint8_t levels)
{
    uint8_t output = 0;
    uint8_t directions = 0;
    return bus_->writeRegister(address_, kOutputRegister, levels) &&
           bus_->writeRegister(address_, kDirectionRegister, direction()) &&
           bus_->readRegister(address_, kOutputRegister, output) && output == levels &&
           bus_->readRegister(address_, kDirectionRegister, directions) &&
           directions == direction();
}

// Read back: I2C does not protect the data it carries.
bool Tca9554::writeLevels(uint8_t levels)
{
    uint8_t output = 0;
    return bus_->writeRegister(address_, kOutputRegister, levels) &&
           bus_->readRegister(address_, kOutputRegister, output) && output == levels;
}

bool Tca9554::refresh(uint8_t levels, bool& restarted)
{
    uint8_t directions = 0;
    if (!bus_->readRegister(address_, kDirectionRegister, directions)) return false;
    if (directions != direction()) {
        // The chip restarted, or does not keep its setting: set it up and check it.
        restarted = true;
        count(restarts_);
        return setUp(levels);
    }
    return writeLevels(levels) &&
           bus_->writeRegister(address_, kDirectionRegister, direction());
}

}  // namespace plc
