# ADR-0009: web editor

**Date**: 2026-11-28
**Status**: accepted. Written: the project model, the compiler, the page and the editor
on a grid. Not yet: drag and drop.

## Context
The editor is a page served by the board: it works without the Internet, fits in 500 KB
compressed, and compiles the programs in the browser.

## Decision
- TypeScript without a large framework. Node runs the tests; the development tools are
  TypeScript and the types of Node, and a bundler once there is a page.
- A ladder network is a tree of series and parallel elements, not a grid of cells.
- Errors are codes; the page words them in English and French, the user choosing.
- Editing on a grid (a place, then an element) first; drag and drop later.
- For a PC first; a tablet if the resources of the board allow what it needs.

## Alternatives
- A grid of cells with vertical links as the stored form: rejected, it can hold wirings
  that mean nothing and needs to be analysed before it can be compiled.
- One language for the page: rejected, the project is published in English and its first
  user works in French.

## Consequences
- Whatever the editor shows or moves, what it saves can be compiled or is refused with a
  place.
- A wiring that is neither series nor parallel (a bridge) has to be written as two
  networks.
- Every text of the page exists twice.
