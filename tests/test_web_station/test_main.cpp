// The web task of a station: button, API, interfaces, and requests told apart by the
// address they came to.
#include <plc/factory_reset.h>
#include <plc/runner.h>
#include <plc/standard_blocks.h>
#include <plc/web_station.h>
#include <unity.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../common/fake_crypto.h"
#include "../common/fake_network.h"
#include "../common/fake_ports.h"
#include "../common/fake_storage.h"

using plc::ipv4;
using plc::Method;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kHotspot = ipv4(192, 168, 4, 1);
constexpr uint32_t kPlant = ipv4(10, 0, 0, 2);
const plc::BoardInput kButton = {"BOOT", 9, true, plc::BoardPull::kUp, 0};

struct FakePause : plc::Pause {
    FakeClock& clock;
    std::function<void()> during;
    uint32_t pauses = 0;
    explicit FakePause(FakeClock& used) : clock(used) {}
    void pause() override
    {
        TEST_ASSERT_TRUE_MESSAGE(++pauses < 1000000, "a wait without end");
        clock.advanceMs(1);
        if (during) during();
    }
};

struct FakeLock : plc::Lock {
    int held = 0;
    int taken = 0;
    void lock() override
    {
        TEST_ASSERT_EQUAL_MESSAGE(0, held, "taken twice");
        ++held;
        ++taken;
    }
    void unlock() override
    {
        TEST_ASSERT_EQUAL_MESSAGE(1, held, "given back twice");
        --held;
    }
};

struct FakePins : plc::DigitalPins {
    bool level = true;  // the button is released
    int configured = -1;
    plc::BoardPull pull = plc::BoardPull::kNone;
    bool configureInput(uint8_t pin, plc::BoardPull wanted) override
    {
        configured = pin;
        pull = wanted;
        return true;
    }
    bool configureOutput(uint8_t, bool) override { return false; }
    bool read(uint8_t) override { return level; }
    bool write(uint8_t, bool) override { return false; }
};

// The interfaces must not be touched while a request is being answered.
struct WatchedNetwork : FakeNetwork {
    FakeLock* lock = nullptr;
    bool openHotspot(const char* ssid, const char* password) override
    {
        TEST_ASSERT_EQUAL(0, lock->held);
        return FakeNetwork::openHotspot(ssid, password);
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
    FakePause pause{clock};
    plc::ScanMailbox mailbox{clock, pause};
    plc::RelayStorage relay{storage, mailbox};
    plc::Account account{relay, crypto, 2};
    plc::Auth auth{account, crypto};
    plc::NetworkSettings factory;
    plc::LinkPolicy links{{true, true}, factory};
    plc::BoardProfile profile{};
    WatchedNetwork network;
    plc::LinkDriver driver{network, {true, true}};
    FakeLock lock;
    FakePins pins;
    std::unique_ptr<plc::Controller> controller;
    std::unique_ptr<plc::ProgramUpload> upload;
    std::unique_ptr<plc::Runner> runner;
    std::unique_ptr<plc::Api> api;
    std::unique_ptr<plc::WebStation> web;
    std::vector<char> reply = std::vector<char>(plc::kReplyCapacity);

    explicit Station(const plc::BoardInput* button = &kButton)
    {
        profile.id = "board";
        profile.name = "Board";
        network.lock = &lock;
        plc::registerStandardBlocks(blocks);
        controller.reset(new plc::Controller(clock, io, watchdog, blocks,
                                             plc::ControllerConfig{}, nullptr, &retain));
        upload.reset(new plc::ProgramUpload(*controller, programs));
        runner.reset(new plc::Runner(*controller, programs, retain, guard, clock, &mailbox,
                                     &live));
        runner->start(plc::ResetCause::kPowerOn);
        pause.during = [this] { runner->cycle(); };
        account.load();
        api.reset(new plc::Api({*controller, auth, account, relay, mailbox, *upload, links,
                                live, clock, pause, profile, blocks, nullptr, 10}));
        api->begin(factory);
        web.reset(new plc::WebStation(*api, driver, lock, clock, pins, button));
    }
    plc::ResetOutcome step()
    {
        runner->cycle();
        clock.advanceMs(100);
        const plc::ResetOutcome outcome = web->step();
        TEST_ASSERT_EQUAL(0, lock.held);
        return outcome;
    }
    void steps(int count)
    {
        for (int i = 0; i < count; ++i) step();
    }
    plc::HttpReply send(Method method, const std::string& path, uint32_t local,
                        const std::string& body = "")
    {
        std::vector<uint8_t> bytes(body.begin(), body.end());
        plc::HttpRequest request;
        request.method = method;
        request.path = path;
        request.host = "192.168.4.1";
        request.contentType = "application/json";
        request.body = bytes.data();
        request.size = bytes.size();
        request.localAddress = local;
        request.remoteAddress = ipv4(192, 168, 4, 2);
        web->lock();
        const plc::HttpReply answer = web->handle(request, reply.data(), reply.size());
        web->unlock();
        for (const uint8_t byte : bytes) TEST_ASSERT_EQUAL(0, byte);
        return answer;
    }
    std::string text(const plc::HttpReply& answer) const
    {
        return std::string(reply.data(), answer.size);
    }
};

}  // namespace

static void test_the_first_step_opens_the_hotspot()
{
    Station station;
    TEST_ASSERT_EQUAL(403, station.send(Method::kGet, "/api/session", kHotspot).status);
    station.steps(2);
    TEST_ASSERT_TRUE(station.network.hotspotOn);
    TEST_ASSERT_FALSE(station.network.ethernetOn);
    TEST_ASSERT_EQUAL(200, station.send(Method::kGet, "/api/session", kHotspot).status);
}

static void test_a_request_is_judged_by_the_address_it_came_to()
{
    Station station;
    station.network.ethernet = kPlant;
    station.steps(2);
    for (const uint32_t address : {kPlant, ipv4(1, 2, 3, 4), uint32_t{0}}) {
        const plc::HttpReply answer = station.send(Method::kGet, "/api/session", address);
        TEST_ASSERT_EQUAL(403, answer.status);
        TEST_ASSERT_EQUAL_STRING("{\"error\":\"forbidden\"}", station.text(answer).c_str());
    }
    // A body refused is wiped all the same.
    TEST_ASSERT_EQUAL(403, station.send(Method::kPost, "/api/login", 0,
                                        "{\"password\":\"correct horse\"}")
                               .status);
}

static void test_a_small_buffer_is_respected()
{
    Station station;
    station.steps(2);
    char small[4];
    plc::HttpRequest request;
    const plc::HttpReply answer = station.web->handle(request, small, sizeof(small));
    TEST_ASSERT_EQUAL(403, answer.status);
    TEST_ASSERT_EQUAL(0, answer.size);
}

static void test_the_button_resets_after_its_delay()
{
    Station station;
    TEST_ASSERT_EQUAL(9, station.pins.configured);
    TEST_ASSERT_TRUE(station.pins.pull == plc::BoardPull::kUp);
    station.steps(2);
    TEST_ASSERT_EQUAL(201, station.send(Method::kPost, "/api/password", kHotspot,
                                        "{\"password\":\"correct horse\"}")
                               .status);
    station.pins.level = false;  // pressed: the button is active low
    int done = 0;
    for (uint32_t ms = 0; ms < plc::kResetHoldMs - 200; ms += 100) {
        TEST_ASSERT_TRUE(station.step() == plc::ResetOutcome::kNone);
    }
    TEST_ASSERT_TRUE(station.account.state() == plc::AccountState::kSet);
    for (int i = 0; i < 100; ++i) {
        if (station.step() == plc::ResetOutcome::kDone) ++done;
    }
    TEST_ASSERT_EQUAL(1, done);
    TEST_ASSERT_TRUE(station.account.state() == plc::AccountState::kNone);
}

static void test_a_failed_reset_is_told()
{
    Station station;
    station.steps(2);
    station.send(Method::kPost, "/api/password", kHotspot,
                 "{\"password\":\"correct horse\"}");
    station.storage.writesLeft = 0;
    station.pins.level = false;
    int failed = 0;
    for (int i = 0; i < 150; ++i) {
        if (station.step() == plc::ResetOutcome::kFailed) ++failed;
    }
    TEST_ASSERT_EQUAL(1, failed);
}

static void test_without_a_button()
{
    Station station(nullptr);
    station.pins.level = false;
    for (int i = 0; i < 150; ++i) {
        TEST_ASSERT_TRUE(station.step() == plc::ResetOutcome::kNone);
    }
    TEST_ASSERT_EQUAL(-1, station.pins.configured);
}

static void test_live_values_through_the_station()
{
    Station station;
    station.steps(2);
    const plc::HttpReply created = station.send(Method::kPost, "/api/password", kHotspot,
                                                "{\"password\":\"correct horse\"}");
    const std::string body = station.text(created);
    const std::string token = body.substr(body.find(":\"") + 2, plc::kTokenLength);
    std::string message = "{\"token\":\"" + token + "\",\"watch\":\"M0\"}";
    plc::HttpRequest request;
    request.host = "192.168.4.1";
    request.body = reinterpret_cast<uint8_t*>(&message[0]);
    request.size = message.size();
    request.localAddress = ipv4(1, 2, 3, 4);
    TEST_ASSERT_FALSE(station.web->openLive(request));
    message = "{\"token\":\"" + token + "\",\"watch\":\"M0\"}";
    request.body = reinterpret_cast<uint8_t*>(&message[0]);
    request.localAddress = kHotspot;
    TEST_ASSERT_TRUE(station.web->openLive(request));
    station.steps(3);
    char frame[256];
    size_t size = 0;
    TEST_ASSERT_TRUE(station.web->liveFrame(frame, sizeof(frame), size) ==
                     plc::LiveState::kFrame);
    station.web->closeLive();
    TEST_ASSERT_TRUE(station.web->liveFrame(frame, sizeof(frame), size) ==
                     plc::LiveState::kClosed);
}

// A new connection from a machine; the one to drop, if any, comes back in "drop".
static bool connect(Station& station, int socket, uint32_t address, uint32_t machine,
                    int* drop = nullptr)
{
    int dropped = 12345;
    const bool admitted = station.web->connectionOpened(socket, address, machine, dropped);
    if (drop != nullptr) *drop = dropped;
    if (!admitted || drop == nullptr) {
        TEST_ASSERT_EQUAL_MESSAGE(-1, dropped, "something dropped unasked");
    }
    return admitted;
}

static void test_only_a_served_network_may_connect()
{
    Station station;
    station.network.ethernet = kPlant;
    TEST_ASSERT_FALSE(connect(station, 50, kHotspot, 1));  // no turn yet
    station.steps(2);
    TEST_ASSERT_TRUE(connect(station, 50, kHotspot, 1));
    TEST_ASSERT_FALSE(connect(station, 51, kPlant, 2));
    TEST_ASSERT_FALSE(connect(station, 52, ipv4(1, 2, 3, 4), 2));
    TEST_ASSERT_FALSE(connect(station, 53, 0, 2));
    TEST_ASSERT_EQUAL(0, station.lock.held);
    TEST_ASSERT_EQUAL(4, station.web->refusedUnserved());
    TEST_ASSERT_EQUAL(0, station.web->refusedFull());
}

// A machine may leave connections behind that it will never close, such as after a loss
// of the radio. It must still get in.
static void test_a_new_connection_replaces_the_quietest_of_its_machine()
{
    Station station;
    station.steps(2);
    TEST_ASSERT_TRUE(connect(station, 90, kHotspot, 8));
    for (int socket = 0; socket < static_cast<int>(plc::kMaxPerMachine); ++socket) {
        TEST_ASSERT_TRUE(connect(station, socket, kHotspot, 7));
        station.clock.advanceMs(100);
    }
    TEST_ASSERT_TRUE(station.web->mayTransfer(0));  // no longer the quietest
    station.web->transferDone(0);
    int drop = -1;
    TEST_ASSERT_TRUE(connect(station, 20, kHotspot, 7, &drop));
    TEST_ASSERT_EQUAL(1, drop);
    TEST_ASSERT_FALSE(station.web->mayTransfer(1));
    TEST_ASSERT_TRUE(station.web->mayTransfer(0));
    TEST_ASSERT_TRUE(station.web->mayTransfer(2));
    TEST_ASSERT_TRUE(station.web->mayTransfer(20));
    TEST_ASSERT_TRUE(station.web->mayTransfer(90));  // another machine keeps its own
    station.web->connectionClosed(1);                // the server closes it later
    TEST_ASSERT_TRUE(station.web->mayTransfer(20));
}

static void test_a_machine_gets_in_time_after_time()
{
    Station station;
    station.steps(2);
    int held = 0;
    for (int socket = 0; socket < 500; ++socket) {
        int drop = -1;
        TEST_ASSERT_TRUE(connect(station, socket, kHotspot, 7, &drop));
        held += drop < 0 ? 1 : 0;
        station.clock.advanceMs(50);
    }
    TEST_ASSERT_EQUAL(static_cast<int>(plc::kMaxPerMachine), held);
}

static void test_the_table_is_bounded()
{
    Station station;
    station.steps(2);
    int taken = 0;
    for (uint32_t machine = 100; machine < 200; ++machine) {
        if (connect(station, static_cast<int>(machine), kHotspot, machine)) ++taken;
    }
    TEST_ASSERT_EQUAL(static_cast<int>(plc::ConnectionGuard::kMaxSockets), taken);
    TEST_ASSERT_EQUAL(100 - taken, station.web->refusedFull());
}

static void test_a_slow_transfer_is_cut()
{
    Station station;
    station.steps(2);
    TEST_ASSERT_FALSE(station.web->mayTransfer(5));  // never opened
    TEST_ASSERT_TRUE(connect(station, 5, kHotspot, 1));
    // A byte now and then, never far enough apart to be a new request.
    uint32_t passed = 0;
    while (station.web->mayTransfer(5)) {
        station.clock.advanceMs(1900);
        passed += 1900;
        TEST_ASSERT_TRUE_MESSAGE(passed < 2 * plc::kTransferMs, "never cut");
    }
    TEST_ASSERT_TRUE(passed >= plc::kTransferMs);
}

static void test_each_transfer_has_its_own_delay()
{
    Station station;
    station.steps(2);
    TEST_ASSERT_TRUE(connect(station, 5, kHotspot, 1));
    for (int i = 0; i < 20; ++i) {  // requests one after the other
        TEST_ASSERT_TRUE(station.web->mayTransfer(5));
        station.clock.advanceMs(1000);
        station.web->transferDone(5);
    }
    for (int i = 0; i < 20; ++i) {  // a quiet connection, then something new
        TEST_ASSERT_TRUE(station.web->mayTransfer(5));
        station.clock.advanceMs(plc::kQuietMs + 1);
    }
    station.web->connectionClosed(5);
    TEST_ASSERT_FALSE(station.web->mayTransfer(5));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_the_first_step_opens_the_hotspot);
    RUN_TEST(test_a_request_is_judged_by_the_address_it_came_to);
    RUN_TEST(test_a_small_buffer_is_respected);
    RUN_TEST(test_the_button_resets_after_its_delay);
    RUN_TEST(test_a_failed_reset_is_told);
    RUN_TEST(test_without_a_button);
    RUN_TEST(test_live_values_through_the_station);
    RUN_TEST(test_only_a_served_network_may_connect);
    RUN_TEST(test_a_new_connection_replaces_the_quietest_of_its_machine);
    RUN_TEST(test_a_machine_gets_in_time_after_time);
    RUN_TEST(test_the_table_is_bounded);
    RUN_TEST(test_a_slow_transfer_is_cut);
    RUN_TEST(test_each_transfer_has_its_own_delay);
    return UNITY_END();
}
