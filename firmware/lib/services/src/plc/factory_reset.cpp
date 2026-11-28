#include <plc/factory_reset.h>

#include <plc/network_settings.h>

namespace plc {

bool HoldDetector::update(bool pressed, uint32_t nowMs)
{
    const bool watched = nowMs - seenMs_ <= kButtonGapMs;
    seenMs_ = nowMs;
    if (!pressed) {
        armed_ = true;
        holding_ = false;
        return false;
    }
    if (!armed_) return false;
    if (!holding_ || !watched) {
        holding_ = true;
        sinceMs_ = nowMs;
        return false;
    }
    if (nowMs - sinceMs_ < kResetHoldMs) return false;
    armed_ = false;
    holding_ = false;
    return true;
}

bool factoryReset(Storage& storage, Account& account)
{
    return saveNetworkSettings(storage, NetworkSettings{}) == SettingsSave::kSaved &&
           account.erase() == AuthResult::kDone;
}

bool resetFromRun(Controller& controller, Storage& storage, Account& account, Clock& clock,
                  Pause& pause, uint32_t periodMs)
{
    const uint32_t timeoutMs = kResetTimeoutMs + 4 * periodMs;
    const uint32_t start = clock.nowMs();
    for (;;) {
        controller.requestStop();
        if (factoryReset(storage, account)) return true;
        if (clock.nowMs() - start >= timeoutMs) return false;
        const uint32_t failed = clock.nowMs();
        while (clock.nowMs() - failed < kResetRetryMs) pause.pause();
    }
}

}  // namespace plc
