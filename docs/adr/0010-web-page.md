# ADR-0010: the page served by the board

**Date**: 2026-11-28
**Status**: accepted. Tried in a browser on a PC, not on a board.

## Context
The board serves its own interface, without the Internet, to a browser that may open
several connections while the board keeps few of them
([network](../network.md#connections)).

## Decision
- The page is **one file**, with its style and its code inside, compressed. One request
  loads it.
- It is built from `web-editor/` **during the build of the firmware** and compiled into
  it. Building a firmware therefore needs Node.js. `custom_web_page = no` builds one
  without the editor, which says so.
- esbuild bundles the code. It is a development tool: nothing of it runs on the board.
- The content security policy allows the style and the code of this very file, by their
  hash, and requests to the board only.
- The token of a session is kept in the storage of the tab, and sent in a header: no
  cookie.

## Alternatives
- A built page kept in the repository, so that Node.js is not needed to flash: rejected,
  it can fall behind its sources and every change would carry a generated file.
- Several files: rejected, each one asks for a request and often a connection.
- A file system partition for the page: rejected, a second thing to flash, which may not
  match the firmware.
- A silent firmware without a page when Node.js is missing: rejected, found out only once
  on the board.

## Consequences
- The page and the API of a firmware always match.
- Updating the page means updating the firmware.
- The whole page is sent again at each load: nothing is cached.
