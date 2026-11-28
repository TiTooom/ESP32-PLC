# Board drivers

How the firmware reads the inputs and drives the outputs described by a
[board profile](board-profile.md). The logic is in `firmware/lib/drivers/` and is tested
on a PC with simulated hardware. **Nothing here has been tried on a board.**

## Layers

| Part | Role |
|---|---|
| `lib/ports/` (`plc/hardware.h`) | `DigitalPins` and `I2cBus`: what the drivers need from the chip |
| `lib/drivers/` | `BoardIo`, the `IoDriver` of the scan controller; digital inputs; TCA9554 |
| `lib/esp32/` | the two interfaces and the clock on an ESP32 |

## Start

`BoardIo::begin` puts everything at rest, in this order: expanders, output pins, buzzer,
then it prepares the inputs. An output pin is given its level before it becomes an
output. An expander is given its output levels before any channel is enabled, then read
back.

The firmware calls it first in `setup()`. Until then:

- a chip pin is not driven by the firmware: the wiring decides its level;
- an expander **keeps what it drove** before a restart of the processor, as long as it
  stays powered. The time between a restart and `setup()` has not been measured.

`begin` returns false if anything failed. A pin that cannot be set up makes every later
read (input) or write (output) fail. A description that cannot be used (unknown bus or
expander, too many points) drives nothing.

## Inputs

All inputs are read at each scan. `activeLow` is applied, then the filter: with
`filterMs` above 0, an input changes once its new level has been seen at two reads at
least `filterMs` apart, without the old level in between. The first read takes the levels
as they are. A pulse shorter than the scan period may not be seen at all.

## Outputs

`activeLow` is applied to every value written, including the rest values. Every output is
tried at each write, even after another one failed.

- **Chip pins** are written at each scan.
- **TCA9554**: a change writes the output register and reads it back. Every second the
  direction register is read and everything is written again; a chip found with another
  direction (it restarted) is set up again and read back, and that write reports one
  failure. Between a restart of the chip and this check its outputs are off.
- At each write, **one expander at most** does this periodic work, each in turn. When
  there are several, and as many scans as expanders last more than a second, each one is
  checked less often than every second.

## Failures

| Situation | Behaviour |
|---|---|
| One transaction with an expander fails | the write stops talking to that bus, reports a failure, and writes everything again at the next one |
| An expander does not answer at start | tried three times at once, then as a paused one |
| Three failures in a row | the expander is left alone for one second, writes keep failing, then it is set up again |
| The controller sees three failed writes in a row | fault `output failure`; it keeps writing the rest values |
| The expander answers again | the values in force at that moment are written, then the channels enabled |

With unchanged outputs, a silent expander is found at the next check, within about one
second.

## Time

An I2C transaction is limited to 4 ms on an ESP32. One write spends, per bus, at most
one such failure, plus its successful transactions: two per changed expander and four
for the periodic work. A successful one has not been timed on a board (about 0.4 ms
expected at 100 kHz). With one expander, a failure leaves room in a 10 ms scan; many
expanders on one bus, all changing at once, take several milliseconds.

Logs are turned off where they could be printed from the scan: the Arduino core
(`CORE_DEBUG_LEVEL=0`) and the I2C driver of ESP-IDF. A bus with an expander is used by
the scan only (and the supervisor before a restart); other buses may serve several
components.

## Not covered yet

- The status LED is not driven.
- Pins are not held at their level during a restart of the processor.
- The driver counts expander failures and restarts (`BoardIo::stats`), but nothing shows
  them yet.
