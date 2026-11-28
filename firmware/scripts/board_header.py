"""Turns a board profile into the C++ header that the firmware is built with.

prepare() is what the PlatformIO script pio_board.py calls.
"""

import re
from pathlib import Path
from typing import NamedTuple

import board_profile

HEADER_NAME = "generated_board.h"

PULLS = {"none": "kNone", "up": "kUp", "down": "kDown"}
EXPANDERS = {"tca9554": "kTca9554"}
# Set by the profile or the PlatformIO board, never by the build flags of an environment.
RESERVED_FLAGS = ("ARDUINO_USB_MODE", "ARDUINO_USB_CDC_ON_BOOT", "BOARD_HAS_PSRAM")
CONSOLE_DEFINES = {
    "usb": [("ARDUINO_USB_MODE", 1), ("ARDUINO_USB_CDC_ON_BOOT", 1)],
    "uart": [("ARDUINO_USB_CDC_ON_BOOT", 0)],
}


class BuildError(Exception):
    pass


class Prepared(NamedTuple):
    include_dir: Path  # holds the generated header
    defines: list  # (name, value) pairs for the compiler
    warnings: list


def _string(text):
    """A C string literal holding the UTF-8 bytes of any text."""
    parts = []
    for byte in text.encode("utf-8"):
        if byte in b'"\\?':  # "?" so that no trigraph can appear
            parts.append("\\" + chr(byte))
        elif 0x20 <= byte < 0x7F:
            parts.append(chr(byte))
        else:
            parts.append(f"\\{byte:03o}")
    return f'"{"".join(parts)}"'


def _boolean(value):
    return "true" if value else "false"


def _input(point):
    return (
        f"{_string(point['name'])}, {point['gpio']}, {_boolean(point.get('activeLow', False))}, "
        f"BoardPull::{PULLS[point.get('pull', 'none')]}, {point.get('filterMs', 0)}"
    )


def _output(point, expanders):
    if "gpio" in point:
        wiring = f"BoardOutputKind::kGpio, {point['gpio']}, 0, 0"
    else:
        index = expanders[point["expander"]]
        wiring = f"BoardOutputKind::kExpander, kNoPin, {index}, {point['channel']}"
    return (
        f"{_string(point['name'])}, {wiring}, {_boolean(point.get('activeLow', False))}, "
        f"{_boolean(point.get('safe', False))}"
    )


def render(profile):
    """The header of a profile that board_profile.check_file accepts."""
    lines = [
        f'// Generated at build time from the board profile "{profile["id"]}". Do not edit.',
        "#pragma once",
        "",
        "#include <plc/board.h>",
        "",
        "namespace plc::generated {",
        "",
    ]

    def array(kind, name, entries):
        """Defines the array and returns "pointer, count" for the profile."""
        if not entries:
            return "nullptr, 0"
        lines.append(f"inline constexpr {kind} {name}[] = {{")
        lines.extend(f"    {{{entry}}}," for entry in entries)
        lines.extend(["};", ""])
        return f"{name}, {len(entries)}"

    buses = profile.get("i2cBuses", [])
    expanders = profile.get("expanders", [])
    bus_index = {bus["id"]: index for index, bus in enumerate(buses)}
    expander_index = {entry["id"]: index for index, entry in enumerate(expanders)}

    inputs = array("BoardInput", "kInputs", [_input(p) for p in profile["inputs"]])
    outputs = array(
        "BoardOutput", "kOutputs", [_output(p, expander_index) for p in profile["outputs"]]
    )
    bus_list = array(
        "BoardI2cBus", "kI2cBuses", [f"{b['sda']}, {b['scl']}, {b['hz']}" for b in buses]
    )
    expander_list = array(
        "BoardExpander",
        "kExpanders",
        [
            f"BoardExpanderType::{EXPANDERS[e['type']]}, {bus_index[e['bus']]}, "
            f"0x{int(e['address'], 16):02X}"
            for e in expanders
        ],
    )
    buttons = array("BoardInput", "kButtons", [_input(p) for p in profile.get("buttons", [])])

    ethernet = "nullptr"
    if "ethernet" in profile:
        e = profile["ethernet"]
        lines.extend(
            [
                "inline constexpr BoardEthernet kEthernet = {",
                f"    {e['sck']}, {e['mosi']}, {e['miso']}, {e['cs']}, {e['int']}, "
                f"{e.get('reset', 'kNoPin')}, {e['phyAddress']},",
                "};",
                "",
            ]
        )
        ethernet = "&kEthernet"

    def optional_pin(part):
        return profile[part]["gpio"] if part in profile else "kNoPin"

    fields = [
        _string(profile["id"]),
        _string(profile["name"]),
        _boolean(profile["verified"] == "board"),
        inputs,
        outputs,
        bus_list,
        expander_list,
        ethernet,
        _boolean(profile.get("wifi", False)),
        optional_pin("statusLed"),
        optional_pin("buzzer"),
        _boolean(profile.get("buzzer", {}).get("activeLow", False)),
        buttons,
    ]
    lines.append("inline constexpr BoardProfile kBoard = {")
    lines.extend(f"    {field}," for field in fields)
    lines.extend(
        [
            "};",
            "",
            "static_assert(kBoard.inputCount <= kMaxBits && kBoard.outputCount <= kMaxBits,",
            '              "the board has more points than the engine");',
            "",
            "}  // namespace plc::generated",
            "",
        ]
    )
    return "\n".join(lines)


def board_mismatches(profile, board_get):
    """How the PlatformIO board departs from the profile. board_get(key, default)."""
    memory = profile["memory"]
    errors = []

    chip = board_get("build.mcu", "")
    if chip != profile["chip"]:
        errors.append(f"the profile needs a {profile['chip']}, the PlatformIO board has: {chip}")
    flash = board_get("upload.flash_size", "")
    if flash != f"{memory['flashMb']}MB":
        errors.append(
            f"the profile has {memory['flashMb']}MB of flash, the PlatformIO board: {flash}"
        )

    flags = board_get("build.extra_flags", [])
    flags = flags if isinstance(flags, str) else " ".join(flags)
    if "BOARD_HAS_PSRAM" not in (flag.removeprefix("-D") for flag in flags.split()):
        psram = "none"
    elif str(board_get("build.arduino.memory_type", "")).endswith("_opi"):
        psram = "octal"
    else:
        psram = "quad"
    if psram != memory["psramMode"]:
        errors.append(
            f"the profile has PSRAM mode {memory['psramMode']}, the PlatformIO board: {psram}"
        )
    return errors


def prepare(profile_id, board_get, build_dir, profiles=board_profile.PROFILES, build_flags=()):
    """Checks the chosen profile against the board and writes its header under build_dir.

    build_flags: those of the environment, as text or a list of texts.
    """
    flags = build_flags if isinstance(build_flags, str) else " ".join(build_flags)
    taken = [name for name in RESERVED_FLAGS if name in flags]
    if taken:
        raise BuildError(
            f"build_flags must not set or unset {', '.join(taken)}: "
            "the board profile and the PlatformIO board decide it"
        )
    if not re.fullmatch(r"[a-z][a-z0-9_]*", profile_id or ""):
        raise BuildError(
            "custom_board_profile of the environment must name a file of board-profiles/, "
            f'without ".json": "{profile_id}"'
        )
    path = Path(profiles) / f"{profile_id}.json"
    warnings = []
    try:
        errors = board_profile.check_file(path, warnings)
        if errors:
            raise BuildError("\n".join(errors))
        profile = board_profile.load_json(path)
    except board_profile.ProfileError as error:
        raise BuildError(str(error)) from error
    errors = board_mismatches(profile, board_get)
    if errors:
        raise BuildError("\n".join(f"{path}: {line}" for line in errors))

    include_dir = Path(build_dir) / "generated"
    header = include_dir / HEADER_NAME
    content = render(profile).encode("utf-8")
    try:
        # An unchanged header keeps its date: nothing is rebuilt for it.
        if not header.is_file() or header.read_bytes() != content:
            include_dir.mkdir(parents=True, exist_ok=True)
            header.write_bytes(content)
    except OSError as error:
        raise BuildError(f"{header}: cannot be written: {error.strerror}") from error
    return Prepared(include_dir, list(CONSOLE_DEFINES[profile["console"]]), warnings)
