"""Check Windows desktop startup and stdio without a visible terminal."""
import filecmp
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

app, fixture, runtime = map(Path, sys.argv[1:])
for name in ("nane_engine.dll", "SDL3.dll"):
    assert filecmp.cmp(app.parent / name, runtime / name, shallow=False), f"Wrong SDK runtime: {name}"

with app.open("rb") as image:
    image.seek(0x3C)
    pe, = struct.unpack("<I", image.read(4))
    image.seek(pe + 24 + 68)
    subsystem, = struct.unpack("<H", image.read(2))
    assert subsystem == 2, "The launcher must be a Windows GUI executable"

version = subprocess.run([app, "--version"], check=True, capture_output=True, timeout=10)
assert version.stdout.startswith(b"nane Launcher ") and not version.stderr

# Opening the Projects page returns ProjectInspection across the DLL boundary.
# A mismatched SDK can pass --version and crash on the first populated registry.
with tempfile.TemporaryDirectory(prefix="launcher-desktop-") as directory:
    home = Path(directory)
    project = home / "sample"
    scenes = project / "assets/scenes"
    scenes.mkdir(parents=True)
    (scenes / "start.json").write_text("{}")
    (project / "project.naneproject.json").write_text(json.dumps({
        "format": "nane_project", "version": 1, "name": "Sample",
        "startup_scene": "scenes/start.json", "executable": "sample.exe",
        "game_module": "bin/sample.dll"}))
    env = dict(os.environ, NANE_LAUNCHER_HOME=str(home))
    for action in (["--register", "sample"], ["--list"]):
        result = subprocess.run([app, "--registry", "registry.json", *action], cwd=home,
                                env=env, check=True, capture_output=True, timeout=15)
    project_info, = json.loads(result.stdout)["projects"]
    assert project_info["ready"] and project_info["game_module"] == "bin/sample.dll", project_info
    assert project_info["scenes"] == ["scenes/start.json"], project_info
    manifest = project / "project.naneproject.json"
    before = json.loads(manifest.read_bytes())
    before["custom"] = {"preserve": True}
    manifest.write_text(json.dumps(before))
    (scenes / "next.json").write_text("{}")
    select = [app, "--set-startup-scene", project]
    subprocess.run([*select, "scenes/next.json"], cwd=home, env=env, check=True, capture_output=True, timeout=15)
    assert json.loads(manifest.read_bytes()) == dict(before, startup_scene="scenes/next.json")
    # A damaged V2 manifest must not silently fall back to leftover loose files.
    store = project / "assets/store.nane"
    store.mkdir()
    (store / "catalog.naneidx").touch()
    saved = manifest.read_bytes()
    result = subprocess.run([*select, "scenes/start.json"], cwd=home, env=env, capture_output=True, timeout=15)
    assert result.returncode != 0 and b"Dev V2" in result.stderr and manifest.read_bytes() == saved, result

# Simulate Explorer startup with no standard handles supplied by a parent shell.
subprocess.run([fixture, "--local"], creationflags=subprocess.DETACHED_PROCESS, check=True, timeout=10)
