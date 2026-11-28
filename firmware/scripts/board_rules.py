"""Rules of a board profile that board-profiles/schema.json cannot express.

check() expects a profile that already matches the schema.
"""

from typing import NamedTuple


class Chip(NamedTuple):
    pins: frozenset  # GPIO numbers that exist
    flash: range
    octal_psram: range
    consoles: dict  # console kind -> its pins
    strapping: frozenset  # read at power-up
    driven_at_start: frozenset  # driven or pulled by the chip while it starts
    analog: range  # pins of the converter that works while Wi-Fi is on


CHIPS = {
    "esp32s3": Chip(
        pins=frozenset(range(0, 22)) | frozenset(range(26, 49)),
        flash=range(26, 33),
        octal_psram=range(33, 38),
        consoles={"usb": (19, 20), "uart": (43, 44)},
        strapping=frozenset({0, 3, 45, 46}),
        driven_at_start=frozenset({19, 20, 43}),  # native USB, UART0 boot messages
        analog=range(1, 11),  # ADC1
    ),
}

# 7-bit I2C addresses that each expander can be wired to.
EXPANDER_ADDRESSES = {
    "tca9554": (range(0x20, 0x28), range(0x38, 0x40)),  # TCA9554 and TCA9554A
}

BUS_PINS = ("sda", "scl")
SPI_PINS = ("sck", "mosi", "miso")
ETHERNET_PINS = ("sck", "mosi", "miso", "cs", "int", "reset")


def _pin_uses(profile):
    """Yields (key path, GPIO number, role) for every pin that the board uses."""
    for group, keys in (("i2cBuses", BUS_PINS), ("spiBuses", SPI_PINS)):
        for index, bus in enumerate(profile.get(group, [])):
            for key in keys:
                yield f"{group}[{index}].{key}", bus[key], "bus"
    for group, role in (("inputs", "input"), ("outputs", "output"), ("buttons", "button")):
        for index, point in enumerate(profile.get(group, [])):
            if "gpio" in point:
                yield f"{group}[{index}].gpio", point["gpio"], role
    ethernet = profile.get("ethernet", {})
    for key in ETHERNET_PINS:
        if key in ethernet:
            yield f"ethernet.{key}", ethernet[key], "bus"
    if "statusLed" in profile:
        yield "statusLed.gpio", profile["statusLed"]["gpio"], "led"
    if "buzzer" in profile:
        yield "buzzer.gpio", profile["buzzer"]["gpio"], "buzzer"


def _chip_refusal(profile, chip, pin):
    """Why the chip or its memory keeps this pin, or None."""
    if pin not in chip.pins:
        return f"GPIO {pin}: no such pin on {profile['chip']}"
    if pin in chip.flash:
        return f"GPIO {pin} is wired to the flash memory"
    if profile["memory"]["psramMode"] == "octal" and pin in chip.octal_psram:
        return f"GPIO {pin} is wired to the octal PSRAM"
    if pin in chip.consoles[profile["console"]]:
        return f"GPIO {pin} carries the {profile['console']} console"
    return None


def _role_refusal(chip, role, pin):
    """Why this pin cannot take this role, or None. Roles whose level at start-up
    matters: "output" and "buzzer"."""
    if role == "output" and pin in chip.strapping:
        return (
            f"GPIO {pin} is a strapping pin: an output there may be active at start-up, "
            "or change how the board starts"
        )
    if role in ("output", "buzzer") and pin in chip.driven_at_start:
        return f"GPIO {pin} is driven by the chip at start-up: it cannot be an output"
    if role == "analog" and pin not in chip.analog:
        return (
            f"GPIO {pin} is not an analog pin usable with Wi-Fi "
            f"({chip.analog.start} to {chip.analog.stop - 1})"
        )
    return None


def _check_pins(profile, component_pins, errors, warnings):
    chip = CHIPS[profile["chip"]]
    reserved = {}
    for index, entry in enumerate(profile.get("reservedPins", [])):
        where, pin = f"reservedPins[{index}]", entry["gpio"]
        if pin not in chip.pins:
            errors.append(f"{where}.gpio: GPIO {pin}: no such pin on {profile['chip']}")
        elif pin in reserved:
            errors.append(f"{where}.gpio: GPIO {pin} is already reserved by {reserved[pin][0]}")
        else:
            reserved[pin] = (where, entry["reason"])

    used = {}
    for where, pin, role in [*_pin_uses(profile), *component_pins]:
        refusal = _chip_refusal(profile, chip, pin) or _role_refusal(chip, role, pin)
        if refusal:
            errors.append(f"{where}: {refusal}")
        elif pin in reserved:
            errors.append(f"{where}: GPIO {pin} is reserved: {reserved[pin][1]}")
        elif pin in chip.strapping and role != "button":
            warnings.append(
                f"{where}: GPIO {pin} is a strapping pin: the level wired to it at "
                "power-up may change how the board starts"
            )
        if pin in used:
            errors.append(f"{where}: GPIO {pin} is already used by {used[pin]}")
        else:
            used[pin] = where


def _check_unique(entries, errors):
    """entries: (key path, value, text shown) that must all have different values."""
    seen = {}
    for where, value, shown in entries:
        if value in seen:
            errors.append(f"{where}: {shown} is already used by {seen[value]}")
        else:
            seen[value] = where


def _check_names(profile, errors):
    # Names that differ by case only would be confused by whoever writes a program.
    _check_unique(
        (
            (f"{group}[{index}].name", point["name"].lower(), f"name {point['name']}")
            for group in ("inputs", "outputs", "buttons", "components")
            for index, point in enumerate(profile.get(group, []))
        ),
        errors,
    )
    for group in ("i2cBuses", "spiBuses", "expanders"):
        _check_unique(
            (
                (f"{group}[{index}].id", entry["id"], f"id {entry['id']}")
                for index, entry in enumerate(profile.get(group, []))
            ),
            errors,
        )


def _check_expanders(profile, component_addresses, errors):
    buses = {bus["id"] for bus in profile.get("i2cBuses", [])}
    expanders = profile.get("expanders", [])
    for index, expander in enumerate(expanders):
        where = f"expanders[{index}]"
        if expander["bus"] not in buses:
            errors.append(f"{where}.bus: no I2C bus named {expander['bus']}")
        address = int(expander["address"], 16)
        if not any(address in allowed for allowed in EXPANDER_ADDRESSES[expander["type"]]):
            errors.append(
                f"{where}.address: a {expander['type']} cannot be at {expander['address']}"
            )
    _check_unique(
        [
            (
                f"expanders[{index}].address",
                (expander["bus"], int(expander["address"], 16)),
                f"address {expander['address']}",
            )
            for index, expander in enumerate(expanders)
        ]
        + list(component_addresses),
        errors,
    )

    # The scan drives the expanders: a component on their bus could make it wait.
    taken = {expander["bus"] for expander in expanders}
    for where, (bus, _), _ in component_addresses:
        if bus in taken:
            errors.append(
                f"{where.removesuffix('.address')}.bus: {bus} serves an expander of the "
                "board: components need another bus"
            )

    names = {expander["id"] for expander in expanders}
    driven = []
    for index, output in enumerate(profile["outputs"]):
        if "expander" not in output:
            continue
        where = f"outputs[{index}]"
        if output["expander"] not in names:
            errors.append(f"{where}.expander: no expander named {output['expander']}")
        driven.append(
            (
                f"{where}.channel",
                (output["expander"], output["channel"]),
                f"channel {output['channel']} of {output['expander']}",
            )
        )
    _check_unique(driven, errors)


def _check_memory(profile, errors):
    memory = profile["memory"]
    if (memory["psramMb"] == 0) != (memory["psramMode"] == "none"):
        errors.append('memory: no PSRAM means psramMb 0 and psramMode "none", both')


def check(profile, file_stem, component_pins=(), component_addresses=()):
    """Returns (errors, warnings) as readable lines. component_pins and
    component_addresses: what component_rules.resolve found."""
    errors, warnings = [], []
    if profile["id"] != file_stem:
        errors.append(f'id: "{profile["id"]}" differs from the file name "{file_stem}"')
    _check_memory(profile, errors)
    _check_names(profile, errors)
    _check_expanders(profile, component_addresses, errors)
    _check_pins(profile, component_pins, errors, warnings)
    return errors, warnings
