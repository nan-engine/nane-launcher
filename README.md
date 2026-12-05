# nane Launcher

nane Launcher manages game projects, installations of [nane](https://github.com/nan-engine/nane), [Character Studio](https://github.com/nan-engine/nane-character) and [Vegetation Studio](https://github.com/nan-engine/nane-vegetation). Both desktop builds use C++ and Dear ImGui.

## Run

Extract the entire Windows x64 ZIP and open `nane_launcher.exe`. On Linux x86-64, extract the ZIP and run `./nane-launcher`. Linux requires X11 or XWayland. Install curl to download releases. Git is required for source installations.

On Windows the launcher uses FIFO presentation, redraws at up to 60 FPS during interaction and waits for events when idle. An active installation or shipping job also wakes it for progress updates.

## Install an engine or studio

To install a ready-to-run engine, open **Engines and studios → Prebuilt release**, click **Refresh releases**, choose a version and click **Download and use**. The launcher verifies the platform archive against its GitHub SHA-256 digest and activates it for projects.

For source installations select **Build from source** (engine) or choose a studio, then click **Refresh tags**. Choose a Git tag and click **Install selected tag**. On Windows, the engine supports Release, Debug and ASan. Each selected configuration is built from the chosen tag and registered separately. Build logs are saved alongside the source. The engine requires Visual Studio 2022 Desktop development with C++, CMake and access to the pinned dependencies.

For a studio, the launcher first looks for the Windows x64 ZIP attached to the selected GitHub Release. When a tag only contains source, Windows builds it using a local Release tools SDK. Install a Release engine or set `NaneTools_DIR` to the SDK's `cmake` directory. Linux records the downloaded source directory. Engine tags from 0.1.1 support the native Linux Release build.

**Attach local bin** registers an existing build. Choose **Use version** to switch the active installation. Native Linux executables run directly. Windows executables require Wine on Linux.

## Update the launcher

Starting with 0.1.2, click **Updates...** to see newer stable releases for this platform. Select the version and click **Install and restart**. The launcher downloads the ZIP, checks its SHA-256 and executable version, then closes. Its native updater replaces the installed files and starts the selected version. Keep the extracted launcher in a writable directory. Project settings and the installation catalog live in the separate data directory. Checking and installing updates are both manual.

## Projects and settings

Use **New project** or **Add existing** to populate the project list. Select a project to open its editor or run the game. The studio buttons start the active studio in its own workspace. Use **Scan Folder** to register projects in a directory. On Windows you can also build C++ modules and ship Release games.

Windows stores the catalog and project registry in `%LOCALAPPDATA%\nane\launcher`. Linux uses `$XDG_DATA_HOME/nane/launcher`, defaulting to `~/.local/share/nane/launcher`. Both versions reuse existing 0.1.0 data. Set `NANE_LAUNCHER_HOME` for an alternate location. On Windows, `--registry` overrides the project list and `NANE_PROJECTS_ROOT` sets the starting directory for new projects.

The catalog is also available from the command line.

```text
--launcher-updates
--launcher-update <newer-version>
--engine-releases
--engine-install 0.1.1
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
