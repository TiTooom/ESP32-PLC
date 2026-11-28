"""Board profile check: rules that the schema cannot express."""

import contextlib
import copy
import io
import json
import unittest

from test_board_profile import MINIMAL, PROFILES, Case

import board_profile
import board_rules

ETHERNET = {
    "type": "w5500", "sck": 15, "mosi": 13, "miso": 14, "cs": 16, "int": 12,
    "reset": 11, "phyAddress": 1,
}


def board(**changes):
    """A board that passes, using every kind of pin."""
    profile = copy.deepcopy(MINIMAL)
    profile.update(
        i2cBuses=[{"id": "i2c0", "sda": 8, "scl": 9, "hz": 100000}],
        expanders=[{"id": "relays", "type": "tca9554", "bus": "i2c0", "address": "0x20"}],
        outputs=[
            {"name": "Q1", "gpio": 5},
            {"name": "Q2", "expander": "relays", "channel": 0},
        ],
        ethernet=dict(ETHERNET),
        statusLed={"gpio": 38, "type": "rgb"},
        buzzer={"gpio": 46},
        buttons=[{"name": "BOOT", "gpio": 0}],
        reservedPins=[{"gpio": 17, "reason": "sensor on the board"}],
    )
    profile.update(copy.deepcopy(changes))
    return profile


def with_pin(where, pin):
    """The full board with one pin moved: where is a path such as inputs.0.gpio."""
    profile = board()
    node = profile
    *path, last = where.split(".")
    for step in path:
        node = node[int(step)] if step.isdigit() else node[step]
    node[last] = pin
    return profile


EVERY_PIN = (
    "i2cBuses.0.sda", "i2cBuses.0.scl", "inputs.0.gpio", "outputs.0.gpio",
    "ethernet.sck", "ethernet.mosi", "ethernet.miso", "ethernet.cs", "ethernet.int",
    "ethernet.reset", "statusLed.gpio", "buzzer.gpio", "buttons.0.gpio",
)


class Rules(Case):
    def test_full_board_passes(self):
        self.assertEqual(self.errors(board()), [])

    def test_every_chip_of_the_schema_has_rules(self):
        schema = board_profile.load_schema()
        self.assertEqual(set(schema["properties"]["chip"]["enum"]), set(board_rules.CHIPS))

    def test_identifier_differs_from_the_file_name(self):
        self.assertRefused(self.errors(board(id="other_board")), "id", "sample_board")

    def test_rules_wait_for_a_sound_structure(self):
        errors = self.errors(board(inputs="none", id="other_board"))
        self.assertRefused(errors, "inputs")
        self.assertNotIn("other_board", "\n".join(errors))


class EthernetKeys(Case):
    def ethernet(self, **changes):
        profile = board()
        profile["ethernet"].update(changes)
        return self.errors(profile)

    def test_interrupt_may_be_absent(self):
        profile = board()
        del profile["ethernet"]["int"]
        self.assertEqual(self.errors(profile), [])

    def test_the_other_pins_may_not(self):
        for key in ("sck", "mosi", "miso", "cs", "phyAddress"):
            with self.subTest(key):
                profile = board()
                del profile["ethernet"][key]
                self.assertRefused(self.errors(profile), "ethernet", key)

    def test_spi_host(self):
        for host in (2, 3):
            with self.subTest(host=host):
                self.assertEqual(self.ethernet(spiHost=host), [])
        for host in (0, 1, 4, "2", 2.0, True, None):
            with self.subTest(host=host):
                self.assertRefused(self.ethernet(spiHost=host), "ethernet.spiHost")


class Pins(Case):
    def test_pin_absent_from_the_chip(self):
        for where in EVERY_PIN:
            with self.subTest(where):
                self.assertRefused(self.errors(with_pin(where, 22)), "GPIO 22", "no such pin")

    def test_flash_pins(self):
        for pin in (26, 32):
            for where in EVERY_PIN:
                with self.subTest(where=where, pin=pin):
                    self.assertRefused(self.errors(with_pin(where, pin)), f"GPIO {pin}", "flash")

    def test_octal_psram_pins(self):
        for pin in (33, 37):
            with self.subTest(pin):
                errors = self.errors(with_pin("inputs.0.gpio", pin))
                self.assertRefused(errors, "inputs[0].gpio", f"GPIO {pin}", "PSRAM")

    def test_psram_pins_are_free_without_octal_psram(self):
        for megabytes, mode in ((0, "none"), (2, "quad")):
            with self.subTest(mode):
                profile = with_pin("inputs.0.gpio", 33)
                profile["memory"].update(psramMb=megabytes, psramMode=mode)
                self.assertEqual(self.errors(profile), [])

    def test_usb_console_keeps_the_usb_pins(self):
        for pin in (19, 20):
            with self.subTest(pin):
                profile = with_pin("inputs.0.gpio", pin)
                profile["console"] = "usb"
                self.assertRefused(self.errors(profile), f"GPIO {pin}", "console")
                profile["console"] = "uart"
                self.assertEqual(self.errors(profile), [])

    def test_uart_console_keeps_the_uart_pins(self):
        for pin in (43, 44):
            with self.subTest(pin):
                profile = with_pin("inputs.0.gpio", pin)
                profile["console"] = "uart"
                self.assertRefused(self.errors(profile), f"GPIO {pin}", "console")
                profile["console"] = "usb"
                self.assertEqual(self.errors(profile), [])

    def test_reserved_pin_cannot_be_used(self):
        for where in EVERY_PIN:
            with self.subTest(where):
                errors = self.errors(with_pin(where, 17))
                self.assertRefused(errors, "GPIO 17", "sensor on the board")

    def test_pin_may_be_reserved_even_if_the_chip_keeps_it(self):
        reserved = [{"gpio": 26, "reason": "flash"}]
        self.assertEqual(self.errors(board(reservedPins=reserved)), [])

    def test_reserved_pin_absent_from_the_chip(self):
        reserved = [{"gpio": 23, "reason": "x"}]
        self.assertRefused(self.errors(board(reservedPins=reserved)), "reservedPins[0]", "GPIO 23")

    def test_pin_reserved_twice(self):
        reserved = [{"gpio": 17, "reason": "a"}, {"gpio": 17, "reason": "b"}]
        errors = self.errors(board(reservedPins=reserved))
        self.assertRefused(errors, "reservedPins[1]", "reservedPins[0]")

    def test_pin_used_twice(self):
        for first in EVERY_PIN:
            profile = board()
            for second in EVERY_PIN:
                if first == second:
                    continue
                with self.subTest(first=first, second=second):
                    node = profile
                    for step in first.split("."):
                        node = node[int(step)] if step.isdigit() else node[step]
                    errors = self.errors(with_pin(second, node))
                    self.assertRefused(errors, f"GPIO {node}", "already used")

    def test_two_inputs_on_one_pin(self):
        inputs = [{"name": "I1", "gpio": 4}, {"name": "I2", "gpio": 4}]
        errors = self.errors(board(inputs=inputs))
        self.assertRefused(errors, "inputs[1].gpio", "inputs[0].gpio")


class OutputPins(Case):
    """Pins that the chip itself drives or pulls while it starts."""

    def test_output_on_a_strapping_pin(self):
        for pin in (0, 3, 45, 46):
            with self.subTest(pin):
                profile = with_pin("outputs.0.gpio", pin)
                del profile["buttons"], profile["buzzer"]
                self.assertRefused(self.errors(profile), "outputs[0].gpio", f"GPIO {pin}", "start")

    def test_output_on_a_pin_active_at_start_whatever_the_console(self):
        for console, pin in (("uart", 19), ("uart", 20), ("usb", 43)):
            for where in ("outputs.0.gpio", "buzzer.gpio"):
                with self.subTest(console=console, pin=pin, where=where):
                    profile = with_pin(where, pin)
                    profile["console"] = console
                    self.assertRefused(self.errors(profile), f"GPIO {pin}", "start")

    def test_input_on_such_a_pin_is_accepted(self):
        for console, pin in (("uart", 19), ("uart", 20), ("usb", 43)):
            with self.subTest(console=console, pin=pin):
                profile = with_pin("inputs.0.gpio", pin)
                profile["console"] = console
                self.assertEqual(self.errors(profile), [])

    def test_output_on_the_other_serial_receive_pin_is_accepted(self):
        profile = with_pin("outputs.0.gpio", 44)
        profile["console"] = "usb"
        self.assertEqual(self.errors(profile), [])


class Names(Case):
    def test_same_name_in_two_lists(self):
        for where in ("outputs", "buttons"):
            with self.subTest(where):
                profile = board()
                profile[where][0]["name"] = "I1"
                self.assertRefused(self.errors(profile), f"{where}[0].name", "inputs[0].name")

    def test_names_that_differ_by_case_only(self):
        profile = board()
        profile["outputs"][0]["name"] = "i1"
        self.assertRefused(self.errors(profile), "outputs[0].name", "inputs[0].name")

    def test_bus_identifier_given_twice(self):
        buses = [
            {"id": "i2c0", "sda": 8, "scl": 9, "hz": 100000},
            {"id": "i2c0", "sda": 6, "scl": 7, "hz": 100000},
        ]
        errors = self.errors(board(i2cBuses=buses))
        self.assertRefused(errors, "i2cBuses[1].id", "i2cBuses[0].id")

    def test_expander_identifier_given_twice(self):
        profile = board()
        profile["expanders"].append(dict(profile["expanders"][0], address="0x21"))
        self.assertRefused(self.errors(profile), "expanders[1].id", "expanders[0].id")


class Expanders(Case):
    def test_unknown_bus(self):
        profile = board()
        profile["expanders"][0]["bus"] = "i2c1"
        self.assertRefused(self.errors(profile), "expanders[0].bus", "i2c1")

    def test_no_bus_at_all(self):
        profile = board()
        del profile["i2cBuses"]
        self.assertRefused(self.errors(profile), "expanders[0].bus", "i2c0")

    def test_unknown_expander(self):
        profile = board()
        profile["outputs"][1]["expander"] = "leds"
        self.assertRefused(self.errors(profile), "outputs[1].expander", "leds")

    def test_no_expander_at_all(self):
        profile = board()
        del profile["expanders"]
        self.assertRefused(self.errors(profile), "outputs[1].expander", "relays")

    def test_channel_used_twice(self):
        profile = board()
        profile["outputs"].append({"name": "Q3", "expander": "relays", "channel": 0})
        errors = self.errors(profile)
        self.assertRefused(errors, "outputs[2].channel", "outputs[1].channel")

    def test_addresses_of_the_chip(self):
        for address, accepted in (
            ("0x1f", False), ("0x20", True), ("0x27", True), ("0x28", False),
            ("0x37", False), ("0x38", True), ("0x3F", True), ("0x40", False),
            ("0x00", False),
        ):
            with self.subTest(address):
                profile = board()
                profile["expanders"][0]["address"] = address
                if accepted:
                    self.assertEqual(self.errors(profile), [])
                else:
                    self.assertRefused(self.errors(profile), "expanders[0].address")

    def test_address_used_twice_on_a_bus(self):
        profile = board()
        profile["expanders"][0]["address"] = "0x3a"
        profile["expanders"].append(
            {"id": "more", "type": "tca9554", "bus": "i2c0", "address": "0x3A"}
        )
        errors = self.errors(profile)
        self.assertRefused(errors, "expanders[1].address", "expanders[0].address")

    def test_same_address_on_two_buses(self):
        profile = board()
        profile["i2cBuses"].append({"id": "i2c1", "sda": 6, "scl": 7, "hz": 400000})
        profile["expanders"].append(
            {"id": "more", "type": "tca9554", "bus": "i2c1", "address": "0x20"}
        )
        self.assertEqual(self.errors(profile), [])


class Memory(Case):
    def test_size_and_mode_agree(self):
        for megabytes, mode in ((0, "octal"), (0, "quad"), (8, "none")):
            with self.subTest(megabytes=megabytes, mode=mode):
                profile = board()
                profile["memory"].update(psramMb=megabytes, psramMode=mode)
                self.assertRefused(self.errors(profile), "memory", "PSRAM")


class Warnings(Case):
    def check(self, profile):
        warnings = []
        errors = board_profile.check_file(self.write(profile), warnings)
        return errors, warnings

    def test_other_uses_of_a_strapping_pin(self):
        for pin in (3, 45):
            for where in EVERY_PIN:
                if where in ("outputs.0.gpio", "buttons.0.gpio"):
                    continue
                with self.subTest(where=where, pin=pin):
                    profile = with_pin(where, pin)
                    profile.pop("buzzer" if where != "buzzer.gpio" else "statusLed")
                    errors, warnings = self.check(profile)
                    self.assertEqual(errors, [])
                    self.assertEqual(len(warnings), 1, warnings)
                    self.assertIn(f"GPIO {pin}", warnings[0])
                    self.assertIn("strapping", warnings[0])

    def test_button_does_not_warn(self):
        profile = board()
        del profile["buzzer"]
        self.assertEqual(self.check(profile), ([], []))

    def test_published_profiles_warnings(self):
        expected = {
            "esp32_s3_devkitc_1_n16r8": [],
            "waveshare_esp32_s3_poe_eth_8di_8ro": ["buzzer.gpio: GPIO 46"],
        }
        for path in board_profile.profile_files(PROFILES):
            with self.subTest(path.name):
                warnings = []
                self.assertEqual(board_profile.check_file(path, warnings), [])
                self.assertEqual(len(warnings), len(expected[path.stem]), warnings)
                for warning, fragment in zip(warnings, expected[path.stem]):
                    self.assertIn(fragment, warning)

    def test_command_line_shows_warnings_and_succeeds(self):
        path = self.write(with_pin("inputs.0.gpio", 45))
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = board_profile.main([str(path)])
        self.assertEqual(code, 0)
        self.assertIn("warning", err.getvalue())
        self.assertIn("GPIO 45", err.getvalue())


class PublishedReservations(unittest.TestCase):
    def test_chip_pins_are_listed_as_reserved(self):
        for path in board_profile.profile_files(PROFILES):
            with self.subTest(path.name):
                profile = json.loads(path.read_text(encoding="utf-8"))
                reserved = {pin["gpio"] for pin in profile["reservedPins"]}
                self.assertTrue(set(range(26, 38)) | {19, 20, 43, 44} <= reserved)


if __name__ == "__main__":
    unittest.main()
