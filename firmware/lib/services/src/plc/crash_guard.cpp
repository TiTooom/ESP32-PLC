#include <plc/crash_guard.h>

#include <cstddef>

#include <plc/crc32.h>

namespace plc {
namespace {

constexpr uint32_t kMagic = 0x43524153;  // "SARC"
constexpr uint32_t kStalled = 0x4C415453;  // "STAL"

uint32_t checkOf(const CrashRecord& record)
{
    return crc32(&record, offsetof(CrashRecord, check));
}

}  // namespace

bool CrashGuard::sound() const
{
    return record_.magic == kMagic && record_.check == checkOf(record_);
}

void CrashGuard::write(uint32_t crashes)
{
    record_.magic = kMagic;
    record_.crashes = crashes;
    record_.check = checkOf(record_);
}

BootVerdict CrashGuard::start(ResetCause cause)
{
    const bool known = cause != ResetCause::kPowerOn && sound();
    uint32_t crashes = known ? record_.crashes : 0;
    const bool stalled = known && record_.stall == kStalled;
    record_.stall = 0;

    FaultCode fault = FaultCode::kNone;
    if (cause == ResetCause::kCrash) {
        fault = FaultCode::kCrash;
    } else if (cause == ResetCause::kWatchdog || (cause == ResetCause::kSoftware && stalled)) {
        fault = FaultCode::kWatchdog;
    }

    bool tooMany = false;
    if (fault != FaultCode::kNone) {
        if (crashes < kCrashLimit) ++crashes;
        tooMany = crashes >= kCrashLimit;
    }
    const auto seen = static_cast<uint8_t>(crashes);
    write(tooMany ? 0 : crashes);
    return {fault, seen, tooMany};
}

void CrashGuard::stable()
{
    write(0);
}

void CrashGuard::announceStall()
{
    record_.stall = kStalled;
}

}  // namespace plc
