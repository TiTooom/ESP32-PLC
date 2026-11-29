# firmware

PLC engine and drivers (PlatformIO project).

## Status

- `lib/core/`: engine core, no Arduino code. Its tests run on a PC:
  `pio test -e native` passes (1284 tests with the drivers, services and components). It contains:
  - types, CRC-32, block registry, program validation against
    [docs/program-format.md](../docs/program-format.md), memory image, virtual machine;
  - the nine standard blocks (TON, TOF, TP, CTU, CTD, R_TRIG, F_TRIG, SR, RS);
  - the scan controller: cycle, states, faults and fault history, I/O failure totals,
    scan time statistics, a worst-case time check at load (a program too slow for its
    period is refused), time between cycles;
  - the component interface (`plc/component.h`) and its host (`plc/component_host.h`):
    service calls at each component's period, exchanges with the scan without locks
    (triple buffers), commands, time limits, detected silences;
  - the share of the [network connections](../docs/network.md).
- `lib/ports/`: the headers that board code includes. `plc/ports.h` brings the
  interfaces `Clock`, `IoDriver` and `Watchdog`, declared in the core; tests use fakes
  from `../tests/common/`. `plc/board.h` declares the board description and
  `plc/hardware.h` what the drivers need from the chip.
- `lib/drivers/`: [board drivers](../docs/board-drivers.md), no Arduino code: digital
  inputs, outputs on pins and TCA9554 expanders. Tested on a PC.
- `lib/services/`: [runtime](../docs/runtime.md) logic, no Arduino code: program slots,
  retained variables, crash count, the loop of the station, the
  [exchange of variables](../docs/runtime.md#variables-shared-with-a-network-service) with a
  network service (not used by the firmware yet), the
  [network settings](../docs/network.md), the choice of the links, the
  [login](../docs/access.md) and the routes of the [web API](../docs/api.md). Tested on
  a PC.
- `lib/esp32/`: pins, I2C bus, clock, flash storage, watchdog, tasks, component
  resources, cryptography, Wi-Fi, Ethernet and web server of an ESP32. The server also
  gives the [page](../docs/api.md#the-page) of the web interface.
- `components/`: [components](../docs/components.md), one folder each: the template and
  the SHT3x sensor.
- `scripts/`: [board profiles](../docs/board-profile.md). `board_profile.py` checks
  their structure, `board_rules.py` their pins, names and references,
  `board_header.py` writes the C++ header of a board, and `pio_board.py` runs all of this
  before a board environment is compiled. `web_page.py`, run by `pio_web.py`, builds the
  [web editor](../web-editor/) and writes its page into a C++ header.
- `src/main.cpp` builds the station: outputs at rest first, then the stored program, the
  component tasks (the published boards declare no component), the scan task, the
  supervisor, then the web: interfaces, server and web task, which prints the state, the
  addresses and the scan time.
- Memory, measured by compilation only on ESP32-S3: about 185 KB of static internal RAM
  out of 320 KB, of which the controller takes about 90 KB, and about 1.2 MB of flash.
  The web adds 64 KB of buffers at start-up, in external RAM when the board has it. What
  the radio and the server use while running has not been measured.
- Tried on an ESP32-S3-DevKitC-1 only, with nothing wired: access point, password,
  program upload, run and stop, live values, project, automatic start, reset by button,
  then the web page served by the board (first trials by hand). With a small program and
  150 status requests: scan of 0.4 ms at most, 10.03 ms at most between two starts. Not
  tried: loops decided while running, Ethernet, Wi-Fi station, real inputs and outputs,
  components, retained values, the Waveshare board. `pio run` compiles for the two board
  environments.

Pinned platform: pioarduino 55.03.311 (Arduino-ESP32 3.3.11).

| Environment | Target |
|---|---|
| `esp32_s3_devkitc_1_n16r8` (default) | ESP32-S3-DevKitC-1 N16R8, console on the "UART" USB port |
| `waveshare_esp32_s3_poe_eth_8di_8ro` | Waveshare ESP32-S3-POE-ETH-8DI-8RO, console on the native USB port |
| `native` | Host tests, no board needed (requires g++) |

The `native` environment enables undefined-behaviour checks: `-fsanitize=undefined` with
`-fsanitize-undefined-trap-on-error` (the test stops at the first detected case) and
`-D_GLIBCXX_ASSERTIONS` (bounds checks in the C++ library). These checks depend on the
compiler: on the development PC (TDM-GCC 10.3) the undefined-behaviour check works, but
AddressSanitizer is not available.

A board build also builds the web page, with [Node.js](https://nodejs.org/) 24 or
later. First run `npm ci` in [`../web-editor/`](../web-editor/), and again when its tools
change. To build a firmware
without the page, add `custom_web_page = no` to the environment, for instance in
`platformio_local.ini`. The host tests need neither.

From this folder:

```sh
pio run                                        # build for the default board
pio run -e esp32_s3_devkitc_1_n16r8 -t upload  # flash the board
pio test -e native                             # host tests (tests are in ../tests)
```

In VS Code, open this folder so the PlatformIO extension detects the project.

## Local libraries

`platformio.ini` reads an optional `platformio_local.ini` (ignored by git) through
`extra_configs`. Use it for settings that stay out of the repository, such as
[private components and board profiles](../docs/components.md#private-components-and-boards).
Absolute paths have been tried; relative ones have not.
