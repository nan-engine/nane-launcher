"""Offline Git, dependency, build and stdio contract for the Windows launcher."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

APP = Path(sys.argv[1]).resolve()
BASE = "https://plugins.invalid/"
VERSION = "1.0.0"


def command(*args, fail=None, stdin=None):
    result = subprocess.run(args, text=True, input=stdin, capture_output=True, timeout=120,
                            encoding="utf-8", errors="replace")
    if fail:
        assert result.returncode and fail in result.stderr, (args, result.stdout, result.stderr)
    elif result.returncode:
        raise RuntimeError(f"{args}: {result.stdout} {result.stderr}")
    return result.stdout


def dep(name, version=VERSION):
    return dict(id=name, version=version, url=BASE + name)


def repo(root, name, dependencies=(), version=VERSION, engine=">=0.1.0 <0.2.0", tag=True):
    directory = root / name
    directory.mkdir(exist_ok=True)

    def git(*args):
        return command("git", "-C", directory, *args)

    if not (directory / ".git").exists():
        git("init", "-q", "-b", "main")
        git("config", "user.name", "Fixture")
        git("config", "user.email", "fixture@example.invalid")
    (directory / "nane.plugin.json").write_text(json.dumps(
        dict(id=name, engine=engine, version=version, dependencies=dependencies)))
    (directory / "CMakeLists.txt").write_text(
        'cmake_minimum_required(VERSION 3.22)\nproject(fixture LANGUAGES CXX)\n'
        + ''.join(f'if(NOT EXISTS "${{NANE_DEP_{d["id"]}_DLL}}")\n'
                  'message(FATAL_ERROR "Missing dependency binary")\nendif()\n' for d in dependencies)
        + 'add_library(nane_plugin SHARED plugin.cpp)\n')
    (directory / "plugin.cpp").write_text(
        f'extern "C" __declspec(dllexport) int {name}() {{ return 1; }}\n')
    git("add", ".")
    git("commit", "-qm", version)
    if tag:
        git("tag", "v" + version)


def exercise(root):
    project = root / "test project"
    project.mkdir()
    (project / "assets").mkdir()
    # A launcher linked against the old SDK silently skips projects above 131072 draws.
    (project / "project.naneproject.json").write_text(json.dumps(
        {"format": "nane_project", "version": 1, "name": "Plugin test",
         "scene_draw_capacity": 262144,
         "startup_scene": "scenes/editor_scene.json", "executable": "fixture.exe"}))
    home = root / "home"
    home.mkdir()
    bin_dir = root / "engine"
    bin_dir.mkdir()
    os.environ.update(NANE_LAUNCHER_HOME=str(home), GIT_CONFIG_GLOBAL=str(root / "gitconfig"),
                      GIT_CONFIG_NOSYSTEM="1", GIT_TERMINAL_PROMPT="0")
    command("git", "config", "--global", f"url.{root.as_uri()}/.insteadOf", BASE)
    (home / "catalog.json").write_text(json.dumps({"active": {"nane": str(bin_dir)}}))
    # First launch with a custom registry must not import the normal projects.
    os.environ["NANE_PROJECTS_ROOT"] = str(root)
    os.environ["NANE_PROJECT_REGISTRY"] = str(home / "isolated.json")
    assert not json.loads(command(APP, "--list"))["projects"]
    assert not json.loads(command(APP, "--registry", home / "explicit.json", "--list"))["projects"]
    del os.environ["NANE_PROJECT_REGISTRY"]
    discovered = json.loads(command(APP, "--list"))["projects"]
    assert len(discovered) == 1 and discovered[0]["ready"], discovered
    host = bin_dir / "nane-plugin-host.json"
    host.write_text('{"version":"0.1.5","abi":1}')
    lock = project / "nane.plugins.json"

    def run(action, *args, fail=None):
        before = lock.read_bytes() if lock.exists() else None
        result = command(APP, "--plugins", project, action, *args, fail=fail)
        if fail:
            assert before == (lock.read_bytes() if lock.exists() else None)
        else:
            return json.loads(result)

    # Engine-owned DLLs have a separate catalog and never enter the Git lock.
    plugins = bin_dir / "plugins"
    specs = {}
    for key, requires in (("weather", []), ("rain", [dict(id="weather", version=VERSION)])):
        file = plugins / key / f"nane_{key}.dll"
        file.parent.mkdir(parents=True)
        file.write_bytes(key.encode())
        specs[key] = dict(version=VERSION, engine="*", dependencies=requires,
                          binary=hashlib.sha256(file.read_bytes()).hexdigest())
    (plugins / "standard.json").write_text(json.dumps(dict(format=1, packages=specs)))
    assert run("list")["active"] == ["weather", "rain"] and not lock.exists()
    assert not run("disable", "--id", "weather")["active"]
    assert run("enable", "--id", "rain")["active"] == ["weather", "rain"]
    assert not run("disable-standard")["active"]
    assert not json.loads(lock.read_text())["packages"]
    assert not (project / ".nane/plugins/bin").exists()
    assert run("enable-standard")["active"] == ["weather", "rain"]
    (plugins / "weather/nane_weather.dll").unlink()
    assert not run("list")["packages"]

    repo(root, "shared", engine="0.1.5")
    repo(root, "shared", version="1.10.0")
    repo(root, "shared", version="1.9.0")
    repo(root, "parent", [dep("shared")])
    repo(root, "conflict", [dep("shared", "1.9.0")])
    repo(root, "loop", [dep("other")])
    repo(root, "other", [dep("loop")])
    repo(root, "unsupported", engine="0.9.0")
    repo(root, "dependent", [dep("unsupported")])
    assert {"hello", "jolt", "weather", "rain", "snow", "clouds", "storm", "landscape", "vegetation", "scatter"} <= run("list")["registry"].keys()
    assert run("versions", "--url", BASE + "shared")["versions"] == ["v1.10.0", "v1.9.0", "v1.0.0"]
    run("add", "--url", "file:///tmp/repo", fail="HTTPS")
    run("add", "--url", BASE + "loop", fail="cycle")
    run("add", "--url", BASE + "dependent", fail="unsupported requires nane")
    p = run("add", "--url", BASE + "parent")
    assert p["active"] == [] and not p["packages"]["shared"]["direct"]
    run("add", "--url", BASE + "conflict", fail="requires shared")
    run("remove", "--id", "shared", fail="required")
    run("enable", "--id", "parent", "--trust", fail="Build")
    run("build", "--id", "parent", fail="trust=true")
    host.write_text('{"version":"0.1.6","abi":1}')
    run("build", "--id", "parent", "--trust", fail="shared requires nane 0.1.5")
    host.write_text('{"version":"0.1.5","abi":1}')
    assert run("build", "--id", "parent", "--trust")["packages"]["parent"]["built"]
    assert run("enable", "--id", "parent", "--trust")["active"] == ["shared", "parent"]
    offline = root / "offline"
    offline.mkdir()
    (offline / "project.naneproject.json").write_bytes((project / "project.naneproject.json").read_bytes())
    imported = json.loads(command(APP, "--plugins", offline, "import", "--directory", project))
    assert not imported["active"] and all(p["built"] and not p["source"] for p in imported["packages"].values())
    enabled = json.loads(command(APP, "--plugins", offline, "enable", "--id", "parent", "--trust"))
    assert enabled["active"] == ["shared", "parent"]
    next((offline / ".nane/plugins/bin").glob("*.dll")).write_bytes(b"corrupt")
    run("import", "--directory", offline, fail="checksum mismatch")
    run("disable", "--id", "shared", fail="required")
    assert run("disable", "--id", "parent")["active"] == []
    assert not run("pull", "--id", "parent")["changed"]
    # Restore an exact locked graph into a second project without its build cache.
    restored = root / "cloned"
    restored.mkdir()
    for path in (project / "project.naneproject.json", lock):
        (restored / path.name).write_bytes(path.read_bytes())
    clone = json.loads(command(APP, "--plugins", restored, "restore"))
    assert all(p["source"] and not p["built"] for p in clone["packages"].values())
    assert not run("remove", "--id", "parent")["packages"]
    assert not list((project / ".nane/plugins/bin").glob("*.dll"))
    assert not list((project / ".nane/plugins/src").iterdir())
    repo(root, "dev")
    run("add", "--url", BASE + "dev", "--version", "branch:main")
    repo(root, "dev", version="2.0.0", tag=False)
    assert run("pull", "--id", "dev")["packages"]["dev"]["version"] == "2.0.0"
    assert run("update", "--id", "dev")["packages"]["dev"]["version"] == VERSION
    command("git", "-C", root / "dev", "tag", "-f", "v" + VERSION)
    run("pull", "--id", "dev", fail="tag and manifest version disagree")
    repo(root, "dev", version=VERSION, tag=False)
    command("git", "-C", root / "dev", "tag", "-f", "v" + VERSION)
    run("pull", "--id", "dev", fail="tag moved")
    calls = [("initialize", {"protocolVersion": "2025-11-25"}), ("tools/list", {}),
             ("tools/call", {"name": "project.plugins", "arguments": {"action": "list"}}),
             ("tools/call", {"name": "project.plugins", "arguments": {"action": "build", "id": "dev"}})]
    messages = "".join(json.dumps(dict(jsonrpc="2.0", id=i, method=m, params=p)) + "\n"
                       for i, (m, p) in enumerate(calls))
    replies = [json.loads(line)["result"] for line in
               command(APP, "--plugins-mcp", project, stdin=messages).splitlines()]
    assert replies[1]["tools"][0]["name"] == "project.plugins"
    assert "dev" in replies[2]["structuredContent"]["packages"]
    assert replies[3]["isError"]


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="nane-plugins-") as temp:
        exercise(Path(temp))
