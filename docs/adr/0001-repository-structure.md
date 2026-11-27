# ADR-0001: repository structure

**Date**: 2026-11-27
**Status**: accepted

## Context
The tool combines embedded firmware, a web interface and board descriptions.

## Decision
One folder per part: `firmware/`, `board-profiles/`, `web-editor/`, `tests/`, `docs/`.

## Consequences
- Adding a board only touches `board-profiles/`.
- The contract between editor and engine is documented in `docs/`.
