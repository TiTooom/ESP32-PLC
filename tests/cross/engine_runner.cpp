// Runs one program binary on the engine, step by step, for the tests of the editor.
//
// engine_runner --catalog prints the standard blocks. Else:
// engine_runner <program file>, then one line of standard input per scan:
//     <milliseconds to let pass> [name=value ...] [?name ...]
// A name is a symbol of the program, or an address: %I0 %Q0 %M0 %IW0 %QW0 %D0. Only
// inputs can be set; they keep their value. Each line is answered by the state and the
// values asked. A program that the engine refuses is answered by "refused ...".
#include <plc/controller.h>
#include <plc/standard_blocks.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "../common/fake_ports.h"

namespace {

struct Place {
    plc::Area area;
    size_t index;
    bool real;
};

[[noreturn]] void fail(const std::string& message)
{
    std::fprintf(stderr, "engine_runner: %s\n", message.c_str());
    std::exit(2);
}

Place placeOf(const std::string& name, const plc::Program& program)
{
    if (!name.empty() && name[0] == '%') {
        static const struct {
            const char* letters;
            plc::Area area;
            size_t size;
        } kAreas[] = {{"%IW", plc::Area::kIW, plc::kMaxWords},
                      {"%QW", plc::Area::kQW, plc::kMaxWords},
                      {"%I", plc::Area::kI, plc::kMaxBits},
                      {"%Q", plc::Area::kQ, plc::kMaxBits},
                      {"%M", plc::Area::kM, plc::kMaxBits},
                      {"%D", plc::Area::kD, plc::kMaxDataCells}};
        for (const auto& area : kAreas) {
            const size_t length = std::strlen(area.letters);
            if (name.compare(0, length, area.letters) != 0) continue;
            char* end = nullptr;
            const unsigned long index = std::strtoul(name.c_str() + length, &end, 10);
            if (end == name.c_str() + length || *end != '\0' || index >= area.size) break;
            return {area.area, index, false};
        }
        fail("unknown address " + name);
    }
    for (size_t i = 0; i < program.symbolCount(); ++i) {
        const plc::SymbolInfo symbol = program.symbol(i);
        if (std::string(symbol.name, symbol.nameLength) == name) {
            return {symbol.area, symbol.index, symbol.type == plc::ValueType::kReal};
        }
    }
    fail("unknown name " + name);
}

std::string valueAt(const Place& place, const plc::Memory& memory)
{
    int32_t value = 0;
    switch (place.area) {
        case plc::Area::kI: value = memory.input.bits[place.index]; break;
        case plc::Area::kQ: value = memory.output.bits[place.index]; break;
        case plc::Area::kM: value = memory.memoryBits[place.index]; break;
        case plc::Area::kIW: value = memory.input.words[place.index]; break;
        case plc::Area::kQW: value = memory.output.words[place.index]; break;
        case plc::Area::kD: value = memory.data[place.index]; break;
        case plc::Area::kS: fail("texts are not read");
    }
    if (!place.real) return std::to_string(value);
    float real = 0;
    std::memcpy(&real, &value, sizeof(real));
    char text[32];
    std::snprintf(text, sizeof(text), "%.9g", static_cast<double>(real));
    return text;
}

}  // namespace

// The blocks of the engine, in JSON, in the order of their keys.
void printCatalog()
{
    plc::BlockRegistry blocks;
    if (!plc::registerStandardBlocks(blocks)) fail("blocks not registered");
    static const char* const kTypes[] = {"BOOL", "INT", "DINT", "REAL", "TIME", "STRING"};
    std::printf("[");
    for (size_t i = 0; i < blocks.count(); ++i) {
        const plc::BlockType& type = *blocks.at(i);
        std::printf("%s{\"key\":%u,\"version\":%u,\"type\":\"%s\",\"pins\":[",
                    i == 0 ? "" : ",", static_cast<unsigned>(type.typeKey),
                    static_cast<unsigned>(type.version), type.name);
        for (size_t p = 0; p < type.pinCount; ++p) {
            const plc::PinInfo& pin = type.pins[p];
            std::printf("%s{\"name\":\"%s\",\"type\":\"%s\",\"direction\":\"%s\"}",
                        p == 0 ? "" : ",", pin.name, kTypes[static_cast<size_t>(pin.type)],
                        pin.direction == plc::PinDirection::kInput ? "in" : "out");
        }
        std::printf("]}");
    }
    std::printf("]\n");
}

int main(int count, char** arguments)
{
    if (count != 2) fail("usage: engine_runner <program file> | --catalog");
    if (std::strcmp(arguments[1], "--catalog") == 0) {
        printCatalog();
        return 0;
    }
    std::ifstream file(arguments[1], std::ios::binary);
    if (!file) fail("cannot read the program file");
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                     std::istreambuf_iterator<char>());

    FakeClock clock;
    FakeIo io(clock);
    FakeWatchdog watchdog;
    plc::BlockRegistry blocks;
    if (!plc::registerStandardBlocks(blocks)) fail("blocks not registered");
    plc::ControllerConfig config;
    config.autoStart = true;
    auto controller =
        std::make_unique<plc::Controller>(clock, io, watchdog, blocks, config);
    const plc::LoadResult loaded = controller->load(bytes.data(), bytes.size());
    if (!loaded.ok()) {
        std::printf("refused %u %s\n", static_cast<unsigned>(loaded.position),
                    plc::toString(loaded.error));
        return 0;
    }
    // A second reading of the same bytes, for the symbols.
    auto program = std::make_unique<plc::Program>();
    if (!program->load(bytes.data(), bytes.size(), blocks, nullptr).ok()) {
        fail("the program reads differently the second time");
    }
    // The first cycle of a controller only puts the outputs at rest: each line read is
    // then a cycle that runs the program.
    controller->scan();
    std::printf("loaded\n");

    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream words(line);
        unsigned long milliseconds = 0;
        if (!(words >> milliseconds)) fail("a line must start with a time: " + line);
        std::vector<std::string> asked;
        std::string word;
        while (words >> word) {
            if (word[0] == '?') {
                asked.push_back(word.substr(1));
                continue;
            }
            const size_t equals = word.find('=');
            if (equals == std::string::npos) fail("neither a value nor a question: " + word);
            const Place place = placeOf(word.substr(0, equals), *program);
            const long value = std::strtol(word.c_str() + equals + 1, nullptr, 10);
            if (place.area == plc::Area::kI) {
                io.inputs.bits[place.index] = value != 0 ? 1 : 0;
            } else if (place.area == plc::Area::kIW) {
                io.inputs.words[place.index] = static_cast<int16_t>(value);
            } else {
                fail("only inputs can be set: " + word);
            }
        }
        clock.advanceMs(milliseconds);
        controller->scan();
        std::string answer = controller->state() == plc::State::kRun     ? "RUN"
                             : controller->state() == plc::State::kFault ? "FAULT"
                                                                         : "STOP";
        for (const std::string& name : asked) {
            answer += ' ' + valueAt(placeOf(name, *program), controller->memory());
        }
        std::printf("%s\n", answer.c_str());
    }
    return 0;
}
