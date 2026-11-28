// ESP32 PLC firmware entry point: builds the station and starts its tasks.
#include <Arduino.h>
#include <Wire.h>
#include <esp_attr.h>

#include <algorithm>
#include <type_traits>

#include <plc/block.h>
#include <plc/board_io.h>
#include <plc/board_rest.h>
#include <plc/component_host.h>
#include <plc/controller.h>
#include <plc/crash_guard.h>
#include <plc/esp32_hardware.h>
#include <plc/esp32_resources.h>
#include <plc/esp32_storage.h>
#include <plc/esp32_system.h>
#include <plc/esp32_tasks.h>
#include <plc/program_store.h>
#include <plc/retain_keeper.h>
#include <plc/runner.h>
#include <plc/standard_blocks.h>

#include <generated_board.h>  // the board profile of the build environment

#ifdef PLC_DEMO_PROGRAM
#include "demo_program.h"
#endif

namespace {

using plc::generated::kBoard;

constexpr uint32_t kPeriodMs = 10;
constexpr uint32_t kMinWatchdogMs = 5000;
// Flash writes are left to the task watchdog.
constexpr uint32_t kStallLimitMs = std::max<uint32_t>(1000, 5 * kPeriodMs);
constexpr uint32_t kReportMs = 10000;

// Kept through a restart of the processor: never cleared at start-up.
__NOINIT_ATTR plc::RetainedMemory retainedMemory;
__NOINIT_ATTR plc::CrashRecord crashRecord;
static_assert(std::is_trivially_default_constructible_v<plc::RetainedMemory> &&
                  std::is_trivially_default_constructible_v<plc::CrashRecord>,
              "a constructor would clear the kept memory");

// Engine objects live in static storage, in internal RAM: they are too large for a task
// stack.
plc::Esp32Pins pins;
plc::Esp32Clock boardClock;
plc::Esp32I2cBus firstBus(Wire);
#if SOC_I2C_NUM > 1
plc::Esp32I2cBus secondBus(Wire1);
plc::Esp32I2cBus* const chipBuses[] = {&firstBus, &secondBus};
plc::I2cBus* const buses[] = {&firstBus, &secondBus};
#else
plc::Esp32I2cBus* const chipBuses[] = {&firstBus};
plc::I2cBus* const buses[] = {&firstBus};
#endif
static_assert(kBoard.i2cBusCount <= sizeof(buses) / sizeof(buses[0]),
              "the board has more I2C buses than the chip");

plc::Esp32Resources resources(kBoard, pins, chipBuses,
                              sizeof(chipBuses) / sizeof(chipBuses[0]));
plc::BoardIo boardIo(kBoard, pins, buses, kBoard.i2cBusCount, boardClock);
const plc::OutputImage rest = plc::safeOutputImage(kBoard);

plc::Esp32Watchdog watchdog;
plc::Esp32Storage storage;
plc::BlockRegistry blockRegistry;
plc::ComponentHost components(boardClock, plc::ServiceLayout::kSplit);
plc::ProgramStore programs(storage);
plc::RetainKeeper retained(retainedMemory, storage);
plc::CrashGuard crashGuard(crashRecord);

// Built in setup, once the clock speed is known.
plc::Controller* engine = nullptr;
plc::Runner* station = nullptr;
bool scanning = false;

plc::ControllerConfig configuration()
{
    plc::ControllerConfig config;
    config.periodMs = kPeriodMs;
    config.safeOutputs = rest;
    config.cpuMhz = static_cast<uint16_t>(getCpuFrequencyMhz());
#ifdef PLC_DEMO_PROGRAM
    config.autoStart = true;
#endif
    return config;
}

void printStart(const plc::StartReport& report)
{
    static const char* const kSources[] = {"none", "stored", "previous", "built-in"};
    Serial.printf("Program: %s\n", kSources[static_cast<size_t>(report.source)]);
    if (report.damagedStore) Serial.println("Stored program choice unreadable");
    if (report.refused != plc::LoadError::kNone) {
        Serial.printf("Stored program refused: %s\n", plc::toString(report.refused));
    }
    if (report.fault != plc::FaultCode::kNone) {
        Serial.printf("Restart after a failure: %s\n", plc::toString(report.fault));
    }
    if (report.tooManyCrashes) Serial.println("Too many failures in a row");
}

// By the supervisor, before it restarts a board whose scan has stopped.
void forceRest()
{
    plc::restOutputs(kBoard, pins, buses, kBoard.i2cBusCount);
}

void startStation()
{
    if (!plc::registerStandardBlocks(blockRegistry)) Serial.println("Blocks not registered");
    const bool mounted = storage.begin();
    plc::quietI2cLogs();  // a format brings the logs back
    if (!mounted) {
        Serial.println("Storage not available");
    } else if (storage.formatted()) {
        Serial.println("Storage formatted: no program kept");
    }

    // The components are added before anything uses the host.
    if (!plc::generated::addComponents(components, resources)) {
        Serial.println("A component of the board is refused");
    }

    static plc::Controller controller(boardClock, boardIo, watchdog, blockRegistry,
                                      configuration(), &components, &retained);
    static plc::Runner runner(controller, programs, retained, crashGuard, boardClock);
    engine = &controller;
    station = &runner;

#ifdef PLC_DEMO_PROGRAM
    // Without storage, a stored program could be there: the demonstration stays out.
    printStart(runner.start(plc::resetCause(), mounted ? plc::demo::kProgram : nullptr,
                            sizeof(plc::demo::kProgram)));
#else
    printStart(runner.start(plc::resetCause()));
#endif

    // A pass of a service task may make every call of its group, and as many safe states.
    uint32_t watchdogMs = kMinWatchdogMs;
    for (size_t group = 0; group < components.groupCount(); ++group) {
        watchdogMs = std::max(watchdogMs, 2 * components.groupCallMs(group) + 2000);
    }
    if (!watchdog.configure(watchdogMs)) Serial.println("Task watchdog not configured");

    if (components.firstShortCommandTimeout(kPeriodMs) < components.count()) {
        Serial.println("A component command timeout is too short for the scan period");
        controller.reportFault(plc::FaultCode::kInternal);
    }
    // The services first: the cycle would take a service not started for a silent one.
    for (size_t group = 0; group < components.groupCount(); ++group) {
        if (!plc::startServiceTask(components, group, watchdog)) {
            Serial.println("A component task is not started");
            controller.reportFault(plc::FaultCode::kInternal);
        }
    }
    scanning = plc::startScanTask(runner, watchdog, kPeriodMs);
    if (!scanning) {
        Serial.println("Scan task not started: outputs held at rest");
    } else if (!plc::startSupervisor(runner, kStallLimitMs, forceRest)) {
        Serial.println("Supervisor not started");
    }
}

}  // namespace

void setup()
{
    // The outputs go to rest before anything else: an expander keeps what it drove
    // before a restart. A bus that fails to start makes its transactions fail.
    for (size_t i = 0; i < kBoard.i2cBusCount; ++i) {
        chipBuses[i]->begin(kBoard.i2cBuses[i]);
    }
    const bool ready = boardIo.begin();
    const bool driven = boardIo.writeOutputs(rest);

    Serial.begin(115200);
    Serial.println(kBoard.name);
    if (!ready || !driven) Serial.println("Board inputs or outputs not ready");

    startStation();
}

// Reports on the console; the PLC runs in its own tasks.
void loop()
{
    if (!scanning) {
        boardIo.writeOutputs(rest);
        delay(100);
        return;
    }

    static plc::State shownState = plc::State::kStarting;
    static uint32_t shownFaults = 0;
    static uint32_t reportedMs = 0;
    static const char* const kStates[] = {"STARTING", "STOP", "RUN", "FAULT"};

    // loop is the only reader of the status.
    const plc::ControllerStatus& status = engine->status();
    if (status.state != shownState || status.faultCount != shownFaults) {
        shownState = status.state;
        shownFaults = status.faultCount;
        Serial.printf("State %s", kStates[static_cast<size_t>(status.state)]);
        if (status.state == plc::State::kFault) {
            Serial.printf(": %s", plc::toString(status.fault.code));
        }
        Serial.println();
    }
    if (millis() - reportedMs >= kReportMs) {
        reportedMs = millis();
        Serial.printf(
            "Scan %lu us (max %lu, interval %lu), I/O failures %lu/%lu, "
            "flash failures %lu, scan stack free %lu\n",
            static_cast<unsigned long>(status.stats.lastUs),
            static_cast<unsigned long>(status.stats.maxUs),
            static_cast<unsigned long>(status.stats.maxIntervalUs),
            static_cast<unsigned long>(status.io.readFailures),
            static_cast<unsigned long>(status.io.writeFailures),
            static_cast<unsigned long>(station->persistFailures()),
            static_cast<unsigned long>(plc::scanStackFree()));
    }
    delay(100);
}
