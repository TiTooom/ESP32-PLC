# Project format, version 1

The source of a program: what the editor shows, saves and compiles into
[the program format](program-format.md). It is a JSON text. The types are in
`web-editor/src/model/project.ts`, the check in `project_check.ts`.

The editor sends it to the board as compact JSON compressed with **gzip**, 32768 bytes at
most, next to the program ([API](api.md#routes), [ADR-0011](adr/0011-editor-and-board.md)).
The board keeps these bytes as it receives them. Reading them back, the editor accepts
plain JSON too, gives up past 4 million bytes of text, and refuses a project made for
another board profile.

## Example

A motor that holds itself on, and a lamp that follows after a delay:

```json
{
  "format": 1,
  "name": "Self hold",
  "board": "esp32_s3_devkitc_1_n16r8",
  "variables": [
    { "name": "Start", "type": "BOOL", "address": "%I0" },
    { "name": "Stop", "type": "BOOL", "address": "%I1" },
    { "name": "Motor", "type": "BOOL", "address": "%Q0" },
    { "name": "Lamp", "type": "BOOL", "address": "%Q1" },
    { "name": "Delay", "type": "TIME", "initial": 2000 }
  ],
  "programs": [
    {
      "name": "Main",
      "language": "ladder",
      "networks": [
        {
          "logic": {
            "kind": "series",
            "items": [
              {
                "kind": "parallel",
                "branches": [
                  { "kind": "contact", "operand": "Start" },
                  { "kind": "contact", "operand": "Motor" }
                ]
              },
              { "kind": "contact", "operand": "Stop", "negated": true }
            ]
          },
          "outputs": [{ "kind": "coil", "target": "Motor" }]
        },
        {
          "logic": {
            "kind": "series",
            "items": [
              { "kind": "contact", "operand": "Motor" },
              { "kind": "block", "type": "TON", "name": "LampDelay", "pins": { "PT": "Delay" } }
            ]
          },
          "outputs": [{ "kind": "coil", "target": "Lamp" }]
        }
      ]
    }
  ]
}
```

## Project

| Key | Content |
|---|---|
| `format` | `1` |
| `name` | text |
| `board` | identifier of the [board profile](board-profile.md) |
| `variables` | shared by every program, 256 at most |
| `programs` | run in this order at each scan, 32 at most |
| `boxes` | optional: [code boxes](#code-boxes), 32 at most |

No other key is accepted, here or in any object below.

## Variables

| Key | Required | Content |
|---|---|---|
| `name` | yes | see Names |
| `type` | yes | `BOOL`, `INT`, `DINT`, `REAL`, `TIME` |
| `address` | no | a point of the board: `%I0` to `%I255`, `%Q0` to `%Q255` (BOOL), `%IW0` to `%IW63`, `%QW0` to `%QW63` (INT). One variable per address |
| `initial` | no | value at load; not for a variable with an address. TIME in milliseconds, 0 to 2147483647 |
| `retain` | no | kept through a stop and a restart ([runtime](runtime.md)); not with an address |
| `access` | no | from outside the board: `internal` (default), `read`, `readwrite` (not for an input) |
| `comment` | no | text |

A variable without an address is placed by the compiler. STRING variables will come with
the components.

## Programs

A program has a `name` and a `language`: `ladder`, with its `networks`, or `grafcet`,
with its `chart` (see [GRAFCET](#grafcet)). Programs of both languages share the
variables.

## Ladder networks

A ladder program holds `networks`, 500 at most in a project. A network has:

| Key | Content |
|---|---|
| `comment` | optional text |
| `logic` | the element that gives the power of the outputs |
| `outputs` | one coil at least |

### Elements

A network is a tree of series and parallel elements: no other wiring can be written.

| `kind` | Keys | Power |
|---|---|---|
| `contact` | `operand`, `negated` | passes while the operand is true (false if negated) |
| `compare` | `op` (`=`, `<>`, `<`, `<=`, `>`, `>=`), `left`, `right` | passes while the comparison holds |
| `block` | `type`, `name`, `pins` | given to the first boolean input of the block, taken from its first boolean output |
| `series` | `items` | through each item in turn; with no item, a wire |
| `parallel` | `branches` (two at least, none of them empty) | through any branch |

Elements nest 32 levels at most; a project holds 4000 elements, coils, parts of charts
and actions at most.
Characters at most: 1000 in a comment, 200 in the name of the project and of the board,
100 in an operand, 47 in the type of a block and the name of a pin; 16 pins in a block.

### Outputs

| `kind` | Keys | Effect |
|---|---|---|
| `coil` | `target`, `negated`, `when` | the target takes the power |
| `set` | `target`, `when` | the target becomes true while there is power |
| `reset` | `target`, `when` | the target becomes false while there is power |

`when` is an element: a further condition of this output alone. A target is a boolean
variable or output.

## GRAFCET

A chart is a list of parts, from top to bottom, following IEC 60848. The links are not
written: the order of the parts and their branches make them.

```json
{
  "name": "Cycle",
  "language": "grafcet",
  "chart": [
    { "kind": "step", "number": 0, "initial": true },
    { "kind": "transition", "condition": "Start AND NOT Stop" },
    { "kind": "step", "number": 1, "actions": [
      { "kind": "continuous", "target": "Motor" },
      { "kind": "continuous", "target": "Lamp", "when": "2s/X1" }
    ] },
    { "kind": "transition", "condition": "Stop" },
    { "kind": "jump", "step": 0 }
  ]
}
```

| `kind` | Keys | Meaning |
|---|---|---|
| `step` | `number` (0 to 999), `initial`, `actions`, `comment` | a state of the sequence |
| `transition` | `condition`, `comment` | leads from the steps before it to those after it |
| `choice` | `branches` | one sequence or another: divergence and convergence in OR |
| `parallel` | `branches` | sequences that run together: divergence and convergence in AND |
| `jump` | `step` | leads to this step instead of what would come next |

A chart holds as many steps as wanted within 128 in a project; their numbers are unique
in the project. A choice or a parallel holds 2 to 16 branches, 8 levels deep at most.

### Order of the parts

- The chart begins with a step. **One** of its steps is marked `initial`, outside any
  parallel: a second one would run the chart twice over, or leave the end of a parallel
  waiting for ever.
- Steps and transitions alternate. A step is followed by a transition or a choice; a
  transition by a step, a parallel or a jump.
- Each branch of a **choice** begins with a transition and ends with a transition, which
  leads to the step after the choice, or with a jump. A choice whose branches all jump
  has nothing after it.
- A **parallel** stands between two transitions: the first one enters the first step of
  every branch, the second one waits for all their last steps. Each branch begins and
  ends with a step.
- The chart ends with a step, with a jump, or with a choice whose branches all jump.
- A **jump** stays in its chart, and in its branch of a parallel: it can neither enter
  nor leave sequences that run together.

### Actions

16 at most for a step. A target is a boolean variable or output.

| `kind` | Keys | Effect |
|---|---|---|
| `continuous` | `target`, `when` | the target is true while one of its steps is active and its condition (`when`, optional) holds, false otherwise |
| `set` | `target`, `on` | the target becomes true when the step is activated or deactivated (`on`: `activation`, `deactivation`) |
| `reset` | `target`, `on` | the same, false |
| `call` | `type`, `name`, `pins`, `on` | runs the instance `name` of the [code box](#code-boxes) `type` at each scan while the step is active, or once with `on` |

In one chart, a target is either held by continuous actions or written by set and reset;
a variable on a point of the board and the address of that point are one target.
A delayed action has the condition `2s/X1` (step 1 active for 2 s), a limited one
`NOT 2s/X1`.

### Conditions

The condition of a transition (its receptivity) and of an action is a text of 200
characters at most. Keywords and names ignore the case of letters.

| Form | True |
|---|---|
| `Start`, `%I0`, `Delay.Q`, `X3` | while the boolean is true; `X3` while step 3 is active |
| `1`, `TRUE`, `0`, `FALSE` | always, never |
| `RE(a)`, `FE(a)` | for one scan, when `a` becomes true, becomes false |
| `2s/X3` | once step 3 has been active for 2 s |
| `Count >= 5`, `Delay.ET < 500ms` | while the comparison holds (see [Types](#types)) |
| `NOT a`, `a AND b`, `a XOR b`, `a OR b`, `(a)` | `NOT` binds first, then `AND`, `XOR`, `OR` |

A time is written with `h`, `m` or `min`, `s` and `ms`, largest first: `1m30s`, `1.5s`,
`T#2s`. Parentheses and `NOT` nest 16 levels at most; a condition that mixes `OR`, `XOR`
and `AND` at many levels may pass the stack of the engine before that (`tooComplex`).

### Evolution

Each chart evolves **once at each scan**, in the order of the programs:

1. The edges (`RE`, `FE`) are read from the values as the chart finds them.
2. The first scan of a run activates the initial steps, and clears no transition.
3. Every transition whose steps are all active and whose condition holds is cleared,
   all of them judged on the same situation.
4. Their steps are left, then the steps they lead to are entered: a step left and entered
   in the same scan **stays active**, with its time, and is not activated again.
5. The actions of deactivation are done, then those of activation, then the continuous
   ones.

- No search for a stable situation: a transition just reached is judged at the next scan.
  A fleeting step lasts one scan and its actions are done.
- Two branches of a choice whose conditions hold together are both taken, as the standard
  says: write conditions that exclude each other.
- The time of a step starts when the chart that reads it sees the step active: at once
  in its own chart; for a step of a program that runs later, at the next scan.
- On the first scan of a run, a value already true counts as a rising edge, as with
  `R_TRIG`. Only an action can see it: no transition is cleared on that scan.
- The edge of a step is seen one scan after its activation.
- A stop forgets the situation: a run starts from the initial steps. Steps are not
  retained.
- The last write of a variable wins, as between networks: a chart that holds a target
  writes it at each scan, active or not.

## Code boxes

A box is used by its name: as a `block` element of a network, or by a `call` action of a
step. Its language is in [code boxes](code-boxes.md).

| Key | Content |
|---|---|
| `name` | see Names; not the name of a standard block |
| `kind` | `function`, `block` or `action` |
| `pins` | each with `name`, `type` (`BOOL`, `INT`, `DINT`, `REAL`, `TIME`), `direction` (`in`, `out`, `memory`) and, for a memory value, an optional `initial`. 16 inputs and outputs and 32 values at most. A pin name is not a keyword of the language |
| `code` | text, 4000 characters at most |
| `loopLimit` | optional, 1 to 10000: how many times a loop that is not written out may go back; 100 without it |

## Operands and names

An operand is a text or a constant (number, `true`, `false`):

- the name of a variable;
- a step: `X` and its number, read only;
- an address of the board: `%I0`, `%Q3`, `%IW0`, `%QW1`;
- a pin of a block instance: `LampDelay.Q`.

A contact takes a text that names a boolean.

Names of variables, programs and block instances start with a letter or `_`, hold
letters, digits and `_`, 47 characters at most, and are not `TRUE` or `FALSE`. Two names
that differ only by letter case are the same. A block instance appears once in the
project and does not share the name of a variable. While a step `3` exists, `X3` names it
alone: no variable nor instance takes that name.

## Compilation

`web-editor/src/compiler/` turns a checked project into a
[program binary](program-format.md), with the standard blocks and the code boxes of the
project. **Components of a board and STRING variables are not compiled yet.**

- Each call of a code box is written out in place; its pins, memory and local values
  take data cells. The boxes that no program uses are judged too.
- In a chart, the calls made once come with the set and reset actions of the same moment;
  those that run while their step is active come after the continuous actions.
- Each step and each chart takes a data cell, as do the transitions, the edges and the
  activity that set and reset follow. Each time read by the conditions of a chart takes a
  `TON` block, one for the same time of the same step. Steps are not symbols of the
  binary.
- Programs run in their order, networks in theirs. The power of a network is worked out
  once, then given to each output in turn; a `when` is worked out when its output comes.
- Set makes the target true while there is power, reset makes it false; the last output
  that writes a target wins.
- A variable with an address is that point of the board. Without one, a boolean takes a
  memory bit; a boolean that starts true, and every other type, takes a data cell.
  Retained variables come first in each area.
- Each variable becomes a symbol of the binary, with its name and access.
- The 8-byte fingerprint of the binary is a hash of the project written as compact JSON:
  it tells whether a program and a project match, whatever the layout of the file.
- Given the points of a board, an address it does not have is refused. No board has
  analog points yet.
- The compiler does not work out how long a program takes: the board refuses one too slow
  for its scan period ([runtime](runtime.md)).

### Blocks

The compiler knows the blocks of the catalog of the board ([API](api.md#routes)); the
standard ones are in [the program format](program-format.md#standard-blocks-version-1).

- The power at the left of a block goes into its **first boolean input**, and the power
  after it comes from its **first boolean output**, whatever series or parallels surround
  it. Every block is called at each scan, with or without power.
- The other pins are named in `pins`, whatever the case. A boolean input left open stays
  false; every other input must be given. An output is written into the variable or the
  output point named; the power input is never named.
- A pin of an instance can be read (`LampDelay.ET`) if it is an output. Before its block
  in the program, it still holds the value of the former scan.
- A parallel that holds blocks keeps the power of its start in a memory bit that no
  variable uses.

### Types

| Where | Accepted |
|---|---|
| contact | BOOL |
| BOOL pin | BOOL variable or pin, `true`, `false` |
| INT pin | INT, whole constant from -32768 to 32767 |
| DINT pin | INT, DINT, whole constant of 32 bits |
| TIME pin | TIME, whole constant from 0 (milliseconds) |
| REAL pin | REAL, a number constant that a REAL holds |
| output of a block | a variable of the same type; an INT output may also go to a DINT |
| comparison | two values of the same kind: whole numbers (INT, DINT), REAL, TIME, or BOOL with `=` and `<>` only. A constant takes the kind of the other side |

Nothing else is converted.

## Errors

The check and the compiler give a list, 100 errors at most, each with a code, the program, the network
of a ladder program (from 0) and the path of the faulty value, such as
`chart[2].condition` in a chart. The editor translates the codes.

| Code | Meaning |
|---|---|
| `notJson` | the text cannot be read |
| `badFormat` | unknown format version |
| `badShape` | a value is missing or of the wrong form |
| `unknownKey` | |
| `tooMany`, `tooDeep` | a limit is passed |
| `badName`, `duplicateName` | |
| `badType` | unknown variable type |
| `badAddress`, `duplicateAddress` | |
| `badInitial`, `badRetain`, `badAccess` | |
| `badLanguage` | |
| `badElement` | unknown element, coil or comparison |
| `badOperand` | |
| `unknownName` | no variable nor instance of that name |
| `emptyBranch` | a branch of a parallel is a wire: it would always pass the power |
| `notBoolean` | a boolean is needed |
| `notWritable` | an input or a pin cannot be written by a coil |
| `noSuchPoint` | the board has no such input or output (compiler) |
| `notSupported` | components of the board are not compiled yet (compiler) |
| `tooComplex` | a network or a chart nests more than the engine can work out (compiler) |
| `tooLarge` | the program passes a limit of the [program format](program-format.md) (compiler) |
| `unknownBlock`, `unknownPin` | not in the catalog (compiler) |
| `powerPin` | the power input of a block is named among its pins (compiler) |
| `missingPin` | an input that is not boolean is not given (compiler) |
| `typeMismatch` | see Types (compiler) |
| `notReadable` | only the outputs of a block can be read (compiler) |
| `badCatalog` | the list of blocks given to the compiler cannot be read |
| `badSequence` | a part of a chart is not where it may be |
| `badStep` | a step number is not a whole number from 0 to 999 |
| `duplicateStep` | two steps have the same number |
| `unknownStep` | no step has this number |
| `badJump` | a jump enters or leaves sequences that run together |
| `noInitialStep` | no step of a chart is initial |
| `badInitialStep` | a second initial step in a chart, or one inside a parallel |
| `conflictingAction` | a target is both held by continuous actions and set or reset |
| `badCondition` | a condition cannot be read |
| `badSyntax`, `badLoop`, `badSwitch`, `badBreak`, `badCall`, `divisionByZero` | in the code of a box: see [code boxes](code-boxes.md#what-can-go-wrong). Such an error names the `box`, the `line` and the `column` |
