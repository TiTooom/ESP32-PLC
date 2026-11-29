#include <plc/esp32_system.h>

#include <esp_mac.h>
#include <esp_system.h>
#include <esp_task_wdt.h>

#include <cstdio>

namespace plc {

ResetCause resetCause()
{
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON:
        case ESP_RST_BROWNOUT:
        case ESP_RST_PWR_GLITCH:
            return ResetCause::kPowerOn;
        case ESP_RST_PANIC:
        case ESP_RST_CPU_LOCKUP:
            return ResetCause::kCrash;
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:
            return ResetCause::kWatchdog;
        default:
            return ResetCause::kSoftware;
    }
}

bool Esp32Watchdog::configure(uint32_t timeoutMs)
{
    esp_task_wdt_config_t config = {};
    config.timeout_ms = timeoutMs;
    config.idle_core_mask = 1u << 0;  // as the default setting: the idle task of core 0
    config.trigger_panic = true;
    esp_err_t result = esp_task_wdt_reconfigure(&config);
    if (result == ESP_ERR_INVALID_STATE) result = esp_task_wdt_init(&config);
    return result == ESP_OK;
}

bool Esp32Watchdog::watchCurrentTask()
{
    return esp_task_wdt_add(nullptr) == ESP_OK;
}

void Esp32Watchdog::feed()
{
    // Asked first: a reset from a task that is not watched prints an error.
    if (esp_task_wdt_status(nullptr) == ESP_OK) esp_task_wdt_reset();
}

void boardUnit(char (&unit)[13])
{
    uint8_t mac[8] = {};
    unit[0] = '\0';
    if (esp_efuse_mac_get_default(mac) != ESP_OK) return;
    std::snprintf(unit, sizeof(unit), "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2],
                  mac[3], mac[4], mac[5]);
}

}  // namespace plc
