# ADR-0007: web API and flash writes

**Date**: 2026-11-28
**Status**: accepted. Written and tested on a PC; no server uses it yet.

## Context
The web interface must read and change a running controller from another task, on a chip
where a flash write stalls the processor, with untrusted requests and little memory.

## Decision
- The routes are plain code that turns a request into an answer, apart from any socket
  ([the API](../api.md)).
- One web task owns the account, the sessions, the network settings and the links.
- Only the scan task writes to flash. The web task hands it each write and each new
  program, one job at a time, between two cycles; they are refused during a run.
- Live values are copied by the scan into a buffer without lock, 10 times a second at
  most.
- Request bodies are one flat JSON object, read in place by a small parser of the
  project. The token travels in a header, never in a cookie.
- `Host` must be a numeric address.
- Without an administrator password, no program starts by itself, and the reset by button
  stops the program before it erases.
- New settings of the plant network stay unconfirmed, with the access point open, until a
  login through the link in use. Ethernet and Wi-Fi are confirmed apart.

## Alternatives
- A mutex around the storage, written by both tasks: rejected, a write could start during
  a run.
- A JSON library: rejected, the requests are small and flat, and the parser allocates
  nothing.
- A session cookie: rejected, it would need protection against requests of other sites.
- Confirming new settings by any request: rejected, a page still open would confirm them
  over the former address.

## Consequences
- A program that runs cannot be changed, nor the password or the settings: stop first.
- The web task waits for the scan, one second and two periods at most for it to take a
  job.
- The web server needs buffers of 32 KB for the programs, projects and answers.
- A board reached by a name (not planned yet) would be refused.
