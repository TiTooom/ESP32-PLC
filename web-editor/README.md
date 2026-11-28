# web-editor

Ladder editor served by the ESP32 (GRAFCET later). **Being written: there is no page
yet.**

## What exists

- `src/model/`: the [project format](../docs/project-format.md) and its check.
- `src/compiler/`: compiles a project into a
  [program binary](../docs/program-format.md): contacts, comparisons, series, parallels,
  coils, set and reset, and the standard blocks. Not yet: components, STRING.

The tests run those binaries on the engine of the firmware, built for the PC from
`../tests/cross/`: what the editor writes is judged by what will execute it. Random
networks, with and without blocks, are compared with a plain evaluation of the same
tree. The list of standard blocks is compared with that of the engine.

Planned next: the page served by the board, the ladder editor (grid first, drag and drop
later) and the live view, in English and French, for a PC first.

## Work on it

With Node.js 24 or later, from this folder:

```sh
npm install
npm test        # tests, with the test runner of Node
npm run check   # type check
```

The tests on the engine need `g++` (or the compiler named by the `CXX` variable); without
it they are reported as skipped. The engine is built into `build/` when it changed.

Node runs the TypeScript files as they are. The only dependencies are development tools:
TypeScript and the types of Node.
