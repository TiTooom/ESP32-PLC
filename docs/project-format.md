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

## Programs and networks

A program has a `name`, a `language` (`ladder`; GRAFCET later) and its `networks`, 500
at most in a project. A network has:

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

Elements nest 32 levels at most; a project holds 4000 elements and coils at most.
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

## Operands and names

An operand is a text or a constant (number, `true`, `false`):

- the name of a variable;
- an address of the board: `%I0`, `%Q3`, `%IW0`, `%QW1`;
- a pin of a block instance: `LampDelay.Q`.

A contact takes a text that names a boolean.

Names of variables, programs and block instances start with a letter or `_`, hold
letters, digits and `_`, 47 characters at most, and are not `TRUE` or `FALSE`. Two names
that differ only by letter case are the same. A block instance appears once in the
project and does not share the name of a variable.

## Compilation

`web-editor/src/compiler/` turns a checked project into a
[program binary](program-format.md), with the standard blocks. **Components of a board
and STRING variables are not compiled yet.**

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
(from 0) and the path of the faulty value. The editor translates the codes.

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
| `tooComplex` | a network nests more than the engine can work out (compiler) |
| `tooLarge` | the program passes a limit of the [program format](program-format.md) (compiler) |
| `unknownBlock`, `unknownPin` | not in the catalog (compiler) |
| `powerPin` | the power input of a block is named among its pins (compiler) |
| `missingPin` | an input that is not boolean is not given (compiler) |
| `typeMismatch` | see Types (compiler) |
| `notReadable` | only the outputs of a block can be read (compiler) |
| `badCatalog` | the list of blocks given to the compiler cannot be read |
