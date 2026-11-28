"""Checks board profiles: structure against board-profiles/schema.json, then board_rules.

Usage: python firmware/scripts/board_profile.py [profile or folder ...]
Standard library only. Without arguments, checks every published profile.
"""

import json
import re
import sys
from pathlib import Path

import board_rules

PROFILES = Path(__file__).resolve().parents[2] / "board-profiles"
SCHEMA_NAME = "schema.json"
MAX_BYTES = 64 * 1024

# The part of JSON Schema that this script applies. Any other rule is refused, so that
# no rule of the schema is silently ignored.
ANNOTATIONS = {"$schema", "title", "description"}
RULES = {
    "$ref", "$defs", "type", "const", "enum", "oneOf",
    "properties", "required", "additionalProperties",
    "items", "maxItems",
    "minimum", "maximum", "minLength", "maxLength", "pattern",
}
TYPES = {"object": dict, "array": list, "string": str, "integer": int, "boolean": bool}
REFERENCE_PREFIX = "#/$defs/"


class ProfileError(Exception):
    pass


def _unique_keys(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ProfileError(f'key "{key}" is given twice')
        result[key] = value
    return result


def _refuse_constant(name):
    raise ProfileError(f"{name} is not a JSON value")


def load_json(path):
    try:
        with open(path, "rb") as stream:
            data = stream.read(MAX_BYTES + 1)
        if len(data) > MAX_BYTES:
            raise ProfileError(f"file too large (limit: {MAX_BYTES} bytes)")
        return json.loads(
            data.decode("utf-8-sig"),
            object_pairs_hook=_unique_keys,
            parse_constant=_refuse_constant,
        )
    except OSError as error:
        raise ProfileError(f"cannot be read: {error.strerror}") from error
    except UnicodeDecodeError as error:
        raise ProfileError("not UTF-8 text") from error
    except RecursionError as error:
        raise ProfileError("values nested too deeply") from error
    except ValueError as error:
        raise ProfileError(f"invalid JSON: {error}") from error


def check_schema(schema):
    """Raises ProfileError if the schema holds a rule that validate() does not apply."""
    definitions = schema.get("$defs", {})

    def walk(node, where):
        unknown = sorted(set(node) - RULES - ANNOTATIONS)
        if unknown:
            raise ProfileError(f"schema {where}: unsupported rule {', '.join(unknown)}")
        if "type" in node and node["type"] not in TYPES:
            raise ProfileError(f"schema {where}: unsupported type {node['type']}")
        if "additionalProperties" in node and node["additionalProperties"] is not False:
            raise ProfileError(f"schema {where}: additionalProperties must be false")
        if "$ref" in node:
            ignored = sorted(set(node) & RULES - {"$ref", "$defs"})
            if ignored:
                raise ProfileError(f"schema {where}: {', '.join(ignored)} next to $ref")
            reference = node["$ref"]
            name = reference.removeprefix(REFERENCE_PREFIX)
            if name == reference or name not in definitions:
                raise ProfileError(f"schema {where}: unknown reference {reference}")
        for key in ("properties", "$defs"):
            for name, child in node.get(key, {}).items():
                walk(child, f"{where}/{key}/{name}")
        if "items" in node:
            walk(node["items"], f"{where}/items")
        for index, child in enumerate(node.get("oneOf", [])):
            walk(child, f"{where}/oneOf/{index}")

    walk(schema, "#")


def load_schema():
    schema = load_json(PROFILES / SCHEMA_NAME)
    check_schema(schema)
    return schema


def _same(value, expected):
    # In Python 1 == 1.0 == True: the type must match too.
    return type(value) is type(expected) and value == expected


def validate(value, node, schema, where=""):
    """Returns every way value departs from the schema node, as readable lines."""
    label = where or "profile"
    if "$ref" in node:
        target = schema["$defs"][node["$ref"].removeprefix(REFERENCE_PREFIX)]
        return validate(value, target, schema, where)
    if "type" in node and type(value) is not TYPES[node["type"]]:
        return [f"{label}: must be of type {node['type']}"]
    if "const" in node and not _same(value, node["const"]):
        return [f"{label}: must be {json.dumps(node['const'])}"]
    if "enum" in node and not any(_same(value, option) for option in node["enum"]):
        options = ", ".join(json.dumps(option) for option in node["enum"])
        return [f"{label}: must be one of {options}"]

    errors = []
    if "oneOf" in node:
        results = [validate(value, child, schema, where) for child in node["oneOf"]]
        matches = sum(not result for result in results)
        if matches != 1:
            errors.append(f"{label}: must match exactly one allowed form, matches {matches}")
            if matches == 0:
                errors.extend(dict.fromkeys(line for result in results for line in result))

    if isinstance(value, dict):
        properties = node.get("properties", {})
        for name in node.get("required", []):
            if name not in value:
                errors.append(f'{label}: "{name}" is missing')
        for name, child in value.items():
            inside = f"{where}.{name}" if where else name
            if name in properties:
                errors.extend(validate(child, properties[name], schema, inside))
            elif node.get("additionalProperties") is False:
                errors.append(f'{label}: unknown key "{name}"')
    elif isinstance(value, list):
        if "maxItems" in node and len(value) > node["maxItems"]:
            errors.append(f"{label}: more than {node['maxItems']} items")
        elif "items" in node:
            for index, child in enumerate(value):
                errors.extend(validate(child, node["items"], schema, f"{where}[{index}]"))
    elif isinstance(value, str):
        if len(value) < node.get("minLength", 0):
            errors.append(f"{label}: shorter than {node['minLength']} characters")
        if "maxLength" in node and len(value) > node["maxLength"]:
            errors.append(f"{label}: longer than {node['maxLength']} characters")
        # The whole text must match: "$" alone would accept a final line break.
        if "pattern" in node and not re.fullmatch(node["pattern"], value):
            errors.append(f"{label}: does not match {node['pattern']}")
    elif type(value) is int:
        if "minimum" in node and value < node["minimum"]:
            errors.append(f"{label}: below {node['minimum']}")
        if "maximum" in node and value > node["maximum"]:
            errors.append(f"{label}: above {node['maximum']}")
    return errors


def check_file(path, warnings=None):
    """Returns the errors of one profile, empty when it is accepted.

    Warnings, which do not refuse the profile, are added to the list when one is given.
    """
    try:
        profile = load_json(path)
    except ProfileError as error:
        return [f"{path}: {error}"]
    schema = load_schema()
    errors = validate(profile, schema, schema)
    if not errors:
        errors, notes = board_rules.check(profile, Path(path).stem)
        if warnings is not None:
            warnings.extend(f"{path}: warning: {line}" for line in notes)
    return [f"{path}: {line}" for line in errors]


def profile_files(folder):
    return sorted(path for path in Path(folder).glob("*.json") if path.name != SCHEMA_NAME)


def main(arguments):
    paths = []
    for argument in arguments or [PROFILES]:
        path = Path(argument)
        paths.extend(profile_files(path) if path.is_dir() else [path])
    if not paths:
        print("no profile to check", file=sys.stderr)
        return 1
    warnings = []
    try:
        errors = [line for path in paths for line in check_file(path, warnings)]
    except ProfileError as error:
        errors = [str(error)]
    if warnings:
        print("\n".join(warnings), file=sys.stderr)
    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    print(f"{len(paths)} profiles accepted")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
