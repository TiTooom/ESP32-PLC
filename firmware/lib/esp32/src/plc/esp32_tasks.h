// The tasks of the PLC on an ESP32: scan, component services and supervisor.
//
// With two cores, the scan has core 1 to itself and the rest runs on core 0. Start the
// service tasks first, then the scan, then the supervisor. Everything given here must
// live for ever.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/component_host.h>
#include <plc/esp32_system.h>
#include <plc/system.h>

namespace plc {

// Calls cycle at each period, above every task of the firmware, watched by the task
// watchdog. Late cycles are not caught up.
bool startScanTask(ScanLoop& loop, Esp32Watchdog& watchdog, uint32_t periodMs);

// Serves one group of components, watched by the task watchdog. Once per group.
bool startServiceTask(ComponentHost& host, size_t group, Esp32Watchdog& watchdog);

// Restarts the board if no cycle has ended for more than limitMs, flash writes left to
// the task watchdog. beforeRestart is called first, from this task: it must be bounded
// and share no state with the scan. A restart does not reset the pins nor the chips of
// the board: they keep what they drive until it is changed.
bool startSupervisor(ScanLoop& loop, uint32_t limitMs, void (*beforeRestart)());

// Calls turn at each period, in a task of its own below the component services, on the
// core of the network: for the web.
bool startWebTask(void (*turn)(), uint32_t periodMs, uint32_t stack);

// Calls work once, on the core of the network, and waits for its end. False if it could
// not be called or did not end within waitMs.
bool runOnNetworkCore(void (*work)(), uint32_t stack, uint32_t waitMs);

// Bytes of stack that the scan task has never used; 0 before it is started.
uint32_t scanStackFree();

}  // namespace plc
