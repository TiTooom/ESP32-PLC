# ADR-0002: portable board drivers, thin chip bindings

**Date**: 2026-11-28
**Status**: accepted

## Context
The drivers decide when outputs change and what happens when a device stops answering.
This logic must be tested on a PC, with failures injected, and must serve several chips.

## Decision
- `firmware/lib/drivers/` holds the driver logic in standard C++17, without Arduino.
- It reaches the hardware through two small interfaces, `DigitalPins` and `I2cBus`
  (`firmware/lib/ports/`).
- `firmware/lib/esp32/` implements these interfaces with the chip libraries and holds no
  decision of its own.

## Consequences
- Start-up order, filters, refresh and failure handling are covered by host tests.
- Another chip needs the interfaces only.
- The bindings themselves can only be checked on a board.
