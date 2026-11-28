# ADR-0008: network and web server on the chip

**Date**: 2026-11-28
**Status**: accepted. On a board, the access point, the server and the live channel have
been tried; Ethernet, the Wi-Fi station and the packet filter have not.

## Context
The decisions about links, login and routes are portable code. The chip must open the
interfaces and serve the requests without disturbing the scan cycle.

## Decision
- Wi-Fi and Ethernet use the Arduino libraries; the server is `esp_http_server` of
  ESP-IDF, with its WebSocket support.
- The chip code moves bytes and starts interfaces. Which network a request came by is
  told from the address the board was reached at, in portable code.
- Network events, the web task and the server run on core 0; the scan keeps core 1.
- One lock serialises the web task and the server around the API. Answers are sent
  without it; new settings are applied 1 s after they are saved.
- The server closes at once a connection from a network that is not served, bounds those
  of one machine, and cuts a transfer that lasts more than 10 s.
- No packet passes from one interface to another: the libraries forward, so received
  packets are filtered at link time.
- The Wi-Fi driver stays on once started.
- Random numbers come from CTR_DRBG, seeded at start-up from the entropy source of the
  boot loader, before the radio is used.
- The radio settings are never stored by the Wi-Fi driver; the radio is started once,
  from core 0, before the scan.
- One live channel. A fixed address of the plant network in `192.168.4.0/24` is refused.

## Alternatives
- Libraries rebuilt without forwarding: rejected for now, it changes the pinned build of
  the platform.
- A third-party asynchronous web server: rejected, one more dependency for what the chip
  library does.
- Telling the networks apart by the address of the client: rejected, two networks may use
  the same subnet.
- The hardware random generator alone: rejected, it is weak with the radio off.

## Consequences
- About 24 KB more static internal RAM, and 64 KB of buffers, in external RAM when the
  board has it. Memory use while serving has not been measured.
- A slow client delays the other requests, up to the time limits of the server.
- Whether `Host` and `Origin` reach the live channel depends on the build of the server:
  in this one they do not, and the token alone protects it.
- The interrupt of the Ethernet chip and its task are not tied to a core.
