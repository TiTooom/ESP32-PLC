// The routes of the web API (docs/api.md): a request in, an answer out, without any
// socket.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include <plc/account.h>
#include <plc/auth.h>
#include <plc/block.h>
#include <plc/board.h>
#include <plc/component_host.h>
#include <plc/controller.h>
#include <plc/event_log.h>
#include <plc/json.h>
#include <plc/link_policy.h>
#include <plc/live_values.h>
#include <plc/network_settings.h>
#include <plc/program_upload.h>
#include <plc/relay_storage.h>
#include <plc/scan_mailbox.h>
#include <plc/station_settings.h>
#include <plc/system.h>
#include <plc/web.h>

namespace plc {

inline constexpr uint32_t kApiVersion = 1;
inline constexpr size_t kMaxJsonBody = 1024;
inline constexpr size_t kMaxBinaryBody = 32768;
// Of an answer. A catalog that does not fit, far larger than that of the standard
// blocks, is answered with an error.
inline constexpr size_t kReplyCapacity = 32768;
inline constexpr uint32_t kConfirmDelayMs = 5000;  // before a login confirms new settings
inline constexpr uint32_t kConfirmRetryMs = 5000;  // between two writes of a confirmation
inline constexpr uint32_t kRefusedLogMs = 60000;   // between two refused logins noted

// A request as the server received it. An absent header is an empty text. The peer comes
// from the connection, never from the request.
struct Request {
    Method method = Method::kOther;
    std::string_view path;
    std::string_view host;
    std::string_view origin;
    std::string_view contentType;
    std::string_view authorization;
    uint8_t* body = nullptr;  // wiped once handled; a JSON body is changed first
    size_t size = 0;
    Peer peer = {Origin::kPlant, 0};
};

using Response = HttpReply;

// What the routes work on. Everything must outlive the API.
struct ApiParts {
    Controller& controller;  // the API is the one task that reads its status
    Auth& auth;
    Account& account;
    RelayStorage& storage;
    ScanMailbox& mailbox;
    ProgramUpload& upload;
    LinkPolicy& links;
    LiveValues& live;
    Clock& clock;
    Pause& pause;
    const BoardProfile& board;
    const BlockRegistry& blocks;
    const ComponentHost* components;  // null without any
    uint32_t periodMs;
    // Tells this board from every other one, such as its hardware address. Must outlive
    // the API.
    const char* unit = "";
};

// Everything that serves the web runs in one task, which owns the account, the sessions,
// the network settings and the links. A call may wait for the scan task and for the
// hashing of a password.
class Api {
public:
    explicit Api(const ApiParts& parts) : parts_(parts) {}

    // Once, before any other call, with the account loaded.
    void begin(const NetworkSettings& settings);
    // To be called several times per second: ends old sessions, notes events, saves a
    // confirmation and says what the interfaces must do. Until the first call, every
    // request is refused.
    LinkPlan update(const LinkInputs& inputs);

    // The answer is written into reply, of kReplyCapacity bytes.
    Response handle(const Request& request, char* reply, size_t capacity);

    // True if the web is served on this network, as of the latest update.
    bool serves(Origin from) const
    {
        return from == Origin::kHotspot ? plan_.webOnHotspot : plan_.webOnPlant;
    }
    // True if the web answers this network and these headers: to be asked before a live
    // channel is opened.
    bool admits(std::string_view host, std::string_view origin, Origin from) const;
    // The first message of a live channel; it is changed, then wiped. False if refused:
    // a view under way then goes on.
    bool openLive(const Request& request);
    // The next frame to send, when the channel can take one.
    LiveState liveFrame(char* out, size_t capacity, size_t& size);
    void closeLive();

    // The button was held (HoldDetector): factory network settings, no password. True if
    // both were done. The interfaces must then follow the next update.
    bool resetByButton();

    const NetworkSettings& settings() const { return settings_; }

private:
    struct Context;  // of the request being answered

    void route(Context& context);
    void session(Context& context);
    void createPassword(Context& context);
    void login(Context& context);
    void logout(Context& context);
    void changePassword(Context& context);
    void status(Context& context);
    void board(Context& context);
    void catalog(Context& context);
    void log(Context& context);
    void run(Context& context);
    void stop(Context& context);
    void acknowledge(Context& context);
    void putProgram(Context& context);
    void getProject(Context& context);
    void putProject(Context& context);
    void getNetwork(Context& context);
    void putNetwork(Context& context);
    void getStation(Context& context);
    void putStation(Context& context);

    void passwordResult(Context& context, const AuthReply& reply);
    void writeFailure(Context& context);
    void confirmBy(Origin from);

    const ApiParts parts_;
    NetworkSettings settings_;
    LinkPlan plan_;
    EventLog events_;
    State seenState_ = State::kStarting;
    uint32_t seenFaults_ = 0;
    bool changed_ = false;  // the settings changed since the start, at changedMs_
    uint32_t changedMs_ = 0;
    bool confirmDue_ = false;  // a confirmation waits to be saved
    bool confirmTried_ = false;
    uint32_t confirmTriedMs_ = 0;
    // Refused logins already noted, for each network.
    bool refusedNoted_[2] = {};
    uint32_t refusedMs_[2] = {};
    bool liveOpen_ = false;
    Origin liveFrom_ = Origin::kPlant;
    char liveToken_[kTokenLength] = {};
};

}  // namespace plc
