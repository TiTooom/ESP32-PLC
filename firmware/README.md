# firmware

PLC engine and drivers (PlatformIO project).

## Status

- `lib/core/`: engine core, no Arduino code. Tested on a PC only:
  `pio test -e native` passes (852 tests). It contains:
  - types, CRC-32, block registry, program validation against
    [docs/program-format.md](../docs/program-format.md), memory image, virtual machine;
  - the nine standard blocks (TON, TOF, TP, CTU, CTD, R_TRIG, F_TRIG, SR, RS);
  - the scan controller: cycle, states, faults and fault history, I/O failure totals,
    scan time statistics, a worst-case time check at load (a program too slow for its
    period is refused), time between cycles;
  - the component interface (`plc/component.h`) and its host (`plc/component_host.h`):
    service calls at each component's period, exchanges with the scan without locks
    (triple buffers), commands, time limits, detected silences.
- `lib/ports/`: the header that board code includes (`plc/ports.h`). It declares
  nothing itself; the interfaces `Clock`, `IoDriver` and `Watchdog` are in the core.
  Tests use fakes from `../tests/common/`.
- Not connected yet: `src/main.cpp` is a placeholder. It creates static objects and a
  `loop()` that only waits. No task runs the scan cycle or the component services on a
  board. There are no board drivers, board profiles, real components, network or web
  server.
- Known limit, for the next milestone: with a single service task, a slow component can
  make its neighbours look silent.
- Size, measured by compilation only on ESP32-S3 (not flashed): the controller needs
  about 88 KB of static RAM, the component host about 13.6 KB. Flash size has not been
  measured since the earlier probe of the core.
- Nothing has been run on a board. `pio run` compiles for the two ESP32-S3 environments.

Pinned platform: pioarduino 55.03.311 (Arduino-ESP32 3.3.11).

| Environment | Target |
|---|---|
| `esp32s3` (default) | ESP32-S3-DevKitC-1 N16R8, console on the "UART" USB port |
| `esp32s3_usb` | ESP32-S3 N16R8, console on the native USB port |
| `native` | Host tests, no board needed (requires g++) |

The `native` environment enables undefined-behaviour checks: `-fsanitize=undefined` with
`-fsanitize-undefined-trap-on-error` (the test stops at the first detected case) and
`-D_GLIBCXX_ASSERTIONS` (bounds checks in the C++ library). These checks depend on the
compiler: on the development PC (TDM-GCC 10.3) the undefined-behaviour check works, but
AddressSanitizer is not available.

From this folder:

```sh
pio run                       # build
pio run -e esp32s3 -t upload  # flash the board (not tried yet)
pio test -e native            # run host tests (tests are in ../tests)
```

In VS Code, open this folder so the PlatformIO extension detects the project.

## Local libraries

`platformio.ini` reads an optional `platformio_local.ini` (ignored by git) through
`extra_configs`. Use it for settings that stay out of the repository, such as
`lib_extra_dirs` to add component libraries kept elsewhere. Only an absolute path has
been tried so far; a relative path has not.
