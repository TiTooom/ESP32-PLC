# ESP32 PLC

Turn an ESP32 into a **programmable logic controller**, programmed directly from a web
browser.

> Status: being written, not ready for use. The engine, the board drivers, the runtime,
> the component system and the web interface are written and tested on a PC. The firmware
> builds for two ESP32-S3 boards, with the web page inside: ladder and GRAFCET editor, run
> and stop, transfer, live values and network settings. **First trials on hardware**, on
> an ESP32-S3-DevKitC-1 with nothing wired to it, through its access point: a password, a
> program upload, run and stop, live values and the reset by button worked; the board
> then served the page, and first trials by hand of the editor, of GRAFCET charts and of
> code boxes went well. They did not check every function: loops decided while running
> and what came after them have not been tried. Ethernet, joining a Wi-Fi network, real
> inputs and outputs and the Waveshare board have not been tried. See
> [the editor](web-editor/),
> [the program format](docs/program-format.md),
> [the board profiles](docs/board-profile.md),
> [the board drivers](docs/board-drivers.md), [the runtime](docs/runtime.md),
> [the components](docs/components.md), [the network](docs/network.md),
> [the access](docs/access.md) and [the web API](docs/api.md).

## Goals

- **Online programming**: the editor is a web page served by the ESP32 itself, nothing to
  install to write a program.
- **Combined languages**: ladder, GRAFCET (SFC) and C-like code blocks for complex logic
  and math, compiled in the browser.
- **Deterministic scan cycle** (read inputs, run program, write outputs), like an
  industrial PLC.
- **Reliability**: monitored cycle time, programs checked before loading, outputs in a
  safe state on fault.
- **Any ESP32 board** (ESP32-S3 first): a board profile describes inputs, outputs,
  expanders and network. The board type is chosen when flashing.
- **Components**: sensors and actuators written in C++ to a common standard, then shown
  as blocks in the editor (I2C, SPI, UART, pins).
- **Network**: OPC UA server configured from an XML model, TCP text client, Modbus.
  Network connections are allocated according to the user's configuration.
- **Live view** of variables and active steps from the editor.

## How it works

> This section describes the design. Each part says what the core implements today.
> The rest is planned, and the code samples are drafts.

### Overview

The browser compiles the program. The ESP32 checks it and runs it.

```mermaid
flowchart TB
    subgraph BROWSER["Web browser"]
        EDITOR["Editor: ladder, GRAFCET, code blocks"]
        COMPILER["Compiler"]
        EDITOR --> COMPILER
    end

    subgraph ESP32["ESP32"]
        subgraph SERVICES["Service tasks"]
            WEB["Web server and API"]
            COMPONENTS["Components: C++ and libraries"]
            NETWORK["OPC UA, Modbus, TCP client"]
        end
        subgraph SCAN["Scan cycle task"]
            PROGRAM["Checked program (virtual machine)"]
            MEMORY[("PLC memory")]
            PROGRAM <--> MEMORY
        end
        IO["Board inputs and outputs"]
    end

    HARDWARE["Sensors and actuators"]

    COMPILER -- "compiled program" --> WEB
    WEB -- "component catalog, live values" --> EDITOR
    WEB -- "validated program" --> PROGRAM
    WEB <--> MEMORY
    NETWORK <--> MEMORY
    COMPONENTS <-- "copies between scans" --> MEMORY
    IO <--> MEMORY
    HARDWARE <--> COMPONENTS
```

### What the core implements today

In `firmware/lib/core/`, tested on a PC only:

- Program check and virtual machine, format version 1 (see
  [the program format](docs/program-format.md)).
- Nine standard blocks: TON, TOF, TP, CTU, CTD, R_TRIG, F_TRIG, SR, RS.
- Scan controller with the states STARTING, STOP, RUN and FAULT. A program whose worst
  case exceeds its share of the period is refused at load. Faults (scan overrun,
  failed I/O, arithmetic fault, critical component) are kept as a history, and the
  outputs go to their safe values.
- Component host: service calls at each component's own period, a time limit on `begin`,
  `update` and `safeState`, safe state after a failure, text pins, and the values the
  scan cycle sees.
- Share of the network connections between the web and the other services (see
  [the network](docs/network.md)).

In `firmware/lib/drivers/`, tested on a PC with simulated hardware: digital inputs with
inversion and filter, outputs on chip pins and on TCA9554 expanders, rest values at
start, detection of a silent or restarted expander (see
[board drivers](docs/board-drivers.md)).

In `firmware/lib/services/` and `firmware/lib/esp32/`: the scan task, the watchdogs,
two program slots in flash, retained variables and the fall back after repeated crashes
(see [the runtime](docs/runtime.md)). The ESP32 code has run on a DevKitC only.

Network settings (factory values, check, file in flash) and choice of the links: plant
network first, else the access point of the board (see
[the network](docs/network.md)).

Login logic: administrator password kept as a salted hash, sessions, limit of wrong
passwords and reset by a held button (see [the access](docs/access.md)).

Web API logic: routes for status, program upload, run and stop, project, network
settings and live values, with flash writes handed to the scan task (see
[the web API](docs/api.md)).

On the chip: Wi-Fi station and access point, W5500 Ethernet, the web server with its
WebSocket, and random numbers. The access point and the web server have run on a DevKitC;
Ethernet and the Wi-Fi station are compiled, not run.

Components: hardware given by the board (I2C, SPI, UART, pins, PWM, LED pulses, analog,
counters, interrupts), declared in the board profile, one real example (SHT3x
temperature and humidity sensor) and a template (see [components](docs/components.md)).

Web interface: first password and login, ladder and GRAFCET editor, transfer to the
board, run and stop, reading the project back, live values on the drawing, network
settings, automatic start and password change, with help on each part, in English and
French (see [the editor](web-editor/)).

GRAFCET: charts are drawn in the editor, next to ladder programs
([project format](docs/project-format.md#grafcet)), compiled for the same engine, and
watched in the page, with their active steps. Tested on a PC; one first trial by hand
on a DevKitC.

Code boxes ([a language close to C](docs/code-boxes.md)): written in the editor with
their pins in a table, tried on a bench in the browser, and called from ladder networks
and GRAFCET steps. Their loops are bounded: past its limit, a loop stops the board in
fault ([ADR-0014](docs/adr/0014-loops-while-running.md)). Tested on a PC; one first trial
by hand on a DevKitC, before the loops decided while running.

Simulation: the program shown in the editor runs in the browser, without the board, with
inputs to click. Compared with the engine in the tests.

Variables can be opened to the network, read only or read and write, and the engine
exchanges their values with a service between two cycles
([the runtime](docs/runtime.md#variables-shared-with-a-network-service)). No service uses
it yet.

Not implemented yet: components in the editor, export and import of boxes,
forcing, OPC UA, Modbus.

### Scan cycle

The program runs at a fixed period. Slow work (network, libraries) stays in service
tasks, so it never delays the scan.

```mermaid
flowchart LR
    A["1. Read inputs"] --> B["2. Apply requests: run, stop, forces"]
    B --> C["3. Copy component and network values"]
    C --> D["4. Run the program"]
    D --> E["5. Write outputs"]
    E --> F["6. Measure scan time"]
    F --> A
```

The core cycle reads inputs, applies run, stop and acknowledge requests, shows the
component values to the program, runs it, writes outputs, tells the components how the
cycle ended, and measures its time. Forcing and network values are not implemented.
On a board, a dedicated task runs it every 10 ms.

If the program overruns its time limit or hits an error, the controller enters the fault
state and outputs go to their safe values.

### Components

A **component** is the C++ driver of a sensor, an actuator or a link. It follows a common
standard, so the engine can use it without knowing it. The engine reads its
`descriptor()` once, when it is added, then calls:

| Function | Role |
|---|---|
| `descriptor()` | Static description: type, version, pins, period, time limits, command flag |
| `begin()` | Prepares the hardware. Returns false on failure; retried after a 1 s pause |
| `update(inputs, outputs, start)` | Reads or acts, at the component's own period, from a service task and never from the scan. Returns ok, busy (command in progress) or error |
| `safeState()` | Puts the hardware at rest and abandons any command. Short and bounded; also called after a failed `begin()` |

The descriptor holds the component's own pins (inputs, then outputs). The hardware
(I2C, SPI, UART, pins, PWM, pulses, analog, counter, interrupt) is declared in the
component manifest and wired in the board profile.

```mermaid
sequenceDiagram
    participant S as Sensor
    participant C as Component (C++)
    participant E as Engine
    participant P as PLC program
    participant W as Web editor

    C->>E: Declare name, inputs, outputs
    E->>W: Send component catalog (JSON)
    W->>E: Send program using front.distance_mm
    loop Every component period
        E->>C: update()
        C->>S: Read
        S-->>C: Value
        C-->>E: distance_mm
    end
    loop Every scan
        E->>P: Run with the latest copy of front.distance_mm
    end
    E-->>W: Live values
```

To add a component to a board:

1. Copy the [component template](firmware/components/_template/) and write the functions
   above (or take an existing component).
2. Add one entry to the board profile:

   ```json
   { "type": "sht3x", "name": "ambient", "sensor": { "bus": "i2c1", "address": "0x44" } }
   ```

3. Build and flash. The component catalog and the editor that would show the block are
   not written yet.

**One-shot commands** (send, move, measure on request) use the same signals everywhere:
a rising edge on `execute` starts the command, `busy` is true while it runs, `done` is
true once it succeeded. A component with commands gets these pins; every component gets
`valid` and `error`.

**Time limit**: each component declares the maximum duration of its calls (100 ms if it
declares none). The engine measures them. On overrun the component is put in error, in
its safe state, and begun again after a pause. If the scan cycle goes silent during a
command, the component is put at rest. The watchdog that restarts the board is planned.

Variables include fixed-size text (STRING). Arrays will come later.

Error values of the `error` pin:

| Value | Meaning |
|---|---|
| 0 | none |
| 1 | start failed: `begin()` returned false |
| 2 | update failed: `update()` returned an error |
| 3 | timeout: a call ran too long, or the service no longer answers |
| 4 | no command: the scan cycle went silent while the component was driven |

A component is native code: a bug in it can crash the board, which then restarts with
outputs in their safe state. This restart is planned, not yet tested.

## Repository layout

| Folder | Content |
|---|---|
| [firmware/](firmware/) | PLC engine and drivers (PlatformIO) |
| [board-profiles/](board-profiles/) | One profile per board |
| [web-editor/](web-editor/) | Web interface: ladder and GRAFCET editor |
| [tests/](tests/) | Host tests |
| [docs/](docs/) | Architecture decisions and formats |

## Build

With [PlatformIO](https://platformio.org/) and [Node.js](https://nodejs.org/) 24 or
later, which builds the web page held by the firmware:

```sh
cd web-editor
npm ci                                         # once
cd ../firmware
pio run                                        # ESP32-S3-DevKitC-1
pio run -e waveshare_esp32_s3_poe_eth_8di_8ro  # Waveshare board
pio test -e native                             # engine and driver tests on the PC
```

The editor is tested with Node.js, and its page can be tried on a PC without a board:
see [web-editor/](web-editor/).

The firmware runs the program stored on the board, sent through
[the web API](docs/api.md#trying-it). It starts by itself only if asked
to, on a board with a password. `-DPLC_DEMO_PROGRAM` builds in a demonstration (see
[the runtime](docs/runtime.md)).

Details in [firmware/](firmware/). Board profiles are checked with Python, from the
repository root:

```sh
python firmware/scripts/board_profile.py
```

## Target boards

| Board | Status |
|---|---|
| Waveshare ESP32-S3-POE-ETH-8DI-8RO (8 inputs, 8 relays, PoE Ethernet) | builds with its drivers, not tried on the board |
| ESP32-S3-DevKitC-1 | web page and API tried through its access point; inputs and outputs not wired |
| Other ESP32 chips (ESP32, S2, C3, C6) | later |

## Roadmap

1. Engine core: program check, virtual machine, standard blocks, scan controller,
   component host. Done and tested on host.
2. Board connection: scan task, board profiles, drivers and a first real component.
3. Network, web API and connection allocation. Written; first trials on a DevKitC done,
   Ethernet and Wi-Fi station to be tried.
4. Web ladder editor and live view. Written and tested on a PC: editor, transfer, run
   and stop, live values, settings. First trial on a DevKitC done.
5. GRAFCET: editor and live view. Written and tested on a PC. First trial done.
6. Code boxes and simulation in the browser. Written and tested on a PC. First trial
   done; loops decided while running to be tried.
7. Network protocols: OPC UA, Modbus, TCP text client. OPC UA started: variables can be
   opened to the network and exchanged with a service; no server yet.
8. Other ESP32 chips and first release.

## Safety

This is not a safety PLC: emergency stops must stay hard-wired outside the ESP32.
