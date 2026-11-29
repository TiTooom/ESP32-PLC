# ADR-0013: code boxes

- Status: accepted
- Date: 2026-11-29

## Context

Calculations and some logic are awkward in ladder or GRAFCET. Users need to write them as
text, without any risk of a program that does not end or that reaches memory it should
not. Hardware stays with components written in C++
([ADR-0004](0004-components-from-the-board-profile.md)).

## Decision

- A box declares its pins in a table; its **code holds the logic only**, in a language
  close to C, without pointers, arrays, user functions nor `while`.
- Three kinds: `function` (no memory), `block` (keeps values), `action` (runs only while
  activated).
- A box reaches its pins, memory and local values only.
- The compiler **writes each call in place** into the instructions of the existing virtual
  machine; loops with constant bounds are written out. The engine and the program format
  do not change.
- Strict types with explicit casts; whole numbers worked out on 32 bits and bounded when
  stored in an INT.

## Alternatives

- C compiled on or for the chip: rejected, nothing bounds it.
- Structured Text of IEC 61131-3: rejected, a language close to C was chosen.
- A call instruction in the engine: rejected, writing calls in place needs no change of
  the engine and keeps its time bounded by the size of the program.
- Pins declared in the code: rejected, a table avoids a second grammar and typing errors.

## Consequences

- A box called many times costs its size as many times, out of 4000 instructions.
- A long loop makes a large program.
- A division by zero met while running faults the controller, as in any program.
