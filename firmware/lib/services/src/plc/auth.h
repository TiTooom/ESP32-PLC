// Login of the web: sessions, and the limit of wrong passwords.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include <plc/account.h>
#include <plc/crypto.h>

namespace plc {

inline constexpr size_t kMaxSessions = 4;
inline constexpr uint32_t kSessionIdleMs = 30u * 60u * 1000u;
inline constexpr uint32_t kSessionLifeMs = 12u * 60u * 60u * 1000u;
// Wrong passwords of one machine before each further one costs it a wait.
inline constexpr uint8_t kFreeAttempts = 5;
inline constexpr uint32_t kAttemptWaitMs = 30000;
inline constexpr size_t kMaxSources = 8;  // machines remembered on each network
inline constexpr uint32_t kForgetMs = 15u * 60u * 1000u;  // without a wrong password
// Wrong passwords a whole network may send at once, whatever the machines, then the time
// that gives one more.
inline constexpr uint32_t kNetworkAttempts = 20;
inline constexpr uint32_t kNetworkRefillMs = 6000;
inline constexpr size_t kTokenBytes = 16;
inline constexpr size_t kTokenLength = 2 * kTokenBytes;  // hexadecimal text

// The network a request comes from. Each has its own counts, so that one cannot lock the
// other out.
enum class Origin : uint8_t { kHotspot, kPlant };

// The machine a request comes from, as seen by the board: never taken from the request.
struct Peer {
    Origin origin;
    uint32_t address;  // IPv4
};

struct AuthReply {
    AuthResult result = AuthResult::kFailed;
    uint32_t waitMs = 0;                  // with kWait
    char token[kTokenLength + 1] = "";    // of the session opened, else empty
};

// Used by one task. Sessions live in memory: a restart ends them all, and so does any
// change of the password. nowMs is a free running counter of milliseconds, read when the
// request is handled: it never goes back from one call to the next.
class Auth {
public:
    // The account must be loaded; it and the crypto must outlive the object.
    Auth(Account& account, Crypto& crypto) : account_(account), crypto_(crypto) {}

    // Only without a password; opens a session. The caller decides from where this is
    // allowed. After kFailed the password may exist all the same: log in.
    AuthReply createPassword(std::string_view password, uint32_t nowMs);
    AuthReply login(std::string_view password, Peer peer, uint32_t nowMs);
    // True for a live session, which this keeps alive.
    bool check(std::string_view token, uint32_t nowMs);
    // True for a live session, without keeping it alive.
    bool peek(std::string_view token, uint32_t nowMs);
    // Ends every session.
    void closeAll();
    void logout(std::string_view token);
    // Ends every session, the caller's too.
    AuthReply changePassword(std::string_view token, std::string_view current,
                             std::string_view next, Peer peer, uint32_t nowMs);
    // To be called regularly, so that the counter cannot wrap past an old session or
    // wait.
    void expire(uint32_t nowMs);

private:
    struct Session {
        bool used = false;
        char token[kTokenLength] = {};
        uint32_t openedMs = 0;
        uint32_t seenMs = 0;
        uint32_t generation = 0;  // of the account when it was opened
    };
    struct Source {
        uint8_t wrong = 0;  // 0 for a free place, kFreeAttempts at most
        uint32_t address = 0;
        uint32_t latestMs = 0;
    };
    struct Network {
        Source sources[kMaxSources];
        uint32_t spent = 0;  // of kNetworkAttempts
        uint32_t refillMs = 0;
    };

    // Gives back what time has returned to a network and forgets its quiet machines.
    static void refresh(Network& network, uint32_t nowMs);
    // The wait and the counts around a check of the password.
    AuthReply verify(std::string_view password, Peer peer, uint32_t nowMs);
    AuthReply open(uint32_t nowMs);
    Session* find(std::string_view token);

    Account& account_;
    Crypto& crypto_;
    Session sessions_[kMaxSessions];
    Network networks_[2];
};

}  // namespace plc
