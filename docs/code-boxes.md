# Code boxes

A code box is a block written by the user, for logic and calculation. It has named,
typed pins, declared in a table, and a code in a language close to C. The editor compiles
it into the instructions of the virtual machine of the engine: nothing is added to the
firmware. Hardware and communications stay with [components](components.md).

The format of a box in a project is in [the project format](project-format.md#code-boxes).
The compiler is in `web-editor/src/compiler/` (`box_language.ts`, `box_code.ts`,
`boxes.ts`).

## Kinds

| Kind | Runs | Values between two runs |
|---|---|---|
| `function` | each time it is called | none: it has no memory value, and its outputs start from zero at each run |
| `block` | each time it is called | outputs and memory values are kept |
| `action` | only while it is activated | kept, as for a block |

Every use of a box is an **instance** with its own name and its own values. A `memory`
value starts at its initial value when a run starts; it is not retained.

## Calling a box

**In a ladder network**, a box is a block:

- an `action` runs while it has power, and passes that power on;
- a `function` or a `block` runs at each scan. The power goes into its first boolean
  input and comes out of its first boolean output. Without a boolean output, the box
  passes the power on; with a boolean output and no boolean input, the power before it is
  dropped.

A boolean input left open is false; every other input must be given. An output may be
written into a variable, and is read anywhere as `Instance.pin`.

**In a GRAFCET**, a step calls a box with an action: at each scan while the step is
active, or once when it is activated or deactivated. No power goes into a box there: a
boolean input that the call does not name is false, every other input must be named.

## The language

```c
// Hysteresis: level, high, low are inputs; pump is an output of a block.
if (level > high) {
    pump = true;
} else if (level < low) {
    pump = false;
}
```

The code reads and writes the pins and memory values of its box, and its own local
values. **It does not reach the variables of the project nor the addresses of the board**:
what it needs comes through its pins, so that a box can be used anywhere.

Keywords are lower case; names ignore the case of letters. `//` and `/* */` are comments.
4000 characters at most.

### Types

| Type | Pin type | Values |
|---|---|---|
| `bool` | BOOL | `true`, `false` |
| `int` | INT | -32768 to 32767 |
| `dint` | DINT | 32 bits, written constants up to 2147483647 (or in hexadecimal, `0x7FFF`) |
| `real`, `float` | REAL | 32-bit floating point: `2.5`, `.5`, `1e-3`, `1.5f` |
| `time` | TIME | milliseconds: `500ms`, `2s`, `1m30s` |

- Whole numbers are **worked out on 32 bits** and bounded to the limits of an `int` when
  stored in one. Operations on `dint` wrap around.
- A wider value does not go into a narrower one without a cast: `(int) total`,
  `(dint) speed`, `(real) count`, `(time) delay`, `(bool) flags`. A REAL cast to a whole
  number is rounded to the nearest, halves away from zero; one beyond the limits of a
  `dint` stops the program with a fault (a constant is refused when compiling).
- A whole number may be given where a REAL is wanted. A whole constant may be given
  where a time is wanted.
- A time is added to or taken from a time, multiplied or divided by a whole number, and
  compared with a time.

### Statements

| Form | |
|---|---|
| `int n;`, `real r = 0.5;`, `int a, b = 2;` | local values, zero at first; a name hides no other |
| `const int N = 8;` | a value that is never changed, given at once |
| `a = b;`, `a += b;` (`-=`, `*=`, `/=`, `%=`), `a++;`, `--a;` | change a value; not an input |
| `a &= b;`, `a \|= b;`, `a ^= b;` | of booleans only; both sides are worked out |
| `if (c) ... else if (d) ... else ...` | `c` and `d` are `bool` |
| `switch (n) { case 1: ... break; default: ... }` | see Switch |
| `break;`, `continue;` | leave a loop or a switch; go on with the next turn of a loop |
| `for (int i = 0; i < 10; i++) ...` | see Loops |
| `{ ... }` | a group |

There is no `while`, `do`, `return`, bit operator, pointer, array, text nor function of
your own. Unlike in C, names ignore the case of letters.

### Switch

As in C: the value is a whole number, each `case` has its own constant (a number or a
`const`), there is one `default` at most, and a case without `break` goes on into the next
one. Nothing stands before the first case. A local value declared in a case is known in
that case only.

### Expressions

From the tightest: `! - +` and casts; `* / %`; `+ -`; `< <= > >=`; `== !=`; `&&`; `||`;
`? :`. As in C, `&&`, `||` and `? :` work out only what decides.

Built-in functions: `abs(x)`, `min(a, b)`, `max(a, b)`, `limit(low, value, high)`.

### Loops

A loop is a `for` over an `int` or a `dint` whose start, limit and step are **constants**
(or variables of loops around it), which goes towards its limit and turns 1000 times at
most. The compiler writes it out turn by turn: the program stays one that always ends. It
gives up (`tooLarge`) on loops that would take more than 50000 turns and statements in
all, even if they write nothing.
The variable of a loop cannot be changed in its body.

## What can go wrong

Refused when compiling, with the line and the column in the box:

| Code | Meaning |
|---|---|
| `badSyntax`, `notSupported` | the text cannot be read, or C that boxes do not have |
| `unknownName`, `duplicateName`, `notWritable` | names |
| `typeMismatch`, `notBoolean`, `badCall` | types and values of a function |
| `badLoop` | a loop that does not meet the rules above |
| `badSwitch` | a case without its own constant whole value, or a second `default` |
| `badBreak` | `break` outside a loop and a switch, `continue` outside a loop |
| `divisionByZero` | a divisor written as zero |
| `tooDeep`, `tooMany`, `tooComplex`, `tooLarge` | limits: nesting 32, text, stack of the engine, size of the program |

A division by zero that happens **while running**, a REAL result that is not a finite
number, or a REAL too large for the whole number it is cast to, stops the program with a
fault: the outputs go to rest ([runtime](runtime.md)).
A program whose worst-case duration does not suit the scan period is refused by the
board.

## Limits

32 boxes in a project, 16 inputs and outputs and 32 values in all for a box. Each
instance costs one data cell for each of its values and local values, out of 512; each
call writes the whole code of the box into the program, out of 4000 instructions.
