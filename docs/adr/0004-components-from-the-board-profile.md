# ADR-0004: components declared by the board profile

**Date**: 2026-11-28
**Status**: accepted

## Context
Users add hardware without changing the engine. Pins and buses must not clash, and the
program editor must learn which components a board has.

## Decision
- A component is a folder with its code and a manifest (`component.json`) that lists its
  resources and parameters.
- The board profile lists the instances and wires their resources. The build checks them
  with the board rules and generates the code that creates them.
- Components receive their hardware through interfaces (`plc/resources.h`), never the
  chip libraries.
- A STRING pin is bound by the program to a string variable; no instruction reaches it.

## Alternatives
- Wiring written in C++ by the user: rejected, no check of pins before flashing.
- New string instructions for pins: rejected, a binding needs no change of the machine.

## Consequences
- Adding an instance means editing a profile and flashing.
- Components are testable on a PC with fake resources.
- A new kind of resource needs the interface, the chip binding and the build check.
