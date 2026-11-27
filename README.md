# ESP32 PLC

Turn an ESP32 into a **programmable logic controller**, programmed directly from a web
browser.

> Work in design stage: no usable code yet.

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

> This section describes the design. None of it is implemented yet, and the code
> samples are drafts.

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

If the program overruns its time limit or hits an error, the controller enters the fault
state and outputs go to their safe values.

### Components

A **component** is the C++ driver of a sensor, an actuator or a link. It follows a common
standard, so the engine can use it without knowing it:

| Function | Role |
|---|---|
| `begin()` | Start the hardware |
| `update()` | Read or act, at the component's own period, outside the scan |
| `safeState()` | Stop safely on stop or fault |

It also declares its name, resources, parameters, inputs and outputs. Resources are
I2C, SPI, UART, digital pins, PWM, pulse output, analog input, pulse counter and pin
interrupt. The editor builds the block from that declaration:
**adding a component needs no web code**.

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

Adding a component:

1. Copy the component template and write the three functions.
2. Add one line to the board profile:

   ```json
   { "type": "distance_vl53l0x", "name": "front", "address": "0x29" }
   ```

3. Build and flash. The block appears in the editor.

**One-shot commands** (send, move, measure on request) use the same signals everywhere:
a rising edge on `execute` starts the command, `busy` is true while it runs, `done` is
true once it succeeded.

**Time limit**: each component declares the maximum duration of its calls. The engine
measures them; on overrun the component is marked invalid, put in its safe state and
restarted. A call that never returns is caught by the watchdog, which restarts the board.

Variables include fixed-size text. Arrays will come later.

The engine adds two outputs to every component, `valid` and `error`. A component is
native code: a bug in it can crash the board, which then restarts with outputs in their
safe state.

## Repository layout

| Folder | Content |
|---|---|
| [firmware/](firmware/) | PLC engine and drivers (PlatformIO) |
| [board-profiles/](board-profiles/) | One profile per board |
| [web-editor/](web-editor/) | Ladder and GRAFCET editor |
| [tests/](tests/) | Host tests |
| [docs/](docs/) | Architecture decisions and formats |

## Build

With [PlatformIO](https://platformio.org/):

```sh
cd firmware
pio run              # build for ESP32-S3
pio test -e native   # host tests
```

Details in [firmware/](firmware/).

## Target boards

| Board | Status |
|---|---|
| Waveshare ESP32-S3-POE-ETH-8DI-8RO (8 inputs, 8 relays, PoE Ethernet) | planned |
| ESP32-S3-DevKitC-1 | planned |
| Other ESP32 chips (ESP32, S2, C3, C6) | later |

## Roadmap

1. Engine: scan cycle, I/O image, virtual machine, standard blocks, tested on host.
2. Board profiles, drivers and components.
3. Network, web API and connection allocation.
4. Web ladder editor and live view.
5. GRAFCET editor.
6. Code blocks.
7. Network protocols: OPC UA, Modbus, TCP text client.
8. Other ESP32 chips and first release.

## Safety

This is not a safety PLC: emergency stops must stay hard-wired outside the ESP32.
