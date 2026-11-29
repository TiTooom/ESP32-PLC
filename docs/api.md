# Web API, version 1

The contract between the web interface and the board. The routes are in
`firmware/lib/services/` (`plc/api.h`) and are tested on a PC. The server of the chip
(`plc/esp32_web_server.h`) has been tried on an ESP32-S3-DevKitC-1 through its access
point. [The page](#the-page) uses it; it has been tried in a browser on a PC, **not yet
served by a board**.

## The page

`GET /` gives the web interface: one HTML file holding its style and its code
([ADR-0010](adr/0010-web-page.md)), built with the firmware from `web-editor/`.

- No login: it is the same for everybody and holds nothing of the board. It is served on
  the same networks as the API.
- Always compressed (`Content-Encoding: gzip`), whatever the request accepts.
- `Content-Security-Policy` allows its own style and code, by their hash, and requests to
  the board only. Also `Cache-Control: no-store`, `X-Content-Type-Options: nosniff`,
  `X-Frame-Options: DENY` and `Referrer-Policy: no-referrer`.
- The server reads 1024 bytes of request headers at most. A browser holding large cookies
  for the address of the board, left by another device, would be refused. What browsers
  send has not been measured on a board.
- Like any answer, the page must leave within 10 s, and the server sends one answer at a
  time. A slow reader delays the others, without a login, and a page near its budget of
  500 KB would not pass a slow link. To be measured on a board.

## General rules

- HTTP/1.1 without TLS, for trusted networks only. All paths of the API start with
  `/api/`.
- JSON in UTF-8. A request with a JSON body has `Content-Type: application/json` and
  holds **one flat object**: strings, `true`, `false` and whole numbers from 0 to
  4294967295. No nested value, no `null`, no repeated or unknown key. 1024 bytes at most.
- Binary bodies have `Content-Type: application/octet-stream`.
- After a login, requests carry `Authorization: Bearer <token>`. There is no cookie.
- `Host` must be an IPv4 address, with an optional port. `Origin`, when present, must be
  `http://` followed by `Host`. No cross-origin access is granted.
- The server answers only on the networks the web is served on
  ([network](network.md)): others are closed as soon as they connect. It keeps 4
  connections, 3 at most for one machine: a further one of that machine replaces the one
  it left quiet the longest. A client that vanished without closing is found out in about
  25 s. When the 4 are taken, a new one takes the place of the oldest, even if it is then
  refused. Whoever opens connections again and again can thus disturb the
  others, and slow ones delay them: the server answers one request at a time.
- A request must arrive, and its answer leave, within 10 s each.
- Answers are never cached (`Cache-Control: no-store`) nor framed by another page.
- Without a login, only the three routes marked "no" below can be used.

### Errors

An error has a body `{"error": "<code>"}`.

| Status | Code | Meaning |
|---|---|---|
| 400 | `bad_request` | body or value that cannot be read |
| 401 | `not_logged_in` | no session, or it has ended |
| 401 | `wrong_password` | at login |
| 403 | `forbidden` | this network, `Host` or `Origin` is refused, or the action is not allowed from here |
| 403 | `wrong_password` | former password, when changing it |
| 404 | `not_found` | unknown path, or nothing stored |
| 405 | `method` | wrong method for this path |
| 409 | `running` | the program runs, or a fault waits: stop and acknowledge first |
| 409 | `no_password`, `password_exists`, `damaged` | state of the account |
| 409 | `program_changed` | at a run: the board holds another program than the one named |
| 413 | `too_large` | |
| 415 | `content_type` | |
| 422 | `bad_password` | 8 to 64 bytes, no control character |
| 422 | `refused` | program or settings refused: see the other keys |
| 429 | `wait` | too many wrong passwords; `waitS` gives the seconds to wait |
| 500 | `write_failed`, `failed` | |
| 503 | `busy` | the scan did not answer |

## Trying it

From a computer joined to the access point of a new board (these exact commands have
not been tried; the same requests have, from a script):

```sh
B=http://192.168.4.1
curl $B/api/session
curl -H "Content-Type: application/json" -d '{"password":"choose-one-now"}' $B/api/password
T=token-of-the-answer
curl -H "Authorization: Bearer $T" $B/api/status
curl -X PUT -H "Authorization: Bearer $T" -H "Content-Type: application/octet-stream" \
     --data-binary @program.bin $B/api/program
curl -X POST -H "Authorization: Bearer $T" $B/api/run
curl -X POST -H "Authorization: Bearer $T" $B/api/stop
```

## Routes

| Method and path | Login | Request | Answer |
|---|---|---|---|
| `GET /api/session` | no | | `api` (1), `password` (`none`, `set`, `damaged`), `loggedIn` |
| `POST /api/password` | no | `password` | 201, `token` |
| `POST /api/login` | no | `password` | `token` |
| `POST /api/logout` | yes | | `{}` |
| `PUT /api/password` | yes | `current`, `next` | `{}`; every session ends |
| `GET /api/status` | yes | | see below |
| `GET /api/board` | yes | | `id`, `name`, `unit` (12 hexadecimal digits, one per chip), `verified`, `periodMs`, `inputs`, `outputs` (names in the order of `%I`, `%Q`), `ethernet`, `wifi` |
| `GET /api/catalog` | yes | | `blocks`, `components`: `key`, `version`, `type`, `pins` (`name`, `type`, `direction`); a component also has its `name` |
| `GET /api/log` | yes | | `uptimeMs`, `events` (`ms`, `event`, `detail`), oldest first, 32 at most |
| `POST /api/run` | yes | nothing, or `crc` | 202, `{}` |
| `POST /api/stop` | yes | | 202, `{}` |
| `POST /api/acknowledge` | yes | | 202, `{}` |
| `PUT /api/program` | yes | binary program, 32768 bytes at most | `{}` |
| `GET /api/project` | yes | | binary |
| `PUT /api/project` | yes | binary, 1 to 32768 bytes | `{}` |
| `GET /api/network` | yes | | settings, without any password |
| `PUT /api/network` | yes | settings to change | `{}` |
| `GET /api/station` | yes | | `autoStart` |
| `PUT /api/station` | yes | `autoStart` (boolean) | `{}` |

`POST /api/password` creates the first password. It is accepted only while the board has
none **and** has never been configured.

`POST /api/run`, `stop` and `acknowledge` only hand the request to the next scan: read
the status to see the result.

`POST /api/run` may name the program to start by `crc`, the check written in the header
of its binary ([program format](program-format.md)). The board then starts it only if it
is the one it holds, compared between two scans; else 409 `program_changed`. The web page
always names it. Without a body, whatever program the board holds starts.

The program is the one of [the program format](program-format.md). A refused one gives
`reason` (text) and `position`, and changes nothing. When a program cannot be saved
(`write_failed`), the program in flash is loaded again. On a board that had none, the new
one stays in memory: it can run, and a restart loses it.

The project is what the editor needs to show and change the program. The board keeps it
as it is. The source fingerprint in the program header is meant to tell whether both
match.

Writing a program, the project, the settings or the password needs the program to be
stopped.

`autoStart` takes effect at the next start of the board ([runtime](runtime.md#start-up)).

`GET /api/session` and `GET /api/status` do not keep a session alive, so a page that
refreshes itself still ends it after 30 minutes of inactivity.

### Status

| Key | Content |
|---|---|
| `state` | `STARTING`, `STOP`, `RUN`, `FAULT` |
| `fault`, `lastFault` | `code` (text, `no fault` if none), `instruction` |
| `faultCount` | |
| `program` | `present`, `crc` |
| `scan` | `lastUs`, `minUs`, `maxUs`, `scans`, `overruns`, `maxIntervalUs`, `lateScans` |
| `io` | `readFailures`, `writeFailures` |
| `inputs`, `outputs` | a string of `0` and `1`, in the order of the board |
| `network` | `plant` (`none`, `ethernet`, `wifi`), `hotspot`, `configured`, `confirmed` (the link in use, or any without one), `factoryHotspotPassword` |

The page should warn while `factoryHotspotPassword` is true.

### Network settings

Keys of both `GET` and `PUT`; a `PUT` changes only the keys it holds. The factory values
and the rules are in [network](network.md).

| Key | Type |
|---|---|
| `web` | `plant` or `hotspot` |
| `fallbackS`, `retryS` | number |
| `ethernet.enabled`, `ethernet.dhcp` | boolean |
| `ethernet.address`, `ethernet.mask`, `ethernet.gateway`, `ethernet.dns` | dotted address, empty for none |
| `wifi.enabled`, `wifi.dhcp` | boolean |
| `wifi.ssid` | string |
| `wifi.address`, `wifi.mask`, `wifi.gateway`, `wifi.dns` | dotted address, empty for none |
| `hotspot.ssid` | string |
| `wifi.password`, `hotspot.password` | string, `PUT` only |

`GET` also gives `configured`, `ethernet.confirmed`, `wifi.confirmed` and
`wifi.passwordSet`.

A `PUT` marks the board as configured. A refused one gives `reason` (`ssid`, `password`,
`address`, `mask`, `gateway`, `dns`, `delay`, `web`) and `part` (`ethernet`, `wifi`,
`hotspot`, `general`).

A change of the plant network (Ethernet, Wi-Fi or web access), and the first
configuration, end every session and
leaves both links **unconfirmed**: the access point stays open until somebody logs in
through the link in use, 5 s after the change at the earliest
([network](network.md#confirmation)). Send the answer before the interfaces change.

A catalog larger than an answer (32768 bytes, far more than the standard blocks and the
published boards need) is answered with 500 `failed`.

## Live values

A WebSocket at `/api/live`. **`Host` and `Origin` are not checked on it**: the server of
the chip does not show them. The network it comes by and the token of its message are what
admit. One view at a time: a new one replaces the former.

The page sends a flat JSON message:

| Key | Content |
|---|---|
| `token` | of a session |
| `watch` | addresses separated by spaces, 64 at most: `I0`, `Q3`, `M12`, `IW1`, `QW0`, `D17` |

A refused message closes the connection it came on; a view under way on another one goes
on. The board then sends, 10 times a
second at most:

```json
{"view": 2, "ms": 12345, "values": [1, 0, 42]}
```

`values` are in the order of `watch`. Bits are 0 or 1. Words and data cells are signed
32-bit numbers; a REAL is given by its bits. STRING variables cannot be watched yet.
`view` changes with each subscription. A frame that cannot be sent at once is skipped:
the scan never waits. The channel ends with its session, and when a new program has been
transferred.
