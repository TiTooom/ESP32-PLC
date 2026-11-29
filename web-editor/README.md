# web-editor

Web interface served by the ESP32: ladder and GRAFCET editor, transfer, run and stop,
live values, and the settings of the board. Tested in a browser on a PC with the web API
of the firmware behind; served by a DevKitC in first trials by hand.

## The editor

The project is listed on the left: its programs, its variables and the board. The chosen
one fills the middle; what is wrong is listed below and marked on the drawing.
The drawings take the width of the page: in ladder the coils stand at its right; a
narrow chart is drawn larger, in its middle.

The page of the **variables** gives each its name, type, address on the board, initial
value, retention, and what the network may do with it: hidden (the default), read, or
read and write (not for an input). No network service uses that last choice yet.

A project holds as many programs as wanted, each doing its own job; none is a main one.
All run at each scan, **from the first to the last**, and the last write of a variable
wins. The program shown in the list can be renamed, moved earlier or later, and removed.
A program is written in ladder (**L** in the list) or in GRAFCET (**G**): one button
above the list adds each kind.

Each part of the page has a **“?”** button: it opens a small window that explains it,
in the language of the page (tools and keys, conditions, blocks, actions, board commands,
network, password...). Nothing typed or selected is lost.

### Ladder

1. Choose a tool in the bar, or by its key: contact (C), normally closed contact (X),
   comparison (K), block (F), coil (B), negated coil (N), set (S), reset (R).
2. Click one of the points that appear. On the wire: before or after an element, or a
   whole parallel. Below an element: a branch around it; drag from below one element to
   below another for one branch around both.
3. Type the name on the element. A name that nothing declares can be created from there.

A tool is used once. Double click an element, or press Enter on it, to change it. Delete
removes the selection (shift and click selects several elements of a line), Escape gives
up, Ctrl+Z and Ctrl+Y undo and redo. The number of a rung shows its buttons: move,
delete. The wires are drawn by the editor: no wiring that means nothing can be made.

A parallel added on an empty place takes it: a wire is never put beside an element.

### GRAFCET

A new chart holds its initial step. Choose a tool in the bar, or by its key, then click
one of the points that appear:

| Tool | Key | Where | Effect |
|---|---|---|---|
| Step and transition | E | on a link | adds both, in the order that suits the place |
| Choice (OR) | O | beside a transition, or beside a choice | another way |
| Simultaneous (AND) | P | beside a step, or beside a parallel | another sequence running with it |
| Jump | J | at the end of a sequence or of a way | leads to a step |
| Action | A | beside a step | an action of this step |

Type the condition on the transition, such as `Start AND NOT Stop` or `2s/X1`
([syntax](../docs/project-format.md#conditions)); an action is a target and how it is
written. The links are drawn by the editor, and **only places that keep a chart in order
are offered**: steps and transitions go on alternating. Delete takes the selection away
with what has to leave with it (a step with its transition, a way left empty); a removal
that would break the chart is refused and said, and the editor names the steps a removal
took besides what was selected. A jump to a step that is gone is listed among the errors.
Giving a step another number renames it in the jumps and conditions that name it.

### Both

The program being written is kept **in the browser** ([access](../docs/access.md)):
clearing the data of the browser loses what was not transferred.

## Code boxes

The list on the left holds the [code boxes](../docs/code-boxes.md) under the programs; the
button beside the title adds one. The page of a box has:

- its name, its kind (function, block with memory, action) and its removal;
- its pins and memory values in a **table**;
- the **loop limit**: how often its loops may go back while the program runs
  ([code boxes](../docs/code-boxes.md#loops));
- its **code**, with numbered lines and colours, indented as in C: Enter keeps the
  indentation, a closing brace goes back, Tab and Shift+Tab move the selected lines,
  Escape leaves the field, and a button indents the whole code. What is wrong is listed
  under it by line and column; a click leads there. Leaving the field keeps what was
  typed;
- its **test bench**: set the inputs, then one scan, run, pause or restart, and read the
  outputs and memory values. The box runs alone, in the simulator. A time is typed in
  milliseconds or as in the code (`1m5s`).

A box is then chosen beside the block tool of the ladder, or called by an action of a
GRAFCET step (“Run a code box”). Renaming a box or one of its pins is followed by its
calls and its code. There is no export or import of boxes yet.

## Simulation

**Simulate** runs the program shown in the browser, with no board: a panel gives the
inputs of the board, to click, its outputs, and Run, Pause, One scan and Restart. The
drawing is lit as with a board, without the limit of 64 values. Nothing is sent to the
board. A change of the program starts it again; a program with errors cannot run.

The simulator (`src/sim/`) reads the very binary that the board would get and runs it as
the engine does: `machine.ts` is the virtual machine, `blocks.ts` the standard blocks,
`simulation.ts` the run, `panel.ts` the screen. The tests compare it with the engine of
the firmware on random programs and projects. It does not know the wiring, the duration
of a scan on the chip, a retained value, or a component, and analog inputs stay at zero.
It does not check a program as the board does: one that runs here may be refused as too
slow. Pause freezes the outputs as they are, while a stop of a board puts them at rest.

## The board

The top bar works the board ([ADR-0011](../docs/adr/0011-editor-and-board.md)):

- **Transfer** sends the program, then its source. A running board is stopped first and
  left stopped.
- **Run** and **Stop**; **Acknowledge** appears on a fault. Everything but Stop asks for a
  confirmation that names the board, and is refused if the board has changed since. Stop
  leaves at once, whatever the page is doing.
- **Read from the board** replaces the program shown by the one the board keeps; Undo
  gives the former one back.
- "Same as the board" or "Differs from the board" compares what would be sent with what
  runs. Only on the same program are the **live values** shown: what lets the power
  through is lit (the value of the element, whether the power reaches it or not), and the
  values of comparisons and block pins wired to variables are written.
- On a **chart**, the active steps are lit, a transition whose steps are all active is
  marked, its bar is lit while the condition is true, and an action is lit while its step
  is active and its target holds what it writes (never for what a deactivation does, nor
  while its condition is false). A condition that hangs on a time or on an edge is not
  lit: the board does not give them. The board watches 64 values: the steps of a chart
  come first, and a step beyond them is dimmed.
- After a stop, the drawing goes on showing the values the run ended with; the state of
  the board, at the top, says that nothing runs.

The page of the board holds its state and warnings, the network settings, the automatic
start (confirmed) and the change of password. Leaving it, by a logout or an end of the
session, empties every field and drops every question.

Not yet: moving an element by dragging it, components of a board, STRING, forcing,
export and import of a file. Large programs get slow: about
0.3 s for each action with 500 networks on a PC. Tablets have not been tried.

## What exists

- `src/model/`: the [project format](../docs/project-format.md) and its check;
  `condition.ts` reads the receptivities of GRAFCET.
- `src/grafcet/`: the chart editor. Without any screen: `edit.ts` changes a chart,
  `layout.ts` places its drawing and `watch.ts` reads the live values. On screen:
  `view.ts`, `draw.ts`, `popover.ts`.
- `src/compiler/`: compiles a project into a
  [program binary](../docs/program-format.md): contacts, comparisons, series, parallels,
  coils, set and reset, the standard blocks, GRAFCET charts
  ([ADR-0012](../docs/adr/0012-grafcet.md)) and [code boxes](../docs/code-boxes.md)
  ([ADR-0013](../docs/adr/0013-code-boxes.md),
  [ADR-0014](../docs/adr/0014-loops-while-running.md)). Not yet: components, STRING.
- `src/ladder/`: the editor and its ladder programs. Without any screen: `edit.ts` changes a network,
  `layout.ts` places its drawing, `zones.ts` the places a tool may go, `editor.ts` holds
  the project, the selection and the way back, `draft.ts` keeps it, `online.ts` works the
  board, `watch.ts` reads the live values. On screen: `view.ts` (the whole), `draw.ts`,
  `popover.ts`, `variables.ts`, `fields.ts`, `icons.ts` and `dom.ts`.
- `src/boxes/`: the page of a code box (`view.ts`), what the keys do in its code
  (`code_text.ts`) and its bench (`bench.ts`).
- `src/api/`: the client of the [web API](../docs/api.md), which checks what it reads, and
  the channel of the live values.
- `src/ui/`: the page, in English and French. `flow.ts` decides which screen is shown,
  `view.ts` draws it; `settings.ts` and `settings_view.ts` are the settings of the board.
  `help.ts` makes the “?” buttons and their windows, `help_text.ts` holds what they say:
  to be kept true when the page changes.
- `scripts/`: `page.ts` makes the single file of the page and its content security
  policy; `build.ts` writes them to `dist/`, as the build of the firmware asks;
  `preview.ts` serves the page on the PC.

The tests run the binaries of the compiler on the engine of the firmware, built for the
PC from `../tests/cross/`: what the editor writes is judged by what will execute it.
Random networks, with and without blocks, are compared with a plain evaluation of the
same tree, random charts with a plain evolution of their transitions, and the wires of random drawings with what their network joins. The list of
standard blocks is compared with that of the engine. The client and the screens are
tested against the web API of the firmware, built the same way. The built page is driven
in a browser without a window, with a mouse and a keyboard: a self-hold and a timer made
there, or a chart, run on the engine.

## Work on it

With Node.js 24 or later, from this folder:

```sh
npm ci            # the tools, as locked
npm test          # tests, with the test runner of Node
npm run check     # type check
npm run build     # the page, into dist/
npm run preview   # the page on http://127.0.0.1:8080/, with a board on the PC
```

- The tests on the engine and on the API, and the preview, need `g++` (or the compiler
  named by the `CXX` variable). Without it these tests are reported as skipped.
- The browser tests need Chrome, Edge or Chromium (or the program named by the `BROWSER`
  variable), and are skipped without one.
- The board of the preview keeps nothing: each start is a new board.

Node runs the TypeScript files as they are. The only dependencies are development tools:
TypeScript, the types of Node and the bundler esbuild.
