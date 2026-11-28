#include <plc/auth.h>

#include <algorithm>
#include <cstring>

namespace plc {
namespace {

AuthReply reply(AuthResult result)
{
    AuthReply answer;
    answer.result = result;
    return answer;
}

}  // namespace

AuthReply Auth::createPassword(std::string_view password, uint32_t nowMs)
{
    const AuthResult created = account_.create(password);
    return created == AuthResult::kDone ? open(nowMs) : reply(created);
}

AuthReply Auth::login(std::string_view password, Peer peer, uint32_t nowMs)
{
    const AuthReply checked = verify(password, peer, nowMs);
    return checked.result == AuthResult::kDone ? open(nowMs) : checked;
}

bool Auth::check(std::string_view token, uint32_t nowMs)
{
    expire(nowMs);
    Session* session = find(token);
    if (session == nullptr) return false;
    session->seenMs = nowMs;
    return true;
}

bool Auth::peek(std::string_view token, uint32_t nowMs)
{
    expire(nowMs);
    return find(token) != nullptr;
}

void Auth::closeAll()
{
    for (Session& session : sessions_) session = Session{};
}

void Auth::logout(std::string_view token)
{
    Session* session = find(token);
    if (session != nullptr) *session = Session{};
}

AuthReply Auth::changePassword(std::string_view token, std::string_view current,
                               std::string_view next, Peer peer, uint32_t nowMs)
{
    if (!check(token, nowMs)) return reply(AuthResult::kNotLoggedIn);
    if (!acceptablePassword(next)) return reply(AuthResult::kBadPassword);
    const AuthReply checked = verify(current, peer, nowMs);
    if (checked.result != AuthResult::kDone) return checked;
    const AuthResult replaced = account_.replace(next);
    expire(nowMs);  // the new generation voids the sessions
    return reply(replaced);
}

void Auth::expire(uint32_t nowMs)
{
    for (Network& network : networks_) refresh(network, nowMs);
    for (Session& session : sessions_) {
        if (session.used && (account_.state() != AccountState::kSet ||
                             session.generation != account_.generation() ||
                             nowMs - session.seenMs >= kSessionIdleMs ||
                             nowMs - session.openedMs >= kSessionLifeMs)) {
            session = Session{};
        }
    }
}

void Auth::refresh(Network& network, uint32_t nowMs)
{
    if (network.spent != 0) {
        const uint32_t returned = (nowMs - network.refillMs) / kNetworkRefillMs;
        network.spent -= std::min(returned, network.spent);
        network.refillMs += returned * kNetworkRefillMs;
    }
    for (Source& source : network.sources) {
        if (source.wrong != 0 && nowMs - source.latestMs >= kForgetMs) source = Source{};
    }
}

AuthReply Auth::verify(std::string_view password, Peer peer, uint32_t nowMs)
{
    if (account_.state() != AccountState::kSet) return reply(AuthResult::kRefused);
    Network& network = networks_[peer.origin == Origin::kHotspot ? 0 : 1];
    refresh(network, nowMs);
    Source* known = nullptr;
    for (Source& source : network.sources) {
        if (source.wrong != 0 && source.address == peer.address) known = &source;
    }

    uint32_t wait = 0;
    if (known != nullptr && known->wrong >= kFreeAttempts &&
        nowMs - known->latestMs < kAttemptWaitMs) {
        wait = kAttemptWaitMs - (nowMs - known->latestMs);
    }
    if (network.spent >= kNetworkAttempts) {
        wait = std::max(wait, kNetworkRefillMs - (nowMs - network.refillMs));
    }
    if (wait != 0) {
        AuthReply answer = reply(AuthResult::kWait);
        answer.waitMs = wait;
        return answer;
    }

    const AuthResult result = account_.verify(password);
    if (result == AuthResult::kWrongPassword) {
        if (known == nullptr) {
            // A free place, else that of the machine silent for the longest.
            known = &network.sources[0];
            for (Source& source : network.sources) {
                if (source.wrong == 0) {
                    known = &source;
                    break;
                }
                if (nowMs - source.latestMs > nowMs - known->latestMs) known = &source;
            }
            *known = Source{};
            known->address = peer.address;
        }
        if (known->wrong < kFreeAttempts) ++known->wrong;
        known->latestMs = nowMs;
        if (network.spent == 0) network.refillMs = nowMs;
        ++network.spent;
    } else if (result == AuthResult::kDone && known != nullptr) {
        // The owner mistyped: that takes nothing from the network.
        network.spent -= std::min<uint32_t>(known->wrong, network.spent);
        *known = Source{};
    }
    return reply(result);
}

AuthReply Auth::open(uint32_t nowMs)
{
    expire(nowMs);
    uint8_t secret[kTokenBytes] = {};
    if (!crypto_.random(secret, sizeof(secret))) return reply(AuthResult::kFailed);

    // A free place, else that of the session left unused the longest.
    Session* place = &sessions_[0];
    for (Session& session : sessions_) {
        if (!session.used) {
            place = &session;
            break;
        }
        if (nowMs - session.seenMs > nowMs - place->seenMs) place = &session;
    }
    constexpr char kDigits[] = "0123456789abcdef";
    for (size_t i = 0; i < kTokenBytes; ++i) {
        place->token[2 * i] = kDigits[secret[i] >> 4];
        place->token[2 * i + 1] = kDigits[secret[i] & 0x0F];
    }
    wipe(secret, sizeof(secret));
    place->used = true;
    place->openedMs = nowMs;
    place->seenMs = nowMs;
    place->generation = account_.generation();

    AuthReply answer = reply(AuthResult::kDone);
    std::memcpy(answer.token, place->token, kTokenLength);
    return answer;
}

// Every place is compared, whatever matches.
Auth::Session* Auth::find(std::string_view token)
{
    if (token.size() != kTokenLength) return nullptr;
    Session* found = nullptr;
    for (Session& session : sessions_) {
        const bool same = sameSecret(session.token, token.data(), kTokenLength);
        if (same && session.used && session.generation == account_.generation() &&
            account_.state() == AccountState::kSet) {
            found = &session;
        }
    }
    return found;
}

}  // namespace plc
