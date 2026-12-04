# Nain Launcher

Nain Launcher manages game projects, installations of [nane](https://github.com/nan-engine/nane), [Character Studio](https://github.com/nan-engine/nane-character) and [Vegetation Studio](https://github.com/nan-engine/nane-vegetation) on Windows x64 and Linux x86-64.

Extract the Windows ZIP and open `nane_launcher.exe`. On Linux, extract the tar.gz and run `./nane-launcher` from its directory. The archives include the Python and Tk runtime used by the catalog.

The native Linux launcher lists and downloads source tags and manages projects in `$XDG_DATA_HOME/nane/launcher` (default `~/.local/share/nane/launcher`). It can create a standard project, attach a compiled tool, open a project in the editor, or start either studio independently. Native Linux executables launch directly. Windows executables require Wine. The official 0.1.0 engine and studio build scripts target Windows x64. Release, Debug and ASan compilation, C++ game-module builds and shipping are available in the Windows launcher.

## Install an engine or studio

Open **Engines and studios**, choose a repository, then **Refresh tags**. Select a tag and choose **Install selected tag**. For the engine, check any combination of Release, Debug and ASan. The launcher fetches the exact Git tag, runs the selected native builds and registers each successful configuration. Use **Use selected version** to choose which installation opens projects. Source builds require Git for Windows, Visual Studio 2022 Desktop development with C++, CMake and network access for the pinned dependencies. Build logs are saved beside the installed source.

For a studio, the launcher downloads the Windows x64 ZIP attached to the selected tag's GitHub Release. If the tag only provides source, the launcher builds it with the local Release tools SDK. Install a Release engine or supply `NaneTools_DIR` for this fallback. A packaged studio runs with its own runtime. **Attach local bin** also accepts an existing build directory containing the product's executable.

## Work with a project

Use **New Project**, **Add Existing** or **Scan Folder** in the main window. Select a project to open the editor, run the game, build its C++ module, bundle the runtime or ship a Release game. **Open Character Studio** and **Open Vegetation Studio** start the active studio in its own workspace. Choosing a project does not pass its path to either studio. Both studios can also start directly from **Engines and studios**.

The project list and installation catalog are stored under `%LOCALAPPDATA%\nane\launcher`. Set `NANE_LAUNCHER_HOME` to relocate both, `NANE_PROJECTS_ROOT` to set the default directory for new games, or use the existing `--registry` option for an alternate project list. See `nane_launcher.exe --help` for the project CLI.

## Build from source on Windows

Install Python 3.10 or newer with Tk and add `pythonw.exe` to PATH for the version catalog. Set `NaneTools_DIR` to the `cmake` directory of the Release [tools SDK](https://github.com/nan-engine/nane/blob/main/docs/ENGINE_MODULES.md). Run `scripts\build_windows.cmd` and start `build\windows-release\bin\nane_launcher.exe`. The build copies the required private runtime into that directory. You can start the launcher before installing any engine.


## Package the launcher

Use a local Python environment with Tk and `PyInstaller==6.16.0`. On Windows, first build the Release executable with `scripts\build_windows.cmd`. Run `python scripts/package_launcher.py <output-directory>` on each target operating system. Linux packaging only builds the launcher. The supported Linux package baseline is Ubuntu 22.04 x86-64 with a graphical session (X11 or XWayland) and Git for tag operations. Use `./nane-launcher --version` and `./nane-launcher --smoke-test` to check a Linux extraction.
