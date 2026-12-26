"""Prove Ship calls the selected engine even with a different DLL next to Launcher."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

app, fixture = map(Path, sys.argv[1:])
with tempfile.TemporaryDirectory(prefix="launcher ship ") as directory:
    root = Path(directory)
    home = root / "home"
    home.mkdir()
    env = dict(os.environ, NANE_LAUNCHER_HOME=str(home))

    def run(bin_dir, expected, project="test game", success=True):
        (home / "catalog.json").write_text(json.dumps({"active": {"nane": str(bin_dir)}}))
        proc = subprocess.run([app, "--ship", project, "--output", "test output"], env=env,
                              cwd=root, capture_output=True, encoding="utf-8", timeout=20)
        assert (proc.returncode == 0) == success, proc
        assert expected in (proc.stdout if success else proc.stderr), proc

    def install(path):
        path.mkdir(parents=True)
        (path / "nane.exe").touch()
        (path / "release.marker").touch()
        shutil.copyfile(fixture, path / "nane_engine.dll")

    packaged = root / "версия" / "bin"
    install(packaged)
    metadata = packaged / "nane-release.json"
    metadata.write_text(json.dumps({"product": "nane", "configuration": "Release"}))
    run(packaged, "result.exe (cooked textures: 37)")
    run(packaged, "Test engine rejected this project", project="broken", success=False)
    metadata.write_text(json.dumps({"product": "nane", "configuration": "Debug"}))
    run(packaged, "Select a Release engine", success=False)

    source = root / "checkout"
    (source / "assets").mkdir(parents=True)
    (source / "cmake").mkdir()
    (source / "cmake/NaneEngineSdk.cmake").touch()
    (source / "CMakeLists.txt").touch()
    debug = source / "build/windows-debug/bin"
    debug.mkdir(parents=True)
    run(debug, "Missing Release engine", success=False)
    release = source / "build/windows-release/bin"
    install(release)
    run(debug, "result.exe (cooked textures: 37)")
    (release / "nane_engine.dll").write_bytes(b"invalid DLL")
    run(release, "Cannot load the selected Release engine", success=False)
