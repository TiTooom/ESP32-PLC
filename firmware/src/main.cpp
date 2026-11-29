// ESP32 PLC firmware entry point: builds the station and starts its tasks.
#include <Arduino.h>
#include <Wire.h>
#include <esp_attr.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <type_traits>

#include <plc/account.h>
#include <plc/api.h>
#include <plc/auth.h>
#include <plc/block.h>
#include <plc/board_io.h>
#include <plc/board_rest.h>
#include <plc/component_host.h>
#include <plc/connection_budget.h>
#include <plc/controller.h>
#include <plc/crash_guard.h>
#include <plc/esp32_crypto.h>
#include <plc/esp32_hardware.h>
#include <plc/esp32_network.h>
#include <plc/esp32_resources.h>
#include <plc/esp32_storage.h>
#include <plc/esp32_system.h>
#include <plc/esp32_tasks.h>
#include <plc/esp32_web_server.h>
#include <plc/link_driver.h>
#include <plc/link_policy.h>
#include <plc/live_values.h>
#include <plc/network_settings.h>
#include <plc/program_store.h>
#include <plc/program_upload.h>
#include <plc/relay_storage.h>
#include <plc/retain_keeper.h>
#include <plc/runner.h>
#include <plc/scan_mailbox.h>
#include <plc/standard_blocks.h>
#include <plc/station_settings.h>
#include <plc/web_station.h>

#include <generated_board.h>  // the board profile of the build environment
#include <web_page.h>         // the page of the web editor, built with the firmware

#ifdef PLC_DEMO_PROGRAM
#include "demo_program.h"
#endif

namespace {

using plc::generated::kBoard;

static_assert(ARDUINO_EVENT_RUNNING_CORE == 0,
              "network events must stay off the core of the scan");

constexpr uint32_t kPeriodMs = 10;
constexpr uint32_t kMinWatchdogMs = 5000;
// Flash writes are left to the task watchdog.
constexpr uint32_t kStallLimitMs = std::max<uint32_t>(1000, 5 * kPeriodMs);
constexpr uint32_t kReportMs = 10000;
constexpr uint32_t kWebTurnMs = 50;
constexpr uint32_t kWebSilenceMs = 30000;  // before the web task is said to be stuck
constexpr uint32_t kServerRetryMs = 5000;
constexpr uint32_t kNetworkStartMs = 15000;
constexpr uint32_t kWebStack = 8192;
constexpr size_t kServerStack = 12288;  // hashes passwords
constexpr unsigned kServerPriority = 1;
constexpr uint8_t kWebClients = 4;
// Sockets of the web server itself: it listens, and talks to itself.
constexpr uint8_t kServerSockets = 3;
// Left to the system. Not measured on a board.
constexpr uint8_t kSystemSockets = 3;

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

plc::NetworkHardware hardwareOf(const plc::BoardProfile& board)
{
    return {board.ethernet != nullptr, board.wifi};
}

// The web side. One task at a time uses it, under the lock; its writes to flash go
// through the mailbox to the scan task.
plc::Esp32Pause pauses;
plc::Esp32Lock webLock;
plc::Esp32Crypto crypto;
plc::ScanMailbox mailbox(boardClock, pauses, kPeriodMs);
plc::RelayStorage relayStorage(storage, mailbox);
plc::LiveValues liveValues;
plc::Account account(relayStorage, crypto);
plc::Auth auth(account, crypto);
const plc::NetworkHardware networkHardware = hardwareOf(kBoard);
plc::LinkPolicy links(networkHardware, plc::NetworkSettings{});
plc::Esp32Network network(kBoard);
plc::LinkDriver linkDriver(network, networkHardware);

// Built in setup, once the clock speed is known.
plc::Controller* engine = nullptr;
plc::Runner* station = nullptr;
plc::WebStation* web = nullptr;
plc::Esp32WebServer* server = nullptr;
plc::WebBuffers webBuffers;
std::atomic<uint32_t> webTurns{0};
bool scanning = false;

plc::ControllerConfig configuration()
{
    plc::ControllerConfig config;
    config.periodMs = kPeriodMs;
    config.safeOutputs = rest;
    config.cpuMhz = static_cast<uint16_t>(getCpuFrequencyMhz());
#ifdef PLC_DEMO_PROGRAM
    constexpr bool kDemonstration = true;
#else
    constexpr bool kDemonstration = false;
#endif
    plc::StationSettings settings;
    if (plc::loadStationSettings(relayStorage, settings) == plc::SettingsSource::kDamaged) {
        Serial.println("Station settings unreadable: no automatic start");
    }
    config.autoStart = plc::startsAlone(settings, account.state(), kDemonstration);
    if (config.autoStart) Serial.println("The program starts by itself");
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
        Serial.println("Storage formatted: no program, password or network settings kept");
    }
    // Read before the engine is configured; nothing is written before the scan runs.
    if (account.load() == plc::AccountState::kDamaged) {
        Serial.println("Password unreadable: hold the BOOT button to clear it");
    }

    // The components are added before anything uses the host.
    if (!plc::generated::addComponents(components, resources)) {
        Serial.println("A component of the board is refused");
    }

    static plc::Controller controller(boardClock, boardIo, watchdog, blockRegistry,
                                      configuration(), &components, &retained);
    static plc::Runner runner(controller, programs, retained, crashGuard, boardClock,
                              &mailbox, &liveValues);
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

// The button that clears a forgotten password.
const plc::BoardInput* resetButton()
{
    for (size_t i = 0; i < kBoard.buttonCount; ++i) {
        if (std::strcmp(kBoard.buttons[i].name, "BOOT") == 0) return &kBoard.buttons[i];
    }
    return nullptr;
}

// In external RAM when the board has some.
void* webMemory(size_t size)
{
    void* memory = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return memory != nullptr ? memory : heap_caps_malloc(size, MALLOC_CAP_8BIT);
}

// State and scan time on the console, by the web task: it reads the status.
void report()
{
    static plc::State shownState = plc::State::kStarting;
    static uint32_t shownFaults = 0;
    static uint32_t reportedMs = 0;
    static plc::NetworkAddresses shownAddresses;
    static plc::ControllerStatus status;
    static const char* const kStates[] = {"STARTING", "STOP", "RUN", "FAULT"};

    static bool shownConflict = false;
    if (linkDriver.addressConflict() != shownConflict) {
        shownConflict = linkDriver.addressConflict();
        if (shownConflict) {
            Serial.println("Plant network ignored: its address is in 192.168.4.x");
        }
    }
    const plc::NetworkAddresses& addresses = linkDriver.addresses();
    if (addresses.hotspot != shownAddresses.hotspot || addresses.plant != shownAddresses.plant) {
        shownAddresses = addresses;
        Serial.printf("Web: access point %s, plant network %s\n",
                      IPAddress(__builtin_bswap32(addresses.hotspot)).toString().c_str(),
                      IPAddress(__builtin_bswap32(addresses.plant)).toString().c_str());
    }

    static uint32_t shownUnserved = 0;
    static uint32_t shownFull = 0;
    if (web->refusedUnserved() != shownUnserved || web->refusedFull() != shownFull) {
        shownUnserved = web->refusedUnserved();
        shownFull = web->refusedFull();
        Serial.printf("Connections refused: %lu on a network not served, %lu for want of room\n",
                      static_cast<unsigned long>(shownUnserved),
                      static_cast<unsigned long>(shownFull));
    }

    webLock.lock();
    status = engine->status();
    webLock.unlock();
    if (status.state != shownState || status.faultCount != shownFaults) {
        shownState = status.state;
        shownFaults = status.faultCount;
        Serial.printf("State %s", kStates[static_cast<size_t>(status.state)]);
        if (status.state == plc::State::kFault) {
            Serial.printf(": %s", plc::toString(status.fault.code));
        }
        Serial.println();
    }
    if (scanning && millis() - reportedMs >= kReportMs) {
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
}

void startServer()
{
    plc::ConnectionRequest request;
    request.totalSockets = CONFIG_LWIP_MAX_SOCKETS;
    request.reservedSockets = kSystemSockets;
    request.webSockets = kWebClients + kServerSockets;
    if (!plc::planConnections(request).webServed) {
        Serial.println("Not enough network connections for the web");
        return;
    }
    static plc::Esp32WebServer webServer(*web, webBuffers, plc::generated::kPage);
    if (webServer.start(kWebClients, 0, kServerPriority, kServerStack)) {
        server = &webServer;
    } else {
        Serial.println("Web server not started");
    }
}

// The interfaces and the server start from the web task: the interrupts of the Ethernet
// driver then stay off the core of the scan.
void webTurn()
{
    static bool tried = false;
    static uint32_t triedMs = 0;
    webTurns.fetch_add(1, std::memory_order_relaxed);
    const plc::ResetOutcome outcome = web->step();
    // Tried again for as long as it fails: the board would stay out of reach.
    if (server == nullptr && (!tried || millis() - triedMs >= kServerRetryMs)) {
        tried = true;
        triedMs = millis();
        startServer();
    }
    switch (outcome) {
        case plc::ResetOutcome::kNone: break;
        case plc::ResetOutcome::kDone:
            Serial.println("Button: password and network settings cleared");
            break;
        case plc::ResetOutcome::kFailed: Serial.println("Button: reset failed"); break;
    }
    if (server != nullptr) server->pushLive();
    report();
}

// After the scan: the web hands it what it writes.
void startWeb()
{
    static plc::ProgramUpload upload(*engine, programs);
    static char unit[13];
    plc::boardUnit(unit);
    static plc::Api api({*engine, auth, account, relayStorage, mailbox, upload, links,
                         liveValues, boardClock, pauses, kBoard, blockRegistry, &components,
                         kPeriodMs, unit});
    static plc::NetworkSettings settings;
    if (plc::loadNetworkSettings(relayStorage, settings) == plc::SettingsSource::kDamaged) {
        Serial.println("Network settings unreadable: factory values");
    }
    api.begin(settings);
    static plc::WebStation webStation(api, linkDriver, webLock, boardClock, pins,
                                      resetButton());
    web = &webStation;
    // Taken now, while the memory is whole.
    webBuffers.body = static_cast<uint8_t*>(webMemory(plc::kMaxBinaryBody));
    webBuffers.bodySize = plc::kMaxBinaryBody;
    webBuffers.reply = static_cast<char*>(webMemory(plc::kReplyCapacity));
    webBuffers.replySize = plc::kReplyCapacity;
    if (!plc::startWebTask(webTurn, kWebTurnMs, kWebStack)) {
        Serial.println("Web task not started");
    }
}

void prepareNetwork()
{
    network.begin();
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

    // Before the radio and the analog inputs: it uses what they use.
    const bool random = crypto.begin();

    Serial.begin(115200);
    Serial.println(kBoard.name);
    if (!ready || !driven) Serial.println("Board inputs or outputs not ready");
    if (!random) Serial.println("Random numbers not ready: no login");

    if (!plc::runOnNetworkCore(prepareNetwork, kWebStack, kNetworkStartMs)) {
        Serial.println("Network not prepared");
    }
    startStation();
    startWeb();
}

// The PLC and the web run in their own tasks.
void loop()
{
    static uint32_t seenTurns = 0;
    static uint32_t seenMs = 0;
    static bool told = false;
    if (!scanning) boardIo.writeOutputs(rest);
    // The web task is not watched by a watchdog: a restart would stop a running program.
    const uint32_t turns = webTurns.load(std::memory_order_relaxed);
    if (turns != seenTurns) {
        seenTurns = turns;
        seenMs = millis();
        told = false;
    } else if (web != nullptr && !told && millis() - seenMs >= kWebSilenceMs) {
        told = true;
        Serial.println("Web task stuck: the board cannot be reached nor reset by button");
    }
    delay(100);
}
