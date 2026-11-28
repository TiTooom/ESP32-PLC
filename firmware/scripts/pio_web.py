# PlatformIO pre-build script: builds the web editor and puts its page into the firmware.
# custom_web_page = no builds a firmware without the editor.
import sys
from pathlib import Path

Import("env")  # noqa: F821, provided by PlatformIO

project = Path(env.subst("$PROJECT_DIR"))
sys.path.insert(0, str(project / "scripts"))

import web_page  # noqa: E402

folder = Path(env.subst("$BUILD_DIR")) / "web"
# Cleaning, and the reading of the project by an editor, need no page.
if not (env.IsCleanTarget() or env.IsIntegrationDump()):
    try:
        web_page.prepare(
            str(env.GetProjectOption("custom_web_page", "")), project.parent / "web-editor", folder
        )
    except web_page.PageError as error:
        sys.stderr.write(f"Web page refused:\n{error}\n")
        env.Exit(1)
env.Append(CPPPATH=[str(folder)])
