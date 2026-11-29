# Program format, version 1

The contract between the editor (which compiles) and the engine (which checks and runs).
All values are little-endian.

## Types and areas

| Type code | Type | Size |
|---|---|---|
| 0 | BOOL | 0 or 1 |
| 1 | INT | signed 16 bits |
| 2 | DINT | signed 32 bits |
| 3 | REAL | IEEE 754, 32 bits |
| 4 | TIME | milliseconds, 32 bits |
| 5 | STRING | fixed capacity, 1 to 80 bytes |

| Area code | Area | Content | Symbol types |
|---|---|---|---|
| 0 | I | input bits (read only) | BOOL |
| 1 | Q | output bits | BOOL |
| 2 | M | memory bits | BOOL |
| 3 | IW | input words (read only) | INT |
| 4 | QW | output words | INT |
| 5 | D | 32-bit data cells | BOOL, INT, DINT, REAL, TIME |
| 6 | S | strings | STRING |

## Engine limits

| Limit | Value |
|---|---|
| Program size | 32768 bytes |
| Instructions | 4000 |
| Bits per area (I, Q, M) | 256 |
| Words per area (IW, QW) | 64 |
| Data cells | 512 |
| Strings | 32 |
| Block instances | 64 |
| Pins per block | 16 |
| Symbols | 256 |
| Name length | 47 bytes |
| Stack depth | 32 |

## Layout

Header (48 bytes), then the sections in this order: code, blocks, strings, data,
symbols. The file ends exactly after the last section. Padding and reserved bytes are 0.

### Header

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `EPLC` |
| 4 | 2 | format version = 1 |
| 6 | 2 | header size = 48 |
| 8 | 4 | total size in bytes |
| 12 | 4 | CRC-32 of the whole file, this field taken as 0 |
| 16 | 8 | hash of the source project (opaque to the engine) |
| 24 | 2 | input bits |
| 26 | 2 | output bits |
| 28 | 2 | memory bits |
| 30 | 2 | input words |
| 32 | 2 | output words |
| 34 | 2 | data cells |
| 36 | 2 | strings |
| 38 | 2 | block instances |
| 40 | 2 | symbols |
| 42 | 2 | instructions (at least 1) |
| 44 | 2 | retained memory bits: the first ones, at most the memory bits |
| 46 | 2 | retained data cells: the first ones, at most the data cells |

CRC-32 is the common reflected one (polynomial `0xEDB88320`, initial value and final
XOR `0xFFFFFFFF`); the check value of `123456789` is `0xCBF43926`.

### Code

8 bytes per instruction: `opcode` (u8), `a` (u8), `b` (u16), `c` (i32). Unused operands
are 0.

### Blocks

One entry per instance: `typeKey` (u32), `version` (u16), `nameLength` (u8), reserved
(u8), name padded with zeros to a multiple of 4. Then, for each STRING pin of the block
in pin order, the index (u16) of the string variable bound to it, padded with zeros to a
multiple of 4. Only components have STRING pins; the number of bindings follows from the
component type.

- Standard block: `typeKey` is its identifier (table below), no name.
- Component: `typeKey` is the CRC-32 of the component type name, the name is the
  instance name from the board profile.

### Strings

One entry per string: `capacity` (u8, 1 to 80), `length` (u8, at most capacity),
reserved (u16), `length` bytes of initial text padded to a multiple of 4. Text contains
no zero byte.

### Data

One i32 initial value per data cell.

### Symbols

Names (symbols and component instances) contain no zero byte and are unique within
their section. The engine compares them byte for byte; the editor also refuses names
that differ only by letter case, as IEC 61131-3 identifiers ignore case.

One entry per symbol: `area` (u8), `type` (u8), `access` (u8: 0 internal, 1 external
read, 2 external read and write), `nameLength` (u8, 1 to 47), `index` (u16), reserved
(u16), name padded to a multiple of 4. The area, type and index must be consistent and
in range. Write access is refused on I and IW.

### Retained variables

The first memory bits and the first data cells may be declared retained: their values
outlive a stop and a restart of the board (see [runtime](runtime.md) for what a power
loss keeps). Strings are not retained. The values belong to one program, identified by
its CRC.

## Virtual machine

A stack machine with 32-bit cells. REAL values are stored as their bit pattern. The
program runs from instruction 0 to an `END`. Jumps go forward; `LOOP` alone goes back, a
bounded number of times in each scan, so every scan ends
([ADR-0014](adr/0014-loops-while-running.md)).

In the table, `x` is below `y` on the stack (`y` is the top).

| Code | Name | Operands | Effect |
|---|---|---|---|
| 0x00 | NOP | | nothing |
| 0x01 | END | | stop the scan |
| 0x10 | PUSH | c | push c |
| 0x11 | LOAD | a area (0-5), b index | push the value (bits as 0 or 1, words sign-extended) |
| 0x12 | STORE | a area (1, 2, 4, 5), b index | pop and store; bits: non-zero is 1; words: clamped to INT |
| 0x13 | DUP | | duplicate the top |
| 0x14 | DROP | | pop |
| 0x15 | SWAP | | exchange x and y |
| 0x16 | SEL | | pop condition, then t, then f; push t if condition is non-zero, else f |
| 0x20-0x22 | AND, OR, XOR | | logical on non-zero values, push 0 or 1 |
| 0x23 | NOT | | push 1 if zero, else 0 |
| 0x30-0x32 | ADD, SUB, MUL | | x op y, wrapping |
| 0x33 | DIV | | x / y toward zero; y = 0 is a fault; minimum / -1 gives minimum |
| 0x34 | MOD | | remainder of DIV; y = 0 is a fault; minimum mod -1 gives 0 |
| 0x35, 0x36 | NEG, ABS | | wrapping (minimum stays minimum) |
| 0x37, 0x38 | MIN, MAX | | signed |
| 0x40-0x45 | EQ, NE, LT, LE, GT, GE | | signed comparison, push 0 or 1 |
| 0x50-0x53 | FADD, FSUB, FMUL, FDIV | | REAL; divide by zero (division fault) or non-finite result (invalid REAL fault) |
| 0x55, 0x56 | FNEG, FABS | | REAL; non-finite result is a fault |
| 0x57, 0x58 | FMIN, FMAX | | REAL; non-finite operand is a fault |
| 0x60-0x65 | FEQ, FNE, FLT, FLE, FGT, FGE | | REAL comparison, IEEE rules, no fault |
| 0x70 | ITOF | | DINT to REAL |
| 0x71 | FTOI | | nearest integer, halves away from zero; non-finite or out of DINT range is a fault |
| 0x72 | ITOINT | | clamp to INT |
| 0x73 | ITOBOOL | | push 1 if non-zero, else 0 |
| 0x80 | JMP | c target | jump |
| 0x81 | JZ | c target | pop; jump if zero |
| 0x82 | LOOP | a counter (0-63), b limit, c target | go back to c; a fault if this scan already went back b times through it |
| 0x90 | SETPIN | a pin, b instance | pop into an input pin (BOOL: 0 or 1; INT: clamped) |
| 0x91 | GETPIN | a pin, b instance | push an output pin (BOOL: 0 or 1; INT: clamped) |
| 0x92 | CALL | b instance | run a standard block |
| 0xA0 | SCOPY | b destination, c source | copy a string, truncated to the destination capacity |
| 0xA1 | SEQ | b, c strings | push 1 if both texts are equal, else 0 |

A fault stops the program at once; the controller goes to the fault state.

## Standard blocks, version 1

Pins are numbered from 0, inputs first. Behaviour follows IEC 61131-3.

| Key | Block | Inputs | Outputs |
|---|---|---|---|
| 1 | TON | IN BOOL, PT TIME | Q BOOL, ET TIME |
| 2 | TOF | IN BOOL, PT TIME | Q BOOL, ET TIME |
| 3 | TP | IN BOOL, PT TIME | Q BOOL, ET TIME |
| 4 | CTU | CU BOOL, R BOOL, PV DINT | Q BOOL, CV DINT |
| 5 | CTD | CD BOOL, LD BOOL, PV DINT | Q BOOL, CV DINT |
| 6 | R_TRIG | CLK BOOL | Q BOOL |
| 7 | F_TRIG | CLK BOOL | Q BOOL |
| 8 | SR | S1 BOOL, R BOOL | Q1 BOOL |
| 9 | RS | S BOOL, R1 BOOL | Q1 BOOL |

- Timers use the time sampled at the start of the scan and keep working when the
  millisecond counter wraps, provided a running timer is called at least once every
  49 days. A negative PT counts as 0. ET never exceeds PT. Lowering PT
  below the elapsed time ends the timing at once. With PT = 0, TP never sets Q. A rising edge on the
  scan where a TP pulse ends starts a new pulse.
- CTU: R resets CV to 0; a rising edge of CU adds 1 up to the DINT maximum; Q is CV >= PV.
- CTD: LD loads PV into CV; a rising edge of CD subtracts 1 down to the DINT minimum;
  Q is CV <= 0.
- R and LD take priority over counting. SR is set dominant, RS is reset dominant.
- F_TRIG does not fire on the first scan when CLK is false.

## Component pins

A STRING pin is not reached by instructions: the program writes and reads the variable
bound to it. Before a run, the text of that variable is given to the component; the text
a component returns is copied into the variable, cut to its capacity, before the program.
A component has at most 2 STRING inputs and 2 STRING outputs.

A component instance has these pins, in this order: its inputs, `execute` (BOOL) if it
takes commands, its outputs, `busy` and `done` (BOOL) if it takes commands, then `valid`
(BOOL) and `error` (INT: 0 none, 1 start failed, 2 update failed, 3 timeout: a call ran too long or the service no longer answers, 4 no command from the scan).

## Validation

A program is refused, before any use, if:

- the magic, version, header size, total size or CRC is wrong, a section is truncated,
  data remains after the last section, or a padding or reserved byte is not 0;
- a count exceeds a limit, or a name or string breaks the rules above;
- a block is unknown or its version differs;
- a STRING pin is bound to a string that does not exist;
- an instruction is unknown, has a non-zero unused operand, or refers to an area, index,
  instance, pin or string that does not exist, writes a read-only area or a pin of the
  wrong direction, uses a STRING pin, or calls a component;
- a `JMP` or a `JZ` goes backward, to itself or outside the code;
- a `LOOP` does not go backward, goes outside the code, names a counter above 63, or
  shares its counter with another `LOOP`;
- the last instruction is not `END`;
- an instruction is unreachable;
- the stack underflows, exceeds the maximum depth, differs between two paths reaching
  the same instruction, or is not empty at an `END`.

The engine also computes an upper bound of the execution time (each instruction once,
plus, for each `LOOP`, the instructions from its target to itself as many times as its
limit) and refuses a program that would use more than its allowed share of the scan
period. The counters of the loops start at zero at each scan.
