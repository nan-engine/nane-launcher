# Nain Launcher

Nain Launcher manages game projects, installations of [nane](https://github.com/nan-engine/nane), [Character Studio](https://github.com/nan-engine/nane-character) and [Vegetation Studio](https://github.com/nan-engine/nane-vegetation) on Windows x64.

Download the Windows build from [Releases](https://github.com/nan-engine/nane-launcher/releases), extract the entire archive and open `nane_launcher.exe`. Install Python 3.10 or newer with Tk and add `pythonw.exe` to PATH to use the version catalog.

## Install an engine or studio

Open **Engines and studios**, choose a repository, then **Refresh tags**. Select a tag and choose **Install selected tag**. For the engine, check any combination of Release, Debug and ASan. The launcher fetches the exact Git tag, runs the selected native builds and registers each successful configuration. Use **Use selected version** to choose which installation opens projects. Source builds require Git for Windows, Visual Studio 2022 Desktop development with C++, CMake and network access for the pinned dependencies. Build logs are saved beside the installed source.

For a studio, the launcher downloads the Windows x64 ZIP attached to the selected tag's GitHub Release. If the tag only provides source, the launcher builds it with the local Release tools SDK. Install a Release engine or supply `NaneTools_DIR` for this fallback. A packaged studio runs with its own runtime. **Attach local bin** also accepts an existing build directory containing the product's executable.

## Work with a project

Use **New Project**, **Add Existing** or **Scan Folder** in the main window. Select a project to open the editor, run the game, build its C++ module, bundle the runtime or ship a Release game. **Open Character Studio** and **Open Vegetation Studio** start the active studio in its own workspace. Choosing a project does not pass its path to either studio. Both studios can also start directly from **Engines and studios**.

The project list and installation catalog are stored under `%LOCALAPPDATA%\nane\launcher`. Set `NANE_LAUNCHER_HOME` to relocate both, `NANE_PROJECTS_ROOT` to set the default directory for new games, or use the existing `--registry` option for an alternate project list. See `nane_launcher.exe --help` for the project CLI.

## Build and run

Install Python 3.10 or newer with Tk and add `pythonw.exe` to PATH for the version catalog. Set `NaneTools_DIR` to the `cmake` directory of the Release [tools SDK](https://github.com/nan-engine/nane/blob/main/docs/ENGINE_MODULES.md). Run `scripts\build_windows.cmd` and start `build\windows-release\bin\nane_launcher.exe`. The build copies the required private runtime into that directory. You can start the launcher before installing any engine.
