"""Create the release archive on the target operating system with PyInstaller 6.16."""
import argparse
import json
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
VERSION = "0.1.0"


def pack(output):
    windows = sys.platform == "win32"
    if not (windows or sys.platform == "linux") or platform.machine().lower() not in ("x86_64", "amd64"):
        raise SystemExit("Build the archive on Windows x64 or Linux x86-64.")
    output.mkdir(parents=True, exist_ok=True)
    name = f"nane-launcher-{VERSION}-" + ("windows-x64" if windows else "linux-x86_64")
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        payload = work / name
        payload.mkdir()
        entry = "catalog.pyw" if windows else "linux_launcher.py"
        opts = ["--name", "nane_catalog" if windows else "nane-launcher"]
        if windows:
            opts.extend(["--windowed", "--icon", str(ROOT / "resources/nane-launcher.ico")])
            binary = ROOT / "build/windows-release/bin"
            for item in ("nane_launcher.exe", "render_runtime.json", "assets", "LICENSES", "shaders"):
                src = binary / item
                if src.is_dir():
                    shutil.copytree(src, payload / item)
                else:
                    shutil.copy2(src, payload / item)
            manifest = json.loads((binary / "render_runtime.json").read_text())
            for lib in ["nane_engine.dll", *manifest["libraries"]]:
                shutil.copy2(binary / lib, payload / lib)
        else:
            opts.extend(["--add-data", str(ROOT / "resources/standard") + ":resources/standard"])
            # Relocatable CPython distributions keep their Tcl/Tk libraries outside ldconfig.
            import tkinter
            lib = Path(sys.base_prefix) / "lib"
            for toolkit, version in (("tcl", tkinter.TclVersion), ("tk", tkinter.TkVersion)):
                library = lib / f"lib{toolkit}{version}.so"
                if library.is_file():
                    opts.extend(["--add-binary", str(library) + ":."])
        subprocess.run([sys.executable, "-m", "PyInstaller", "--clean", "--noconfirm", "--onefile",
                        "--distpath", str(payload), "--workpath", str(work / "build"), "--specpath", str(work),
                        *opts, str(ROOT / entry)], cwd=ROOT, check=True)
        shutil.copy2(ROOT / "README.md", payload / "README.md")
        notices = payload / "LICENSES"
        shutil.copytree(ROOT / "resources/notices", notices, dirs_exist_ok=True)
        import sysconfig
        stdlib = Path(sysconfig.get_path("stdlib"))
        import tkinter
        tcl_library = Path(tkinter.Tcl().eval("info library"))
        for src, dest in ((stdlib / "LICENSE.txt", "Python.txt"), (Path(sys.base_prefix) / "LICENSE.txt", "Python.txt"),
                          (tcl_library / "license.terms", "Tcl.txt"), (tcl_library.parent / "tk8.6/license.terms", "Tk.txt")):
            if src.is_file():
                shutil.copy2(src, notices / dest)
        archive = output / (name + (".zip" if windows else ".tar.gz"))
        in_progress = work / archive.name
        if windows:
            with zipfile.ZipFile(in_progress, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as stream:
                for file in sorted(payload.rglob("*")):
                    if file.is_file():
                        stream.write(file, str(file.relative_to(work)))
        else:
            with tarfile.open(in_progress, "w:gz") as stream:
                stream.add(payload, arcname=name)
        # Stage beside the destination for an atomic replacement across filesystems.
        with tempfile.NamedTemporaryFile(dir=output, delete=False) as staging:
            staged = Path(staging.name)
        try:
            shutil.copyfile(in_progress, staged)
            staged.replace(archive)
        finally:
            staged.unlink(missing_ok=True)
        print(archive)


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    cli.add_argument("output", type=Path)
    pack(cli.parse_args().output.resolve())
