# web-editor

Web interface served by the ESP32: ladder editor (GRAFCET later). **Being written: a
program can be drawn and checked, not yet sent to the board.** Tried in a browser on a
PC, not yet served by a board.

## The editor

Click a place of a network, then add an element before it, after it or in parallel:
contact, comparison, block. Shift and click selects several elements of a line, and
"Select group" the parallel or the line around a place. On a coil, an added element is a
condition of that output alone. Networks, programs and variables are managed in the same
page; what is wrong is listed and marked on the drawing. Delete removes the selection,
Ctrl+Z and Ctrl+Y undo and redo.

The program is kept **in the browser**: clearing the data of the browser loses it. It
belongs to an address and a board profile, not to one board ([access](../docs/access.md)).
A parallel added on an empty place takes it: a wire is never put beside an element.

Not yet: sending, running and reading back the program, the live view, drag and drop,
components of a board, STRING, the outside access of a variable. Large programs get slow:
about 0.3 s for each action with 500 networks on a PC. Tablets have not been tried.

## What exists

- `src/model/`: the [project format](../docs/project-format.md) and its check.
- `src/compiler/`: compiles a project into a
  [program binary](../docs/program-format.md): contacts, comparisons, series, parallels,
  coils, set and reset, and the standard blocks. Not yet: components, STRING.
- `src/ladder/`: the editor. Without any screen: `edit.ts` changes a network,
  `layout.ts` places its drawing, `editor.ts` holds the project, the selection and the
  way back, `draft.ts` keeps it. On screen: `draw.ts`, `view.ts` and `dom.ts`.
- `src/api/`: the client of the [web API](../docs/api.md). It checks what it reads.
- `src/ui/`: the page, in English and French. `flow.ts` decides which screen is shown,
  `view.ts` draws it.
- `scripts/`: `page.ts` makes the single file of the page and its content security
  policy; `build.ts` writes them to `dist/`, as the build of the firmware asks;
  `preview.ts` serves the page on the PC.

The tests run the binaries of the compiler on the engine of the firmware, built for the
PC from `../tests/cross/`: what the editor writes is judged by what will execute it.
Random networks, with and without blocks, are compared with a plain evaluation of the
same tree, and the wires of random drawings with what their network joins. The list of
standard blocks is compared with that of the engine. The client and the screens are
tested against the web API of the firmware, built the same way. The built page is driven
in a browser without a window, with a mouse and a keyboard: a self-hold and a timer made
there run on the engine.

Planned next: program upload and the live view, for a PC first.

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
