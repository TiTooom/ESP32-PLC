# ADR-0005: network access

**Date**: 2026-11-28
**Status**: accepted. Written: the connections, the settings, the choice of the links,
the login and the reset by button ([ADR-0006](0006-login.md)). Not written: the network
drivers and the web interface that would use them.

## Context
A new board must be reachable without any tool but a browser. It has no screen, and its
web interface can send programs that drive outputs.

## Decision
- A board that the user has not configured opens its own Wi-Fi access point, and serves
  the web there only. The factory password of that access point is the same on every
  board, published, and the user can change it. A board without Wi-Fi is the exception:
  it serves the web on Ethernet from the start.
- Once configured, the plant network (Ethernet first, then Wi-Fi) comes first. The
  access point opens when it is missing, and the board keeps looking for it. The user
  chooses to serve the web on the plant network or on the access point.
- A forgotten administrator password is cleared by holding the BOOT button for 10 s.
  The network settings are cleared too, the program is kept.
- There is no factory administrator password: the first visitor creates it.
- Without a login, nothing of the board can be read or changed.
- Only the services the user asks for run. They get connections in the order of the
  user's priority; one that does not fit leaves its place to a smaller one after it.

## Alternatives
- An access point password drawn for each board and printed on the console: rejected,
  it needs a serial console before the first use.
- A physical action (a button) required to create the administrator password: rejected,
  to keep the first use simple.
- The web on the plant network before any configuration: rejected, a new board would be
  open to the whole network.
- Ethernet and Wi-Fi at the same time: rejected, one plant network is enough.
- Live values readable without a login: rejected.

## Consequences
- **Until the user has created the administrator password, anyone who reaches the board
  can take it**, and the access point password does not keep anyone out until it is
  changed. A new board must be set up at once, away from untrusted people, before
  outputs are wired to anything that matters.
- On a board without Wi-Fi, a new board can be taken by anyone on its wired network.
- The web interface should say so while the factory password is unchanged.
- HTTP without TLS: for trusted networks only.
