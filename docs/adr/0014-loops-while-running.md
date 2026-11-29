# ADR-0014: loops decided while the program runs

- Status: accepted
- Date: 2026-11-29
- Amends [ADR-0013](0013-code-boxes.md): `while` is part of the language of the boxes

## Context

Code boxes are written like C. Loops with constant bounds, written out by the compiler,
do not cover `while`, `do ... while` nor a `for` whose limit is a value of the run. Until
now every jump of a program went forward, so that every scan ended, and its longest
duration was known when the program was loaded.

## Decision

- One instruction, `LOOP`, goes back. It carries its **limit**: how many times it may go
  back in one scan. Each `LOOP` has a counter of its own, kept by the engine and set to
  zero at each scan; 64 at most in a program.
- A `LOOP` that is to go back once more than its limit **stops the controller in fault**
  (`loop limit exceeded`): outputs at rest, as for any fault.
- `JMP` and `JZ` still go forward only.
- The longest duration is still computed at the load: every instruction once, plus the
  body of each `LOOP` as many times as its limit. A program above its share of the scan
  period is refused.
- The limit is a setting of the box (100 unless changed, 10000 at most). A `for` with
  constant bounds is still written out and costs nothing of that limit.

## Alternatives

- Writing a `while` out up to a bound: no change of the engine, but each turn takes its
  place in the 4000 instructions.
- One budget of turns for the whole program: simpler to run, but the longest duration
  would be counted with the largest body for every turn.
- Backward jumps stopped by the scan watchdog only: nothing would be known before the run,
  and a long loop would be seen as a crash.

## Consequences

- Every scan still ends, and its longest duration is still known before the run.
- That duration counts every loop at its limit: a program with large limits or large loop
  bodies is refused although it would run fast in most scans.
- A board with an older firmware refuses a program that holds a `LOOP`.
- The costs of the instructions are estimates not yet measured on a board; the check of
  the duration of each scan stays the last guard.
