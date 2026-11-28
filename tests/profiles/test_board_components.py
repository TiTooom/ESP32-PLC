"""Components in a board profile: manifests, resources, parameters and generated code."""

import copy
import json
import shutil
import subprocess
import unittest

from test_board_header import COMPILER, INCLUDES
from test_board_profile import MINIMAL, ROOT, Case

import board_header
import board_profile
import component_rules

COMPONENTS = ROOT / "firmware" / "components"

# A component that asks for every kind of resource.
EVERY = {
    "standard": 1,
    "type": "every",
    "header": "every.h",
    "class": "plc::Every",
    "resources": [
        {"name": "sensor", "kind": "i2c", "addresses": ["0x44", "0x45"]},
        {"name": "screen", "kind": "spi", "hz": 1000000},
        {"name": "link", "kind": "uart"},
        {"name": "sense", "kind": "digitalIn", "pull": "up"},
        {"name": "lamp", "kind": "digitalOut", "level": True},
        {"name": "motor", "kind": "pwm", "hz": 20000},
        {"name": "strip", "kind": "pulses"},
        {"name": "level", "kind": "analog"},
        {"name": "encoder", "kind": "counter"},
    ],
    "parameters": [
        {"name": "count", "type": "int", "default": 5, "minimum": 1, "maximum": 10},
        {"name": "fast", "type": "bool"},
    ],
}

EVERY_HEADER = r"""
#pragma once
#include <cstdio>
#include <plc/component.h>
#include <plc/resources.h>

namespace plc {
class Every final : public Component {
public:
    Every(I2cDevice*, SpiDevice*, SerialPort*, InputPin*, OutputPin*, PwmOutput*, PulseOutput*,
          AnalogInput*, PulseCounter*, int count, bool fast)
    {
        std::printf("every count=%d fast=%d\n", count, fast);
    }
    const ComponentDescriptor& descriptor() const override
    {
        static const ComponentDescriptor d = {"every", 1, nullptr, 0, 10, 5, 0, false, false, false};
        return d;
    }
    bool begin() override { return true; }
    UpdateStatus update(const int32_t*, int32_t*, bool) override { return UpdateStatus::kOk; }
    void safeState() override {}
};
}
"""

# Records every resource asked for.
MAIN = r"""
#include <cstdio>
#include <generated_board.h>

struct Clock final : plc::Clock {
    uint32_t nowMs() override { return 0; }
    uint32_t nowUs() override { return 0; }
};

struct Resources final : plc::ComponentResources {
    plc::I2cDevice* i2c(uint8_t b, uint8_t a) override { std::printf("i2c %d %d\n", b, a); return nullptr; }
    plc::SpiDevice* spi(uint8_t b, uint8_t cs, uint32_t hz) override
    { std::printf("spi %d %d %lu\n", b, cs, static_cast<unsigned long>(hz)); return nullptr; }
    plc::SerialPort* serial(uint8_t p, uint8_t tx, uint8_t rx, uint32_t baud) override
    { std::printf("serial %d %d %d %lu\n", p, tx, rx, static_cast<unsigned long>(baud)); return nullptr; }
    plc::InputPin* inputPin(uint8_t p, plc::BoardPull q) override
    { std::printf("input %d %d\n", p, static_cast<int>(q)); return nullptr; }
    plc::OutputPin* outputPin(uint8_t p, bool l) override { std::printf("output %d %d\n", p, l); return nullptr; }
    plc::PwmOutput* pwm(uint8_t p, uint32_t hz) override
    { std::printf("pwm %d %lu\n", p, static_cast<unsigned long>(hz)); return nullptr; }
    plc::PulseOutput* pulses(uint8_t p) override { std::printf("pulses %d\n", p); return nullptr; }
    plc::AnalogInput* analog(uint8_t p) override { std::printf("analog %d\n", p); return nullptr; }
    plc::PulseCounter* counter(uint8_t p) override { std::printf("counter %d\n", p); return nullptr; }
    plc::EdgeInput* edges(uint8_t p, plc::BoardPull q) override
    { std::printf("edges %d %d\n", p, static_cast<int>(q)); return nullptr; }
};

int main()
{
    static Clock clock;
    static plc::ComponentHost host(clock);
    static Resources resources;
    const bool added = plc::generated::addComponents(host, resources);
    std::printf("added %d count %zu components %zu spi %zu\n", added, host.count(),
                plc::generated::kComponentCount, plc::generated::kBoard.spiBusCount);
    for (size_t i = 0; i < plc::generated::kBoard.spiBusCount; ++i) {
        const plc::BoardSpiBus& bus = plc::generated::kBoard.spiBuses[i];
        std::printf("bus %d %d %d\n", bus.sck, bus.mosi, bus.miso);
    }
}
"""


def every_instance(**changes):
    instance = {
        "type": "every",
        "name": "all",
        "sensor": {"bus": "i2c0", "address": "0x44"},
        "screen": {"bus": "spi0", "cs": 10},
        "link": {"tx": 11, "rx": 12, "baud": 9600},
        "sense": 13,
        "lamp": 14,
        "motor": 15,
        "strip": 16,
        "level": 2,
        "encoder": 17,
        "fast": True,
    }
    instance.update(changes)
    return instance


def profile_with(*instances):
    profile = copy.deepcopy(MINIMAL)
    profile.update(
        i2cBuses=[{"id": "i2c0", "sda": 8, "scl": 9, "hz": 100000}],
        spiBuses=[{"id": "spi0", "sck": 38, "mosi": 39, "miso": 40}],
        components=list(instances),
    )
    return profile


class Components(Case):
    def setUp(self):
        super().setUp()
        self.library = self.folder / "library"
        self.manifest(EVERY)
        (self.library / "every" / "every.h").write_text(EVERY_HEADER, encoding="utf-8")

    def manifest(self, content, folder=None):
        place = self.library / (folder or content["type"])
        place.mkdir(parents=True, exist_ok=True)
        (place / "component.json").write_text(json.dumps(content), encoding="utf-8")

    def check(self, profile):
        return board_profile.check_file(
            self.write(profile), component_dirs=[self.library, COMPONENTS]
        )

    def refused(self, profile, *fragments):
        self.assertRefused(self.check(profile), *fragments)

    def instance(self, *fragments, **changes):
        self.refused(profile_with(every_instance(**changes)), *fragments)


class Accepted(Components):
    def test_every_resource(self):
        self.assertEqual(self.check(profile_with(every_instance())), [])

    def test_published_components_have_sound_manifests(self):
        manifests = component_rules.load_manifests([COMPONENTS])
        self.assertEqual(sorted(manifests), ["sht3x"])

    def test_template_manifest_is_sound(self):
        template = COMPONENTS / "_template"
        manifest = component_rules.load_manifest(template / "component.json")
        self.assertEqual(manifest["type"], "template")
        self.assertTrue((template / manifest["header"]).is_file())

    def test_published_sensor_instance(self):
        sensor = {"type": "sht3x", "name": "ambient",
                  "sensor": {"bus": "i2c0", "address": "0x45"}}
        self.assertEqual(self.check(profile_with(sensor)), [])


class Refused(Components):
    def test_unknown_type(self):
        self.instance("components[0].type", "nothing", type="nothing")

    def test_template_is_not_a_component_to_use(self):
        self.refused(profile_with({"type": "template", "name": "t", "output": 21}), "template")

    def test_name_given_twice(self):
        sensor = {"type": "sht3x", "name": "ambient",
                  "sensor": {"bus": "i2c0", "address": "0x44"}}
        other = {"type": "sht3x", "name": "AMBIENT",
                 "sensor": {"bus": "i2c0", "address": "0x45"}}
        self.refused(profile_with(sensor, other), "components[1].name", "components[0].name")

    def test_bad_name_or_type(self):
        self.instance("components[0].name", name="a b")
        self.instance("components[0]", name=None)

    def test_missing_or_unknown_key(self):
        broken = every_instance()
        del broken["lamp"]
        self.refused(profile_with(broken), "components[0]", "lamp")
        self.instance("components[0]", "lmap", lmap=3)

    def test_parameters(self):
        for value in (0, 11, "5", True, 1.5):
            with self.subTest(value=value):
                self.instance("components[0].count", count=value)
        self.instance("components[0].fast", fast=1)
        broken = every_instance()
        del broken["fast"]
        self.refused(profile_with(broken), "fast")

    def test_i2c(self):
        self.instance("sensor.bus", sensor={"bus": "i2c1", "address": "0x44"})
        self.instance("sensor.address", sensor={"bus": "i2c0", "address": "0x46"})
        self.instance("sensor", sensor={"bus": "i2c0"})
        self.instance("sensor", sensor="0x44")
        self.instance("sensor", sensor={"bus": "i2c0", "address": "0x44", "x": 1})

    def test_i2c_address_shared_with_a_component_or_an_expander(self):
        sensor = {"type": "sht3x", "name": "ambient",
                  "sensor": {"bus": "i2c0", "address": "0x44"}}
        self.refused(profile_with(every_instance(), sensor), "0x44", "already used")
        profile = profile_with(every_instance(sensor={"bus": "i2c0", "address": "0x20"}))
        self.manifest(dict(EVERY, resources=[{"name": "sensor", "kind": "i2c"}] + EVERY["resources"][1:]))
        profile["expanders"] = [
            {"id": "relays", "type": "tca9554", "bus": "i2c0", "address": "0x20"}
        ]
        self.refused(profile, "0x20", "already used")

    def test_i2c_address_outside_the_range(self):
        self.manifest(dict(EVERY, resources=[{"name": "sensor", "kind": "i2c"}] + EVERY["resources"][1:]))
        for address in ("0x00", "0x07", "0x78"):
            with self.subTest(address):
                self.instance("sensor.address", sensor={"bus": "i2c0", "address": address})

    def test_spi_and_uart(self):
        self.instance("screen.bus", screen={"bus": "spi9", "cs": 10})
        self.instance("screen", screen={"bus": "spi0"})
        for baud in (0, 299, 5000001, "9600"):
            with self.subTest(baud=baud):
                self.instance("link.baud", link={"tx": 11, "rx": 12, "baud": baud})

    def test_pins_follow_the_board_rules(self):
        self.instance("components[0].sense", "GPIO 26", "flash", sense=26)
        self.instance("components[0].sense", "GPIO 4", "already used", sense=4)
        self.instance("components[0].lamp", "GPIO 5", "already used", lamp=5)
        self.instance("components[0].screen.cs", "GPIO 9", screen={"bus": "spi0", "cs": 9})
        self.instance("components[0].motor", "GPIO 38", "already used", motor=38)
        for value in ("14", 14.0, True, 60, -1):
            with self.subTest(value=value):
                self.instance("components[0].lamp", lamp=value)

    def test_outputs_stay_off_the_pins_active_at_start(self):
        for change in ({"lamp": 45}, {"motor": 3}, {"strip": 46},
                       {"screen": {"bus": "spi0", "cs": 0}},
                       {"link": {"tx": 45, "rx": 12, "baud": 9600}}):
            with self.subTest(change=change):
                self.instance("start", **change)

    def test_analog_pins_of_the_first_converter(self):
        for pin in (11, 18, 47):
            with self.subTest(pin):
                self.instance("components[0].level", "analog", level=pin)

    def test_too_many_of_a_kind(self):
        resources = [{"name": f"p{i}", "kind": "pulses"} for i in range(5)]
        self.manifest(dict(EVERY, type="many", resources=resources, parameters=[]))
        instance = {"type": "many", "name": "m", **{f"p{i}": 10 + i for i in range(5)}}
        self.refused(profile_with(instance), "pulses", "4")

    def test_too_many_serial_ports(self):
        links = [
            {"type": "every", "name": f"c{i}",
             "link": {"tx": 11, "rx": 12, "baud": 9600}} for i in range(3)
        ]
        errors = self.check(profile_with(*[every_instance(**link) for link in links]))
        self.assertRefused(errors, "uart", "2")

    def test_too_many_components(self):
        instances = [{"type": "sht3x", "name": f"s{i}",
                      "sensor": {"bus": "i2c0", "address": "0x44"}} for i in range(17)]
        self.refused(profile_with(*instances), "components")

    def test_spi_bus_pins_are_checked(self):
        profile = profile_with()
        profile["spiBuses"][0]["sck"] = 26
        self.refused(profile, "spiBuses[0].sck", "flash")

    def test_bad_manifest_stops_everything(self):
        self.manifest(dict(EVERY, standard=2))
        self.refused(profile_with(every_instance()), "standard")

    def test_folder_name_is_the_type(self):
        self.manifest(dict(EVERY, type="other"), folder="every")
        self.refused(profile_with(every_instance()), "folder")

    def test_manifest_names_must_differ_and_be_free(self):
        for names in (("type",), ("name",), ("sense", "sense")):
            with self.subTest(names=names):
                resources = [{"name": n, "kind": "digitalIn"} for n in names]
                self.manifest(dict(EVERY, resources=resources, parameters=[]))
                self.refused(profile_with(every_instance()), "component.json")

    def test_manifest_default_matches_its_type(self):
        for parameter in ({"name": "n", "type": "int", "default": True},
                          {"name": "n", "type": "int", "default": 11, "maximum": 10},
                          {"name": "n", "type": "bool", "default": 1}):
            with self.subTest(parameter=parameter):
                self.manifest(dict(EVERY, parameters=[parameter]))
                self.refused(profile_with(every_instance()), "default")

    def test_same_type_in_two_folders(self):
        extra = self.folder / "extra" / "sht3x"
        shutil.copytree(COMPONENTS / "sht3x", extra)
        errors = board_profile.check_file(
            self.write(profile_with()), component_dirs=[COMPONENTS, self.folder / "extra"]
        )
        self.assertRefused(errors, "sht3x", "twice")


class SharedAndTimed(Components):
    def sensor(self, bus="i2c0", name="ambient", address="0x44"):
        return {"type": "sht3x", "name": name, "sensor": {"bus": bus, "address": address}}

    def test_component_cannot_share_the_bus_of_an_expander(self):
        profile = profile_with(self.sensor())
        profile["expanders"] = [
            {"id": "relays", "type": "tca9554", "bus": "i2c0", "address": "0x20"}
        ]
        self.refused(profile, "components[0].sensor.bus", "expander")
        profile["i2cBuses"].append({"id": "i2c1", "sda": 6, "scl": 7, "hz": 100000})
        profile["components"] = [self.sensor("i2c1")]
        self.assertEqual(self.check(profile), [])

    def test_slow_bus_is_refused(self):
        profile = profile_with(self.sensor())
        profile["i2cBuses"][0]["hz"] = 99999
        self.refused(profile, "i2cBuses[0].hz")

    def test_name_of_a_point(self):
        for name in ("I1", "q1"):
            with self.subTest(name):
                self.refused(profile_with(self.sensor(name=name)), "components[0].name", name)

    def test_pwm_frequencies_of_the_chip(self):
        resources = [{"name": f"p{i}", "kind": "pwm", "hz": 1000 + i} for i in range(5)]
        self.manifest(dict(EVERY, type="many", resources=resources, parameters=[]))
        instance = {"type": "many", "name": "m", **{f"p{i}": 10 + i for i in range(5)}}
        self.refused(profile_with(instance), "frequencies", "4")
        same = [{"name": f"p{i}", "kind": "pwm", "hz": 1000} for i in range(5)]
        self.manifest(dict(EVERY, type="many", resources=same, parameters=[]))
        self.assertEqual(self.check(profile_with(instance)), [])

    def test_level_follows_a_boolean_parameter(self):
        lamp = {"name": "lamp", "kind": "digitalOut", "level": {"parameter": "flip"}}
        self.manifest(dict(EVERY, type="lamp", resources=[lamp],
                           parameters=[{"name": "flip", "type": "bool", "default": False}]))
        manifests = component_rules.load_manifests([self.library])
        for given, level in (({}, "false"), ({"flip": True}, "true")):
            with self.subTest(given=given):
                profile = profile_with({"type": "lamp", "name": "l", "lamp": 14, **given})
                self.assertEqual(self.check(profile), [])
                arguments = component_rules.resolve(profile, manifests)[1][0]["arguments"]
                self.assertEqual(arguments, [f"resources.outputPin(14, {level})", level])

    def test_level_must_name_a_boolean_parameter(self):
        for parameters in ([], [{"name": "flip", "type": "int", "default": 1}]):
            with self.subTest(parameters=parameters):
                lamp = {"name": "lamp", "kind": "digitalOut", "level": {"parameter": "flip"}}
                self.manifest(dict(EVERY, resources=[lamp], parameters=parameters))
                self.refused(profile_with(), "flip")

    def test_template_starts_at_its_rest_level(self):
        manifest = component_rules.load_manifest(COMPONENTS / "_template" / "component.json")
        self.assertEqual(manifest["resources"][0]["level"], {"parameter": "inverted"})


class Libraries(Components):
    """PlatformIO does not see what the generated header includes: the build names the
    libraries of the components."""

    BOARD = {
        "build.mcu": "esp32s3",
        "upload.flash_size": "16MB",
        "build.arduino.memory_type": "qio_opi",
        "build.extra_flags": ["-DBOARD_HAS_PSRAM"],
    }

    def prepare(self, profile):
        path = self.write(profile)
        return board_header.prepare(
            "sample_board", self.BOARD.get, self.folder / "build", path.parent,
            component_dirs=[self.library, COMPONENTS],
        )

    def library_file(self, content):
        (self.library / "every" / "library.json").write_text(content, encoding="utf-8")

    def test_libraries_of_the_components_used(self):
        self.library_file('{"name": "mine-every", "version": "1.0.0"}')
        sensors = [
            {"type": "sht3x", "name": f"s{i}",
             "sensor": {"bus": "i2c0", "address": address}}
            for i, address in enumerate(("0x44", "0x45"))
        ]
        profile = profile_with(*sensors, every_instance(sensor={"bus": "i2c0", "address": "0x44"}))
        profile["components"] = sensors
        self.assertEqual(self.prepare(profile).libraries, ["plc-component-sht3x"])
        profile["components"] = [every_instance()]
        self.assertEqual(self.prepare(profile).libraries, ["mine-every"])

    def test_no_component_no_library(self):
        self.assertEqual(self.prepare(copy.deepcopy(MINIMAL)).libraries, [])

    def test_component_without_library_file_stops_the_build(self):
        with self.assertRaisesRegex(board_header.BuildError, "library.json"):
            self.prepare(profile_with(every_instance()))
        for content in ("{}", "[]", '{"name": 3}', "{"):
            with self.subTest(content):
                self.library_file(content)
                with self.assertRaisesRegex(board_header.BuildError, "library.json"):
                    self.prepare(profile_with(every_instance()))


@unittest.skipIf(COMPILER is None, "g++ not found: the generated code is not compiled")
class Generated(Components):
    def run_program(self, profile):
        self.assertEqual(self.check(profile), [])
        manifests = component_rules.load_manifests([self.library, COMPONENTS])
        header = board_header.render(profile, component_rules.resolve(profile, manifests)[1])
        (self.folder / board_header.HEADER_NAME).write_text(header, encoding="utf-8")
        source = self.folder / "main.cpp"
        source.write_text(MAIN, encoding="utf-8")
        program = self.folder / "program.exe"
        core = ROOT / "firmware" / "lib" / "core" / "src" / "plc"
        command = [COMPILER, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-static"]
        command += [f"-I{path}" for path in (self.folder, *INCLUDES, self.library / "every",
                                             COMPONENTS / "sht3x")]
        command += [str(source), str(COMPONENTS / "sht3x" / "sht3x.cpp"), "-o", str(program)]
        names = ("component_host.cpp", "crc32.cpp", "program.cpp", "block.cpp")
        command += [str(core / name) for name in names]
        build = subprocess.run(command, capture_output=True, text=True)
        self.assertEqual(build.returncode, 0, build.stderr)
        run = subprocess.run([str(program)], capture_output=True, text=True, check=True)
        return run.stdout.splitlines()

    def test_resources_and_parameters_reach_the_components(self):
        sensor = {"type": "sht3x", "name": "ambient",
                  "sensor": {"bus": "i2c0", "address": "0x45"}}
        lines = self.run_program(profile_with(every_instance(count=7), sensor))
        self.assertEqual(
            sorted(lines),
            sorted([
                "i2c 0 68", "spi 0 10 1000000", "serial 1 11 12 9600", "input 13 1",
                "output 14 1", "pwm 15 20000", "pulses 16", "analog 2", "counter 17",
                "every count=7 fast=1", "i2c 0 69",
                "added 1 count 2 components 2 spi 1", "bus 38 39 40",
            ]),
        )

    def test_default_parameter(self):
        lines = self.run_program(profile_with(every_instance(fast=False)))
        self.assertIn("every count=5 fast=0", lines)

    def test_no_component(self):
        profile = copy.deepcopy(MINIMAL)
        self.assertEqual(self.run_program(profile), ["added 1 count 0 components 0 spi 0"])


if __name__ == "__main__":
    unittest.main()
