# Network

The share of the connections (`firmware/lib/core/`), the settings, the choice of the
links and the driver that applies it (`firmware/lib/services/`) are tested on a PC. The
Wi-Fi and Ethernet code is in `firmware/lib/esp32/`. **On a board, only the access
point and the web through it have been tried** (ESP32-S3-DevKitC-1): not Ethernet, nor
joining a Wi-Fi network, nor the filter between networks. The choices behind are in [ADR-0005](adr/0005-network-access.md) and
[ADR-0008](adr/0008-chip-network.md).

## Links

`plc/link_policy.h` decides which interfaces run and where the web is served, and
`plc/link_driver.h` makes the interfaces follow. All of this is set through the web
interface ([API](api.md#network-settings)).

The **plant network** is the one the user's site provides, by Ethernet or by Wi-Fi. The
**access point** is the Wi-Fi network the board opens itself (hotspot).

### Before the first configuration

Only the access point runs, and the web is served there only. A cable plugged into the
board is not used. A board without Wi-Fi always has Ethernet and the web on it instead,
even if Ethernet is disabled in its settings.

### Once configured

| Web access chosen | Access point | Web served on |
|---|---|---|
| plant network (factory choice) | open while the link in use is not confirmed, then opens without the plant network | the plant network; the access point while it is open |
| access point | always open | the access point only; the plant network serves the other services |

- The plant network comes first. Ethernet comes before Wi-Fi: Wi-Fi is joined only
  without Ethernet.
- The access point opens after 30 s without the plant network (5 to 600 s), at start-up
  as after a loss. A network that comes back for less than 10 s does not start this delay
  again: a link that comes and goes ends up opening the access point. It opens at once if
  no plant interface is enabled.
- It closes once the plant network has been there for 10 s and nobody is connected to
  it, or after 5 minutes if somebody stays.
- The plant network is looked for all the time. A cable is seen when plugged. Wi-Fi is
  tried continuously while the access point is closed. While it is open, tries disturb
  its visitors: one try of 15 s, then a pause of 60 s (10 to 3600 s), of 5 minutes at
  least while somebody is connected to the access point.
- New settings do not close an open access point by themselves, so the result can be
  seen from it.

### Confirmation

New network settings are not trusted until somebody has logged in through the plant
network: a fixed address that is well formed but wrong for the site would otherwise close
the access point on a board nobody can reach.

Ethernet and Wi-Fi are confirmed **apart**: a login through one says nothing of the
other. The access point stays open while the link in use has not been confirmed, or while
none has been. A board that falls back on a link nobody has tried opens its access point
at once. The confirmation is saved with the settings, when the program is not running.

### Driver

- New settings are applied 1 s after they are saved: the answer leaves first. Only the
  interfaces whose settings changed start again.
- An interface that cannot start is tried again every 5 s.
- Without a name, the access point is called `ESP32-PLC-` followed by four digits of the
  address of the board. Its address is `192.168.4.1`.
- A request is told to come from the access point or from the plant network by the
  address the board was reached at.
- **The board is not a router.** An IPv4 packet that is not sent to the interface it came
  by is dropped, so nothing passes between the access point and the plant network, in
  either direction. An interface still without an address takes only broadcasts and the
  answers of an address server. The ESP-IDF libraries are built to forward: the firmware filters at
  link time (`--wrap=ip4_input`). **To be checked on a board.**
- A plant network that gives the board an address in `192.168.4.0/24`, the subnet of the
  access point, is stopped at once, reported on the console, and tried again 60 s later.
- The Wi-Fi driver stays on once started, also when no Wi-Fi network is joined and the
  access point is closed.

## Connections

The platform has a fixed number of sockets (16 on the ESP32-S3 libraries used here).
Services ask for them according to their configuration. `planConnections`
(`plc/connection_budget.h`) decides who is served:

1. Some sockets are kept for the system. How many has not been measured.
2. The web is served first. It cannot be disabled.
3. The other services follow, in the order of priority chosen by the user.
4. A service gets all it asked for, or nothing.
5. A service after a refused one is still served if what is left holds it.
6. A service asking for no socket is disabled: it is neither served nor refused.

The result gives the sockets available, requested and used, and the refused service of
highest priority.

| Result | Meaning |
|---|---|
| fits | every enabled service is served |
| over budget | at least one service is refused |
| no room for the web | nothing is served |
| invalid request | no socket for the web, or more than 8 other services: none of those is served, the web is if it fits |

At start-up the firmware asks for the web only: 4 clients and 3 sockets of the server,
with 3 kept for the system. The other services are not written, so no configuration is
checked against the budget yet.

## Settings

`plc/network_settings.h`. The settings are kept in one file of the flash.

| Part | Setting | Factory value |
|---|---|---|
| General | configured by the user | no |
| | web access: plant network or access point | plant network |
| | Ethernet and Wi-Fi each confirmed by a login | no |
| | delay before the access point opens | 30 s |
| | pause between two Wi-Fi tries | 60 s |
| Ethernet (if the board has it) | enabled | yes |
| | address | given by the network (DHCP) |
| Wi-Fi network to join | enabled | no |
| | name, password | empty |
| | address | given by the network (DHCP) |
| Access point of the board | name | empty: made by the board |
| | password | `esp32plc` |

**The factory password of the access point is the same on every board and is public.
Change it.**

Check, before saving and after reading:

- Delay before the access point opens: 5 to 600 s. Pause between tries: 10 to 3600 s.
- Names: at most 32 bytes, no control character. An enabled Wi-Fi network needs a name.
- Wi-Fi password: empty (open network) or 8 to 63 printable ASCII characters. The
  64-digit hexadecimal key is not accepted.
- Access point password: 8 to 63 printable ASCII characters. It cannot be empty.
- Fixed address of an enabled interface: a usable address outside `192.168.4.0/24` (the
  access point), neither the first nor the last of its subnet; a mask of ones followed by zeros, with room for two machines;
  a gateway (optional) in the same subnet; a DNS server (optional) with a usable address.

| Reading | Result |
|---|---|
| no file | factory values |
| valid file | its values |
| unreadable, damaged or invalid file | factory values, reported as damaged |

A save replaces the file as a whole: a power cut leaves the old settings or the new
ones. It writes to flash, so it must never happen during a run. **Passwords are stored in
clear**: anyone who can read the flash of the board can read them.
