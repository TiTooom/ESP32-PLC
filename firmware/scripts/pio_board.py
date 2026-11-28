# PlatformIO pre-build script: builds the board profile named by the environment
# (custom_board_profile) into the firmware.
import sys
from pathlib import Path

Import("env")  # noqa: F821, provided by PlatformIO

sys.path.insert(0, str(Path(env.subst("$PROJECT_DIR")) / "scripts"))

import board_header  # noqa: E402

try:
    prepared = board_header.prepare(
        env.GetProjectOption("custom_board_profile", ""),
        env.BoardConfig().get,
        env.subst("$BUILD_DIR"),
        build_flags=[
            str(env.GetProjectOption(option, ""))
            for option in ("build_flags", "build_unflags")
        ],
    )
except board_header.BuildError as error:
    sys.stderr.write(f"Board profile refused:\n{error}\n")
    env.Exit(1)
else:
    for warning in prepared.warnings:
        sys.stderr.write(f"{warning}\n")
    env.Append(CPPPATH=[str(prepared.include_dir)], CPPDEFINES=prepared.defines)
