# ADR-0011: the editor and the board

**Date**: 2026-11-29
**Status**: accepted. Tried with the web API of the firmware on a PC, not on a board.

## Context
The program being edited lives in the browser, the program that runs lives on the board.
Both change, a transfer takes two requests and may be cut, and several boards may be
reached at the same address.

## Decision
- The board keeps the source next to the program: the JSON text of the project,
  compressed with gzip, 32768 bytes at most. A project that does not fit stops the
  transfer before anything is sent.
- A transfer sends **the program first, then the source**. A refused program changes
  nothing; a source that cannot be saved is said, and shows at the next reading.
- The editor compares the check of the binary it would send with that of the board:
  "same", "differs" or "no program". Live values are shown **only when the same**.
- Transfer, run and reading back are confirmed, naming the board; **stop is not**, and
  leaves even during another action. A running board is stopped by a transfer, as the
  confirmation says, and left stopped. At the confirmation the state is read again: a
  board that changed since the question is not acted on.
- Reading the project of the board replaces that of the editor, and can be undone.
- Each board tells a number of its own (`unit`, from its factory address): the program
  kept by the browser is kept per board, not per model.

## Alternatives
- The source first: rejected, a refused program would leave the board with a source that
  is not that of what it runs.
- Restarting the program after a transfer: rejected, outputs would move without anybody
  deciding it then.
- Live values on any program, matched by name: rejected, a value shown on the wrong
  element is worse than none.

## Consequences
- A start names its program, which the board compares between two scans: another page
  cannot make it start another one.
- A change of a comment makes the board "differ": the check covers the source too,
  through its fingerprint.
- The values of the pins of a block are only seen through the variables they are wired
  to.
- A browser reaching a board at another address still holds another program: reading the
  board gives its own.
