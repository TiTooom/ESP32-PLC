"""Strict JSON files, checked against a part of JSON Schema. Standard library only."""

import json
import re

MAX_BYTES = 64 * 1024

# The part of JSON Schema that this module applies. Any other rule is refused, so that
# no rule of a schema is silently ignored.
ANNOTATIONS = {"$schema", "title", "description"}
RULES = {
    "$ref", "$defs", "type", "const", "enum", "oneOf",
    "properties", "required", "additionalProperties",
    "items", "maxItems",
    "minimum", "maximum", "minLength", "maxLength", "pattern",
}
TYPES = {"object": dict, "array": list, "string": str, "integer": int, "boolean": bool}
REFERENCE_PREFIX = "#/$defs/"


class JsonError(Exception):
    pass


def _unique_keys(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise JsonError(f'key "{key}" is given twice')
        result[key] = value
    return result


def _refuse_constant(name):
    raise JsonError(f"{name} is not a JSON value")


def load_json(path):
    """The content of the file. Raises JsonError."""
    try:
        with open(path, "rb") as stream:
            data = stream.read(MAX_BYTES + 1)
        if len(data) > MAX_BYTES:
            raise JsonError(f"file too large (limit: {MAX_BYTES} bytes)")
        return json.loads(
            data.decode("utf-8-sig"),
            object_pairs_hook=_unique_keys,
            parse_constant=_refuse_constant,
        )
    except OSError as error:
        raise JsonError(f"cannot be read: {error.strerror}") from error
    except UnicodeDecodeError as error:
        raise JsonError("not UTF-8 text") from error
    except RecursionError as error:
        raise JsonError("values nested too deeply") from error
    except ValueError as error:
        raise JsonError(f"invalid JSON: {error}") from error


def check_schema(schema):
    """Raises JsonError if the schema holds a rule that validate() does not apply."""
    definitions = schema.get("$defs", {})

    def walk(node, where):
        unknown = sorted(set(node) - RULES - ANNOTATIONS)
        if unknown:
            raise JsonError(f"schema {where}: unsupported rule {', '.join(unknown)}")
        if "type" in node and node["type"] not in TYPES:
            raise JsonError(f"schema {where}: unsupported type {node['type']}")
        if "additionalProperties" in node and node["additionalProperties"] is not False:
            raise JsonError(f"schema {where}: additionalProperties must be false")
        if "$ref" in node:
            ignored = sorted(set(node) & RULES - {"$ref", "$defs"})
            if ignored:
                raise JsonError(f"schema {where}: {', '.join(ignored)} next to $ref")
            reference = node["$ref"]
            name = reference.removeprefix(REFERENCE_PREFIX)
            if name == reference or name not in definitions:
                raise JsonError(f"schema {where}: unknown reference {reference}")
        for key in ("properties", "$defs"):
            for name, child in node.get(key, {}).items():
                walk(child, f"{where}/{key}/{name}")
        if "items" in node:
            walk(node["items"], f"{where}/items")
        for index, child in enumerate(node.get("oneOf", [])):
            walk(child, f"{where}/oneOf/{index}")

    walk(schema, "#")


def load_schema(path):
    schema = load_json(path)
    check_schema(schema)
    return schema


def _same(value, expected):
    # In Python 1 == 1.0 == True: the type must match too.
    return type(value) is type(expected) and value == expected


def validate(value, node, schema, where="", root="value"):
    """Returns every way value departs from the schema node, as readable lines. root
    names the whole value in those lines."""
    label = where or root
    if "$ref" in node:
        target = schema["$defs"][node["$ref"].removeprefix(REFERENCE_PREFIX)]
        return validate(value, target, schema, where, root)
    if "type" in node and type(value) is not TYPES[node["type"]]:
        return [f"{label}: must be of type {node['type']}"]
    if "const" in node and not _same(value, node["const"]):
        return [f"{label}: must be {json.dumps(node['const'])}"]
    if "enum" in node and not any(_same(value, option) for option in node["enum"]):
        options = ", ".join(json.dumps(option) for option in node["enum"])
        return [f"{label}: must be one of {options}"]

    errors = []
    if "oneOf" in node:
        results = [validate(value, child, schema, where, root) for child in node["oneOf"]]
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
                errors.extend(validate(child, properties[name], schema, inside, root))
            elif node.get("additionalProperties") is False:
                errors.append(f'{label}: unknown key "{name}"')
    elif isinstance(value, list):
        if "maxItems" in node and len(value) > node["maxItems"]:
            errors.append(f"{label}: more than {node['maxItems']} items")
        elif "items" in node:
            for index, child in enumerate(value):
                errors.extend(
                    validate(child, node["items"], schema, f"{where}[{index}]", root)
                )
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
