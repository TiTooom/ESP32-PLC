#include <plc/api.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <plc/config.h>
#include <plc/factory_reset.h>

namespace plc {
namespace {

enum class Body : uint8_t { kNone, kJson, kBinary, kOptionalJson };  // the last: or nothing
// kQuiet: needs a session but does not keep it alive.
enum class Login : uint8_t { kOpen, kQuiet, kNeeded };

constexpr std::string_view kBearer = "Bearer ";

const char* stateName(State state)
{
    static const char* const kNames[] = {"STARTING", "STOP", "RUN", "FAULT"};
    return kNames[static_cast<size_t>(state) % 4];
}

const char* accountName(AccountState state)
{
    switch (state) {
        case AccountState::kNone: return "none";
        case AccountState::kSet: return "set";
        case AccountState::kDamaged: break;
    }
    return "damaged";
}

const char* typeName(ValueType type)
{
    static const char* const kNames[] = {"BOOL", "INT", "DINT", "REAL", "TIME", "STRING"};
    return kNames[static_cast<size_t>(type) % 6];
}

const char* eventName(EventKind kind)
{
    static const char* const kNames[] = {
        "state",    "fault",        "program", "project",      "network",
        "password", "loginRefused", "reset",   "confirmation", "station"};
    return kNames[static_cast<size_t>(kind) % 10];
}

const char* reasonName(NetworkError error)
{
    static const char* const kNames[] = {"none",    "ssid", "password", "address", "mask",
                                         "gateway", "dns",  "delay",    "web"};
    return kNames[static_cast<size_t>(error) % 9];
}

const char* partName(NetworkPart part)
{
    static const char* const kNames[] = {"ethernet", "wifi", "hotspot", "general"};
    return kNames[static_cast<size_t>(part) % 4];
}

// Takes a number of at most limit, without a leading zero, off the text.
bool takeNumber(std::string_view& text, uint32_t limit, uint32_t& value)
{
    size_t digits = 0;
    value = 0;
    while (digits < text.size() && text[digits] >= '0' && text[digits] <= '9' && digits < 6) {
        value = value * 10 + static_cast<uint32_t>(text[digits] - '0');
        ++digits;
    }
    if (digits == 0 || value > limit || (digits > 1 && text[0] == '0')) return false;
    text.remove_prefix(digits);
    return true;
}

bool takeCharacter(std::string_view& text, char expected)
{
    if (text.empty() || text.front() != expected) return false;
    text.remove_prefix(1);
    return true;
}

bool takeAddress(std::string_view& text, uint32_t& address)
{
    address = 0;
    for (int i = 0; i < 4; ++i) {
        uint32_t part = 0;
        if ((i != 0 && !takeCharacter(text, '.')) || !takeNumber(text, 255, part)) return false;
        address = (address << 8) | part;
    }
    return true;
}

// An IPv4 address and an optional port: a name could be one that an attacker points at
// the board.
bool addressedByNumber(std::string_view host)
{
    uint32_t value = 0;
    if (!takeAddress(host, value)) return false;
    if (host.empty()) return true;
    return takeCharacter(host, ':') && takeNumber(host, 65535, value) && host.empty();
}

bool isType(std::string_view contentType, std::string_view type)
{
    return contentType.substr(0, type.size()) == type &&
           (contentType.size() == type.size() || contentType[type.size()] == ';' ||
            contentType[type.size()] == ' ');
}

void writeAddress(JsonWriter& json, const char* key, uint32_t address)
{
    char text[16] = "";
    if (address != 0) {
        std::snprintf(text, sizeof(text), "%u.%u.%u.%u",
                      static_cast<unsigned>(address >> 24),
                      static_cast<unsigned>((address >> 16) & 0xFF),
                      static_cast<unsigned>((address >> 8) & 0xFF),
                      static_cast<unsigned>(address & 0xFF));
    }
    json.text(key, text);
}

// Readers of one member of a PUT: false if its type or its form is wrong.
bool readFlag(const FlatJson::Member& member, bool& result)
{
    result = member.flag;
    return member.type == JsonType::kBool;
}

bool readDelay(const FlatJson::Member& member, uint16_t& result)
{
    // A number too large for the field is refused by the check of the settings.
    result = static_cast<uint16_t>(std::min<uint32_t>(member.number, UINT16_MAX));
    return member.type == JsonType::kNumber;
}

bool readAddress(const FlatJson::Member& member, uint32_t& result)
{
    if (member.type != JsonType::kString) return false;
    result = 0;
    std::string_view text = member.text;
    return text.empty() || (takeAddress(text, result) && text.empty());
}

// A text too long fills the field without an end, which the check refuses.
template <size_t N>
bool readText(const FlatJson::Member& member, char (&field)[N])
{
    if (member.type != JsonType::kString) return false;
    std::memset(field, 0, N);
    std::memcpy(field, member.text.data(), std::min(member.text.size(), N));
    return true;
}

// The keys of one interface that joins the plant network. False if the key is not one.
bool readIp(std::string_view key, const FlatJson::Member& member, IpSettings& ip, bool& valid)
{
    if (key == "dhcp") {
        valid = readFlag(member, ip.dhcp);
    } else if (key == "address") {
        valid = readAddress(member, ip.address);
    } else if (key == "mask") {
        valid = readAddress(member, ip.mask);
    } else if (key == "gateway") {
        valid = readAddress(member, ip.gateway);
    } else if (key == "dns") {
        valid = readAddress(member, ip.dns);
    } else {
        return false;
    }
    return true;
}

bool applyMember(const FlatJson::Member& member, NetworkSettings& settings)
{
    const std::string_view key = member.key;
    const auto after = [key](std::string_view prefix) {
        return key.substr(0, prefix.size()) == prefix ? key.substr(prefix.size())
                                                      : std::string_view();
    };
    bool valid = false;
    if (key == "web") {
        if (member.type != JsonType::kString) return false;
        if (member.text == "plant") {
            settings.web = WebAccess::kPlant;
        } else if (member.text == "hotspot") {
            settings.web = WebAccess::kHotspot;
        } else {
            return false;
        }
        return true;
    }
    if (key == "fallbackS") return readDelay(member, settings.fallbackS);
    if (key == "retryS") return readDelay(member, settings.retryS);
    if (key == "ethernet.enabled") return readFlag(member, settings.ethernet.enabled);
    if (key == "wifi.enabled") return readFlag(member, settings.wifi.enabled);
    if (key == "wifi.ssid") return readText(member, settings.wifi.ssid);
    if (key == "wifi.password") return readText(member, settings.wifi.password);
    if (key == "hotspot.ssid") return readText(member, settings.accessPoint.ssid);
    if (key == "hotspot.password") return readText(member, settings.accessPoint.password);
    if (readIp(after("ethernet."), member, settings.ethernet.ip, valid)) return valid;
    if (readIp(after("wifi."), member, settings.wifi.ip, valid)) return valid;
    return false;
}

bool sameIp(const IpSettings& a, const IpSettings& b)
{
    return a.dhcp == b.dhcp && a.address == b.address && a.mask == b.mask &&
           a.gateway == b.gateway && a.dns == b.dns;
}

// True if nothing changed in the way the plant network reaches the board.
bool samePlant(const NetworkSettings& a, const NetworkSettings& b)
{
    return a.configured == b.configured && a.web == b.web &&
           a.ethernet.enabled == b.ethernet.enabled && sameIp(a.ethernet.ip, b.ethernet.ip) &&
           a.wifi.enabled == b.wifi.enabled && std::strcmp(a.wifi.ssid, b.wifi.ssid) == 0 &&
           std::strcmp(a.wifi.password, b.wifi.password) == 0 && sameIp(a.wifi.ip, b.wifi.ip);
}

}  // namespace

struct Api::Context {
    const Request& request;
    char* reply;
    size_t capacity;
    uint32_t now = 0;
    std::string_view token;
    FlatJson body;
    Response response;

    Context(const Request& received, char* out, size_t size)
        : request(received), reply(out), capacity(size)
    {
    }

    JsonWriter writer() { return JsonWriter(reply, capacity); }
    void send(uint16_t status, const JsonWriter& json)
    {
        if (!json.ok()) {
            fail(500, "failed");
            return;
        }
        response = {status, false, json.size()};
    }
    void accept(uint16_t status = 200)
    {
        JsonWriter json = writer();
        json.beginObject();
        json.endObject();
        send(status, json);
    }
    void fail(uint16_t status, const char* code)
    {
        JsonWriter json = writer();
        json.beginObject();
        json.text("error", code);
        json.endObject();
        response = {status, false, json.ok() ? json.size() : 0};
    }
    // The only member of the body with this name, as a text.
    bool text(const char* key, std::string_view& result) const
    {
        const FlatJson::Member* member = body.find(key);
        if (member == nullptr || member->type != JsonType::kString) return false;
        result = member->text;
        return true;
    }
};

void Api::begin(const NetworkSettings& settings)
{
    settings_ = settings;
    parts_.links.configure(settings_);
}

LinkPlan Api::update(const LinkInputs& inputs)
{
    const uint32_t now = parts_.clock.nowMs();
    parts_.auth.expire(now);
    const ControllerStatus& status = parts_.controller.status();
    if (status.state != seenState_) {
        seenState_ = status.state;
        events_.add(now, EventKind::kState, static_cast<uint8_t>(status.state));
    }
    if (status.faultCount != seenFaults_) {
        seenFaults_ = status.faultCount;
        events_.add(now, EventKind::kFault, static_cast<uint8_t>(status.lastFault.code));
    }
    if (confirmDue_ && status.state != State::kRun &&
        (!confirmTried_ || now - confirmTriedMs_ >= kConfirmRetryMs)) {
        const bool first = !confirmTried_;
        confirmTried_ = true;
        confirmTriedMs_ = now;
        confirmDue_ =
            saveNetworkSettings(parts_.storage, settings_) != SettingsSave::kSaved;
        // A failure is noted once, however often the write is tried again.
        if (!confirmDue_ || first) {
            events_.add(now, EventKind::kConfirmation, confirmDue_ ? 0 : 1);
        }
    }
    plan_ = parts_.links.update(inputs, now);
    return plan_;
}

bool Api::admits(std::string_view host, std::string_view origin, Origin from) const
{
    if (!serves(from)) return false;
    if (!addressedByNumber(host)) return false;
    constexpr std::string_view kScheme = "http://";
    return origin.empty() || (origin.substr(0, kScheme.size()) == kScheme &&
                              origin.substr(kScheme.size()) == host);
}

Response Api::handle(const Request& request, char* reply, size_t capacity)
{
    if (reply == nullptr) return {};
    Context context(request, reply, capacity);
    context.now = parts_.clock.nowMs();
    if (admits(request.host, request.origin, request.peer.origin)) {
        route(context);
    } else {
        context.fail(403, "forbidden");
    }
    // A body may hold passwords, whatever it says it is.
    if (request.body != nullptr) wipe(request.body, request.size);
    return context.response;
}

// Whatever is not listed here as open needs a session.
void Api::route(Context& context)
{
    struct Route {
        std::string_view path;
        Method method;
        Login login;
        Body body;
        void (Api::*answer)(Context&);
    };
    static const Route kRoutes[] = {
        {"/api/session", Method::kGet, Login::kOpen, Body::kNone, &Api::session},
        {"/api/password", Method::kPost, Login::kOpen, Body::kJson, &Api::createPassword},
        {"/api/login", Method::kPost, Login::kOpen, Body::kJson, &Api::login},
        {"/api/logout", Method::kPost, Login::kNeeded, Body::kNone, &Api::logout},
        {"/api/password", Method::kPut, Login::kNeeded, Body::kJson, &Api::changePassword},
        {"/api/status", Method::kGet, Login::kQuiet, Body::kNone, &Api::status},
        {"/api/board", Method::kGet, Login::kNeeded, Body::kNone, &Api::board},
        {"/api/catalog", Method::kGet, Login::kNeeded, Body::kNone, &Api::catalog},
        {"/api/log", Method::kGet, Login::kNeeded, Body::kNone, &Api::log},
        {"/api/run", Method::kPost, Login::kNeeded, Body::kOptionalJson, &Api::run},
        {"/api/stop", Method::kPost, Login::kNeeded, Body::kNone, &Api::stop},
        {"/api/acknowledge", Method::kPost, Login::kNeeded, Body::kNone, &Api::acknowledge},
        {"/api/program", Method::kPut, Login::kNeeded, Body::kBinary, &Api::putProgram},
        {"/api/project", Method::kGet, Login::kNeeded, Body::kNone, &Api::getProject},
        {"/api/project", Method::kPut, Login::kNeeded, Body::kBinary, &Api::putProject},
        {"/api/network", Method::kGet, Login::kNeeded, Body::kNone, &Api::getNetwork},
        {"/api/network", Method::kPut, Login::kNeeded, Body::kJson, &Api::putNetwork},
        {"/api/station", Method::kGet, Login::kNeeded, Body::kNone, &Api::getStation},
        {"/api/station", Method::kPut, Login::kNeeded, Body::kJson, &Api::putStation},
    };

    const Request& request = context.request;
    const Route* found = nullptr;
    bool known = false;
    for (const Route& entry : kRoutes) {
        if (entry.path != request.path) continue;
        known = true;
        if (entry.method == request.method) found = &entry;
    }
    if (found == nullptr) {
        context.fail(known ? 405 : 404, known ? "method" : "not_found");
        return;
    }

    if (request.authorization.substr(0, kBearer.size()) == kBearer) {
        context.token = request.authorization.substr(kBearer.size());
    }
    if (found->login != Login::kOpen) {
        const bool admitted = found->login == Login::kQuiet
                                  ? parts_.auth.peek(context.token, context.now)
                                  : parts_.auth.check(context.token, context.now);
        if (!admitted) {
            context.fail(401, "not_logged_in");
            return;
        }
    }

    const bool given = found->body != Body::kNone &&
                       (found->body != Body::kOptionalJson || request.size != 0);
    if (given) {
        const bool json = found->body != Body::kBinary;
        if (!isType(request.contentType,
                    json ? "application/json" : "application/octet-stream")) {
            context.fail(415, "content_type");
            return;
        }
        if (request.size > (json ? kMaxJsonBody : kMaxBinaryBody)) {
            context.fail(413, "too_large");
            return;
        }
        if (request.body == nullptr && request.size != 0) {
            context.fail(400, "bad_request");
            return;
        }
        if (json && !context.body.parse(reinterpret_cast<char*>(request.body), request.size)) {
            context.fail(400, "bad_request");
            return;
        }
    }
    (this->*found->answer)(context);
}

void Api::session(Context& context)
{
    JsonWriter json = context.writer();
    json.beginObject();
    json.number("api", kApiVersion);
    json.text("password", accountName(parts_.account.state()));
    json.boolean("loggedIn", parts_.auth.peek(context.token, context.now));
    json.endObject();
    context.send(200, json);
}

void Api::createPassword(Context& context)
{
    std::string_view password;
    if (context.body.count() != 1 || !context.text("password", password)) {
        context.fail(400, "bad_request");
    } else if (parts_.account.state() == AccountState::kSet) {
        context.fail(409, "password_exists");
    } else if (parts_.account.state() == AccountState::kDamaged) {
        context.fail(409, "damaged");
    } else if (settings_.configured) {
        // A configured board without a password has lost it: only the button clears it.
        context.fail(403, "forbidden");
    } else {
        const AuthReply reply = parts_.auth.createPassword(password, context.now);
        if (reply.result == AuthResult::kDone) {
            events_.add(context.now, EventKind::kPassword);
        }
        passwordResult(context, reply);
        if (reply.result == AuthResult::kDone) context.response.status = 201;
    }
}

void Api::login(Context& context)
{
    std::string_view password;
    if (context.body.count() != 1 || !context.text("password", password)) {
        context.fail(400, "bad_request");
        return;
    }
    const Peer peer = context.request.peer;
    const AuthReply reply = parts_.auth.login(password, peer, context.now);
    if (reply.result == AuthResult::kDone) {
        confirmBy(peer.origin);
    } else if (reply.result == AuthResult::kWrongPassword) {
        const size_t network = peer.origin == Origin::kHotspot ? 0 : 1;
        // Guesses must not push the other events out of the log.
        if (!refusedNoted_[network] || context.now - refusedMs_[network] >= kRefusedLogMs) {
            refusedNoted_[network] = true;
            refusedMs_[network] = context.now;
            events_.add(context.now, EventKind::kLoginRefused,
                        static_cast<uint8_t>(peer.origin));
        }
        context.fail(401, "wrong_password");
        return;
    } else if (reply.result == AuthResult::kRefused) {
        context.fail(409, parts_.account.state() == AccountState::kNone ? "no_password"
                                                                        : "damaged");
        return;
    }
    passwordResult(context, reply);
}

// A login through the plant network shows that the settings of the link in use lead to
// the board. It says nothing of the other link.
void Api::confirmBy(Origin from)
{
    if (from != Origin::kPlant || !settings_.configured) return;
    bool* confirmed = nullptr;
    if (plan_.plant == PlantLink::kEthernet) confirmed = &settings_.ethernetConfirmed;
    if (plan_.plant == PlantLink::kWifi) confirmed = &settings_.wifiConfirmed;
    if (confirmed == nullptr || *confirmed) return;
    // Right after a change, the request may still have come with the former settings.
    if (changed_ && parts_.clock.nowMs() - changedMs_ < kConfirmDelayMs) return;
    changed_ = false;
    *confirmed = true;
    parts_.links.confirm(plan_.plant);
    confirmDue_ = true;  // saved by update, out of run
    confirmTried_ = false;
}

// The answer to what opens a session or changes the password.
void Api::passwordResult(Context& context, const AuthReply& reply)
{
    switch (reply.result) {
        case AuthResult::kDone: {
            JsonWriter json = context.writer();
            json.beginObject();
            if (reply.token[0] != '\0') json.text("token", reply.token);
            json.endObject();
            context.send(200, json);
            return;
        }
        case AuthResult::kWrongPassword: context.fail(403, "wrong_password"); return;
        case AuthResult::kBadPassword: context.fail(422, "bad_password"); return;
        case AuthResult::kRefused: context.fail(409, "damaged"); return;
        case AuthResult::kWait: {
            JsonWriter json = context.writer();
            json.beginObject();
            json.text("error", "wait");
            json.number("waitS", (reply.waitMs + 999) / 1000);
            json.endObject();
            context.send(429, json);
            return;
        }
        case AuthResult::kNotLoggedIn: context.fail(401, "not_logged_in"); return;
        case AuthResult::kWriteFailed: writeFailure(context); return;
        case AuthResult::kFailed: break;
    }
    context.fail(500, "failed");
}

void Api::writeFailure(Context& context)
{
    if (parts_.storage.refusedByRun()) {
        context.fail(409, "running");
    } else if (parts_.storage.unanswered()) {
        context.fail(503, "busy");
    } else {
        context.fail(500, "write_failed");
    }
}

void Api::logout(Context& context)
{
    parts_.auth.logout(context.token);
    context.accept();
}

void Api::changePassword(Context& context)
{
    std::string_view current;
    std::string_view next;
    if (context.body.count() != 2 || !context.text("current", current) ||
        !context.text("next", next)) {
        context.fail(400, "bad_request");
        return;
    }
    const AuthReply reply = parts_.auth.changePassword(context.token, current, next,
                                                       context.request.peer, context.now);
    if (reply.result == AuthResult::kDone) events_.add(context.now, EventKind::kPassword);
    passwordResult(context, reply);
}

void Api::status(Context& context)
{
    const ControllerStatus& status = parts_.controller.status();
    JsonWriter json = context.writer();
    json.beginObject();
    json.text("state", stateName(status.state));
    const auto fault = [&json](const char* key, const Fault& value) {
        json.beginObject(key);
        json.text("code", toString(value.code));
        json.number("instruction", value.instruction);
        json.endObject();
    };
    fault("fault", status.fault);
    fault("lastFault", status.lastFault);
    json.number("faultCount", status.faultCount);
    json.beginObject("program");
    json.boolean("present", status.hasProgram);
    json.number("crc", status.programCrc);
    json.endObject();
    json.beginObject("scan");
    json.number("lastUs", status.stats.lastUs);
    json.number("minUs", status.stats.minUs);
    json.number("maxUs", status.stats.maxUs);
    json.number("scans", status.stats.scans);
    json.number("overruns", status.stats.overruns);
    json.number("maxIntervalUs", status.stats.maxIntervalUs);
    json.number("lateScans", status.stats.lateScans);
    json.endObject();
    json.beginObject("io");
    json.number("readFailures", status.io.readFailures);
    json.number("writeFailures", status.io.writeFailures);
    json.endObject();
    const auto bits = [&json](const char* key, const uint8_t* values, size_t count) {
        char text[kMaxBits];
        const size_t shown = std::min(count, kMaxBits);
        for (size_t i = 0; i < shown; ++i) text[i] = values[i] != 0 ? '1' : '0';
        json.text(key, std::string_view(text, shown));
    };
    bits("inputs", status.inputs, parts_.board.inputCount);
    bits("outputs", status.outputs, parts_.board.outputCount);
    json.beginObject("network");
    static const char* const kPlants[] = {"none", "ethernet", "wifi"};
    json.text("plant", kPlants[static_cast<size_t>(plan_.plant) % 3]);
    json.boolean("hotspot", plan_.hotspot);
    json.boolean("configured", settings_.configured);
    const bool confirmed =
        plan_.plant == PlantLink::kEthernet ? settings_.ethernetConfirmed
        : plan_.plant == PlantLink::kWifi
            ? settings_.wifiConfirmed
            : settings_.ethernetConfirmed || settings_.wifiConfirmed;
    json.boolean("confirmed", confirmed);
    json.boolean("factoryHotspotPassword",
                 std::strcmp(settings_.accessPoint.password,
                             AccessPointSettings{}.password) == 0);
    json.endObject();
    json.endObject();
    context.send(200, json);
}

void Api::board(Context& context)
{
    const BoardProfile& board = parts_.board;
    JsonWriter json = context.writer();
    json.beginObject();
    json.text("id", board.id);
    json.text("name", board.name);
    json.text("unit", parts_.unit);
    json.boolean("verified", board.verifiedOnBoard);
    json.number("periodMs", parts_.periodMs);
    json.beginArray("inputs");
    for (size_t i = 0; i < board.inputCount; ++i) json.text(nullptr, board.inputs[i].name);
    json.endArray();
    json.beginArray("outputs");
    for (size_t i = 0; i < board.outputCount; ++i) json.text(nullptr, board.outputs[i].name);
    json.endArray();
    json.boolean("ethernet", board.ethernet != nullptr);
    json.boolean("wifi", board.wifi);
    json.endObject();
    context.send(200, json);
}

void Api::catalog(Context& context)
{
    JsonWriter json = context.writer();
    const auto write = [&json](const BlockType& type, const char* instance) {
        json.beginObject();
        if (instance != nullptr) json.text("name", instance);
        json.number("key", type.typeKey);
        json.number("version", type.version);
        json.text("type", type.name);
        json.beginArray("pins");
        for (size_t i = 0; i < type.pinCount; ++i) {
            json.beginObject();
            json.text("name", type.pins[i].name);
            json.text("type", typeName(type.pins[i].type));
            json.text("direction",
                      type.pins[i].direction == PinDirection::kInput ? "in" : "out");
            json.endObject();
        }
        json.endArray();
        json.endObject();
    };
    json.beginObject();
    json.beginArray("blocks");
    for (size_t i = 0; i < parts_.blocks.count(); ++i) write(*parts_.blocks.at(i), nullptr);
    json.endArray();
    json.beginArray("components");
    const ComponentHost* components = parts_.components;
    for (size_t i = 0; components != nullptr && i < components->count(); ++i) {
        write(*components->instanceType(i), components->instanceName(i));
    }
    json.endArray();
    json.endObject();
    context.send(200, json);
}

void Api::log(Context& context)
{
    JsonWriter json = context.writer();
    json.beginObject();
    json.number("uptimeMs", context.now);
    json.beginArray("events");
    for (size_t i = 0; i < events_.count(); ++i) {
        const Event& event = events_.at(i);
        const char* detail = "";
        if (event.kind == EventKind::kState) {
            detail = stateName(static_cast<State>(event.detail));
        } else if (event.kind == EventKind::kFault) {
            detail = toString(static_cast<FaultCode>(event.detail));
        } else if (event.kind == EventKind::kLoginRefused) {
            detail = event.detail == static_cast<uint8_t>(Origin::kHotspot) ? "hotspot"
                                                                            : "plant";
        } else if (event.kind == EventKind::kReset) {
            detail = event.detail != 0 ? "done" : "failed";
        } else if (event.kind == EventKind::kConfirmation) {
            detail = event.detail != 0 ? "saved" : "failed";
        } else if (event.kind == EventKind::kStation) {
            detail = event.detail != 0 ? "autoStart" : "manualStart";
        }
        json.beginObject();
        json.number("ms", event.ms);
        json.text("event", eventName(event.kind));
        json.text("detail", detail);
        json.endObject();
    }
    json.endArray();
    json.endObject();
    context.send(200, json);
}

void Api::run(Context& context)
{
    if (context.request.size == 0) {
        parts_.controller.requestRun();
        context.accept(202);
        return;
    }
    const FlatJson::Member* crc = context.body.find("crc");
    if (context.body.count() != 1 || crc == nullptr || crc->type != JsonType::kNumber) {
        context.fail(400, "bad_request");
        return;
    }
    NamedRun job(parts_.controller, crc->number);
    if (!parts_.mailbox.call(job)) {
        context.fail(503, "busy");
    } else if (!job.asked()) {
        context.fail(409, "program_changed");
    } else {
        context.accept(202);
    }
}

void Api::stop(Context& context)
{
    parts_.controller.requestStop();
    context.accept(202);
}

void Api::acknowledge(Context& context)
{
    parts_.controller.requestAcknowledge();
    context.accept(202);
}

void Api::putProgram(Context& context)
{
    ProgramUpload& upload = parts_.upload;
    upload.set(context.request.body, context.request.size);
    if (!parts_.mailbox.call(upload)) {
        context.fail(503, "busy");
        return;
    }
    switch (upload.result()) {
        case UploadResult::kDone:
            events_.add(context.now, EventKind::kProgram);
            // The addresses watched were those of the former program.
            closeLive();
            context.accept();
            return;
        case UploadResult::kNotStopped: context.fail(409, "running"); return;
        case UploadResult::kRefused: {
            JsonWriter json = context.writer();
            json.beginObject();
            json.text("error", "refused");
            json.text("reason", toString(upload.refusal().error));
            json.number("position", upload.refusal().position);
            json.endObject();
            context.send(422, json);
            return;
        }
        case UploadResult::kWriteFailed: context.fail(500, "write_failed"); return;
        case UploadResult::kNoAnswer: break;
    }
    context.fail(503, "busy");
}

void Api::getProject(Context& context)
{
    const size_t size = parts_.storage.read(
        StorageFile::kProject, reinterpret_cast<uint8_t*>(context.reply), context.capacity);
    if (size == 0) {
        context.fail(404, "not_found");
        return;
    }
    context.response = {200, true, size};
}

void Api::putProject(Context& context)
{
    if (context.request.size == 0) {
        context.fail(400, "bad_request");
    } else if (!parts_.storage.write(StorageFile::kProject, context.request.body,
                                     context.request.size)) {
        writeFailure(context);
    } else {
        events_.add(context.now, EventKind::kProject);
        context.accept();
    }
}

void Api::getNetwork(Context& context)
{
    const NetworkSettings& settings = settings_;
    JsonWriter json = context.writer();
    json.beginObject();
    json.boolean("configured", settings.configured);
    json.text("web", settings.web == WebAccess::kHotspot ? "hotspot" : "plant");
    json.number("fallbackS", settings.fallbackS);
    json.number("retryS", settings.retryS);
    json.boolean("ethernet.confirmed", settings.ethernetConfirmed);
    json.boolean("ethernet.enabled", settings.ethernet.enabled);
    json.boolean("ethernet.dhcp", settings.ethernet.ip.dhcp);
    writeAddress(json, "ethernet.address", settings.ethernet.ip.address);
    writeAddress(json, "ethernet.mask", settings.ethernet.ip.mask);
    writeAddress(json, "ethernet.gateway", settings.ethernet.ip.gateway);
    writeAddress(json, "ethernet.dns", settings.ethernet.ip.dns);
    json.boolean("wifi.confirmed", settings.wifiConfirmed);
    json.boolean("wifi.enabled", settings.wifi.enabled);
    json.text("wifi.ssid", settings.wifi.ssid);
    json.boolean("wifi.passwordSet", settings.wifi.password[0] != '\0');
    json.boolean("wifi.dhcp", settings.wifi.ip.dhcp);
    writeAddress(json, "wifi.address", settings.wifi.ip.address);
    writeAddress(json, "wifi.mask", settings.wifi.ip.mask);
    writeAddress(json, "wifi.gateway", settings.wifi.ip.gateway);
    writeAddress(json, "wifi.dns", settings.wifi.ip.dns);
    json.text("hotspot.ssid", settings.accessPoint.ssid);
    json.endObject();
    context.send(200, json);
}

void Api::putNetwork(Context& context)
{
    NetworkSettings next = settings_;
    for (size_t i = 0; i < context.body.count(); ++i) {
        if (!applyMember(context.body.member(i), next)) {
            wipe(&next, sizeof(next));
            context.fail(400, "bad_request");
            return;
        }
    }
    next.configured = true;
    const NetworkCheck check = checkNetworkSettings(next);
    const bool plantChanged = !samePlant(settings_, next);
    if (plantChanged) {
        next.ethernetConfirmed = false;
        next.wifiConfirmed = false;
    }

    if (!check.ok()) {
        JsonWriter json = context.writer();
        json.beginObject();
        json.text("error", "refused");
        json.text("reason", reasonName(check.error));
        json.text("part", partName(check.part));
        json.endObject();
        context.send(422, json);
    } else if (saveNetworkSettings(parts_.storage, next) != SettingsSave::kSaved) {
        writeFailure(context);
    } else {
        settings_ = next;
        parts_.links.configure(settings_);
        events_.add(context.now, EventKind::kNetwork);
        confirmDue_ = false;
        if (plantChanged) {
            // The next login through the plant network confirms the new settings.
            changed_ = true;
            changedMs_ = parts_.clock.nowMs();
            parts_.auth.closeAll();
        }
        context.accept();
    }
    wipe(&next, sizeof(next));
}

void Api::getStation(Context& context)
{
    StationSettings settings;
    loadStationSettings(parts_.storage, settings);
    JsonWriter json = context.writer();
    json.beginObject();
    json.boolean("autoStart", settings.autoStart);
    json.endObject();
    context.send(200, json);
}

void Api::putStation(Context& context)
{
    const FlatJson::Member* autoStart = context.body.find("autoStart");
    if (context.body.count() != 1 || autoStart == nullptr ||
        autoStart->type != JsonType::kBool) {
        context.fail(400, "bad_request");
        return;
    }
    StationSettings settings;
    settings.autoStart = autoStart->flag;
    if (saveStationSettings(parts_.storage, settings) != SettingsSave::kSaved) {
        writeFailure(context);
        return;
    }
    events_.add(context.now, EventKind::kStation, settings.autoStart ? 1 : 0);
    context.accept();
}

bool Api::openLive(const Request& request)
{
    char* text = reinterpret_cast<char*>(request.body);
    FlatJson message;
    bool opened = false;
    if (admits(request.host, request.origin, request.peer.origin) &&
        request.size <= kMaxJsonBody && message.parse(text, request.size) &&
        message.count() == 2) {
        const FlatJson::Member* token = message.find("token");
        const FlatJson::Member* watch = message.find("watch");
        WatchItem items[kMaxWatched];
        if (token != nullptr && token->type == JsonType::kString && watch != nullptr &&
            watch->type == JsonType::kString &&
            parts_.auth.check(token->text, parts_.clock.nowMs())) {
            const size_t count = parseWatch(watch->text, items);
            if (parts_.live.watch(items, count) != 0) {
                wipe(liveToken_, sizeof(liveToken_));
                std::memcpy(liveToken_, token->text.data(), kTokenLength);
                liveFrom_ = request.peer.origin;
                liveOpen_ = true;
                opened = true;
            }
        }
    }
    if (request.body != nullptr) wipe(request.body, request.size);
    return opened;
}

LiveState Api::liveFrame(char* out, size_t capacity, size_t& size)
{
    size = 0;
    if (!liveOpen_) return LiveState::kClosed;
    const bool served = liveFrom_ == Origin::kHotspot ? plan_.webOnHotspot : plan_.webOnPlant;
    if (!served || !parts_.auth.peek(std::string_view(liveToken_, kTokenLength),
                                     parts_.clock.nowMs())) {
        closeLive();
        return LiveState::kClosed;
    }
    const LiveFrame* frame = parts_.live.next();
    if (frame == nullptr) return LiveState::kNothing;
    JsonWriter json(out, capacity);
    json.beginObject();
    json.number("view", frame->view);
    json.number("ms", frame->ms);
    json.beginArray("values");
    for (size_t i = 0; i < frame->count; ++i) json.signedNumber(nullptr, frame->values[i]);
    json.endArray();
    json.endObject();
    if (!json.ok()) return LiveState::kNothing;
    size = json.size();
    return LiveState::kFrame;
}

void Api::closeLive()
{
    if (liveOpen_) parts_.live.stop();
    liveOpen_ = false;
    wipe(liveToken_, sizeof(liveToken_));
}

bool Api::resetByButton()
{
    const bool done = resetFromRun(parts_.controller, parts_.storage, parts_.account,
                                   parts_.clock, parts_.pause, parts_.periodMs);
    // What the flash holds now, whether the reset went to its end or not.
    loadNetworkSettings(parts_.storage, settings_);
    parts_.links.configure(settings_);
    parts_.auth.closeAll();
    closeLive();
    confirmDue_ = false;
    changed_ = false;
    // No request from the plant network before the interfaces have followed.
    if (!settings_.configured) plan_.webOnPlant = false;
    events_.add(parts_.clock.nowMs(), EventKind::kReset, done ? 1 : 0);
    return done;
}

}  // namespace plc
