#include <plc/digital_inputs.h>

namespace plc {

bool DigitalInputs::begin(const BoardInput* inputs, size_t count, DigitalPins& pins)
{
    ready_ = false;
    primed_ = false;
    if (count > kMaxBits || (count != 0 && inputs == nullptr)) return false;
    inputs_ = inputs;
    pins_ = &pins;
    count_ = count;

    bool ok = true;
    for (size_t i = 0; i < count_; ++i) {
        if (!pins.configureInput(inputs_[i].gpio, inputs_[i].pull)) ok = false;
    }
    ready_ = ok;
    return ok;
}

bool DigitalInputs::read(uint8_t* bits, uint32_t nowMs)
{
    if (!ready_) return false;
    for (size_t i = 0; i < count_; ++i) {
        const BoardInput& input = inputs_[i];
        Point& point = points_[i];
        const bool value = pins_->read(input.gpio) != input.activeLow;

        if (!primed_) {
            point.accepted = value;
            point.pending = false;
        } else if (value == point.accepted) {
            point.pending = false;
        } else {
            if (!point.pending) {
                point.pending = true;
                point.sinceMs = nowMs;
            }
            if (nowMs - point.sinceMs >= input.filterMs) {
                point.accepted = value;
                point.pending = false;
            }
        }
        bits[i] = point.accepted ? 1 : 0;
    }
    primed_ = true;
    return true;
}

}  // namespace plc
