"""Turns a board profile into the C++ header that the firmware is built with.

prepare() is what the PlatformIO script pio_board.py calls.
"""

import re
from pathlib import Path
from typing import NamedTuple

import board_profile
import component_rules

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
    libraries: list  # of the components, which the build must be told to include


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


def _components(instances):
    """The function that builds the components and gives them to the host."""
    lines = [
        f"inline constexpr size_t kComponentCount = {len(instances)};",
        "",
        "// Builds the components of the board with the resources of the chip and adds",
        "// them to the host. Once, at start-up. False if one was not added.",
        "inline bool addComponents(ComponentHost& host, ComponentResources& resources)",
        "{",
        "    bool added = true;",
    ]
    for index, instance in enumerate(instances):
        arguments = ", ".join(instance["arguments"])
        # Braces, so that a component without argument is not read as a function.
        lines.append(
            f"    static {instance['manifest']['class']} component{index}{{{arguments}}};"
        )
        lines.append(
            f"    added = host.add({_string(instance['name'])}, component{index}) && added;"
        )
    lines.extend(
        [
            "    static_cast<void>(host);",
            "    static_cast<void>(resources);",
            "    return added;",
            "}",
            "",
        ]
    )
    return lines


def render(profile, instances=()):
    """The header of a profile that board_profile.check_file accepts, with the instances
    that component_rules.resolve found in it."""
    headers = sorted({instance["manifest"]["header"] for instance in instances})
    lines = [
        f'// Generated at build time from the board profile "{profile["id"]}". Do not edit.',
        "#pragma once",
        "",
        "#include <plc/board.h>",
        "#include <plc/component_host.h>",
        "#include <plc/resources.h>",
        "",
        *[f"#include <{header}>" for header in headers],
        *([""] if headers else []),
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
    spi_buses = array(
        "BoardSpiBus",
        "kSpiBuses",
        [f"{b['sck']}, {b['mosi']}, {b['miso']}" for b in profile.get("spiBuses", [])],
    )

    ethernet = "nullptr"
    if "ethernet" in profile:
        e = profile["ethernet"]
        lines.extend(
            [
                "inline constexpr BoardEthernet kEthernet = {",
                f"    {e['sck']}, {e['mosi']}, {e['miso']}, {e['cs']}, "
                f"{e.get('int', 'kNoPin')}, {e.get('reset', 'kNoPin')}, {e['phyAddress']}, "
                f"{e.get('spiHost', 2)},",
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
        spi_buses,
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
            *_components(instances),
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


def prepare(
    profile_id,
    board_get,
    build_dir,
    profiles=board_profile.PROFILES,
    build_flags=(),
    component_dirs=None,
):
    """Checks the chosen profile against the board and writes its header under build_dir.

    build_flags: those of the environment, as text or a list of texts. component_dirs:
    the folders that hold the components; firmware/components if None.
    """
    folders = component_dirs or [component_rules.COMPONENTS]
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
        errors = board_profile.check_file(path, warnings, folders)
        if errors:
            raise BuildError("\n".join(errors))
        profile = board_profile.load_json(path)
        manifests = component_rules.load_manifests(folders)
        instances = component_rules.resolve(profile, manifests)[1]
        libraries = sorted(
            {component_rules.library_name(instance["manifest"]) for instance in instances}
        )
    except board_profile.ProfileError as error:
        raise BuildError(str(error)) from error
    errors = board_mismatches(profile, board_get)
    if errors:
        raise BuildError("\n".join(f"{path}: {line}" for line in errors))

    include_dir = Path(build_dir) / "generated"
    header = include_dir / HEADER_NAME
    content = render(profile, instances).encode("utf-8")
    try:
        # An unchanged header keeps its date: nothing is rebuilt for it.
        if not header.is_file() or header.read_bytes() != content:
            include_dir.mkdir(parents=True, exist_ok=True)
            header.write_bytes(content)
    except OSError as error:
        raise BuildError(f"{header}: cannot be written: {error.strerror}") from error
    defines = list(CONSOLE_DEFINES[profile["console"]])
    return Prepared(include_dir, defines, warnings, libraries)
