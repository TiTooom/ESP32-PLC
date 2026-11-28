# firmware

PLC engine and drivers (PlatformIO project).

## Status

- `lib/core/`: engine core, no Arduino code. Tested on a PC only:
  `pio test -e native` passes (916 tests with the drivers). It contains:
  - types, CRC-32, block registry, program validation against
    [docs/program-format.md](../docs/program-format.md), memory image, virtual machine;
  - the nine standard blocks (TON, TOF, TP, CTU, CTD, R_TRIG, F_TRIG, SR, RS);
  - the scan controller: cycle, states, faults and fault history, I/O failure totals,
    scan time statistics, a worst-case time check at load (a program too slow for its
    period is refused), time between cycles;
  - the component interface (`plc/component.h`) and its host (`plc/component_host.h`):
    service calls at each component's period, exchanges with the scan without locks
    (triple buffers), commands, time limits, detected silences.
- `lib/ports/`: the headers that board code includes. `plc/ports.h` brings the
  interfaces `Clock`, `IoDriver` and `Watchdog`, declared in the core; tests use fakes
  from `../tests/common/`. `plc/board.h` declares the board description and
  `plc/hardware.h` what the drivers need from the chip.
- `lib/drivers/`: [board drivers](../docs/board-drivers.md), no Arduino code: digital
  inputs, outputs on pins and TCA9554 expanders. Tested on a PC.
- `lib/esp32/`: pins, I2C bus and clock of an ESP32. Compiled only.
- `scripts/`: [board profiles](../docs/board-profile.md). `board_profile.py` checks
  their structure, `board_rules.py` their pins, names and references,
  `board_header.py` writes the C++ header of a board, and `pio_board.py` runs all of this
  before a board environment is compiled.
- Not connected yet: `src/main.cpp` puts the outputs of the board at rest first, then
  writes them again every 100 ms. It runs no program: no task runs the scan cycle or the
  component services on a board. There are no real components, network or web server.
- Known limit, for the next milestone: with a single service task, a slow component can
  make its neighbours look silent.
- Size, measured by compilation only on ESP32-S3 (not flashed): the controller needs
  about 88 KB of static RAM, the component host about 13.6 KB. Flash size has not been
  measured since the earlier probe of the core.
- Nothing has been run on a board. `pio run` compiles for the two board environments.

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

From this folder:

```sh
pio run                                        # build for the default board
pio run -e esp32_s3_devkitc_1_n16r8 -t upload  # flash the board (not tried yet)
pio test -e native                             # host tests (tests are in ../tests)
```

In VS Code, open this folder so the PlatformIO extension detects the project.

## Local libraries

`platformio.ini` reads an optional `platformio_local.ini` (ignored by git) through
`extra_configs`. Use it for settings that stay out of the repository, such as
`lib_extra_dirs` to add component libraries kept elsewhere. Only an absolute path has
been tried so far; a relative path has not.
