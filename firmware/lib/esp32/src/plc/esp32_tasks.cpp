#include <plc/esp32_tasks.h>

#include <Arduino.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <plc/config.h>
#include <plc/stall_detector.h>

namespace plc {
namespace {

constexpr BaseType_t kScanCore = portNUM_PROCESSORS - 1;
constexpr BaseType_t kServiceCore = 0;

constexpr UBaseType_t kScanPriority = configMAX_PRIORITIES - 2;
constexpr UBaseType_t kSupervisorPriority = configMAX_PRIORITIES - 3;
constexpr UBaseType_t kServicePriority = 2;  // above loop(), below the system tasks
constexpr UBaseType_t kWebPriority = 1;

// In bytes. The scan task also writes the retained values to flash.
constexpr uint32_t kScanStack = 8192;
constexpr uint32_t kServiceStack = 6144;
constexpr uint32_t kSupervisorStack = 4096;  // it writes I2C and restarts

constexpr uint32_t kSupervisorPeriodMs = 50;

struct ScanArguments {
    ScanLoop* loop;
    Esp32Watchdog* watchdog;
    TickType_t period;
};

struct ServiceArguments {
    ComponentHost* host;
    Esp32Watchdog* watchdog;
    size_t group;
};

struct SupervisorArguments {
    ScanLoop* loop;
    uint32_t limitMs;
    void (*beforeRestart)();
};

ScanArguments scanArguments;
ServiceArguments serviceArguments[kMaxComponents];
SupervisorArguments supervisorArguments;
TaskHandle_t scanTask = nullptr;

struct WebArguments {
    void (*turn)();
    TickType_t period;
};

WebArguments webArguments;

void runWeb(void* given)
{
    const WebArguments& arguments = *static_cast<const WebArguments*>(given);
    for (;;) {
        arguments.turn();
        vTaskDelay(arguments.period);
    }
}

void runScan(void* given)
{
    const ScanArguments& arguments = *static_cast<const ScanArguments*>(given);
    arguments.watchdog->watchCurrentTask();
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        // Work held the cycle up: the period starts again.
        if (arguments.loop->cycle()) wake = xTaskGetTickCount();
        if (xTaskDelayUntil(&wake, arguments.period) == pdFALSE) {
            // Late: the other tasks of this core still get a moment.
            vTaskDelay(1);
            wake = xTaskGetTickCount();
        }
    }
}

void runService(void* given)
{
    const ServiceArguments& arguments = *static_cast<const ServiceArguments*>(given);
    arguments.watchdog->watchCurrentTask();
    for (;;) {
        arguments.host->serviceGroup(arguments.group);
        arguments.watchdog->feed();
        vTaskDelay(1);
    }
}

void runSupervisor(void* given)
{
    const SupervisorArguments& arguments = *static_cast<const SupervisorArguments*>(given);
    StallDetector detector(arguments.limitMs);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(kSupervisorPeriodMs));
        // The flag is read first: after a write, the new sign of life is then seen.
        const bool writing = arguments.loop->writingFlash();
        if (detector.stalled(arguments.loop->beats(), millis()) && !writing) {
            arguments.loop->stalled();
            if (arguments.beforeRestart != nullptr) arguments.beforeRestart();
            esp_restart();
        }
    }
}

struct Errand {
    void (*work)();
    SemaphoreHandle_t ended;
};

// Kept for ever: the work may end after its caller gave up.
Errand errand;
StaticSemaphore_t errandMemory;

void runErrand(void*)
{
    errand.work();
    xSemaphoreGive(errand.ended);
    vTaskDelete(nullptr);
}

}  // namespace

bool runOnNetworkCore(void (*work)(), uint32_t stack, uint32_t waitMs)
{
    if (work == nullptr || errand.work != nullptr) return false;
    errand = {work, xSemaphoreCreateBinaryStatic(&errandMemory)};
    return xTaskCreatePinnedToCore(runErrand, "plc_boot", stack, nullptr, kServicePriority,
                                   nullptr, kServiceCore) == pdPASS &&
           xSemaphoreTake(errand.ended, pdMS_TO_TICKS(waitMs)) == pdTRUE;
}

bool startScanTask(ScanLoop& loop, Esp32Watchdog& watchdog, uint32_t periodMs)
{
    if (scanTask != nullptr) return false;
    const TickType_t period = pdMS_TO_TICKS(periodMs);
    scanArguments = {&loop, &watchdog, period != 0 ? period : 1};
    return xTaskCreatePinnedToCore(runScan, "plc_scan", kScanStack, &scanArguments,
                                   kScanPriority, &scanTask, kScanCore) == pdPASS;
}

bool startServiceTask(ComponentHost& host, size_t group, Esp32Watchdog& watchdog)
{
    if (group >= kMaxComponents) return false;
    serviceArguments[group] = {&host, &watchdog, group};
    return xTaskCreatePinnedToCore(runService, "plc_service", kServiceStack,
                                   &serviceArguments[group], kServicePriority, nullptr,
                                   kServiceCore) == pdPASS;
}

bool startSupervisor(ScanLoop& loop, uint32_t limitMs, void (*beforeRestart)())
{
    supervisorArguments = {&loop, limitMs, beforeRestart};
    return xTaskCreatePinnedToCore(runSupervisor, "plc_supervisor", kSupervisorStack,
                                   &supervisorArguments, kSupervisorPriority, nullptr,
                                   kServiceCore) == pdPASS;
}

bool startWebTask(void (*turn)(), uint32_t periodMs, uint32_t stack)
{
    if (turn == nullptr || webArguments.turn != nullptr) return false;
    const TickType_t period = pdMS_TO_TICKS(periodMs);
    webArguments = {turn, period != 0 ? period : 1};
    return xTaskCreatePinnedToCore(runWeb, "plc_web", stack, &webArguments, kWebPriority,
                                   nullptr, kServiceCore) == pdPASS;
}

uint32_t scanStackFree()
{
    return scanTask != nullptr ? uxTaskGetStackHighWaterMark(scanTask) : 0;
}

}  // namespace plc
