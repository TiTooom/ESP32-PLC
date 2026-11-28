#include <plc/web_station.h>

#include <cstring>

namespace plc {

WebStation::WebStation(Api& api, LinkDriver& driver, Lock& guard, Clock& clock,
                       DigitalPins& pins, const BoardInput* button)
    : api_(api), driver_(driver), guard_(guard), clock_(clock), pins_(pins), button_(button)
{
    // A pin that cannot be prepared reads as it is: the button then does what it can.
    if (button_ != nullptr) pins_.configureInput(button_->gpio, button_->pull);
}

ResetOutcome WebStation::step()
{
    ResetOutcome outcome = ResetOutcome::kNone;
    guard_.lock();
    if (button_ != nullptr &&
        hold_.update(pins_.read(button_->gpio) != button_->activeLow, clock_.nowMs())) {
        outcome = api_.resetByButton() ? ResetOutcome::kDone : ResetOutcome::kFailed;
    }
    const LinkPlan plan = api_.update(inputs_);
    const NetworkSettings settings = api_.settings();
    guard_.unlock();

    // Starting an interface may take a while: requests are answered meanwhile.
    inputs_ = driver_.apply(plan, settings, clock_.nowMs());

    guard_.lock();
    addresses_ = driver_.addresses();
    guard_.unlock();
    return outcome;
}

bool WebStation::translate(const HttpRequest& received, Request& request) const
{
    request.method = received.method;
    request.path = received.path;
    request.host = received.host;
    request.origin = received.origin;
    request.contentType = received.contentType;
    request.authorization = received.authorization;
    request.body = received.body;
    request.size = received.size;
    request.peer.address = received.remoteAddress;
    return originOf(received.localAddress, addresses_, request.peer.origin);
}

HttpReply WebStation::handle(const HttpRequest& received, char* reply, size_t capacity)
{
    Request request;
    if (translate(received, request)) return api_.handle(request, reply, capacity);

    if (received.body != nullptr) wipe(received.body, received.size);
    constexpr char kForbidden[] = "{\"error\":\"forbidden\"}";
    constexpr size_t kSize = sizeof(kForbidden) - 1;
    HttpReply answer;
    answer.status = 403;
    if (reply != nullptr && capacity >= kSize) {
        std::memcpy(reply, kForbidden, kSize);
        answer.size = kSize;
    }
    return answer;
}

bool WebStation::connectionOpened(int socket, uint32_t localAddress, uint32_t remoteAddress,
                                  int& drop)
{
    drop = -1;
    Origin origin = Origin::kPlant;
    guard_.lock();
    // Refused at once: a network that is not served may not hold a connection.
    const bool served = originOf(localAddress, addresses_, origin) && api_.serves(origin);
    guard_.unlock();
    if (!served) {
        unserved_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (connections_.open(socket, remoteAddress, clock_.nowMs(), drop)) return true;
    full_.fetch_add(1, std::memory_order_relaxed);
    return false;
}

bool WebStation::openLive(const HttpRequest& received)
{
    Request request;
    if (translate(received, request)) return api_.openLive(request);
    if (received.body != nullptr) wipe(received.body, received.size);
    return false;
}

}  // namespace plc
