# ADR-0003: restarts and retained values

**Date**: 2026-11-28
**Status**: accepted

## Context
Writing to flash stalls the processor for tens of milliseconds, which a scan cycle cannot
afford. Retained variables must still survive restarts, and a program that crashes the
board must not do so for ever.

## Decision
- The program declares its retained variables: the first memory bits and data cells.
- After each cycle they are copied to a RAM area that a restart does not clear, in two
  copies with a check. They are written to flash only when a run ends.
- Restarts after a crash or a watchdog start in FAULT. Three in a row bring back the
  previous program, three more leave no program. The count lives in the same RAM area.

## Alternatives
- Flash writes during the run, from another task: rejected, they stall both cores.
- A battery-backed or FRAM memory: not present on the target boards.

## Consequences
- A power loss during a run brings back the values of the last stop.
- A new version of a program starts from its initial values.
- Hardware with a non-volatile RAM could remove the first limit later.
