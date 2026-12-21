"""Check Windows desktop startup and stdio without a visible terminal."""
from pathlib import Path
import struct
import subprocess
import sys

app, fixture = map(Path, sys.argv[1:])
with app.open("rb") as image:
    image.seek(0x3C)
    pe, = struct.unpack("<I", image.read(4))
    image.seek(pe + 24 + 68)
    subsystem, = struct.unpack("<H", image.read(2))
    assert subsystem == 2, "The launcher must be a Windows GUI executable"

version = subprocess.run([app, "--version"], check=True, capture_output=True, timeout=10)
assert version.stdout.startswith(b"nane Launcher ") and not version.stderr

# Simulate Explorer startup with no standard handles supplied by a parent shell.
subprocess.run([fixture, "--local"], creationflags=subprocess.DETACHED_PROCESS, check=True, timeout=10)
