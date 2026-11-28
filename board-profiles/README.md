# board-profiles

One JSON file per board: chip, memory, inputs, outputs, expanders, network, reserved
pins. The format is described in [docs/board-profile.md](../docs/board-profile.md) and
defined by `schema.json`.

| Profile | Board | Source |
|---|---|---|
| `waveshare_esp32_s3_poe_eth_8di_8ro` | Waveshare ESP32-S3-POE-ETH-8DI-8RO: 8 inputs, 8 relays, PoE Ethernet | documentation, not tried on the board |
| `esp32_s3_devkitc_1_n16r8` | ESP32-S3-DevKitC-1 N16R8 wired with 8 buttons and 8 LEDs | documentation, not tried on the board |

DevKitC wiring: each button connects its pin to GND, each output drives an LED to GND
through a 330 Ω resistor. The pins are 3.3 V only. The RGB LED is on GPIO 38 on board
revision 1.1; revision 1.0 uses GPIO 48.

Check the profiles from the repository root:

```sh
python firmware/scripts/board_profile.py
```

Each profile has a PlatformIO environment of the same name, which builds it into the
firmware, for the [board drivers](../docs/board-drivers.md).
