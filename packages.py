"""Global tool and engine installations for Nain Launcher (Windows x64)."""
from contextlib import contextmanager
import hashlib
import json
import msvcrt
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from urllib.error import HTTPError
from urllib.parse import quote
from urllib.request import urlopen
import zipfile

HOME = Path(os.environ.get("NANE_LAUNCHER_HOME") or Path(os.environ["LOCALAPPDATA"]) / "nane" / "launcher")
PRODUCTS = {
    "nane": ("nane", "nane_editor.exe"),
    "nane-character": ("Character Studio", "nane_character_studio.exe"),
    "nane-vegetation": ("Vegetation Studio", "nane_vegetation_studio.exe"),
}
CONFIGS = ("Release", "Debug", "ASan")
ORG = "https://github.com/nan-engine"
NO_WINDOW = subprocess.CREATE_NO_WINDOW


def state():
    try:
        return json.loads((HOME / "catalog.json").read_text(encoding="utf-8"))
    except FileNotFoundError:
        return {"installed": [], "active": {}}


@contextmanager
def lock(name):
    HOME.mkdir(parents=True, exist_ok=True)
    with (HOME / name).open("a+b") as handle:
        handle.seek(0)
        try:
            msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError as exc:
            raise RuntimeError("Another catalog operation is in progress. Try again when it finishes.") from exc
        try:
            yield
        finally:
            handle.seek(0)
            msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)


def activate(product, label, folder):
    folder = Path(folder).resolve()
    names = [PRODUCTS[product][1]]
    if product == "nane":
        names.append("nane.exe")
    for name in names:
        if not (folder / name).is_file():
            raise ValueError(f"Missing {name} in {folder}")
    row = dict(product=product, label=label, bin=str(folder))
    with lock("catalog.lock"):
        data = state()
        data["installed"] = [r for r in data["installed"] if (r["product"], r["bin"]) != (product, str(folder))]
        data["installed"].append(row)
        data["active"][product] = str(folder)
        tmp = HOME / "catalog.json.tmp"
        tmp.write_text(json.dumps(data, indent=2), encoding="utf-8")
        tmp.replace(HOME / "catalog.json")


def git(*args, cwd=None):
    env = {**os.environ, "GIT_TERMINAL_PROMPT": "0", "GCM_INTERACTIVE": "never"}
    p = subprocess.run(["git", *args], cwd=cwd, env=env, capture_output=True, encoding="utf-8",
                       errors="replace", creationflags=NO_WINDOW, timeout=600)
    if p.returncode:
        raise RuntimeError(p.stderr.strip() or "Git command failed")
    return p.stdout


def tags(remote):
    lines = git("ls-remote", "--sort=-version:refname", "--refs", "--tags", remote)
    return {ref.removeprefix("refs/tags/"): oid for oid, ref in (line.split("\t") for line in lines.splitlines())}


def checkout(root, remote, tag, oid):
    root.mkdir(parents=True, exist_ok=True)
    if not (root / ".git").is_dir():
        git("init", "--quiet", cwd=root)
    git("fetch", "--quiet", "--depth=1", "--no-tags", remote, "refs/tags/" + tag, cwd=root)
    if git("rev-parse", "FETCH_HEAD", cwd=root).strip() != oid:
        raise RuntimeError("This tag changed. Refresh the tag list before installing.")
    git("checkout", "--quiet", "--detach", "FETCH_HEAD", cwd=root)


def build(cmd, source, log, env=None):
    with log.open("a", encoding="utf-8") as output:
        p = subprocess.run(cmd, cwd=source, env=env, stdout=output, stderr=subprocess.STDOUT, creationflags=NO_WINDOW)
    if p.returncode:
        raise RuntimeError(f"Build failed ({p.returncode}). See {log}")


def install(product, tag, oid, configs, progress, remote=None):
    if not configs or any(c not in CONFIGS for c in configs):
        raise ValueError("Select at least one supported build configuration.")
    if product != "nane":
        configs = ["Release"]
    remote = remote or f"{ORG}/{product}.git"
    key = hashlib.sha256((remote + "\n" + tag + "\n" + oid).encode()).hexdigest()[:16]
    folder = HOME / "versions" / product / key
    source = folder / "source"
    with lock(product + "-install.lock"):
        folder.mkdir(parents=True, exist_ok=True)
        if product != "nane" and not (folder / "binary").exists():
            archive_url = f"{ORG}/{product}/releases/download/{quote(tag, safe='')}/{product}-windows-x64.zip"
            if remote == f"{ORG}/{product}.git":
                progress("Checking for a packaged studio…")
                try:
                    with urlopen(archive_url, timeout=45) as response, tempfile.TemporaryDirectory(dir=folder) as tmp:
                        archive = Path(tmp) / "release.zip"
                        with archive.open("wb") as out:
                            shutil.copyfileobj(response, out)
                        dest = Path(tmp) / "bin"
                        with zipfile.ZipFile(archive) as z:
                            for member in z.infolist():
                                path = (dest / member.filename).resolve()
                                if not path.is_relative_to(dest) or ":" in member.filename:
                                    raise ValueError("Invalid release archive path.")
                            z.extractall(dest)
                        if not (dest / PRODUCTS[product][1]).is_file():
                            raise ValueError("Studio release is missing its executable.")
                        dest.rename(folder / "binary")
                except HTTPError as exc:
                    if exc.code != 404:
                        raise
        if (folder / "binary").is_dir():
            activate(product, tag, folder / "binary")
            return
        progress(f"Fetching {product} at {tag}…")
        checkout(source, remote, tag, oid)
        # Keep this checkout at a stable path. CMake stores absolute source and build paths.
        for cfg in configs:
            tree = source / "build" / ("windows-" + cfg.lower())
            log = folder / ("build-" + cfg + ".log")
            progress(f"Building {product} · {cfg}\n{log}")
            if product == "nane":
                env = dict(os.environ)
                env.setdefault("NANE_DEPENDENCY_CACHE", str(HOME / "deps"))
                build(["cmd.exe", "/d", "/c", r"scripts\build_windows.cmd", cfg], source, log, env)
            else:
                sdk = Path(os.environ.get("NaneTools_DIR") or Path(os.environ["LOCALAPPDATA"]) / "nane/SDK/windows-release/cmake")
                if not (sdk / "NaneToolsConfig.cmake").is_file():
                    engine = state()["active"].get("nane")
                    if not engine:
                        raise ValueError("This tag has no binary release. Install a Release engine or set NaneTools_DIR to a Release SDK.")
                    engine_tree = Path(engine).parents[1] / "windows-release"
                    prefix = folder / "sdk"
                    build(["cmake", "--install", str(engine_tree), "--component", "NaneTools", "--prefix", str(prefix)], source, log)
                    sdk = prefix / "cmake"
                build(["cmd.exe", "/d", "/c", r"scripts\build_windows.cmd"], source, log, {**os.environ, "NaneTools_DIR":str(sdk)})
            activate(product, f"{tag} · {cfg}", tree / "bin")


def open_studio(product):
    if product == "nane":
        raise ValueError("Select a studio.")
    folder = state()["active"].get(product)
    if not folder:
        raise ValueError("Install or attach a studio first.")
    exe = Path(folder) / PRODUCTS[product][1]
    subprocess.Popen([str(exe)], cwd=exe.parent, creationflags=NO_WINDOW)
