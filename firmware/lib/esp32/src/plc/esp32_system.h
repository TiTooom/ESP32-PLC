// Restart causes, the task watchdog, waits and locks of an ESP32.
#pragma once

#include <cstdint>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <plc/port_interfaces.h>
#include <plc/system.h>
#include <plc/web.h>

namespace plc {

ResetCause resetCause();

// 12 hexadecimal digits that tell this chip from every other one: its factory address.
// Empty if it cannot be read.
void boardUnit(char (&unit)[13]);

// The task watchdog restarts the board when a watched task stops feeding it.
class Esp32Watchdog final : public Watchdog {
public:
    // Time a watched task may stay silent. False on failure.
    bool configure(uint32_t timeoutMs);
    // Watches the calling task from now on. False on failure.
    bool watchCurrentTask();
    // Feeds for the calling task; does nothing if it is not watched.
    void feed() override;
};

// One tick of the scheduler, 1 ms with the Arduino core.
class Esp32Pause final : public Pause {
public:
    void pause() override { vTaskDelay(1); }
};

// A mutex: a task that holds it takes the priority of a higher one that waits.
class Esp32Lock final : public Lock {
public:
    Esp32Lock() : mutex_(xSemaphoreCreateMutexStatic(&memory_)) {}
    Esp32Lock(const Esp32Lock&) = delete;
    Esp32Lock& operator=(const Esp32Lock&) = delete;

    void lock() override { xSemaphoreTake(mutex_, portMAX_DELAY); }
    void unlock() override { xSemaphoreGive(mutex_); }

private:
    StaticSemaphore_t memory_ = {};
    SemaphoreHandle_t mutex_;
};

}  // namespace plc
