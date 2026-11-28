"""Checks board profiles: structure against board-profiles/schema.json, then the rules of
board_rules and component_rules.

Usage: python firmware/scripts/board_profile.py [profile or folder ...]
Standard library only. Without arguments, checks every published profile.
"""

import sys
from pathlib import Path

import board_rules
import component_rules
import json_check
from json_check import MAX_BYTES, check_schema, load_json, validate  # noqa: F401

PROFILES = Path(__file__).resolve().parents[2] / "board-profiles"
SCHEMA_NAME = "schema.json"

ProfileError = json_check.JsonError


def load_schema():
    return json_check.load_schema(PROFILES / SCHEMA_NAME)


def check_file(path, warnings=None, component_dirs=None):
    """Returns the errors of one profile, empty when it is accepted.

    Warnings, which do not refuse the profile, are added to the list when one is given.
    component_dirs: the folders that hold the components; firmware/components if None.
    """
    try:
        profile = load_json(path)
    except ProfileError as error:
        return [f"{path}: {error}"]
    schema = load_schema()
    errors = validate(profile, schema, schema, root="profile")
    if not errors:
        try:
            manifests = component_rules.load_manifests(
                component_dirs or [component_rules.COMPONENTS]
            )
        except ProfileError as error:
            return [f"{path}: {error}"]
        errors, _, pins, addresses = component_rules.resolve(profile, manifests)
        rule_errors, notes = board_rules.check(profile, Path(path).stem, pins, addresses)
        errors = errors + rule_errors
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
