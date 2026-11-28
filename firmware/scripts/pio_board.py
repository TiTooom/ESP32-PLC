# PlatformIO pre-build script: builds the board profile named by the environment
# (custom_board_profile) into the firmware.
import sys
from pathlib import Path

Import("env")  # noqa: F821, provided by PlatformIO

project = Path(env.subst("$PROJECT_DIR"))
sys.path.insert(0, str(project / "scripts"))

import board_header  # noqa: E402

# A profile kept outside board-profiles/: custom_board_profile_dir names its folder.
profile_dir = str(env.GetProjectOption("custom_board_profile_dir", "")).strip()

# Components kept outside the repository: custom_component_dirs, one folder per line or
# separated by commas, in addition to components/. lib_extra_dirs must name them too.
extra = str(env.GetProjectOption("custom_component_dirs", ""))
folders = [project / "components"]
folders += [project / name.strip() for name in extra.replace(",", "\n").splitlines() if name.strip()]

try:
    prepared = board_header.prepare(
        env.GetProjectOption("custom_board_profile", ""),
        env.BoardConfig().get,
        env.subst("$BUILD_DIR"),
        build_flags=[
            str(env.GetProjectOption(option, ""))
            for option in ("build_flags", "build_unflags")
        ],
        component_dirs=folders,
        **({"profiles": project / profile_dir} if profile_dir else {}),
    )
except board_header.BuildError as error:
    sys.stderr.write(f"Board profile refused:\n{error}\n")
    env.Exit(1)
else:
    for warning in prepared.warnings:
        sys.stderr.write(f"{warning}\n")
    env.Append(CPPPATH=[str(prepared.include_dir)], CPPDEFINES=prepared.defines)
    # The library finder does not read what the generated header includes: the libraries
    # of the components are named as dependencies of the project.
    if prepared.libraries:
        wanted = list(env.GetProjectOption("lib_deps", [])) + prepared.libraries
        env.GetProjectConfig().set(f"env:{env['PIOENV']}", "lib_deps", wanted)
