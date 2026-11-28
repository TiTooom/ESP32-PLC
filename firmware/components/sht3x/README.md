# sht3x: temperature and humidity

Sensirion SHT30, SHT31 and SHT35 sensors, single measurements at high repeatability,
twice per second. **Tested on a PC with a simulated sensor only**, never on a real one.

## Wiring

On an I2C bus of the board profile that serves no expander (on the Waveshare board,
declare a second bus on free pins): SDA, SCL, 3.3 V and GND. The address is `0x44` with
the ADDR pin low, `0x45` with it high. Pull-up resistors are needed on the bus; most
sensor modules have them.

## Pins

| Pin | Type | Direction |
|---|---|---|
| `TEMPERATURE` | REAL | output, degrees Celsius |
| `HUMIDITY` | REAL | output, % of relative humidity |
| `valid` | BOOL | output: the latest measurement is good |
| `error` | INT | output: see [the component pins](../../../docs/program-format.md) |

The values keep their last good reading while `valid` is false. The sensor is read in
STOP too.

## In a board profile

```json
{ "type": "sht3x", "name": "ambient", "sensor": { "bus": "i2c1", "address": "0x44" } }
```
