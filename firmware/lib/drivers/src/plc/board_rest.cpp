#include <plc/board_rest.h>

#include <cstdint>

#include <plc/board_io.h>
#include <plc/config.h>
#include <plc/tca9554.h>

namespace plc {

void restOutputs(const BoardProfile& board, DigitalPins& pins, I2cBus* const* buses,
                 size_t busCount)
{
    if (board.outputs == nullptr || board.outputCount > kMaxBits) return;
    for (size_t i = 0; i < board.outputCount; ++i) {
        const BoardOutput& output = board.outputs[i];
        if (output.kind == BoardOutputKind::kGpio && output.gpio >= 0) {
            pins.write(static_cast<uint8_t>(output.gpio), output.safe != output.activeLow);
        }
    }

    if (board.expanders == nullptr || buses == nullptr ||
        board.expanderCount > kMaxExpanders) {
        return;
    }
    bool failed[kMaxExpanders] = {};
    for (size_t e = 0; e < board.expanderCount; ++e) {
        const size_t bus = board.expanders[e].bus;
        if (bus >= busCount || buses[bus] == nullptr) continue;
        bool busFailed = false;
        for (size_t other = 0; other < e; ++other) {
            if (failed[other] && board.expanders[other].bus == bus) busFailed = true;
        }
        if (busFailed) continue;

        uint8_t levels = 0;
        bool driven = false;
        for (size_t i = 0; i < board.outputCount; ++i) {
            const BoardOutput& output = board.outputs[i];
            if (output.kind != BoardOutputKind::kExpander || output.expander != e ||
                output.channel >= 8) {
                continue;
            }
            driven = true;
            if (output.safe != output.activeLow) {
                levels |= static_cast<uint8_t>(1u << output.channel);
            }
        }
        if (driven) {
            failed[e] = !buses[bus]->writeRegister(board.expanders[e].address,
                                                   Tca9554::kOutputRegister, levels);
        }
    }
}

}  // namespace plc
