"""Board profile check: structure against board-profiles/schema.json.

Run from the repository root: python -m unittest discover -s tests/profiles
"""

import contextlib
import copy
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "firmware" / "scripts"))

import board_profile  # noqa: E402

PROFILES = ROOT / "board-profiles"

MINIMAL = {
    "format": 1,
    "id": "sample_board",
    "name": "Sample board",
    "verified": "documentation",
    "chip": "esp32s3",
    "memory": {"flashMb": 16, "psramMb": 8, "psramMode": "octal"},
    "console": "uart",
    "inputs": [{"name": "I1", "gpio": 4}],
    "outputs": [{"name": "Q1", "gpio": 5}],
}


class Case(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def write(self, content, name="sample_board.json"):
        path = self.folder / name
        if isinstance(content, bytes):
            path.write_bytes(content)
        else:
            text = content if isinstance(content, str) else json.dumps(content)
            path.write_text(text, encoding="utf-8")
        return path

    def errors(self, content):
        return board_profile.check_file(self.write(content))

    def changed(self, change):
        profile = copy.deepcopy(MINIMAL)
        change(profile)
        return self.errors(profile)

    def assertRefused(self, errors, *fragments):
        self.assertTrue(errors, "the profile was accepted")
        text = "\n".join(errors)
        for fragment in fragments:
            self.assertIn(fragment, text)


class PublishedProfiles(unittest.TestCase):
    def test_the_two_boards_are_present(self):
        names = {path.stem for path in board_profile.profile_files(PROFILES)}
        self.assertEqual(
            names,
            {"esp32_s3_devkitc_1_n16r8", "waveshare_esp32_s3_poe_eth_8di_8ro"},
        )

    def test_every_published_profile_passes(self):
        for path in board_profile.profile_files(PROFILES):
            with self.subTest(path.name):
                self.assertEqual(board_profile.check_file(path), [])

    def test_identifier_matches_the_file_name(self):
        for path in board_profile.profile_files(PROFILES):
            with self.subTest(path.name):
                profile = json.loads(path.read_text(encoding="utf-8"))
                self.assertEqual(profile["id"], path.stem)

    def test_eight_inputs_and_eight_outputs(self):
        for path in board_profile.profile_files(PROFILES):
            with self.subTest(path.name):
                profile = json.loads(path.read_text(encoding="utf-8"))
                self.assertEqual(len(profile["inputs"]), 8)
                self.assertEqual(len(profile["outputs"]), 8)


class Structure(Case):
    def test_minimal_profile_passes(self):
        self.assertEqual(self.errors(MINIMAL), [])

    def test_byte_order_mark_is_accepted(self):
        self.assertEqual(self.errors(b"\xef\xbb\xbf" + json.dumps(MINIMAL).encode()), [])

    def test_each_required_field(self):
        for field in MINIMAL:
            with self.subTest(field):
                self.assertRefused(self.changed(lambda p: p.pop(field)), field)

    def test_unknown_field(self):
        self.assertRefused(self.changed(lambda p: p.update(inpus=[])), "inpus")

    def test_unknown_field_in_a_point(self):
        errors = self.changed(lambda p: p["inputs"][0].update(pullup=True))
        self.assertRefused(errors, "inputs[0]", "pullup")

    def test_other_format_version(self):
        for value in (0, 2, "1", True, 1.0):
            with self.subTest(value=value):
                self.assertRefused(self.changed(lambda p: p.update(format=value)), "format")

    def test_integer_refuses_other_types(self):
        for value in ("4", 4.0, 4.5, True, None, [4]):
            with self.subTest(value=value):
                errors = self.changed(lambda p: p["inputs"][0].update(gpio=value))
                self.assertRefused(errors, "inputs[0].gpio")

    def test_boolean_refuses_integers(self):
        errors = self.changed(lambda p: p["inputs"][0].update(activeLow=1))
        self.assertRefused(errors, "inputs[0].activeLow")

    def test_listed_values_refuse_other_types(self):
        errors = self.changed(lambda p: p["memory"].update(flashMb=16.0))
        self.assertRefused(errors, "memory.flashMb")

    def test_pin_number_limits(self):
        for value in (-1, 49):
            with self.subTest(value=value):
                errors = self.changed(lambda p: p["inputs"][0].update(gpio=value))
                self.assertRefused(errors, "inputs[0].gpio")
        for value in (0, 48):
            with self.subTest(value=value):
                self.assertEqual(self.changed(lambda p: p["inputs"][0].update(gpio=value)), [])

    def test_value_outside_a_list(self):
        errors = self.changed(lambda p: p["inputs"][0].update(pull="both"))
        self.assertRefused(errors, "inputs[0].pull")

    def test_bad_names(self):
        for value in ("", "1A", "A B", "A-1", "Q1\n", "é", "A" * 48):
            with self.subTest(value=value):
                errors = self.changed(lambda p: p["outputs"][0].update(name=value))
                self.assertRefused(errors, "outputs[0]")

    def test_output_needs_a_pin_or_an_expander(self):
        errors = self.changed(lambda p: p.update(outputs=[{"name": "Q1"}]))
        self.assertRefused(errors, "outputs[0]")

    def test_output_cannot_have_both(self):
        errors = self.changed(lambda p: p["outputs"][0].update(expander="relays", channel=0))
        self.assertRefused(errors, "outputs[0]")

    def test_expander_output_passes(self):
        def change(profile):
            profile["i2cBuses"] = [{"id": "i2c0", "sda": 8, "scl": 9, "hz": 100000}]
            profile["expanders"] = [
                {"id": "relays", "type": "tca9554", "bus": "i2c0", "address": "0x20"}
            ]
            profile["outputs"] = [{"name": "Q1", "expander": "relays", "channel": 7}]

        self.assertEqual(self.changed(change), [])

    def test_too_many_points(self):
        points = [{"name": f"I{i}", "gpio": 4} for i in range(257)]
        self.assertRefused(self.changed(lambda p: p.update(inputs=points)), "inputs")

    def test_every_error_is_reported(self):
        def change(profile):
            profile["console"] = "serial"
            profile["inputs"][0]["gpio"] = 99

        self.assertRefused(self.changed(change), "console", "inputs[0].gpio")

    def test_top_level_must_be_an_object(self):
        for content in ("[]", "1", '"x"', "null"):
            with self.subTest(content):
                self.assertRefused(self.errors(content), "object")


class Files(Case):
    def test_invalid_json(self):
        self.assertRefused(self.errors('{"format": 1,'), "JSON")

    def test_invalid_utf8(self):
        self.assertRefused(self.errors(b"\xff\xfe{}"), "UTF-8")

    def test_duplicate_key(self):
        text = json.dumps(MINIMAL)[:-1] + ', "chip": "esp32s3"}'
        self.assertRefused(self.errors(text), "chip", "twice")

    def test_not_a_number(self):
        for constant in ("NaN", "Infinity", "-Infinity"):
            with self.subTest(constant):
                self.assertRefused(self.errors('{"format": %s}' % constant), constant)

    def test_deep_nesting(self):
        self.assertRefused(self.errors("[" * 60000), "nested")

    def test_huge_file(self):
        self.assertRefused(self.errors(" " * (board_profile.MAX_BYTES + 1)), "large")

    def test_missing_file(self):
        self.assertRefused(board_profile.check_file(self.folder / "absent.json"), "absent.json")

    def test_schema_file_is_not_a_profile(self):
        self.write(MINIMAL)
        self.write({}, "schema.json")
        names = [path.name for path in board_profile.profile_files(self.folder)]
        self.assertEqual(names, ["sample_board.json"])


class Schema(unittest.TestCase):
    def test_published_schema_is_fully_understood(self):
        board_profile.check_schema(board_profile.load_schema())

    def test_unknown_rule_is_not_ignored(self):
        schema = {"type": "object", "properties": {"a": {"exclusiveMinimum": 1}}}
        with self.assertRaisesRegex(board_profile.ProfileError, "exclusiveMinimum"):
            board_profile.check_schema(schema)

    def test_unknown_reference_is_refused(self):
        with self.assertRaisesRegex(board_profile.ProfileError, "nothing"):
            board_profile.check_schema({"$ref": "#/$defs/nothing", "$defs": {}})

    def test_rule_next_to_a_reference_is_not_ignored(self):
        schema = {"$ref": "#/$defs/a", "maximum": 3, "$defs": {"a": {"type": "integer"}}}
        with self.assertRaisesRegex(board_profile.ProfileError, "maximum"):
            board_profile.check_schema(schema)

    def test_unknown_type_is_refused(self):
        with self.assertRaisesRegex(board_profile.ProfileError, "number"):
            board_profile.check_schema({"type": "number"})


class CommandLine(Case):
    def run_main(self, *arguments):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = board_profile.main([str(a) for a in arguments])
        return code, out.getvalue(), err.getvalue()

    def test_published_profiles_by_default(self):
        code, out, err = self.run_main()
        self.assertEqual(code, 0)
        self.assertIn("2 profiles", out)
        for line in err.splitlines():
            self.assertIn(": warning: ", line)

    def test_refused_profile(self):
        good = self.write(MINIMAL)
        bad = self.write({}, "bad.json")
        code, _, err = self.run_main(good, bad)
        self.assertEqual(code, 1)
        self.assertIn("bad.json", err)

    def test_no_profile_is_a_failure(self):
        code, _, err = self.run_main(self.folder)
        self.assertEqual(code, 1)
        self.assertIn("no profile", err)


if __name__ == "__main__":
    unittest.main()
