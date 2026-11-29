# ADR-0012: GRAFCET programs

- Status: accepted
- Date: 2026-11-29

## Context

Sequences are easier to write as a GRAFCET (IEC 60848) than as ladder networks. It must
combine with the ladder, run on the same engine, and be drawn in the same editor.

## Decision

- A chart is a **tree of parts**: steps, transitions, choices, parallels and jumps. As in
  the ladder, no link is written: no drawing that means nothing can be made.
- A chart has **one initial step**, outside any parallel.
- Receptivities are **text** (`a AND NOT b`, `RE(c)`, `2s/X1`, `Count > 3`).
- A step is read as `X` and its number, from every program.
- Actions are continuous (with an optional condition, which gives delayed and limited
  actions), or set and reset on activation or deactivation.
- The compiler turns a chart into the instructions of the existing virtual machine: **the
  engine and the program format do not change**.
- One evolution at each scan: every transition is judged on the same situation, steps
  are left before steps are entered, and the first scan only activates the initial steps.
- Steps are not retained: a run starts from the initial steps.

## Alternatives

- Free placement of steps and links: rejected for now, it needs wire routing and allows
  charts that deadlock or duplicate their activity.
- Receptivities drawn as ladder networks: rejected, longer to write and to read.
- Search for a stable situation within a scan: rejected, its duration would not be
  bounded.
- A GRAFCET instruction set in the engine: rejected, the existing instructions are
  enough.

## Consequences

- A chart whose structure cannot be written as a tree needs jumps, or is not accepted:
  a jump cannot cross sequences that run together.
- Each step and transition costs data cells and instructions; each timed step a timer
  block (64 blocks in a program).
- The project format stays at version 1: a version of the page from before GRAFCET
  refuses such a project (`badLanguage`).
