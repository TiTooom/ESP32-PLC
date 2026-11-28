#include <plc/board_io.h>

namespace plc {

BoardIo::BoardIo(const BoardProfile& board, DigitalPins& pins, I2cBus* const* buses,
                 size_t busCount, Clock& clock)
    : board_(board), pins_(pins), buses_(buses), busCount_(busCount), clock_(clock)
{
}

bool BoardIo::usable() const
{
    if (board_.inputCount > kMaxBits || board_.outputCount > kMaxBits ||
        board_.expanderCount > kMaxExpanders) {
        return false;
    }
    if ((board_.inputCount != 0 && board_.inputs == nullptr) ||
        (board_.outputCount != 0 && board_.outputs == nullptr) ||
        (board_.expanderCount != 0 && board_.expanders == nullptr)) {
        return false;
    }
    for (size_t e = 0; e < board_.expanderCount; ++e) {
        const size_t bus = board_.expanders[e].bus;
        if (bus >= busCount_ || buses_ == nullptr || buses_[bus] == nullptr) return false;
    }
    for (size_t i = 0; i < board_.outputCount; ++i) {
        const BoardOutput& output = board_.outputs[i];
        if (output.kind == BoardOutputKind::kGpio) {
            if (output.gpio < 0) return false;
        } else if (output.expander >= board_.expanderCount || output.channel >= 8) {
            return false;
        }
    }
    return true;
}

bool BoardIo::begin()
{
    begun_ = false;
    if (!usable()) return false;
    bool ok = true;

    // Expanders first: they may still drive what they drove before a restart.
    for (size_t e = 0; e < board_.expanderCount; ++e) {
        uint8_t channels = 0;
        uint8_t rest = 0;
        for (size_t i = 0; i < board_.outputCount; ++i) {
            const BoardOutput& output = board_.outputs[i];
            if (output.kind != BoardOutputKind::kExpander || output.expander != e) continue;
            const auto bit = static_cast<uint8_t>(1u << output.channel);
            channels |= bit;
            if (output.safe != output.activeLow) rest |= bit;
        }
        driven_[e] = channels != 0;
        if (!driven_[e]) continue;
        const BoardExpander& expander = board_.expanders[e];
        expanders_[e].configure(*buses_[expander.bus], expander.address, channels, rest);
        if (!expanders_[e].begin(clock_.nowMs())) ok = false;
    }

    pinsReady_ = true;
    for (size_t i = 0; i < board_.outputCount; ++i) {
        const BoardOutput& output = board_.outputs[i];
        if (output.kind != BoardOutputKind::kGpio) continue;
        if (!pins_.configureOutput(static_cast<uint8_t>(output.gpio),
                                   output.safe != output.activeLow)) {
            pinsReady_ = false;
        }
    }
    if (board_.buzzerGpio != kNoPin &&
        !pins_.configureOutput(static_cast<uint8_t>(board_.buzzerGpio), board_.buzzerActiveLow)) {
        ok = false;
    }

    if (!inputs_.begin(board_.inputs, board_.inputCount, pins_)) ok = false;
    begun_ = true;
    return ok && pinsReady_;
}

bool BoardIo::readInputs(InputImage& image)
{
    if (!begun_) return false;
    return inputs_.read(image.bits, clock_.nowMs());
}

bool BoardIo::writeOutputs(const OutputImage& image)
{
    if (!begun_) return false;
    bool ok = pinsReady_;
    uint8_t levels[kMaxExpanders] = {};

    for (size_t i = 0; i < board_.outputCount; ++i) {
        const BoardOutput& output = board_.outputs[i];
        const bool level = (image.bits[i] != 0) != output.activeLow;
        if (output.kind == BoardOutputKind::kGpio) {
            if (!pins_.write(static_cast<uint8_t>(output.gpio), level)) ok = false;
        } else if (level) {
            levels[output.expander] |= static_cast<uint8_t>(1u << output.channel);
        }
    }

    const uint32_t now = clock_.nowMs();
    const size_t turn = takeTurn(now);
    bool silent[kMaxExpanders] = {};  // a transaction with this expander failed just now
    for (size_t e = 0; e < board_.expanderCount; ++e) {
        if (!driven_[e]) continue;
        // A failed transaction costs its whole time limit: one per bus and call.
        bool busFailed = false;
        for (size_t other = 0; other < e; ++other) {
            if (silent[other] && board_.expanders[other].bus == board_.expanders[e].bus) {
                busFailed = true;
            }
        }
        if (busFailed) {
            ok = false;
            continue;
        }
        const uint32_t failures = expanders_[e].failures();
        if (!expanders_[e].write(levels[e], now, e == turn)) ok = false;
        silent[e] = expanders_[e].failures() != failures;
    }
    return ok;
}

size_t BoardIo::takeTurn(uint32_t nowMs)
{
    for (size_t step = 0; step < board_.expanderCount; ++step) {
        const size_t e = (nextTurn_ + step) % board_.expanderCount;
        if (driven_[e] && expanders_[e].longWorkDue(nowMs)) {
            nextTurn_ = e + 1;
            return e;
        }
    }
    return kMaxExpanders;
}

BoardIoStats BoardIo::stats() const
{
    BoardIoStats total{};
    for (const Tca9554& expander : expanders_) {
        total.expanderFailures += expander.failures();
        total.expanderRestarts += expander.restarts();
    }
    return total;
}

}  // namespace plc
