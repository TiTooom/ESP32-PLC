"""Turns the page of the web editor into the C++ header that the firmware is built with.

prepare() is what the PlatformIO script pio_web.py calls.
"""

import gzip
import shutil
import subprocess
from pathlib import Path

HEADER_NAME = "web_page.h"
BUDGET = 500 * 1024  # bytes of the compressed page
MAX_POLICY = 512

# Served by a firmware built without the editor. No style and no script.
PLACEHOLDER = (
    b'<!doctype html><html lang="en"><meta charset="utf-8"><title>ESP32 PLC</title>'
    b"<p>This firmware was built without the web editor (custom_web_page = no). "
    b"The web API answers under /api/.</p>"
)
PLACEHOLDER_POLICY = "default-src 'none'; frame-ancestors 'none'"


class PageError(Exception):
    pass


def header(html, policy):
    """The header holding the page, compressed, and its content security policy."""
    if not html:
        raise PageError("the web page is empty")
    # Written between quotes in C++ and sent as an HTTP header.
    if (not policy or len(policy) > MAX_POLICY
            or any(not " " <= c <= "~" or c in '"\\?' for c in policy)):
        raise PageError(f"the content security policy cannot be used: {policy[:80]!r}")
    # No time in the file: the same page gives the same firmware.
    data = gzip.compress(html, 9, mtime=0)
    if len(data) > BUDGET:
        raise PageError(f"the web page takes {len(data)} bytes compressed, {BUDGET} at most")
    rows = (
        "    " + " ".join(f"0x{byte:02x}," for byte in data[start:start + 12])
        for start in range(0, len(data), 12)
    )
    return "\n".join([
        "// Generated from web-editor/ by scripts/web_page.py. Do not edit.",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "#include <plc/web.h>",
        "",
        "namespace plc::generated {",
        "",
        "inline constexpr uint8_t kPageBytes[] = {",
        *rows,
        "};",
        "inline constexpr WebPage kPage = {kPageBytes, sizeof(kPageBytes),",
        f'    "{policy}"}};',
        "",
        "}  // namespace plc::generated",
        "",
    ])


def _built(editor, run, which):
    """Builds the editor and returns its page and policy."""
    node = which("node")
    if node is None:
        raise PageError(
            "Node.js (24 or later) is needed to build the web editor. Install it, or set "
            "custom_web_page = no to build a firmware without the editor.")
    if not (editor / "node_modules").is_dir():
        raise PageError(f"The tools of the web editor are missing: run npm ci in {editor}")
    files = (editor / "dist" / "index.html", editor / "dist" / "policy.txt")
    # A former page must not stand for the one of this build.
    for file in files:
        file.unlink(missing_ok=True)
    done = run([node, "scripts/build.ts"], cwd=editor, capture_output=True, text=True,
               encoding="utf-8", errors="replace")
    if done.returncode != 0:
        raise PageError(f"The web editor does not build:\n{done.stdout}{done.stderr}")
    if not all(file.is_file() for file in files):
        raise PageError("The build of the web editor wrote no page")
    return files[0].read_bytes(), files[1].read_text(encoding="utf-8")


def prepare(option, editor, out_dir, run=subprocess.run, which=shutil.which):
    """Writes the header into out_dir and returns that folder.

    option: custom_web_page, empty to build the editor, "no" for a firmware without it.
    """
    option = option.strip()
    if option == "no":
        page = PLACEHOLDER, PLACEHOLDER_POLICY
    elif option == "":
        page = _built(Path(editor), run, which)
    else:
        raise PageError(f'custom_web_page is "no" or absent, not "{option}"')
    text = header(*page)
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    target = out_dir / HEADER_NAME
    # Left alone when unchanged, so that nothing is compiled again.
    if not target.is_file() or target.read_text(encoding="utf-8") != text:
        target.write_text(text, encoding="utf-8", newline="\n")
    return out_dir
