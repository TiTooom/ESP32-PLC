"""The web page embedded in the firmware: the C++ header made from it, and the build."""

import gzip
import random
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "firmware" / "scripts"))

import web_page  # noqa: E402

COMPILER = shutil.which("g++")
POLICY = "default-src 'none'; script-src 'sha256-a+b/c='"
HTML = "<!doctype html><title>é</title>".encode("utf-8")


def embedded(header):
    """The bytes and the policy of a generated header."""
    body = re.search(r"kPageBytes\[\] = \{(.*?)\};", header, re.S).group(1)
    data = bytes(int(value, 16) for value in re.findall(r"0x([0-9a-f]{2})", body))
    policy = re.search(r'sizeof\(kPageBytes\),\s*"(.*?)"\};', header, re.S).group(1)
    return data, policy


class Header(unittest.TestCase):
    def test_holds_the_page_compressed_and_its_policy(self):
        data, policy = embedded(web_page.header(HTML, POLICY))
        self.assertEqual(gzip.decompress(data), HTML)
        self.assertEqual(policy, POLICY)

    def test_is_the_same_each_time(self):
        self.assertEqual(web_page.header(HTML, POLICY), web_page.header(HTML, POLICY))
        # No time of the compression in the file.
        self.assertEqual(embedded(web_page.header(HTML, POLICY))[0][4:8], bytes(4))

    def test_a_page_over_the_budget_is_refused(self):
        noise = random.Random(1).randbytes(web_page.BUDGET + 1)
        with self.assertRaisesRegex(web_page.PageError, "bytes"):
            web_page.header(noise, POLICY)

    def test_an_empty_page_is_refused(self):
        with self.assertRaises(web_page.PageError):
            web_page.header(b"", POLICY)

    def test_a_policy_that_cannot_be_a_header_is_refused(self):
        for policy in ("", 'a "b"', "a\\b", "a\r\nSet-Cookie: x", "é", "x" * 600):
            with self.assertRaisesRegex(web_page.PageError, "policy", msg=repr(policy)):
                web_page.header(HTML, policy)

    @unittest.skipUnless(COMPILER, "g++ not found")
    def test_compiles_and_gives_the_same_bytes(self):
        program = r"""
#include <cstdio>
#include <web_page.h>
int main()
{
    const plc::WebPage& page = plc::generated::kPage;
    std::printf("%s\n", page.policy);
    for (size_t i = 0; i < page.size; ++i) std::printf("%02x", page.data[i]);
}
"""
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "web_page.h").write_text(web_page.header(HTML, POLICY), encoding="utf-8")
            (folder / "main.cpp").write_text(program, encoding="utf-8")
            ports = ROOT / "firmware" / "lib" / "ports" / "src"
            subprocess.run(
                [COMPILER, "-std=c++17", "-Wall", "-Werror", f"-I{ports}", f"-I{folder}",
                 str(folder / "main.cpp"), "-static", "-o", str(folder / "dump.exe")],
                check=True, capture_output=True)
            output = subprocess.run([str(folder / "dump.exe")], check=True,
                                    capture_output=True, text=True).stdout.split("\n")
        self.assertEqual(output[0], POLICY)
        self.assertEqual(gzip.decompress(bytes.fromhex(output[1])), HTML)


class Prepare(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.folder = Path(temporary.name)
        self.editor = self.folder / "editor"
        (self.editor / "node_modules").mkdir(parents=True)
        self.out = self.folder / "out"
        self.commands = []

    def builder(self, html=HTML, code=0, output="", writes=True):
        """Stands for the build of the editor."""
        def run(command, cwd, **options):
            self.commands.append((command, cwd))
            if writes:
                dist = Path(cwd) / "dist"
                dist.mkdir(exist_ok=True)
                (dist / "index.html").write_bytes(html)
                (dist / "policy.txt").write_text(POLICY, encoding="utf-8")
            return subprocess.CompletedProcess(command, code, output, "")
        return run

    def prepare(self, option="", run=None, node="node"):
        include = web_page.prepare(option, self.editor, self.out,
                                   run=run or self.builder(), which=lambda _name: node)
        return (include / "web_page.h").read_text(encoding="utf-8")

    def test_builds_the_editor_and_embeds_its_page(self):
        data, policy = embedded(self.prepare())
        self.assertEqual(gzip.decompress(data), HTML)
        self.assertEqual(policy, POLICY)
        self.assertEqual(self.commands, [(["node", "scripts/build.ts"], self.editor)])

    def test_without_node_says_what_to_do(self):
        with self.assertRaisesRegex(web_page.PageError, "custom_web_page = no"):
            self.prepare(node=None)
        self.assertEqual(self.commands, [])

    def test_without_the_dependencies_says_what_to_do(self):
        (self.editor / "node_modules").rmdir()
        with self.assertRaisesRegex(web_page.PageError, "npm ci"):
            self.prepare()
        self.assertEqual(self.commands, [])

    def test_a_build_that_fails_stops_even_with_a_former_page(self):
        self.prepare()
        with self.assertRaisesRegex(web_page.PageError, "broken here"):
            self.prepare(run=self.builder(code=1, output="broken here", writes=False))

    def test_a_build_that_writes_nothing_is_not_trusted(self):
        self.prepare()
        with self.assertRaises(web_page.PageError):
            self.prepare(run=self.builder(writes=False))

    def test_no_page_on_demand_needs_no_node(self):
        data, policy = embedded(self.prepare("no", node=None))
        page = gzip.decompress(data).decode("utf-8")
        self.assertIn("without the web editor", page)
        self.assertEqual(policy, "default-src 'none'; frame-ancestors 'none'")
        self.assertEqual(self.commands, [])

    def test_another_value_is_refused(self):
        for option in ("yes", "off", "No page"):
            with self.assertRaisesRegex(web_page.PageError, "custom_web_page", msg=option):
                self.prepare(option)

    def test_the_header_is_rewritten_only_when_it_changes(self):
        self.prepare()
        header = self.out / "web_page.h"
        first = header.stat().st_mtime_ns
        self.prepare()
        self.assertEqual(header.stat().st_mtime_ns, first)
        self.prepare(run=self.builder(html=HTML + b"!"))
        self.assertIn(b"!", gzip.decompress(embedded(header.read_text(encoding="utf-8"))[0]))


if __name__ == "__main__":
    unittest.main()
