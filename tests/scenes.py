"""Select scenes with the real V2 cooker. Set NANE_TEST_ENGINE_BIN to its Release directory."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

if not os.environ.get("NANE_TEST_ENGINE_BIN"):
    print("Set NANE_TEST_ENGINE_BIN to run the binary storage integration test.")
    sys.exit(77)
engine = Path(os.environ["NANE_TEST_ENGINE_BIN"]).resolve()
app = Path(sys.argv[1]).resolve()
cooker = engine / "nane_content_cooker.exe"
with tempfile.TemporaryDirectory(prefix="launcher scenes ") as directory:
    home = Path(directory)
    parent = home / "projects"
    parent.mkdir()
    project = parent / "sample"
    manifest = project / "project.naneproject.json"
    env = dict(os.environ, NANE_LAUNCHER_HOME=directory, NANE_PROJECTS_ROOT=str(parent),
               NANE_PROJECT_REGISTRY=str(home / "registry.json"))
    (home / "catalog.json").write_text(json.dumps({"active": {"nane": str(engine)}}))

    def run(*args, success=True):
        proc = subprocess.run(args, cwd=home, env=env, capture_output=True, timeout=45)
        assert (proc.returncode == 0) == success, proc
        return proc.stdout

    run(app, "--create", "Sample", "--folder", "sample", "--location", parent, "--template", "empty")
    first = project / "assets/scenes/editor_scene.json"
    other = first.with_name("another.json")
    other.write_bytes(first.read_bytes())
    run(cooker, "--migrate-storage", project, "--apply")
    run(cooker, "--migrate-storage", project, "--binary")
    assert (project / "assets/store.nane/catalog.naneidx").is_file()
    first.unlink(missing_ok=True)
    other.unlink(missing_ok=True)
    original = json.loads(manifest.read_bytes())
    assert original["version"] == 2 and original["storage"]["mode"] == "dev"
    original.update(surface_shader="sample", project_keyboard_shortcuts=True,
                    solar_day=dict(date="2026-01-30", latitude=49, longitude=-120, utc_offset_hours=-5),
                    custom={"nested": [2, 3]})
    manifest.write_text(json.dumps(original))
    run(app, "--remove", project)
    run(app, "--register", project)
    run(app, "--remove", project)
    run(app, "--scan", parent)
    scenes = ["scenes/another.json", "scenes/editor_scene.json"]
    for scene in scenes:
        run(app, "--set-startup-scene", project, scene)
        assert json.loads(manifest.read_bytes()) == dict(original, startup_scene=scene)
        info, = json.loads(run(app, "--list"))["projects"]
        assert info["ready"] and info["startup_scene"] == scene and sorted(info["scenes"]) == scenes, info
    saved = manifest.read_bytes()
    for scene in ["scenes/missing.json", "../outside.json"]:
        run(app, "--set-startup-scene", project, scene, success=False)
        assert manifest.read_bytes() == saved
    manifest.unlink()
    run(app, "--register", project, "--init-manifest", success=False)
    assert not manifest.exists() and not first.exists()
