# firmware

PLC engine and drivers (PlatformIO project). The engine is not written yet:
`src/main.cpp` is an empty entry point.

Pinned platform: pioarduino 55.03.311 (Arduino-ESP32 3.3.11).

| Environment | Target |
|---|---|
| `esp32s3` (default) | ESP32-S3-DevKitC-1 N16R8, console on the "UART" USB port |
| `esp32s3_usb` | ESP32-S3 N16R8, console on the native USB port |
| `native` | Host tests, no board needed (requires g++) |

From this folder:

```sh
pio run                       # build
pio run -e esp32s3 -t upload  # flash the board (not tried yet)
pio test -e native            # run host tests
```

In VS Code, open this folder so the PlatformIO extension detects the project.
