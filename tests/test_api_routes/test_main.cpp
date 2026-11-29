// The routes of the web API, on a whole station with fake hardware.
#include <plc/api.h>
#include <plc/runner.h>
#include <plc/standard_blocks.h>
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include "../common/fake_crypto.h"
#include "../common/fake_ports.h"
#include "../common/fake_storage.h"
#include "../common/program_builder.h"
#include "../common/random.h"
#include "../common/sim_component.h"

using plc::Method;
using plc::Origin;
using plc::State;
using plc::StorageFile;
using Bytes = std::vector<uint8_t>;

static uint32_t seed = 0;

void setUp() {}
void tearDown() {}

namespace {

const plc::BoardInput kInputs[] = {{"DI1", 1, false, plc::BoardPull::kNone, 0},
                                   {"DI2", 2, false, plc::BoardPull::kNone, 0}};
const plc::BoardOutput kOutputs[] = {
    {"RO1", plc::BoardOutputKind::kGpio, 3, 0, 0, false, false}};

plc::BoardProfile board()
{
    plc::BoardProfile profile{};
    profile.id = "test_board";
    profile.name = "Test \"board\"";
    profile.inputs = kInputs;
    profile.inputCount = 2;
    profile.outputs = kOutputs;
    profile.outputCount = 1;
    profile.wifi = true;
    return profile;
}

// Writes "tag" to QW0 and copies I0 to Q0.
Bytes program(int32_t tag)
{
    std::vector<pb::Instruction> code = {pb::push(tag), pb::store(pb::kQW, 0),
                                         pb::load(pb::kI, 0), pb::store(pb::kQ, 0),
                                         pb::end()};
    pb::ProgramBuilder builder = pb::programWith(code);
    builder.inputBits = 1;
    builder.outputBits = 1;
    builder.outputWords = 1;
    return builder.build().bytes;
}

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

struct Answer {
    uint16_t status = 0;
    bool binary = false;
    std::string body;
    bool has(const char* part) const { return body.find(part) != std::string::npos; }
};

struct Headers {
    std::string host = "192.168.4.1";
    std::string origin;
    std::string contentType;  // chosen by the method and path when empty
};

struct Web {
    FakeClock clock;
    FakeStorage storage;
    FakeIo io{clock};
    FakeWatchdog watchdog;
    FakeCrypto crypto;
    plc::RetainedMemory retainedMemory{};
    plc::CrashRecord crashes{};
    plc::BlockRegistry blocks;
    sim::SimComponent sensor{clock, sim::Spec{}};
    plc::ComponentHost components{clock};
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
    plc::BoardProfile profile = board();
    std::unique_ptr<plc::Controller> controller;
    std::unique_ptr<plc::ProgramUpload> upload;
    std::unique_ptr<plc::Runner> runner;
    std::unique_ptr<plc::Api> api;
    plc::LinkInputs inputs;
    std::vector<char> reply = std::vector<char>(plc::kReplyCapacity);

    explicit Web(const plc::NetworkSettings& settings = plc::NetworkSettings{},
                 bool first = true)
    {
        plc::registerStandardBlocks(blocks);
        TEST_ASSERT_TRUE(components.add("ambient", sensor));
        controller.reset(new plc::Controller(clock, io, watchdog, blocks,
                                             plc::ControllerConfig{}, nullptr, &retain));
        upload.reset(new plc::ProgramUpload(*controller, programs));
        runner.reset(new plc::Runner(*controller, programs, retain, guard, clock, &mailbox,
                                     &live));
        runner->start(plc::ResetCause::kPowerOn);
        pause.during = [this] { runner->cycle(); };
        account.load();
        api.reset(new plc::Api({*controller, auth, account, relay, mailbox, *upload, links,
                                live, clock, pause, profile, blocks, &components, 10,
                                "0123456789ab"}));
        api->begin(settings);
        cycle();
        if (first) update();
    }
    void cycle()
    {
        runner->cycle();
        clock.advanceMs(10);
    }
    plc::LinkPlan update() { return api->update(inputs); }
    // Time passes, the station and the web task both running.
    void wait(uint32_t ms)
    {
        for (uint32_t passed = 0; passed < ms; passed += 100) {
            clock.advanceMs(90);
            cycle();
            update();
        }
    }

    Answer call(Method method, const std::string& path, const std::string& body = "",
                const std::string& token = "", Origin from = Origin::kHotspot,
                Headers headers = {})
    {
        const bool binary = path == "/api/program" || path == "/api/project";
        if (headers.contentType.empty() && method != Method::kGet) {
            headers.contentType = binary ? "application/octet-stream" : "application/json";
        }
        const std::string authorization = token.empty() ? "" : "Bearer " + token;
        Bytes bytes(body.begin(), body.end());
        plc::Request request;
        request.method = method;
        request.path = path;
        request.host = headers.host;
        request.origin = headers.origin;
        request.contentType = headers.contentType;
        request.authorization = authorization;
        request.body = bytes.empty() ? nullptr : bytes.data();
        request.size = bytes.size();
        request.peer = {from, 7};
        const plc::Response response = api->handle(request, reply.data(), reply.size());
        TEST_ASSERT_TRUE(response.size <= reply.size());
        // A password does not stay in the buffer of the server.
        for (const uint8_t byte : bytes) TEST_ASSERT_EQUAL(0, byte);
        return {response.status, response.binary,
                std::string(reply.data(), response.size)};
    }
    Answer get(const std::string& path, const std::string& token,
               Origin from = Origin::kHotspot)
    {
        return call(Method::kGet, path, "", token, from);
    }

    static std::string tokenOf(const Answer& answer)
    {
        const size_t at = answer.body.find("\"token\":\"");
        TEST_ASSERT_TRUE_MESSAGE(at != std::string::npos, answer.body.c_str());
        return answer.body.substr(at + 9, plc::kTokenLength);
    }
    std::string create()
    {
        const Answer answer =
            call(Method::kPost, "/api/password", "{\"password\":\"correct horse\"}");
        TEST_ASSERT_EQUAL_MESSAGE(201, answer.status, answer.body.c_str());
        return tokenOf(answer);
    }
    Answer login(const std::string& password = "correct horse",
                 Origin from = Origin::kHotspot)
    {
        return call(Method::kPost, "/api/login", "{\"password\":\"" + password + "\"}", "",
                    from);
    }
    Answer send(const Bytes& bytes, const std::string& token)
    {
        return call(Method::kPut, "/api/program", std::string(bytes.begin(), bytes.end()),
                    token);
    }
    // A program uploaded and running.
    void run(const std::string& token)
    {
        TEST_ASSERT_EQUAL(200, send(program(7), token).status);
        TEST_ASSERT_EQUAL(202, call(Method::kPost, "/api/run", "", token).status);
        wait(100);
        TEST_ASSERT_TRUE(controller->state() == State::kRun);
    }
};

// Configured, Ethernet, web on the plant network, confirmed.
plc::NetworkSettings plantSettings()
{
    plc::NetworkSettings settings;
    settings.configured = true;
    settings.ethernetConfirmed = true;
    return settings;
}

}  // namespace

static void assertAnswer(const Answer& answer, uint16_t status, const char* part = nullptr)
{
    TEST_ASSERT_EQUAL_MESSAGE(status, answer.status, answer.body.c_str());
    if (part != nullptr) TEST_ASSERT_TRUE_MESSAGE(answer.has(part), answer.body.c_str());
}

struct Route {
    Method method;
    const char* path;
};
static const Route kProtected[] = {
    {Method::kPost, "/api/logout"},     {Method::kPut, "/api/password"},
    {Method::kGet, "/api/status"},      {Method::kGet, "/api/board"},
    {Method::kGet, "/api/catalog"},     {Method::kGet, "/api/log"},
    {Method::kPost, "/api/run"},        {Method::kPost, "/api/stop"},
    {Method::kPost, "/api/acknowledge"}, {Method::kPut, "/api/program"},
    {Method::kGet, "/api/project"},     {Method::kPut, "/api/project"},
    {Method::kGet, "/api/network"},     {Method::kPut, "/api/network"},
    {Method::kGet, "/api/station"},     {Method::kPut, "/api/station"}};

// ---- who is answered

static void test_nothing_before_the_first_update()
{
    Web web(plc::NetworkSettings{}, false);
    assertAnswer(web.get("/api/session", ""), 403, "forbidden");
    web.update();
    assertAnswer(web.get("/api/session", ""), 200);
}

static void test_only_the_networks_that_serve_the_web()
{
    Web web;
    assertAnswer(web.get("/api/session", "", Origin::kPlant), 403, "forbidden");
    assertAnswer(web.get("/api/session", "", Origin::kHotspot), 200);

    Web plant(plantSettings());
    plant.inputs.ethernetUp = true;
    plant.wait(100);
    assertAnswer(plant.get("/api/session", "", Origin::kPlant), 200);
    assertAnswer(plant.get("/api/session", "", Origin::kHotspot), 403);
}

static void test_host_and_origin()
{
    Web web;
    const auto with = [&](const char* host, const char* origin) {
        Headers headers;
        headers.host = host;
        headers.origin = origin;
        return web.call(Method::kGet, "/api/session", "", "", Origin::kHotspot, headers)
            .status;
    };
    TEST_ASSERT_EQUAL(200, with("192.168.4.1", ""));
    TEST_ASSERT_EQUAL(200, with("10.0.0.255:8080", "http://10.0.0.255:8080"));
    for (const char* host : {"", "plc.local", "attacker.example", "192.168.4", "1.2.3.4.5",
                             "192.168.4.256", "192.168.04.1", "192.168.4.1:", "192.168.4.1:x",
                             "192.168.4.1:65536", "192.168.4.1.attacker.example",
                             "192.168.4.1 ", "[::1]"}) {
        TEST_ASSERT_EQUAL_MESSAGE(403, with(host, ""), host);
    }
    for (const char* origin :
         {"null", "https://192.168.4.1", "http://192.168.4.2", "http://192.168.4.1.evil",
          "http://192.168.4.1:81", "192.168.4.1", "http://192.168.4.1/"}) {
        TEST_ASSERT_EQUAL_MESSAGE(403, with("192.168.4.1", origin), origin);
    }
}

static void test_everything_else_needs_a_session()
{
    Web web;
    const std::string token = web.create();
    for (const Route& route : kProtected) {
        for (const std::string& wrong :
             {std::string(), std::string(32, '0'), token.substr(1), token + "x"}) {
            const Answer answer = web.call(route.method, route.path, "{}", wrong);
            TEST_ASSERT_EQUAL_MESSAGE(401, answer.status, route.path);
        }
    }
    // The token alone is not a header.
    Headers headers;
    TEST_ASSERT_EQUAL(
        401, web.call(Method::kGet, "/api/board", "", "", Origin::kHotspot, headers).status);
}

static void test_unknown_paths_and_methods()
{
    Web web;
    const std::string token = web.create();
    for (const char* path : {"", "/", "/api", "/api/", "/api/board/", "/api/Board", "/board"}) {
        assertAnswer(web.get(path, token), 404, "not_found");
    }
    assertAnswer(web.call(Method::kPost, "/api/board", "", token), 405, "method");
    assertAnswer(web.call(Method::kOther, "/api/session", "", token), 405);
    assertAnswer(web.get("/api/run", token), 405);
}

// ---- password and sessions

static void test_session_tells_the_state_of_the_account()
{
    Web web;
    assertAnswer(web.get("/api/session", ""), 200,
                 "{\"api\":1,\"password\":\"none\",\"loggedIn\":false}");
    const std::string token = web.create();
    assertAnswer(web.get("/api/session", token), 200,
                 "\"password\":\"set\",\"loggedIn\":true");
}

static void test_first_password()
{
    Web web;
    assertAnswer(web.call(Method::kPost, "/api/password", "{\"password\":\"short\"}"), 422,
                 "bad_password");
    web.create();
    assertAnswer(web.call(Method::kPost, "/api/password", "{\"password\":\"another one\"}"),
                 409, "password_exists");
}

static void test_no_first_password_on_a_configured_board()
{
    Web web(plantSettings());
    web.inputs.ethernetUp = true;
    web.wait(100);
    assertAnswer(web.call(Method::kPost, "/api/password",
                          "{\"password\":\"correct horse\"}", "", Origin::kPlant),
                 403, "forbidden");
    TEST_ASSERT_TRUE(web.account.state() == plc::AccountState::kNone);
}

static void test_damaged_account()
{
    Web web;
    web.storage.files[StorageFile::kAccount] = {1, 2, 3};
    web.account.load();
    assertAnswer(web.get("/api/session", ""), 200, "\"password\":\"damaged\"");
    assertAnswer(web.login(), 409, "damaged");
    assertAnswer(web.call(Method::kPost, "/api/password",
                          "{\"password\":\"correct horse\"}"),
                 409, "damaged");
}

static void test_login()
{
    Web web;
    assertAnswer(web.login(), 409, "no_password");
    web.create();
    assertAnswer(web.login("wrong password"), 401, "wrong_password");
    const Answer answer = web.login();
    assertAnswer(answer, 200, "token");
    assertAnswer(web.get("/api/board", Web::tokenOf(answer)), 200);
    for (int i = 0; i < plc::kFreeAttempts; ++i) web.login("wrong password");
    assertAnswer(web.login(), 429, "{\"error\":\"wait\",\"waitS\":30}");
}

static void test_bodies_are_checked()
{
    Web web;
    web.create();
    Headers text;
    text.contentType = "text/plain";
    assertAnswer(web.call(Method::kPost, "/api/login", "{\"password\":\"correct horse\"}", "",
                          Origin::kHotspot, text),
                 415, "content_type");
    Headers charset;
    charset.contentType = "application/json; charset=utf-8";
    assertAnswer(web.call(Method::kPost, "/api/login", "{\"password\":\"correct horse\"}", "",
                          Origin::kHotspot, charset),
                 200);
    Headers longer;
    longer.contentType = "application/jsonx";
    assertAnswer(web.call(Method::kPost, "/api/login", "{}", "", Origin::kHotspot, longer),
                 415);
    assertAnswer(web.login(std::string(2000, 'p')), 413, "too_large");
    for (const char* body :
         {"", "{", "[]", "{}", "{\"password\":1}", "{\"password\":\"x\",\"more\":1}",
          "{\"pass\":\"correct horse\"}"}) {
        assertAnswer(web.call(Method::kPost, "/api/login", body), 400, "bad_request");
    }
}

static void test_logout_and_change_of_password()
{
    Web web;
    const std::string first = web.create();
    const std::string second = Web::tokenOf(web.login());
    assertAnswer(web.call(Method::kPost, "/api/logout", "", first), 200);
    assertAnswer(web.get("/api/board", first), 401);
    assertAnswer(web.call(Method::kPut, "/api/password",
                          "{\"current\":\"wrong password\",\"next\":\"another one\"}", second),
                 403, "wrong_password");
    assertAnswer(web.call(Method::kPut, "/api/password", "{\"next\":\"another one\"}", second),
                 400);
    assertAnswer(web.call(Method::kPut, "/api/password",
                          "{\"current\":\"correct horse\",\"next\":\"another one\"}", second),
                 200);
    assertAnswer(web.get("/api/board", second), 401);
    assertAnswer(web.login("another one"), 200);
}

static void test_password_needs_a_stopped_program()
{
    Web web;
    const std::string token = web.create();
    web.run(token);
    assertAnswer(web.call(Method::kPut, "/api/password",
                          "{\"current\":\"correct horse\",\"next\":\"another one\"}", token),
                 409, "running");
    assertAnswer(web.login(), 200);
}

// ---- reading the station

static void test_status()
{
    Web web;
    const std::string token = web.create();
    web.io.inputs.bits[0] = 1;
    web.run(token);
    web.wait(100);
    const Answer answer = web.get("/api/status", token);
    assertAnswer(answer, 200, "\"state\":\"RUN\"");
    for (const char* part :
         {"\"fault\":{\"code\":\"no fault\",\"instruction\":0}", "\"faultCount\":0",
          "\"program\":{\"present\":true,\"crc\":", "\"scan\":{\"lastUs\":", "\"io\":{",
          "\"inputs\":\"10\"", "\"outputs\":\"1\"",
          "\"network\":{\"plant\":\"none\",\"hotspot\":true,\"configured\":false,"
          "\"confirmed\":false,\"factoryHotspotPassword\":true}"}) {
        TEST_ASSERT_TRUE_MESSAGE(answer.has(part), answer.body.c_str());
    }
}

static void test_refreshing_pages_do_not_keep_a_session()
{
    Web web;
    const std::string token = web.create();
    for (int i = 0; i < 29; ++i) {
        web.clock.advanceMs(60000);
        assertAnswer(web.get("/api/status", token), 200);
        assertAnswer(web.get("/api/session", token), 200, "\"loggedIn\":true");
    }
    web.clock.advanceMs(60000);
    assertAnswer(web.get("/api/status", token), 401);
}

static void test_board_and_catalog()
{
    Web web;
    const std::string token = web.create();
    assertAnswer(web.get("/api/board", token), 200,
                 "{\"id\":\"test_board\",\"name\":\"Test \\\"board\\\"\","
                 "\"unit\":\"0123456789ab\",\"verified\":false,"
                 "\"periodMs\":10,\"inputs\":[\"DI1\",\"DI2\"],\"outputs\":[\"RO1\"],"
                 "\"ethernet\":false,\"wifi\":true}");
    const Answer catalog = web.get("/api/catalog", token);
    assertAnswer(catalog, 200, "\"type\":\"TON\"");
    TEST_ASSERT_TRUE(catalog.has("\"components\":[{\"name\":\"ambient\",\"key\":"));
    TEST_ASSERT_TRUE(catalog.has("{\"name\":\"valid\",\"type\":\"BOOL\",\"direction\":\"out\"}"));
}

static void test_log()
{
    Web web;
    const std::string token = web.create();
    web.login("wrong password");
    web.run(token);
    web.controller->reportFault(plc::FaultCode::kInternal);
    web.wait(100);
    const Answer answer = web.get("/api/log", token);
    assertAnswer(answer, 200, "\"uptimeMs\":");
    for (const char* part :
         {"\"event\":\"password\"", "\"event\":\"loginRefused\",\"detail\":\"hotspot\"",
          "\"event\":\"program\"", "\"event\":\"state\",\"detail\":\"RUN\"",
          "\"event\":\"fault\",\"detail\":\"internal error\""}) {
        TEST_ASSERT_TRUE_MESSAGE(answer.has(part), answer.body.c_str());
    }
    TEST_ASSERT_FALSE(answer.has("wrong password"));
    TEST_ASSERT_FALSE(answer.has("correct horse"));
    for (int i = 0; i < 100; ++i) web.call(Method::kPut, "/api/project", "x", token);
    assertAnswer(web.get("/api/log", token), 200);
}

// ---- acting on the station

static void test_run_stop_and_acknowledge()
{
    Web web;
    const std::string token = web.create();
    web.run(token);
    assertAnswer(web.call(Method::kPost, "/api/stop", "", token), 202);
    web.wait(100);
    TEST_ASSERT_TRUE(web.controller->state() == State::kStop);
    web.controller->reportFault(plc::FaultCode::kInternal);
    web.wait(100);
    assertAnswer(web.call(Method::kPost, "/api/acknowledge", "", token), 202);
    web.wait(100);
    TEST_ASSERT_TRUE(web.controller->state() == State::kStop);
}

static void test_program_upload()
{
    Web web;
    const std::string token = web.create();
    Bytes bad = program(1);
    bad[bad.size() - 1] ^= 1;
    assertAnswer(web.send(bad, token), 422, "\"error\":\"refused\",\"reason\":");
    assertAnswer(web.send(Bytes{}, token), 422, "refused");
    assertAnswer(web.send(Bytes(plc::kMaxBinaryBody + 1, 0), token), 413);
    web.storage.writesLeft = 0;
    assertAnswer(web.send(program(1), token), 500, "write_failed");
    web.storage.writesLeft = FakeStorage::kNever;
    web.run(token);
    assertAnswer(web.send(program(2), token), 409, "running");
    web.pause.during = nullptr;
    assertAnswer(web.send(program(2), token), 503, "busy");
}

static void test_project()
{
    Web web;
    const std::string token = web.create();
    assertAnswer(web.get("/api/project", token), 404, "not_found");
    const std::string project("{\"any\":\"content\"}\0\x01", 19);
    assertAnswer(web.call(Method::kPut, "/api/project", "", token), 400);
    assertAnswer(web.call(Method::kPut, "/api/project", project, token), 200);
    const Answer answer = web.get("/api/project", token);
    assertAnswer(answer, 200);
    TEST_ASSERT_TRUE(answer.binary);
    TEST_ASSERT_TRUE(answer.body == project);
    const std::string largest(plc::kMaxBinaryBody, 'p');
    assertAnswer(web.call(Method::kPut, "/api/project", largest, token), 200);
    TEST_ASSERT_TRUE(web.get("/api/project", token).body == largest);
    assertAnswer(web.call(Method::kPut, "/api/project", largest + "p", token), 413);
    web.run(token);
    assertAnswer(web.call(Method::kPut, "/api/project", project, token), 409, "running");
    assertAnswer(web.get("/api/project", token), 200);
}

// ---- station settings

static void test_automatic_start_is_chosen_through_the_api()
{
    Web web;
    const std::string token = web.create();
    assertAnswer(web.get("/api/station", token), 200, "{\"autoStart\":false}");
    assertAnswer(web.call(Method::kPut, "/api/station", "{\"autoStart\":true}", token), 200);
    assertAnswer(web.get("/api/station", token), 200, "{\"autoStart\":true}");
    plc::StationSettings stored;
    TEST_ASSERT_TRUE(plc::loadStationSettings(web.storage, stored) ==
                     plc::SettingsSource::kStored);
    TEST_ASSERT_TRUE(stored.autoStart);
    for (const char* body : {"{}", "{\"autoStart\":1}", "{\"autoStart\":\"true\"}",
                             "{\"autostart\":true}", "{\"autoStart\":true,\"more\":1}"}) {
        assertAnswer(web.call(Method::kPut, "/api/station", body, token), 400, "bad_request");
    }
    // Nothing starts now: only the next start-up reads the setting.
    web.wait(500);
    TEST_ASSERT_TRUE(web.controller->state() == State::kStop);
}

static void test_station_settings_need_a_stopped_program()
{
    Web web;
    const std::string token = web.create();
    web.run(token);
    assertAnswer(web.call(Method::kPut, "/api/station", "{\"autoStart\":true}", token), 409,
                 "running");
    assertAnswer(web.get("/api/station", token), 200, "{\"autoStart\":false}");
}

// ---- network settings

static Answer put(Web& web, const std::string& body, const std::string& token,
                  Origin from = Origin::kHotspot)
{
    return web.call(Method::kPut, "/api/network", body, token, from);
}

static void test_network_settings_are_read_without_passwords()
{
    Web web;
    const std::string token = web.create();
    assertAnswer(put(web,
                     "{\"wifi.enabled\":true,\"wifi.ssid\":\"site\","
                     "\"wifi.password\":\"wifi secret\",\"hotspot.password\":\"spot secret\"}",
                     token),
                 200);
    const std::string next = Web::tokenOf(web.login());
    const Answer answer = web.get("/api/network", next);
    assertAnswer(answer, 200, "\"wifi.ssid\":\"site\",\"wifi.passwordSet\":true");
    TEST_ASSERT_FALSE(answer.has("secret"));
    TEST_ASSERT_TRUE(answer.has("\"configured\":true"));
    TEST_ASSERT_TRUE(answer.has("\"ethernet.confirmed\":false"));
    TEST_ASSERT_TRUE(answer.has("\"wifi.confirmed\":false"));
    assertAnswer(web.get("/api/status", next), 200, "\"factoryHotspotPassword\":false");
}

static void test_network_change_is_partial_and_saved()
{
    Web web;
    const std::string token = web.create();
    assertAnswer(put(web,
                     "{\"web\":\"hotspot\",\"fallbackS\":45,\"retryS\":90,"
                     "\"ethernet.dhcp\":false,\"ethernet.address\":\"192.168.1.20\","
                     "\"ethernet.mask\":\"255.255.255.0\",\"ethernet.gateway\":\"192.168.1.1\","
                     "\"ethernet.dns\":\"\"}",
                     token),
                 200);
    const plc::NetworkSettings& settings = web.api->settings();
    TEST_ASSERT_TRUE(settings.configured);
    TEST_ASSERT_TRUE(settings.web == plc::WebAccess::kHotspot);
    TEST_ASSERT_EQUAL(45, settings.fallbackS);
    TEST_ASSERT_EQUAL(90, settings.retryS);
    TEST_ASSERT_EQUAL_HEX32(plc::ipv4(192, 168, 1, 20), settings.ethernet.ip.address);
    TEST_ASSERT_TRUE(settings.ethernet.enabled);
    plc::NetworkSettings stored;
    TEST_ASSERT_TRUE(plc::loadNetworkSettings(web.storage, stored) ==
                     plc::SettingsSource::kStored);
    TEST_ASSERT_EQUAL(45, stored.fallbackS);
    TEST_ASSERT_TRUE(web.update().ethernet);
    assertAnswer(web.get("/api/network", Web::tokenOf(web.login())), 200,
                 "\"ethernet.address\":\"192.168.1.20\",\"ethernet.mask\":\"255.255.255.0\"");
}

static void test_refused_network_settings_change_nothing()
{
    Web web;
    const std::string token = web.create();
    const uint32_t writes = web.storage.writes;
    assertAnswer(put(web, "{\"hotspot.password\":\"short\"}", token), 422,
                 "\"reason\":\"password\",\"part\":\"hotspot\"");
    assertAnswer(put(web, "{\"wifi.enabled\":true}", token), 422,
                 "\"reason\":\"ssid\",\"part\":\"wifi\"");
    assertAnswer(put(web, "{\"wifi.ssid\":\"" + std::string(33, 's') + "\"}", token), 422,
                 "\"reason\":\"ssid\"");
    assertAnswer(put(web, "{\"wifi.password\":\"" + std::string(64, 's') + "\"}", token), 422,
                 "\"reason\":\"password\"");
    assertAnswer(put(web, "{\"fallbackS\":70000}", token), 422,
                 "\"reason\":\"delay\",\"part\":\"general\"");
    assertAnswer(put(web, "{\"ethernet.dhcp\":false}", token), 422,
                 "\"reason\":\"address\",\"part\":\"ethernet\"");
    for (const char* body :
         {"{\"unknown\":1}", "{\"ethernet\":true}", "{\"ethernet.\":true}",
          "{\"wifi.address\":\"1.2.3\"}", "{\"wifi.address\":\"1.2.3.4 \"}",
          "{\"wifi.address\":5}", "{\"web\":\"both\"}", "{\"web\":1}", "{\"retryS\":\"60\"}",
          "{\"ethernet.enabled\":1}", "{\"configured\":false}",
          "{\"ethernet.confirmed\":true}", "{\"wifi.confirmed\":true}",
          "{\"wifi.passwordSet\":true}"}) {
        assertAnswer(put(web, body, token), 400, "bad_request");
    }
    TEST_ASSERT_EQUAL(writes, web.storage.writes);
    TEST_ASSERT_FALSE(web.api->settings().configured);
    assertAnswer(web.get("/api/board", token), 200);  // the session lives on
}

static void test_network_change_needs_a_stopped_program()
{
    Web web;
    const std::string token = web.create();
    web.run(token);
    assertAnswer(put(web, "{\"retryS\":90}", token), 409, "running");
    TEST_ASSERT_FALSE(web.api->settings().configured);
    web.storage.writesLeft = 0;
    web.call(Method::kPost, "/api/stop", "", token);
    web.wait(100);
    web.storage.writesLeft = 0;
    assertAnswer(put(web, "{\"retryS\":90}", token), 500, "write_failed");
}

static void test_a_change_of_the_plant_network_ends_the_sessions()
{
    Web web;
    const std::string token = web.create();
    assertAnswer(put(web, "{}", token), 200);  // the first configuration
    assertAnswer(web.get("/api/board", token), 401);
    const std::string next = Web::tokenOf(web.login());
    // The access point and the delays are no change of the plant network.
    assertAnswer(put(web, "{\"hotspot.password\":\"another secret\",\"retryS\":90}", next),
                 200);
    assertAnswer(web.get("/api/board", next), 200);
    assertAnswer(put(web, "{\"ethernet.enabled\":false}", next), 200);
    assertAnswer(web.get("/api/board", next), 401);
}

// A board configured from its access point, then reached through the plant network.
static std::string configure(Web& web)
{
    const std::string token = web.create();
    assertAnswer(put(web, "{}", token), 200);
    web.inputs.ethernetUp = true;
    web.wait(100);
    return token;
}

static void test_login_through_the_plant_network_confirms()
{
    Web web;
    configure(web);
    web.wait(60000);
    TEST_ASSERT_TRUE(web.update().hotspot);
    TEST_ASSERT_FALSE(web.api->settings().ethernetConfirmed);
    assertAnswer(web.login("correct horse", Origin::kHotspot), 200);
    TEST_ASSERT_FALSE(web.api->settings().ethernetConfirmed);
    assertAnswer(web.login("wrong password", Origin::kPlant), 401);
    TEST_ASSERT_FALSE(web.api->settings().ethernetConfirmed);
    assertAnswer(web.login("correct horse", Origin::kPlant), 200);
    TEST_ASSERT_TRUE(web.api->settings().ethernetConfirmed);
    web.wait(plc::kPlantStableMs + 500);
    TEST_ASSERT_FALSE(web.update().hotspot);
    plc::NetworkSettings stored;
    plc::loadNetworkSettings(web.storage, stored);
    TEST_ASSERT_TRUE(stored.ethernetConfirmed);
}

static void test_a_login_right_after_the_change_does_not_confirm()
{
    Web web;
    configure(web);  // 100 ms after the change
    assertAnswer(web.login("correct horse", Origin::kPlant), 200);
    TEST_ASSERT_FALSE(web.api->settings().ethernetConfirmed);
    web.wait(plc::kConfirmDelayMs);
    assertAnswer(web.login("correct horse", Origin::kPlant), 200);
    TEST_ASSERT_TRUE(web.api->settings().ethernetConfirmed);
}

static void test_unconfirmed_settings_found_at_start_confirm_at_once()
{
    plc::NetworkSettings settings = plantSettings();
    settings.ethernetConfirmed = false;
    Web web(settings);
    web.account.create("correct horse");
    web.inputs.ethernetUp = true;
    web.wait(100);
    assertAnswer(web.login("correct horse", Origin::kPlant), 200);
    TEST_ASSERT_TRUE(web.api->settings().ethernetConfirmed);
}

static void test_confirmation_is_saved_once_the_program_stops()
{
    Web web;
    configure(web);
    const std::string token = Web::tokenOf(web.login());
    web.run(token);
    web.wait(plc::kConfirmDelayMs);
    assertAnswer(web.login("correct horse", Origin::kPlant), 200);
    web.wait(20000);
    plc::NetworkSettings stored;
    plc::loadNetworkSettings(web.storage, stored);
    TEST_ASSERT_FALSE(stored.ethernetConfirmed);
    // The access point has closed: the plant network serves the web.
    assertAnswer(web.call(Method::kPost, "/api/stop", "", token, Origin::kPlant), 202);
    web.wait(plc::kConfirmRetryMs + 500);
    plc::loadNetworkSettings(web.storage, stored);
    TEST_ASSERT_TRUE(stored.ethernetConfirmed);
}

static void test_a_login_over_wifi_does_not_confirm_ethernet()
{
    Web web;
    const std::string token = web.create();
    assertAnswer(put(web, "{\"wifi.enabled\":true,\"wifi.ssid\":\"site\"}", token), 200);
    web.inputs.wifiUp = true;
    web.wait(plc::kConfirmDelayMs + 100);
    assertAnswer(web.login("correct horse", Origin::kPlant), 200);
    TEST_ASSERT_TRUE(web.api->settings().wifiConfirmed);
    TEST_ASSERT_FALSE(web.api->settings().ethernetConfirmed);
    web.inputs.ethernetUp = true;
    web.wait(plc::kPlantStableMs + 500);
    TEST_ASSERT_TRUE(web.update().hotspot);
    assertAnswer(web.get("/api/session", ""), 200);
}

static void test_a_confirmation_that_cannot_be_saved_is_told_once()
{
    Web web;
    configure(web);
    web.wait(plc::kConfirmDelayMs);
    web.storage.writesLeft = 0;
    const std::string token = Web::tokenOf(web.login("correct horse", Origin::kPlant));
    web.wait(60000);
    const Answer log = web.get("/api/log", token, Origin::kPlant);
    const char* failed = "\"event\":\"confirmation\",\"detail\":\"failed\"";
    TEST_ASSERT_TRUE_MESSAGE(log.has(failed), log.body.c_str());
    TEST_ASSERT_EQUAL(log.body.find(failed), log.body.rfind(failed));
    web.storage.writesLeft = FakeStorage::kNever;
    web.wait(plc::kConfirmRetryMs + 500);
    TEST_ASSERT_TRUE(web.get("/api/log", token, Origin::kPlant)
                         .has("\"event\":\"confirmation\",\"detail\":\"saved\""));
}

static void test_refused_logins_do_not_fill_the_log()
{
    Web web;
    const std::string token = web.create();
    for (int i = 0; i < 100; ++i) {
        web.clock.advanceMs(10000);
        web.login("wrong password");
    }
    const Answer log = web.get("/api/log", token);
    TEST_ASSERT_TRUE_MESSAGE(log.has("\"event\":\"password\""), log.body.c_str());
    TEST_ASSERT_TRUE(log.has("\"event\":\"loginRefused\""));
}

static void test_an_unanswered_write_says_busy()
{
    Web web;
    const std::string token = web.create();
    web.pause.during = nullptr;
    assertAnswer(web.call(Method::kPut, "/api/project", "x", token), 503, "busy");
    assertAnswer(put(web, "{}", token), 503, "busy");
}

static void test_any_body_is_wiped()
{
    Web web;
    web.create();
    Headers text;
    text.contentType = "text/plain";
    assertAnswer(web.call(Method::kPost, "/api/login", "{\"password\":\"correct horse\"}", "",
                          Origin::kHotspot, text),
                 415);
}

// ---- live values

static bool openLive(Web& web, const std::string& message, Origin from = Origin::kHotspot,
                     const char* host = "192.168.4.1")
{
    Bytes bytes(message.begin(), message.end());
    plc::Request request;
    request.host = host;
    request.body = bytes.data();
    request.size = bytes.size();
    request.peer = {from, 7};
    const bool opened = web.api->openLive(request);
    for (const uint8_t byte : bytes) TEST_ASSERT_EQUAL(0, byte);
    return opened;
}

static plc::LiveState frame(Web& web, std::string* out = nullptr)
{
    char buffer[1024];
    size_t size = 0;
    const plc::LiveState state = web.api->liveFrame(buffer, sizeof(buffer), size);
    if (out != nullptr) out->assign(buffer, size);
    return state;
}

static std::string runOf(uint32_t crc) { return "{\"crc\":" + std::to_string(crc) + "}"; }

// A run may name its program, so that no other one is started.
static void test_a_run_of_a_named_program()
{
    Web web;
    const std::string token = web.create();
    const auto run = [&](const std::string& body) {
        return web.call(Method::kPost, "/api/run", body, token);
    };
    assertAnswer(run(runOf(0)), 409, "program_changed");  // no program
    const Bytes first = program(7);
    const Bytes second = program(8);
    const auto crcOf = [](const Bytes& binary) {
        return static_cast<uint32_t>(binary[12]) | binary[13] << 8 | binary[14] << 16 |
               static_cast<uint32_t>(binary[15]) << 24;
    };
    TEST_ASSERT_EQUAL(200, web.send(first, token).status);
    TEST_ASSERT_EQUAL(200, web.send(second, token).status);
    // At once after the upload, before any other cycle has told the status.
    assertAnswer(run(runOf(crcOf(first))), 409, "program_changed");
    web.wait(100);
    TEST_ASSERT_TRUE(web.controller->state() == State::kStop);
    for (const char* body : {"{}", "{\"crc\":\"1\"}", "{\"crc\":1,\"x\":2}", "[1]", "x"}) {
        assertAnswer(run(body), 400, "bad_request");
    }
    Headers headers;
    headers.contentType = "text/plain";
    assertAnswer(web.call(Method::kPost, "/api/run", runOf(crcOf(second)), token,
                          Origin::kHotspot, headers),
                 415);
    web.wait(100);
    TEST_ASSERT_TRUE(web.controller->state() == State::kStop);
    assertAnswer(run(runOf(crcOf(second))), 202);
    web.wait(100);
    TEST_ASSERT_TRUE(web.controller->state() == State::kRun);
}

// The addresses watched were those of the former program.
static void test_a_new_program_closes_the_live_view()
{
    Web web;
    const std::string token = web.create();
    TEST_ASSERT_TRUE(openLive(web, "{\"token\":\"" + token + "\",\"watch\":\"QW0\"}"));
    TEST_ASSERT_EQUAL(422, web.send(Bytes(10, 1), token).status);  // refused: nothing changed
    TEST_ASSERT_TRUE(frame(web) != plc::LiveState::kClosed);
    TEST_ASSERT_EQUAL(200, web.send(program(7), token).status);
    TEST_ASSERT_TRUE(frame(web) == plc::LiveState::kClosed);
}

static std::string watch(const std::string& token, const char* list)
{
    return "{\"token\":\"" + token + "\",\"watch\":\"" + list + "\"}";
}

static void test_live_values()
{
    Web web;
    const std::string token = web.create();
    TEST_ASSERT_TRUE(frame(web) == plc::LiveState::kClosed);
    web.run(token);
    TEST_ASSERT_TRUE(openLive(web, watch(token, "QW0 Q0")));
    TEST_ASSERT_TRUE(frame(web) == plc::LiveState::kNothing);
    web.wait(200);
    std::string text;
    TEST_ASSERT_TRUE(frame(web, &text) == plc::LiveState::kFrame);
    TEST_ASSERT_TRUE_MESSAGE(text.find("\"values\":[7,0]") != std::string::npos, text.c_str());
}

static void test_only_a_session_opens_or_replaces_a_view()
{
    Web web;
    const std::string token = web.create();
    TEST_ASSERT_FALSE(openLive(web, watch(std::string(32, 'a'), "QW0")));
    TEST_ASSERT_TRUE(openLive(web, watch(token, "QW0")));
    // Nothing refused may close the view under way.
    for (const std::string& bad :
         {watch(std::string(32, 'a'), "QW0"), watch(token, "X1"), watch(token, ""),
          std::string("{}"), std::string("nonsense")}) {
        TEST_ASSERT_FALSE(openLive(web, bad));
    }
    TEST_ASSERT_FALSE(openLive(web, watch(token, "QW0"), Origin::kPlant));
    TEST_ASSERT_FALSE(openLive(web, watch(token, "QW0"), Origin::kHotspot, "attacker.example"));
    web.wait(200);
    TEST_ASSERT_TRUE(frame(web) == plc::LiveState::kFrame);
}

static void test_the_view_ends_with_its_session()
{
    Web web;
    const std::string token = web.create();
    TEST_ASSERT_TRUE(openLive(web, watch(token, "QW0")));
    web.clock.advanceMs(plc::kSessionIdleMs);
    TEST_ASSERT_TRUE(frame(web) == plc::LiveState::kClosed);
    const std::string next = Web::tokenOf(web.login());
    TEST_ASSERT_TRUE(openLive(web, watch(next, "QW0")));
    web.call(Method::kPost, "/api/logout", "", next);
    TEST_ASSERT_TRUE(frame(web) == plc::LiveState::kClosed);
}

// ---- reset by button

static void test_reset_by_button()
{
    Web web;
    configure(web);
    web.wait(plc::kConfirmDelayMs);
    const std::string token = Web::tokenOf(web.login("correct horse", Origin::kPlant));
    web.run(token);
    TEST_ASSERT_TRUE(web.api->resetByButton());
    TEST_ASSERT_TRUE(web.controller->state() == State::kStop);
    TEST_ASSERT_FALSE(web.api->settings().configured);
    // Before any update: nobody on the plant network may take the board.
    assertAnswer(web.get("/api/session", "", Origin::kPlant), 403);
    web.wait(100);
    assertAnswer(web.get("/api/board", token), 401);
    assertAnswer(web.get("/api/session", ""), 200, "\"password\":\"none\"");
    const std::string next = web.create();
    assertAnswer(web.get("/api/log", next), 200,
                 "\"event\":\"reset\",\"detail\":\"done\"");
}

static void test_failed_reset_keeps_what_the_flash_holds()
{
    Web web;
    const std::string token = web.create();
    assertAnswer(put(web, "{}", token), 200);
    web.storage.writesLeft = 0;
    TEST_ASSERT_FALSE(web.api->resetByButton());
    TEST_ASSERT_TRUE(web.api->settings().configured);
    TEST_ASSERT_TRUE(web.account.state() == plc::AccountState::kSet);
}

// ---- anything at all

static void test_random_requests_open_nothing()
{
    Web web;
    web.create();
    Rng rng(seed);
    const std::string base = "{\"password\":\"correct horse\"}";
    for (int round = 0; round < 3000; ++round) {
        const Route& route = kProtected[rng.below(sizeof(kProtected) / sizeof(Route))];
        std::string path = route.path;
        if (rng.below(4) == 0) {
            path[rng.below(static_cast<uint32_t>(path.size()))] =
                static_cast<char>(rng.byte());
        }
        std::string body = base.substr(0, rng.below(static_cast<uint32_t>(base.size())));
        for (uint32_t i = rng.below(8); i > 0; --i) body += static_cast<char>(rng.byte());
        std::string token(rng.below(40), 'a');
        for (char& c : token) c = static_cast<char>(33 + rng.below(90));
        const Answer answer = web.call(route.method, path, body, token);
        char message[48];
        std::snprintf(message, sizeof(message), "seed 0x%08lX round %d",
                      static_cast<unsigned long>(seed), round);
        TEST_ASSERT_TRUE_MESSAGE(answer.status == 401 || answer.status == 404 ||
                                     answer.status == 405 ||
                                     (answer.status < 500 && (path == "/api/password" ||
                                                              path == "/api/session")),
                                 message);
    }
}

int main()
{
    seed = testSeed(0x00A91205u);
    UNITY_BEGIN();
    RUN_TEST(test_nothing_before_the_first_update);
    RUN_TEST(test_only_the_networks_that_serve_the_web);
    RUN_TEST(test_host_and_origin);
    RUN_TEST(test_everything_else_needs_a_session);
    RUN_TEST(test_unknown_paths_and_methods);
    RUN_TEST(test_session_tells_the_state_of_the_account);
    RUN_TEST(test_first_password);
    RUN_TEST(test_no_first_password_on_a_configured_board);
    RUN_TEST(test_damaged_account);
    RUN_TEST(test_login);
    RUN_TEST(test_bodies_are_checked);
    RUN_TEST(test_logout_and_change_of_password);
    RUN_TEST(test_password_needs_a_stopped_program);
    RUN_TEST(test_status);
    RUN_TEST(test_refreshing_pages_do_not_keep_a_session);
    RUN_TEST(test_board_and_catalog);
    RUN_TEST(test_log);
    RUN_TEST(test_run_stop_and_acknowledge);
    RUN_TEST(test_program_upload);
    RUN_TEST(test_project);
    RUN_TEST(test_automatic_start_is_chosen_through_the_api);
    RUN_TEST(test_station_settings_need_a_stopped_program);
    RUN_TEST(test_network_settings_are_read_without_passwords);
    RUN_TEST(test_network_change_is_partial_and_saved);
    RUN_TEST(test_refused_network_settings_change_nothing);
    RUN_TEST(test_network_change_needs_a_stopped_program);
    RUN_TEST(test_a_change_of_the_plant_network_ends_the_sessions);
    RUN_TEST(test_login_through_the_plant_network_confirms);
    RUN_TEST(test_a_login_right_after_the_change_does_not_confirm);
    RUN_TEST(test_unconfirmed_settings_found_at_start_confirm_at_once);
    RUN_TEST(test_confirmation_is_saved_once_the_program_stops);
    RUN_TEST(test_a_login_over_wifi_does_not_confirm_ethernet);
    RUN_TEST(test_a_confirmation_that_cannot_be_saved_is_told_once);
    RUN_TEST(test_refused_logins_do_not_fill_the_log);
    RUN_TEST(test_an_unanswered_write_says_busy);
    RUN_TEST(test_any_body_is_wiped);
    RUN_TEST(test_live_values);
    RUN_TEST(test_only_a_session_opens_or_replaces_a_view);
    RUN_TEST(test_the_view_ends_with_its_session);
    RUN_TEST(test_reset_by_button);
    RUN_TEST(test_failed_reset_keeps_what_the_flash_holds);
    RUN_TEST(test_random_requests_open_nothing);
    RUN_TEST(test_a_new_program_closes_the_live_view);
    RUN_TEST(test_a_run_of_a_named_program);
    return UNITY_END();
}
