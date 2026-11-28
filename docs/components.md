# Components

A component is a piece of hardware or a communication (sensor, actuator, protocol),
written in C++, flashed with the firmware, and seen by a program as a block. Component
standard version 1. **No component has been run on a board**: the example is tested on a
PC with simulated hardware, and the ESP32 resources are only compiled.

## One component, one folder

```
firmware/components/<type>/
  <type>.h / <type>.cpp   the code
  component.json          what the build needs to know
  library.json            PlatformIO library: name, version, Arduino libraries needed
  README.md               role, wiring, pins, parameters
```

[`_template/`](../firmware/components/_template/) is the model to copy;
[`sht3x/`](../firmware/components/sht3x/) is a real example.

## Manifest: component.json

Checked against [`component.schema.json`](../firmware/components/component.schema.json).

| Key | Content |
|---|---|
| `standard` | `1` |
| `type` | name of the type, the same as the folder and as in the descriptor |
| `header` | header that declares the class |
| `class` | `plc::<Name>` |
| `resources` | what the component needs from the board, in constructor order |
| `parameters` | settings (`int` or `bool`, with `default`, `minimum`, `maximum`), in constructor order, after the resources |

The constructor takes one pointer per resource, then one value per parameter.

## Resources

Declared in the manifest, wired in the board profile, created by the firmware at start-up
(interfaces in [`plc/resources.h`](../firmware/lib/ports/src/plc/resources.h)). A
component never calls `Wire.begin`, `SPI.begin` or `Serial.begin`.

| Kind | In the profile | Constructor receives | Shared |
|---|---|---|---|
| `i2c` (`addresses` allowed) | `{"bus": "i2c1", "address": "0x44"}` | `I2cDevice*` | bus without expander; one address each |
| `spi` (`hz`) | `{"bus": "spi0", "cs": 13}` | `SpiDevice*` | bus; one select pin each |
| `uart` | `{"tx": 14, "rx": 15, "baud": 9600}` | `SerialPort*` | no, 2 ports |
| `digitalIn` (`pull`) | pin number | `InputPin*` | no |
| `digitalOut` (`level` from the start) | pin number | `OutputPin*` | no |
| `pwm` (`hz`) | pin number | `PwmOutput*` | no, 8 |
| `pulses` (WS2812 timing) | pin number | `PulseOutput*` | no, 4 |
| `analog` | pin number, 1 to 10 | `AnalogInput*` | no |
| `counter` (rising edges) | pin number | `PulseCounter*` | no, 4 |
| `interrupt` (`pull`) | pin number | `EdgeInput*` | no |

**A component cannot use the I2C bus of an expander**: the scan drives the relays there
and must not wait for a component. Declare a second bus on free pins. Buses run at
100 kHz or more, so that a transfer fits in its 4 ms limit.

`level` is `true`, `false`, or `{"parameter": "<bool parameter>"}` when the rest level
depends on a setting: the pin must be at rest from its first instant.

A pointer is `nullptr` when the board could not give the resource: `begin()` must then
fail. Transfers are limited (I2C 32 bytes, SPI 64, pulses 192). A signal shorter than the
component period must be latched: use a counter or an interrupt.

## Code

The class derives from `plc::Component`
([`plc/component.h`](../firmware/lib/core/src/plc/component.h)).

| Function | Role |
|---|---|
| `descriptor()` | type, version, pins (inputs then outputs), period, longest call, command timeout, `hasCommand`, `critical`, `updatesWhenStopped` |
| `begin()` | prepares the hardware; false on failure, retried after 1 s |
| `update(inputs, outputs, start)` | reads or acts, at each period, never waits |
| `textInputs`, `textOutputs` | only with STRING pins (at most 2 each way) |
| `safeState()` | puts the hardware at rest; short, also called after a failed `begin` |

Rules:

1. Every call returns within `maxCallMs`; a longer one is a failure.
2. No pin or address written in the code: everything comes from the constructor.
3. No allocation after `begin()`.
4. An actuator implements `safeState()`, and sets `commandTimeoutMs` (more than two scan
   periods plus its own) so that it rests if the program stops giving orders.
5. No access to the program memory: only pins.

A component whose calls may last more than 20 ms, or declared critical, gets a task of
its own (see [the runtime](runtime.md)). A bug in a component can crash the board.

## In a board profile

```json
"components": [
  { "type": "sht3x", "name": "ambient", "sensor": { "bus": "i2c1", "address": "0x44" } }
]
```

`name` is the name the program uses; names differ by more than their case. The build
checks the type, the standard version, the keys, the parameters, the pins against the
board rules and the addresses, then writes the code that creates the components
(see [board profiles](board-profile.md)).

## Private components and boards

Components and profiles can stay outside the repository. In the optional
`firmware/platformio_local.ini` (ignored by git), with paths relative to `firmware/` or
absolute:

```ini
[env:my_board]
extends = esp32
board = esp32-s3-devkitc1-n16r8
board_build.partitions = default_16MB.csv
lib_extra_dirs = components, /path/to/my/components
custom_board_profile = my_board
custom_board_profile_dir = /path/to/my/boards
custom_component_dirs = /path/to/my/components
```

## Testing

Test a component on the PC with fake resources, as
[`tests/test_component_examples`](../tests/test_component_examples/) does.
