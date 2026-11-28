# Access: password, sessions and reset

Who may use the web interface. The logic is in `firmware/lib/services/` and is tested on
a PC with a stand-in for the hashing. The chip code (`firmware/lib/esp32/`: mbedTLS and
the random generator) was tried on an ESP32-S3-DevKitC-1: password, logins, refusals,
restart and reset by button. The quality of the random numbers and the duration of a
hash have not been measured.

The choices behind are in [ADR-0006](adr/0006-login.md).

## Password

There is one administrator password and no user name.

| | |
|---|---|
| Length | 8 to 64 bytes, no control character |
| Factory value | none: the first visitor creates it |
| Kept in flash | a random salt of 16 bytes and a PBKDF2-HMAC-SHA-256 hash, 10 000 iterations |

The password itself is never written. The number of iterations is kept with the hash. Its
duration on a chip has not been measured.

| Account file | State | Effect |
|---|---|---|
| absent, or erased | no password | one may be created, if the board was never configured |
| valid | password set | login needed |
| unreadable, damaged, or storage unavailable | damaged | nobody can log in or create a password; only the reset by button clears it |

A flash partition that cannot be mounted is **formatted** ([runtime](runtime.md)). The
account, the network settings and the program are then gone: the board is a new one, which
the first visitor of its access point can take.

Creating, changing and erasing the password write to flash: never during a run.

## Sessions

A login opens a session, named by a random token of 32 hexadecimal characters.

- 4 sessions at most. A fifth login ends the one left unused the longest.
- A page that only refreshes the status does not keep its session alive.
- A change of the plant network ends every session ([API](api.md#network-settings)).
- A session ends after 30 minutes without a request, and 12 hours after its login.
- Changing or erasing the password ends every session, the caller's too.
- Sessions are kept in memory: a restart ends them all.
- The page keeps the token in the storage of its tab (`sessionStorage`): it survives a
  reload and ends with the tab, unless the browser restores a closed tab. Logging out
  forgets it, even without an answer of the board; the page then says that the session
  still lives there.
- The page asks the board for its status every 2 s. After a change of network, the token
  goes to whatever answers at the same address, until the page is told it is no session
  there. Part of trusting the network.

The program being written in the editor is kept by the browser (`localStorage`). It
stays after a logout, and whoever uses that browser can read it there. Two tabs of the
editor write over one another: the last change wins.

It is kept for the **address** of the page and the identifier of the **board profile**,
not for one board:

- reached at another address (access point, then plant network), a board shows another
  program, or an empty one;
- two boards of the same profile reached at the same address, as through their access
  points, show the same program.

## Wrong passwords

Counted for each machine (its IPv4 address) and for each network (the access point and
the plant network apart).

- **Machine:** after 5 wrong passwords, each further attempt must wait 30 s after the
  latest wrong one. A right password clears its count, as do 15 minutes without a wrong
  one. 8 machines are remembered on each network.
- **Network:** 20 wrong passwords at once, whatever the machines, then one more every
  6 s. A right password gives back what its machine had used.
- Attempts made while waiting are refused without checking the password and do not delay
  the end. Giving a wrong former password when changing it counts too.
- The counts are kept in memory: a restart clears them.

One machine that keeps guessing does not slow the others down. **Somebody who guesses
from many addresses can keep every user of that network waiting**, for as long as they go
on. Guessing from one network never locks the other out.

## Reset by button

For a forgotten password or an unusable network setting. Holding the button for 10 s
stops the program, puts the network settings back to factory values and erases the
password. The program is kept, and does not start by itself while there is no password.
The choice of automatic start is kept too.

- The button is the one named `BOOT` in the board profile. Hold it once the board has
  started, not while it powers up. On some development boards a serial monitor may hold
  the same pin low: this has not been checked.
- The button must first be seen released: one that is stuck, or held at start-up, does
  nothing.
- The network settings are reset first. If that fails, the password stays.
- Erasing is not wiping: the former hash and Wi-Fi password may remain in unused parts of
  the flash.

## Limits

- HTTP without TLS: passwords and tokens travel in clear. For trusted networks only.
- Until the password exists, anyone who reaches the board can create it
  ([ADR-0005](adr/0005-network-access.md)).
- The hashing is far weaker than what a PC or a server would use, to stay usable on a
  microcontroller. Whoever reads the flash can try passwords much faster than the board:
  choose a long one.
- The hardware generator of the ESP32 gives true random numbers only while the radio is
  on. Salts and tokens come from a generator (CTR_DRBG) seeded at start-up from the
  entropy source of the boot loader. Its quality has not been measured.
- A crash may write the memory of the tasks to flash (core dump), secrets included.
