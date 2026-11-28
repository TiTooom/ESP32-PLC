# Board profile format, version 1

One JSON file per commercial board, in [`board-profiles/`](../board-profiles/). The
machine-checkable definition is [`schema.json`](../board-profiles/schema.json); this page
explains it. The profile is built into the firmware: changing the board type means
flashing another firmware.

## Check

From the repository root, with Python 3.9 or later:

```sh
python firmware/scripts/board_profile.py                 # every published profile
python firmware/scripts/board_profile.py path/to/a.json  # some files or folders
```

The exit code is 0 when every profile is accepted. Errors and warnings name the file and
the key.

The **structure** is checked first: keys, types, values and limits. A profile with a
sound structure is then checked against the [rules](#checked-rules) below.

## Build

Each board has its PlatformIO environment, which names its profile:

```ini
[env:waveshare_esp32_s3_poe_eth_8di_8ro]
extends = esp32
board = esp32-s3-devkitc1-n16r8
board_build.partitions = default_16MB.csv
custom_board_profile = waveshare_esp32_s3_poe_eth_8di_8ro
```

Before compiling, `firmware/scripts/pio_board.py`:

1. checks the profile; the build stops if it is refused, and warnings are printed;
2. compares it with the PlatformIO board: chip, flash size and PSRAM mode (the PSRAM size
   is not compared). `build_flags` and `build_unflags` may not name `ARDUINO_USB_MODE`,
   `ARDUINO_USB_CDC_ON_BOOT` or `BOARD_HAS_PSRAM`;
3. sets the console of the Arduino core from `console`;
4. writes `generated_board.h` in the build folder. It defines
   `plc::generated::kBoard`, of the type `plc::BoardProfile` declared in
   [`plc/board.h`](../firmware/lib/ports/src/plc/board.h), and
   `plc::generated::addComponents`, which creates the [components](components.md);
5. names the libraries of those components as dependencies of the project.

`custom_board_profile_dir` and `custom_component_dirs` point to profiles and components
kept [outside the repository](components.md#private-components-and-boards).

The [board drivers](board-drivers.md) and the components use this description.

To add a board: write its profile, add its environment to `firmware/platformio.ini` and
run the [profile tests](../tests/README.md).

## Checked rules

A profile is refused when:

- `id` differs from the file name;
- a pin does not exist on the chip (ESP32-S3: 0 to 21 and 26 to 48);
- a pin is used that the chip or its memory keeps: flash (26 to 32), octal PSRAM (33 to
  37, with `psramMode` `octal`), console (19 and 20 with `usb`, 43 and 44 with `uart`);
- an output is on a strapping pin (ESP32-S3: 0, 3, 45, 46), where it may be active at
  start-up or change how the board starts;
- an output or the buzzer is on a pin that the chip drives while it starts, whatever the
  console (ESP32-S3: 19, 20, 43);
- a pin is used twice, is listed in `reservedPins` and used, or is reserved twice;
- two inputs, outputs or buttons have names that differ by case at most;
- two buses, or two expanders, have the same `id`;
- a component uses the I2C bus of an expander, or has the name of an input, output or
  button;
- components ask for more than 4 different PWM frequencies;
- a component has an unknown type, a missing or unknown key, a value or a resource that
  does not suit its manifest, or a name used twice; there are more serial ports, PWM
  outputs, pulse trains or counters than the chip has;
- an output of a component (output pin, PWM, pulses, SPI select, UART transmit) breaks
  the rules of outputs, or an analog resource is not on pins 1 to 10;
- an expander names a missing bus, or an output a missing expander;
- an address is not one the expander can have (TCA9554: `0x20` to `0x27`; TCA9554A:
  `0x38` to `0x3F`), or two expanders or components of a bus share it;
- two outputs drive the same expander channel;
- `psramMb` 0 and `psramMode` `none` do not go together.

A **warning** is printed, and the profile accepted, when anything else than an output or
a button uses a strapping pin: the level wired to it at power-up may change how the board
starts. The Waveshare profile has one, for its buzzer.

Not checked: pins of memories that the profile does not describe (a module with octal
flash uses 33 to 37: list them in `reservedPins`), the PSRAM size against its mode,
short pulses that some pins show at power-up (see the chip data sheet), and whether the
description matches the real board.

## Format rules

- UTF-8 JSON, 64 KiB at most, no key given twice.
- Unknown keys are refused.
- `name` and `reason` are one line of 1 to 80 characters, without control characters.
- Pin numbers (`gpio`) are chip GPIO numbers.

## Keys

| Key | Required | Content |
|---|---|---|
| `format` | yes | `1` |
| `id` | yes | lower case letters, digits and `_`; same as the file name |
| `name` | yes | name shown to the user |
| `verified` | yes | `board` (tried on the real board) or `documentation` |
| `chip` | yes | `esp32s3` (other chips later) |
| `memory` | yes | `flashMb`, `psramMb`, `psramMode` (`none`, `quad`, `octal`) |
| `console` | yes | `usb` (native USB) or `uart` |
| `inputs` | yes | digital inputs, in the order of `%I` |
| `outputs` | yes | digital outputs, in the order of `%Q` |
| `i2cBuses` | no | `id`, `sda`, `scl`, `hz` |
| `expanders` | no | `id`, `type` (`tca9554`), `bus`, `address` (7 bits, `"0x20"`) |
| `spiBuses` | no | one bus for components at most: `id`, `sck`, `mosi`, `miso` |
| `components` | no | 16 at most: `type`, `name`, then the keys of [its manifest](components.md) |
| `ethernet` | no | `type` (`w5500`), `sck`, `mosi`, `miso`, `cs`, `phyAddress`; `int` and `reset` if wired; `spiHost` |
| `wifi` | no | `true` or `false` |
| `statusLed` | no | `gpio`, `type` (`rgb`) |
| `buzzer` | no | `gpio`, `activeLow` (default `false`: sounds when high) |
| `buttons` | no | same keys as an input |
| `reservedPins` | no | `gpio` and `reason`: pins that nothing else may use |

A profile may name its schema (`"$schema": "schema.json"`) for editors that use it.

### Ethernet

- Without `int`, the chip is asked every 10 ms.
- `spiHost` is the SPI controller of the ESP32-S3 used by Ethernet: `2` (default) or
  `3`. The component bus (`spiBuses`) uses the other one.
- The Ethernet code compiles; it has not been tried on a board.

### Input

| Key | Required | Default | Content |
|---|---|---|---|
| `name` | yes | | letters, digits and `_`, starting with a letter |
| `gpio` | yes | | |
| `activeLow` | no | `false` | the input is true when the pin is low |
| `pull` | no | `none` | `none`, `up`, `down` |
| `filterMs` | no | `0` | 0 to 1000: time a level must hold before it is accepted |

### Output

An output is either a chip pin (`gpio`) or an expander channel (`expander` and
`channel`, 0 to 7), never both.

| Key | Required | Default | Content |
|---|---|---|---|
| `name` | yes | | as for an input |
| `activeLow` | no | `false` | the pin or channel is low when the output is true |
| `safe` | no | `false` | value of the output (`%Q`) at rest, in stop and in fault |

`safe` is what the program would write, not an electrical level: `activeLow` applies to it
as to any value. An output with `activeLow` `true` and `safe` `false` rests **high**.
