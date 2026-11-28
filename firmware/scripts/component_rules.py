"""Components of a board profile: their manifests (component.json), resources and
parameters. See docs/components.md.

resolve() expects a profile that already matches the profile schema.
"""

import json
from pathlib import Path

import json_check

COMPONENTS = Path(__file__).resolve().parents[1] / "components"
MANIFEST_NAME = "component.json"
SCHEMA_PATH = COMPONENTS / "component.schema.json"

PULLS = {"none": "kNone", "up": "kUp", "down": "kDown"}
# Resources given as one pin: kind -> role of the pin.
PIN_KINDS = {
    "digitalIn": "input",
    "digitalOut": "output",
    "pwm": "output",
    "pulses": "output",
    "analog": "analog",
    "counter": "input",
    "interrupt": "input",
}
# Hardware units of the chip.
LIMITS = {"uart": 2, "pwm": 8, "pulses": 4, "counter": 4}
PWM_FREQUENCIES = 4  # timers of the chip
UART_KEYS = {"tx", "rx", "baud"}
BAUD_RANGE = range(300, 5_000_001)
I2C_ADDRESSES = range(0x08, 0x78)


def load_manifest(path):
    """The manifest, checked. Raises json_check.JsonError."""
    schema = json_check.load_schema(SCHEMA_PATH)
    manifest = json_check.load_json(path)
    errors = json_check.validate(manifest, schema, schema)
    if not errors:
        errors = _manifest_rules(manifest)
    if errors:
        raise json_check.JsonError("\n".join(f"{path}: {line}" for line in errors))
    return manifest


def _manifest_rules(manifest):
    errors = []
    names = ["type", "name"]
    for entry in manifest["resources"] + manifest["parameters"]:
        if entry["name"] in names:
            errors.append(f'the name "{entry["name"]}" is taken')
        names.append(entry["name"])
    for resource in manifest["resources"]:
        if resource["kind"] in ("spi", "pwm") and "hz" not in resource:
            errors.append(f'resource {resource["name"]}: "hz" is missing')
    booleans = {p["name"] for p in manifest["parameters"] if p["type"] == "bool"}
    for resource in manifest["resources"]:
        level = resource.get("level")
        if type(level) is dict and level["parameter"] not in booleans:
            errors.append(
                f'resource {resource["name"]}: no boolean parameter {level["parameter"]}'
            )
    for parameter in manifest["parameters"]:
        if "default" in parameter:
            problem = _value_problem(parameter, parameter["default"])
            if problem:
                errors.append(f'parameter {parameter["name"]}: default {problem}')
    return errors


def load_manifests(folders):
    """type -> manifest, for every component of the folders, with its folder under the
    key "folder". Folders whose name starts with "_" are models, not components. Raises
    json_check.JsonError."""
    manifests, places = {}, {}
    for folder in folders:
        for path in sorted(Path(folder).glob(f"*/{MANIFEST_NAME}")):
            if path.parent.name.startswith("_"):
                continue
            manifest = load_manifest(path)
            kind = manifest["type"]
            if kind != path.parent.name:
                raise json_check.JsonError(f'{path}: type "{kind}" differs from the folder name')
            if kind in places:
                raise json_check.JsonError(f"{path}: {kind} is given twice, also {places[kind]}")
            manifests[kind], places[kind] = {**manifest, "folder": path.parent}, path
    return manifests


def library_name(manifest):
    """Name of the PlatformIO library of a component. Raises json_check.JsonError."""
    path = manifest["folder"] / "library.json"
    try:
        library = json_check.load_json(path)
    except json_check.JsonError as error:
        raise json_check.JsonError(f"{path}: {error}") from error
    name = library.get("name") if type(library) is dict else None
    if type(name) is not str or not name:
        raise json_check.JsonError(f'{path}: "name" is missing')
    return name


def _value_problem(parameter, value):
    """Why the value does not suit the parameter, or None."""
    if parameter["type"] == "bool":
        return None if type(value) is bool else "must be true or false"
    if type(value) is not int:
        return "must be an integer"
    low = parameter.get("minimum", -2147483648)
    high = parameter.get("maximum", 2147483647)
    return None if low <= value <= high else f"must be between {low} and {high}"


class Resolver:
    """Walks the instances of a profile and gathers what they use."""

    def __init__(self, profile):
        self.errors = []
        self.pins = []  # (key path, GPIO number, role: "output", "analog" or "input")
        self.addresses = []  # (key path, (bus id, address), text)
        self.i2c = {bus["id"]: index for index, bus in enumerate(profile.get("i2cBuses", []))}
        self.spi = {bus["id"]: index for index, bus in enumerate(profile.get("spiBuses", []))}
        self.used = dict.fromkeys(LIMITS, 0)
        self.frequencies = set()  # of the PWM outputs

    def pin(self, where, value, role):
        if type(value) is not int or not 0 <= value <= 48:
            self.errors.append(f"{where}: must be a GPIO number")
            return 0
        self.pins.append((where, value, role))
        return value

    def keys(self, where, value, expected):
        if type(value) is not dict or set(value) != expected:
            self.errors.append(f"{where}: needs exactly {', '.join(sorted(expected))}")
            return False
        return True

    def take(self, where, kind):
        """The number of the hardware unit that this resource uses."""
        if kind not in LIMITS:
            return 0
        self.used[kind] += 1
        if self.used[kind] > LIMITS[kind]:
            self.errors.append(f"{where}: more than {LIMITS[kind]} {kind} on the board")
        return self.used[kind]

    def argument(self, where, resource, value):
        """The C++ expression that asks the chip for this resource."""
        kind = resource["kind"]
        unit = self.take(where, kind)
        if kind == "i2c":
            return self.i2c_argument(where, resource, value)
        if kind == "spi":
            if not self.keys(where, value, {"bus", "cs"}):
                return ""
            if value["bus"] not in self.spi:
                self.errors.append(f"{where}.bus: no SPI bus named {value['bus']}")
                return ""
            chip_select = self.pin(f"{where}.cs", value["cs"], "output")
            return f"resources.spi({self.spi[value['bus']]}, {chip_select}, {resource['hz']})"
        if kind == "uart":
            if not self.keys(where, value, UART_KEYS):
                return ""
            transmit = self.pin(f"{where}.tx", value["tx"], "output")
            receive = self.pin(f"{where}.rx", value["rx"], "input")
            baud = value["baud"]
            if type(baud) is not int or baud not in BAUD_RANGE:
                self.errors.append(f"{where}.baud: must be between 300 and 5000000")
                return ""
            return f"resources.serial({unit}, {transmit}, {receive}, {baud})"

        if kind == "pwm":
            self.frequencies.add(resource["hz"])
        pin = self.pin(where, value, PIN_KINDS[kind])
        pull = f"plc::BoardPull::{PULLS[resource.get('pull', 'none')]}"
        calls = {
            "digitalIn": f"inputPin({pin}, {pull})",
            "digitalOut": f"outputPin({pin}, {str(resource.get('level', False)).lower()})",
            "pwm": f"pwm({pin}, {resource.get('hz')})",
            "pulses": f"pulses({pin})",
            "analog": f"analog({pin})",
            "counter": f"counter({pin})",
            "interrupt": f"edges({pin}, {pull})",
        }
        return f"resources.{calls[kind]}"

    def i2c_argument(self, where, resource, value):
        if not self.keys(where, value, {"bus", "address"}):
            return ""
        if value["bus"] not in self.i2c:
            self.errors.append(f"{where}.bus: no I2C bus named {value['bus']}")
            return ""
        text = value["address"]
        try:
            address = int(text, 16) if type(text) is str and text.startswith("0x") else -1
        except ValueError:
            address = -1
        allowed = [int(entry, 16) for entry in resource.get("addresses", [])]
        if address not in I2C_ADDRESSES or (allowed and address not in allowed):
            self.errors.append(f"{where}.address: the component cannot be at {json.dumps(text)}")
            return ""
        self.addresses.append((f"{where}.address", (value["bus"], address), f"address {text}"))
        return f"resources.i2c({self.i2c[value['bus']]}, 0x{address:02X})"


def resolve(profile, manifests):
    """Returns (errors, instances, pin uses, I2C address uses).

    Each instance: {"name", "manifest", "arguments": C++ expressions}.
    """
    resolver = Resolver(profile)
    instances = []
    for index, given in enumerate(profile.get("components", [])):
        where = f"components[{index}]"
        manifest = manifests.get(given["type"])
        name = given["name"]
        if manifest is None:
            resolver.errors.append(f"{where}.type: no component named {given['type']}")
            continue

        resources = manifest["resources"]
        parameters = manifest["parameters"]
        known = {"type", "name"} | {entry["name"] for entry in resources + parameters}
        for key in given:
            if key not in known:
                resolver.errors.append(f'{where}: unknown key "{key}"')
        # The parameters first: a resource may depend on one. In the constructor, the
        # resources come first.
        values, settings = {}, []
        for parameter in parameters:
            key = parameter["name"]
            if key not in given and "default" not in parameter:
                resolver.errors.append(f'{where}: "{key}" is missing')
                continue
            value = given.get(key, parameter.get("default"))
            problem = _value_problem(parameter, value)
            if problem:
                resolver.errors.append(f"{where}.{key}: {problem}")
                continue
            values[key] = value
            # The lowest integer has no literal of its own.
            if type(value) is bool:
                settings.append(str(value).lower())
            else:
                settings.append("(-2147483647 - 1)" if value == -2147483648 else str(value))
        arguments = []
        for resource in resources:
            key = resource["name"]
            if key not in given:
                resolver.errors.append(f'{where}: "{key}" is missing')
                continue
            level = resource.get("level")
            if type(level) is dict:
                resource = {**resource, "level": values.get(level["parameter"], False)}
            arguments.append(resolver.argument(f"{where}.{key}", resource, given[key]))
        arguments += settings
        instances.append({"name": name, "manifest": manifest, "arguments": arguments})
    if len(resolver.frequencies) > PWM_FREQUENCIES:
        resolver.errors.append(
            f"components: more than {PWM_FREQUENCIES} different PWM frequencies"
        )
    return resolver.errors, instances, resolver.pins, resolver.addresses
