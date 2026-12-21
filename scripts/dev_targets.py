"""
Development build only (env:esp32-s3-dev): a "Screen capture" button in the
PlatformIO sidebar, PROJECT TASKS > esp32-s3-dev > Custom > Screen capture.

It runs tools/screenshot.py on the upload port (no build, no upload): the PNG
is saved in screenshots/ and opened. Needs the development build on the board
and the serial monitor closed. Same as: pio run -e esp32-s3-dev -t screenshot

Loaded as a "pre:" script: when screenshot is the only target it runs right
here and exits, before the ESP-IDF build setup (which would add ~8 s).
"""
import subprocess

from SCons.Script import COMMAND_LINE_TARGETS  # noqa: F401 (PlatformIO / SCons)

Import("env")  # noqa: F821

port = env.GetProjectOption("upload_port", "") or "COM7"  # noqa: F821
cmd = [env.subst("$PYTHONEXE"), env.subst("$PROJECT_DIR/tools/screenshot.py"), "--port", port]  # noqa: F821

if list(COMMAND_LINE_TARGETS) == ["screenshot"]:
    env.Exit(subprocess.call(cmd))  # noqa: F821

env.AddCustomTarget(  # noqa: F821
    name="screenshot",
    dependencies=None,
    actions=[subprocess.list2cmdline(cmd)],
    title="Screen capture",
    description="RC screen -> screenshots/*.png (close the serial monitor first)",
)
