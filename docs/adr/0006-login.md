# ADR-0006: login

**Date**: 2026-11-28
**Status**: accepted. Written and tested on a PC; not used by the firmware yet.

## Context
The web interface can send programs that drive outputs. It is served without TLS by a
microcontroller with little memory and computing power.

## Decision
- One administrator password. Only a salted PBKDF2-HMAC-SHA-256 hash is kept, computed
  by mbedTLS on the chip, behind an interface (`plc/crypto.h`).
- A damaged account file locks the web: it does not count as "no password". The reset by
  button is the way back.
- Sessions are random tokens kept in memory, bounded in number and in time, and void as
  soon as the password changes.
- Wrong passwords cost a fixed wait to the machine that sends them, and each network has a
  budget of them that refills with time.
- The reset by button restores the network settings before erasing the password.

## Alternatives
- A hash written for the project: rejected, the chip library is reviewed and uses the
  hardware.
- Treating a damaged file as no password: rejected, the next visitor would take the
  board.
- One count for each network: rejected, a single machine could keep the owner out for as
  long as it guessed.
- A count for each machine alone: rejected, changing address would give new guesses
  without limit.
- A lock that grows with each failure: rejected, anyone could keep the owner out for long.
- Sessions kept in flash: rejected, flash is not written during a run.

## Consequences
- PC tests do not check the cryptography itself, only how it is used.
- Whoever guesses from many addresses of the owner's network makes the owner wait too.
- Changing the password needs the program to be stopped, as every flash write.
