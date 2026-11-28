"""C++ header generated from a board profile, and what the build does with a profile."""

import configparser
import copy
import json
import shutil
import subprocess
import unittest

from test_board_profile import MINIMAL, PROFILES, ROOT, Case
from test_board_rules import board

import board_header
import board_profile

INCLUDES = (
    ROOT / "firmware" / "lib" / "core" / "src",
    ROOT / "firmware" / "lib" / "ports" / "src",
)
COMPILER = shutil.which("g++")

# Prints every field of the generated profile, one per line.
DUMP = r"""
#include <cstdio>
#include <generated_board.h>

using plc::BoardInput;

static void text(const char* key, const char* value)
{
    std::printf("%s=", key);
    for (const char* c = value; *c != '\0'; ++c) std::printf("%02x", static_cast<unsigned char>(*c));
    std::printf("\n");
}

static void points(const char* group, const BoardInput* list, size_t count)
{
    std::printf("%s=%zu %d\n", group, count, list == nullptr);
    for (size_t i = 0; i < count; ++i) {
        const BoardInput& p = list[i];
        text("name", p.name);
        std::printf("input=%d %d %d %d\n", p.gpio, p.activeLow, static_cast<int>(p.pull), p.filterMs);
    }
}

static void dump(const plc::BoardProfile& b)
{
    text("id", b.id);
    text("name", b.name);
    std::printf("verified=%d\n", b.verifiedOnBoard);
    points("inputs", b.inputs, b.inputCount);
    std::printf("outputs=%zu %d\n", b.outputCount, b.outputs == nullptr);
    for (size_t i = 0; i < b.outputCount; ++i) {
        const plc::BoardOutput& p = b.outputs[i];
        text("name", p.name);
        std::printf("output=%d %d %d %d %d %d\n", static_cast<int>(p.kind), p.gpio, p.expander,
                    p.channel, p.activeLow, p.safe);
    }
    std::printf("i2cBuses=%zu %d\n", b.i2cBusCount, b.i2cBuses == nullptr);
    for (size_t i = 0; i < b.i2cBusCount; ++i) {
        const plc::BoardI2cBus& x = b.i2cBuses[i];
        std::printf("bus=%d %d %lu\n", x.sda, x.scl, static_cast<unsigned long>(x.hz));
    }
    std::printf("expanders=%zu %d\n", b.expanderCount, b.expanders == nullptr);
    for (size_t i = 0; i < b.expanderCount; ++i) {
        const plc::BoardExpander& x = b.expanders[i];
        std::printf("expander=%d %d %d\n", static_cast<int>(x.type), x.bus, x.address);
    }
    if (b.ethernet == nullptr) {
        std::printf("ethernet=none\n");
    } else {
        const plc::BoardEthernet& e = *b.ethernet;
        std::printf("ethernet=%d %d %d %d %d %d %d %d\n", e.sck, e.mosi, e.miso, e.cs,
                    e.interrupt, e.reset, e.phyAddress, e.spiHost);
    }
    std::printf("componentSpiHost=%d\n", plc::componentSpiHost(b));
    std::printf("wifi=%d\nstatusLed=%d\nbuzzer=%d %d\n", b.wifi, b.statusLedGpio, b.buzzerGpio,
                b.buzzerActiveLow);
    points("buttons", b.buttons, b.buttonCount);
    std::printf("spiBuses=%zu %d\n", b.spiBusCount, b.spiBuses == nullptr);
    for (size_t i = 0; i < b.spiBusCount; ++i) {
        std::printf("spi=%d %d %d\n", b.spiBuses[i].sck, b.spiBuses[i].mosi, b.spiBuses[i].miso);
    }
    const plc::OutputImage rest = plc::safeOutputImage(b);
    std::printf("rest=");
    for (size_t i = 0; i < plc::kMaxBits; ++i) std::printf("%d", rest.bits[i]);
    int words = 0;
    for (size_t i = 0; i < plc::kMaxWords; ++i) words |= rest.words[i];
    std::printf(" %d\n", words);
}

int main()
{
    // Usable at compile time.
    static_assert(plc::generated::kBoard.outputCount <= plc::kMaxBits);
    dump(plc::generated::kBoard);
}
"""

PULLS = {"none": 0, "up": 1, "down": 2}


def expected_dump(profile):
    def text(key, value):
        return f"{key}={value.encode('utf-8').hex()}"

    def points(group):
        entries = profile.get(group, [])
        lines = [f"{group}={len(entries)} {int(not entries)}"]
        for p in entries:
            lines.append(text("name", p["name"]))
            lines.append(
                f"input={p['gpio']} {int(p.get('activeLow', False))} "
                f"{PULLS[p.get('pull', 'none')]} {p.get('filterMs', 0)}"
            )
        return lines

    buses = profile.get("i2cBuses", [])
    expanders = profile.get("expanders", [])
    bus_index = {bus["id"]: i for i, bus in enumerate(buses)}
    expander_index = {x["id"]: i for i, x in enumerate(expanders)}

    lines = [text("id", profile["id"]), text("name", profile["name"])]
    lines.append(f"verified={int(profile['verified'] == 'board')}")
    lines += points("inputs")
    outputs = profile["outputs"]
    lines.append(f"outputs={len(outputs)} {int(not outputs)}")
    for p in outputs:
        lines.append(text("name", p["name"]))
        if "gpio" in p:
            wiring = f"0 {p['gpio']} 0 0"
        else:
            wiring = f"1 -1 {expander_index[p['expander']]} {p['channel']}"
        lines.append(
            f"output={wiring} {int(p.get('activeLow', False))} {int(p.get('safe', False))}"
        )
    lines.append(f"i2cBuses={len(buses)} {int(not buses)}")
    lines += [f"bus={x['sda']} {x['scl']} {x['hz']}" for x in buses]
    lines.append(f"expanders={len(expanders)} {int(not expanders)}")
    lines += [f"expander=0 {bus_index[x['bus']]} {int(x['address'], 16)}" for x in expanders]
    if "ethernet" in profile:
        e = profile["ethernet"]
        lines.append(
            f"ethernet={e['sck']} {e['mosi']} {e['miso']} {e['cs']} {e.get('int', -1)} "
            f"{e.get('reset', -1)} {e['phyAddress']} {e.get('spiHost', 2)}"
        )
    else:
        lines.append("ethernet=none")
    taken = profile.get("ethernet", {}).get("spiHost", 2) if "ethernet" in profile else None
    lines.append(f"componentSpiHost={2 if taken == 3 else 3}")
    lines.append(f"wifi={int(profile.get('wifi', False))}")
    lines.append(f"statusLed={profile.get('statusLed', {}).get('gpio', -1)}")
    buzzer = profile.get("buzzer", {})
    lines.append(f"buzzer={buzzer.get('gpio', -1)} {int(buzzer.get('activeLow', False))}")
    lines += points("buttons")
    spi = profile.get("spiBuses", [])
    lines.append(f"spiBuses={len(spi)} {int(not spi)}")
    lines += [f"spi={x['sck']} {x['mosi']} {x['miso']}" for x in spi]
    rest = "".join(str(int(p.get("safe", False))) for p in outputs).ljust(256, "0")
    lines.append(f"rest={rest} 0")
    return lines


@unittest.skipIf(COMPILER is None, "g++ not found: the generated header is not compiled")
class Header(Case):
    def assertRoundTrip(self, profile):
        self.assertEqual(self.errors(profile), [], "the test profile must be accepted")
        header = self.folder / board_header.HEADER_NAME
        header.write_text(board_header.render(profile), encoding="utf-8")
        source = self.folder / "dump.cpp"
        source.write_text(DUMP, encoding="utf-8")
        program = self.folder / "dump.exe"
        command = [COMPILER, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-static"]
        command += [f"-I{path}" for path in (self.folder, *INCLUDES)]
        command += [str(source), "-o", str(program)]
        build = subprocess.run(command, capture_output=True, text=True)
        self.assertEqual(build.returncode, 0, build.stderr)
        run = subprocess.run([str(program)], capture_output=True, text=True, check=True)
        self.assertEqual(run.stdout.splitlines(), expected_dump(profile))

    def test_published_profiles(self):
        for path in board_profile.profile_files(PROFILES):
            with self.subTest(path.name):
                profile = json.loads(path.read_text(encoding="utf-8"))
                self.assertEqual(profile["id"], path.stem)
                copy_of = dict(profile, id="sample_board")
                self.assertRoundTrip(copy_of)

    def test_every_field(self):
        profile = board(
            verified="board",
            wifi=True,
            buzzer={"gpio": 46, "activeLow": True},
            inputs=[
                {"name": "I1", "gpio": 4, "activeLow": True, "pull": "up", "filterMs": 1000},
                {"name": "I2", "gpio": 6, "pull": "down"},
            ],
        )
        profile["outputs"] = [
            {"name": "Q1", "gpio": 5, "activeLow": True, "safe": True},
            {"name": "Q2", "expander": "more", "channel": 7, "safe": True},
            {"name": "Q3", "expander": "relays", "channel": 1},
            # At rest, %Q is "safe" whatever the wiring: activeLow is left to the driver.
            {"name": "Q4", "expander": "relays", "channel": 2, "activeLow": True},
        ]
        profile["i2cBuses"].append({"id": "i2c1", "sda": 1, "scl": 2, "hz": 1000000})
        profile["expanders"].append(
            {"id": "more", "type": "tca9554", "bus": "i2c1", "address": "0x3F"}
        )
        profile["spiBuses"] = [{"id": "spi0", "sck": 39, "mosi": 40, "miso": 41}]
        self.assertRoundTrip(profile)

    def test_board_with_nothing(self):
        profile = copy.deepcopy(MINIMAL)
        profile.update(inputs=[], outputs=[])
        self.assertRoundTrip(profile)

    def test_ethernet_without_reset(self):
        profile = board()
        del profile["ethernet"]["reset"]
        self.assertRoundTrip(profile)

    def test_ethernet_without_interrupt(self):
        profile = board()
        del profile["ethernet"]["int"]
        self.assertRoundTrip(profile)

    def test_ethernet_on_each_spi_host(self):
        for host in (2, 3):
            with self.subTest(host=host):
                profile = board(spiBuses=[{"id": "spi0", "sck": 39, "mosi": 40, "miso": 41}])
                profile["ethernet"]["spiHost"] = host
                self.assertRoundTrip(profile)

    def test_any_accepted_text_as_a_name(self):
        for name in ('a"b', "a\\", "??=??/", "é € 😀", "*/ #error x", '"; int x = 1; "', "\\0"):
            with self.subTest(name=name):
                profile = copy.deepcopy(MINIMAL)
                profile["name"] = name
                self.assertRoundTrip(profile)


class Text(Case):
    def test_control_characters_are_refused(self):
        for character in ("\x00", "\n", "\r", "\t", "\x1b", "\x7f", "\x85", "\ud800"):
            with self.subTest(character=repr(character)):
                errors = self.changed(lambda p: p.update(name=f"a{character}b"))
                self.assertRefused(errors, "name")
                reserved = [{"gpio": 17, "reason": f"a{character}"}]
                errors = self.changed(lambda p: p.update(reservedPins=reserved))
                self.assertRefused(errors, "reservedPins[0].reason")

    def test_control_characters_are_escaped_anyway(self):
        header = board_header.render(dict(MINIMAL, name="a\nb\x00c"))
        self.assertIn(r'"a\012b\000c"', header)


class Build(Case):
    """prepare() is what the PlatformIO script calls."""

    BOARD = {
        "build.mcu": "esp32s3",
        "upload.flash_size": "16MB",
        "build.arduino.memory_type": "qio_opi",
        "build.extra_flags": ["-DBOARD_HAS_PSRAM"],
    }

    def prepare(self, profile_id="esp32_s3_devkitc_1_n16r8", **changes):
        settings = dict(self.BOARD)
        settings.update({key.replace("__", "."): value for key, value in changes.items()})
        return board_header.prepare(
            profile_id, lambda key, default=None: settings.get(key, default), self.folder
        )

    def test_header_is_written(self):
        result = self.prepare()
        header = result.include_dir / board_header.HEADER_NAME
        self.assertIn("esp32_s3_devkitc_1_n16r8", header.read_text(encoding="utf-8"))
        self.assertEqual(result.warnings, [])

    def test_unchanged_header_is_not_rewritten(self):
        header = self.prepare().include_dir / board_header.HEADER_NAME
        before = header.stat().st_mtime_ns
        self.prepare()
        self.assertEqual(header.stat().st_mtime_ns, before)

    def test_changed_header_is_rewritten(self):
        header = self.prepare().include_dir / board_header.HEADER_NAME
        self.prepare("waveshare_esp32_s3_poe_eth_8di_8ro")
        self.assertIn("waveshare", header.read_text(encoding="utf-8"))

    def test_uart_console(self):
        self.assertEqual(self.prepare().defines, [("ARDUINO_USB_CDC_ON_BOOT", 0)])

    def test_usb_console(self):
        self.assertEqual(
            self.prepare("waveshare_esp32_s3_poe_eth_8di_8ro").defines,
            [("ARDUINO_USB_MODE", 1), ("ARDUINO_USB_CDC_ON_BOOT", 1)],
        )

    def assertStopped(self, fragment, **arguments):
        with self.assertRaisesRegex(board_header.BuildError, fragment):
            self.prepare(**arguments)
        self.assertEqual(list(self.folder.rglob(board_header.HEADER_NAME)), [])

    def test_profile_not_chosen(self):
        self.assertStopped("custom_board_profile", profile_id="")

    def test_unknown_profile(self):
        self.assertStopped("absent_board", profile_id="absent_board")

    def test_path_is_not_a_profile_name(self):
        for name in ("../README", "..\\x", "schema.json", "A"):
            with self.subTest(name):
                self.assertStopped("custom_board_profile", profile_id=name)

    def test_other_chip(self):
        self.assertStopped("esp32c3", build__mcu="esp32c3")

    def test_other_flash_size(self):
        self.assertStopped("8MB", upload__flash_size="8MB")

    def test_other_psram(self):
        self.assertStopped("PSRAM", build__arduino__memory_type="qio_qspi")
        self.assertStopped("PSRAM", build__extra_flags=[])

    def test_flags_given_as_one_text(self):
        self.prepare(build__extra_flags="-DBOARD_HAS_PSRAM -DX")

    def test_build_flags_cannot_change_what_the_profile_sets(self):
        for flag in (
            "-DARDUINO_USB_CDC_ON_BOOT=1",
            "-D ARDUINO_USB_MODE=0",
            "-UBOARD_HAS_PSRAM",
            "-DBOARD_HAS_PSRAM",
        ):
            with self.subTest(flag):
                with self.assertRaisesRegex(board_header.BuildError, "build_flags"):
                    board_header.prepare(
                        "esp32_s3_devkitc_1_n16r8",
                        self.BOARD.get,
                        self.folder,
                        build_flags=["-Wall", flag],
                    )

    def test_other_build_flags_pass(self):
        board_header.prepare(
            "esp32_s3_devkitc_1_n16r8",
            self.BOARD.get,
            self.folder,
            build_flags=["-Wall", "-DARDUINO_USB_MSC_ON_BOOT=0"],
        )

    def test_refused_profile_stops_the_build(self):
        bad = copy.deepcopy(MINIMAL)
        bad["inputs"][0]["gpio"] = 26
        path = self.write(bad)
        with self.assertRaisesRegex(board_header.BuildError, "GPIO 26"):
            board_header.prepare("sample_board", self.BOARD.get, self.folder, path.parent)


class Environments(unittest.TestCase):
    """platformio.ini: one environment per published board."""

    def test_one_environment_per_profile(self):
        ini = configparser.ConfigParser(interpolation=None)
        ini.read(ROOT / "firmware" / "platformio.ini", encoding="utf-8")
        chosen = {
            section.removeprefix("env:"): ini[section].get("custom_board_profile")
            for section in ini.sections()
            if section.startswith("env:") and section != "env:native"
        }
        profiles = {path.stem for path in board_profile.profile_files(PROFILES)}
        self.assertEqual(chosen, {name: name for name in profiles})
        self.assertIn("scripts/pio_board.py", ini["esp32"]["extra_scripts"])
        self.assertIn(ini["platformio"]["default_envs"], profiles)


if __name__ == "__main__":
    unittest.main()
