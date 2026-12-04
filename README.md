# nane Launcher

nane Launcher manages game projects, installations of [nane](https://github.com/nan-engine/nane), [Character Studio](https://github.com/nan-engine/nane-character) and [Vegetation Studio](https://github.com/nan-engine/nane-vegetation). Both desktop builds use C++ and Dear ImGui.

## Run

Extract the entire Windows x64 ZIP and open `nane_launcher.exe`. On Linux x86-64, extract the tar.gz and run `./nane-launcher`. Linux requires X11 or XWayland. Install Git to browse tags and fetch sources, and curl to download packaged studios.

## Install an engine or studio

Open **Engines and studios**, choose a product and click **Refresh tags**. Choose a Git tag and click **Install selected tag**. On Windows, the engine supports Release, Debug and ASan. Each selected configuration is built from the chosen tag and registered separately. Build logs are saved alongside the source. The engine requires Visual Studio 2022 Desktop development with C++, CMake and access to the pinned dependencies.

For a studio, the launcher first looks for the Windows x64 ZIP attached to the selected GitHub Release. When a tag only contains source, Windows builds it using a local Release tools SDK. Install a Release engine or set `NaneTools_DIR` to the SDK's `cmake` directory. Linux records the downloaded source directory. The official 0.1.0 engine and studio source builds target Windows.

**Attach local bin** registers an existing build. Choose **Use version** to switch the active installation. Native Linux executables run directly. Windows executables require Wine on Linux.

## Projects and settings

Use **New project** or **Add existing** to populate the project list. Select a project to open its editor or run the game. The studio buttons start the active studio in its own workspace. Use **Scan Folder** to register projects in a directory. On Windows you can also build C++ modules and ship Release games.

Windows stores the catalog and project registry in `%LOCALAPPDATA%\nane\launcher`. Linux uses `$XDG_DATA_HOME/nane/launcher`, defaulting to `~/.local/share/nane/launcher`. Both versions reuse existing 0.1.0 data. Set `NANE_LAUNCHER_HOME` for an alternate location. On Windows, `--registry` overrides the project list and `NANE_PROJECTS_ROOT` sets the starting directory for new projects.

The catalog is also available from the command line.

```text
--catalog-tags nane
--catalog-install nane 0.1.0 Release Debug
--catalog-attach nane-character <bin-directory>
```

## Build and package

On Windows, set `NaneTools_DIR` to the `cmake` directory of the Release [tools SDK](https://github.com/nan-engine/nane/blob/main/docs/ENGINE_MODULES.md). Run:

```bat
scripts\build_windows.cmd
cpack --config build/windows-release/CPackConfig.cmake -B dist
```

On Ubuntu 22.04 x86-64, install a C++20 toolchain, CMake, Ninja, pkg-config and X11 development headers (`libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxtst-dev`). CMake downloads the pinned SDL3, Dear ImGui, JSON and ZIP libraries. The Linux launcher builds independently of the engine SDK.

```sh
cmake -S . -B build/linux-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux-release --parallel
ctest --test-dir build/linux-release --output-on-failure
cpack --config build/linux-release/CPackConfig.cmake -B dist
```
