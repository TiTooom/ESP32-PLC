// Runs the web API of the firmware on the PC, on a station with fake hardware, so that the
// editor is tested against what will answer it.
//
//   api_runner [damaged|configured]
//
// One request per line of the input, each text in hexadecimal and "-" when empty:
//   <ms passed> <GET|POST|PUT> <path> <host> <origin> <content type> <authorization> <body>
// One answer per request:
//   <status> <0 for JSON, 1 for binary> <body>
// Requests come by the access point. Besides HTTP, as methods:
//   LIVE   opens the live channel with the message in the body: 200, or 403
//   FRAME  the next live frame: 200, 204 without one, 410 once the channel is closed
//   UNLIVE closes the live channel
//   SET    sets the input whose number is the path to the body, "0" or "1"
#include <plc/api.h>
#include <plc/runner.h>
#include <plc/standard_blocks.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "../common/fake_crypto.h"
#include "../common/fake_ports.h"
#include "../common/fake_storage.h"

namespace {

constexpr uint32_t kPeriodMs = 10;
constexpr uint32_t kStepMs = 1000;  // between two turns while time passes

const plc::BoardInput kInputs[] = {{"DI1", 1, false, plc::BoardPull::kNone, 0},
                                   {"DI2", 2, false, plc::BoardPull::kNone, 0}};
const plc::BoardOutput kOutputs[] = {
    {"RO1", plc::BoardOutputKind::kGpio, 3, 0, 0, false, false},
    {"RO2", plc::BoardOutputKind::kGpio, 4, 0, 0, false, false}};

plc::BoardProfile profile()
{
    plc::BoardProfile board{};
    board.id = "pc_board";
    board.name = "Board on the PC";
    board.inputs = kInputs;
    board.inputCount = 2;
    board.outputs = kOutputs;
    board.outputCount = 2;
    board.wifi = true;
    return board;
}

struct RunnerPause : plc::Pause {
    FakeClock& clock;
    std::function<void()> during;
    explicit RunnerPause(FakeClock& used) : clock(used) {}
    void pause() override
    {
        clock.advanceMs(1);
        if (during) during();
    }
};

struct Station {
    FakeClock clock;
    FakeStorage storage;
    FakeIo io{clock};
    FakeWatchdog watchdog;
    FakeCrypto crypto;
    plc::RetainedMemory retainedMemory{};
    plc::CrashRecord crashes{};
    plc::BlockRegistry blocks;
    plc::ProgramStore programs{storage};
    plc::RetainKeeper retain{retainedMemory, storage};
    plc::CrashGuard guard{crashes};
    plc::LiveValues live;
    RunnerPause pause{clock};
    plc::ScanMailbox mailbox{clock, pause};
    plc::RelayStorage relay{storage, mailbox};
    plc::Account account{relay, crypto, 2};
    plc::Auth auth{account, crypto};
    plc::NetworkSettings factory;
    plc::LinkPolicy links{{true, true}, factory};
    plc::BoardProfile board = profile();
    plc::Controller controller{clock,   io,      watchdog, blocks, plc::ControllerConfig{},
                               nullptr, &retain};
    plc::ProgramUpload upload{controller, programs};
    plc::Runner runner{controller, programs, retain, guard, clock, &mailbox, &live};
    plc::Api api{{controller, auth, account, relay, mailbox, upload, links, live, clock,
                  pause, board, blocks, nullptr, kPeriodMs, "00000000000a"}};
    plc::LinkInputs inputs;

    explicit Station(const std::string& mode)
    {
        if (mode == "damaged") storage.files[plc::StorageFile::kAccount] = {1, 2, 3};
        factory.configured = mode == "configured";
        plc::registerStandardBlocks(blocks);
        runner.start(plc::ResetCause::kPowerOn);
        pause.during = [this] { runner.cycle(); };
        account.load();
        api.begin(factory);
        turn();
    }

    void turn()
    {
        runner.cycle();
        clock.advanceMs(kPeriodMs);
        api.update(inputs);
    }

    void pass(uint32_t ms)
    {
        while (ms != 0) {
            const uint32_t step = std::min(ms, kStepMs);
            if (step > kPeriodMs) clock.advanceMs(step - kPeriodMs);
            turn();
            ms -= step;
        }
    }
};

std::string unhex(const std::string& text)
{
    std::string bytes;
    if (text == "-") return bytes;
    for (size_t i = 0; i + 1 < text.size(); i += 2) {
        bytes.push_back(static_cast<char>(std::stoi(text.substr(i, 2), nullptr, 16)));
    }
    return bytes;
}

std::string hex(const char* data, size_t size)
{
    static const char* const kDigits = "0123456789abcdef";
    if (size == 0) return "-";
    std::string text;
    for (size_t i = 0; i < size; ++i) {
        const uint8_t byte = static_cast<uint8_t>(data[i]);
        text.push_back(kDigits[byte >> 4]);
        text.push_back(kDigits[byte & 15]);
    }
    return text;
}

}  // namespace

int main(int argc, char** argv)
{
    static Station station(argc > 1 ? argv[1] : "");
    static char reply[plc::kReplyCapacity];

    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream fields(line);
        uint32_t passed = 0;
        std::string method, path, host, origin, contentType, authorization, body;
        if (!(fields >> passed >> method >> path >> host >> origin >> contentType >>
              authorization >> body)) {
            return 2;
        }
        station.pass(passed);

        path = unhex(path);
        host = unhex(host);
        origin = unhex(origin);
        contentType = unhex(contentType);
        authorization = unhex(authorization);
        std::string bytes = unhex(body);

        plc::Request request;
        request.method = method == "GET"    ? plc::Method::kGet
                         : method == "POST" ? plc::Method::kPost
                         : method == "PUT"  ? plc::Method::kPut
                                            : plc::Method::kOther;
        request.path = path;
        request.host = host;
        request.origin = origin;
        request.contentType = contentType;
        request.authorization = authorization;
        request.body = bytes.empty() ? nullptr : reinterpret_cast<uint8_t*>(&bytes[0]);
        request.size = bytes.size();
        request.peer = {plc::Origin::kHotspot, 7};

        if (method == "SET") {
            const size_t input = static_cast<size_t>(std::stoul(path));
            if (input >= sizeof(station.io.inputs.bits)) return 2;
            station.io.inputs.bits[input] = bytes == "1" ? 1 : 0;
            std::cout << "200 0 -" << std::endl;
            continue;
        }
        if (method == "LIVE") {
            const bool opened = station.api.openLive(request);
            std::cout << (opened ? 200 : 403) << " 0 -" << std::endl;
            continue;
        }
        if (method == "FRAME") {
            size_t size = 0;
            const plc::LiveState state = station.api.liveFrame(reply, sizeof(reply), size);
            const int status = state == plc::LiveState::kFrame    ? 200
                               : state == plc::LiveState::kClosed ? 410
                                                                  : 204;
            std::cout << status << " 0 " << hex(reply, status == 200 ? size : 0) << std::endl;
            continue;
        }
        if (method == "UNLIVE") {
            station.api.closeLive();
            std::cout << "200 0 -" << std::endl;
            continue;
        }

        const plc::Response response = station.api.handle(request, reply, sizeof(reply));
        std::cout << response.status << ' ' << (response.binary ? 1 : 0) << ' '
                  << hex(reply, response.size) << std::endl;
    }
    return 0;
}
