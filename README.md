# nane Launcher

nane Launcher manages game projects, installations of [nane](https://github.com/nan-engine/nane), [Character Studio](https://github.com/nan-engine/nane-character) and [Vegetation Studio](https://github.com/nan-engine/nane-vegetation). Both desktop builds use C++ and Dear ImGui.

## Run

Extract the entire Windows x64 ZIP and open `nane_launcher.exe`. On Linux x86-64, extract the ZIP and run `./nane-launcher`. Linux requires X11 or XWayland. Install curl to download releases. Git is required for source installations.

On Windows the launcher uses FIFO presentation, redraws at up to 60 FPS during interaction and waits for events when idle. An active installation or shipping job also wakes it for progress updates.

Open `nane_launcher.exe` directly for desktop use. **Output** shows live messages from the launcher, editor, games, studios and tools started here. The source includes the process ID so you can distinguish simultaneous sessions. **Diagnostics** filters warnings and errors. Closing the launcher leaves the applications running.

CLI commands and `--plugins-mcp` use the calling terminal or redirected streams. A `.cmd` script runs inside its own command shell.

## Install an engine or studio

To install a ready-to-run engine, open **Engines and studios → Prebuilt release**, click **Refresh releases**, choose a version and click **Download and use**. The launcher verifies the platform archive against its GitHub SHA-256 digest and activates it for projects.

For source installations select **Build from source** (engine) or choose a studio, then click **Refresh tags**. Choose a Git tag and click **Install selected tag**. On Windows, the engine supports Release, Debug and ASan. Each selected configuration is built from the chosen tag and registered separately. Build logs are saved alongside the source. The engine requires Visual Studio 2022 Desktop development with C++, CMake and access to the pinned dependencies.

For a studio, the launcher first looks for the Windows x64 ZIP attached to the selected GitHub Release. When a tag only contains source, Windows builds it using a local Release tools SDK. Install a Release engine or set `NaneTools_DIR` to the SDK's `cmake` directory. Linux records the downloaded source directory. Engine tags from 0.1.1 support the native Linux Release build.

**Attach local bin** registers an existing build. Choose **Use version** to switch the active installation. Native Linux executables run directly. Windows executables require Wine on Linux.

## Windows workspace

Use **Ctrl+F** to filter projects by name, folder or scene. Press **Enter** to open the selected result. The list keeps pinned projects first and sorts the remaining rows by the column you choose. Right-click a project for its commands. **Ctrl+N** creates a project and **Ctrl+O** adds an existing one. Use **F5** to reload the registry.

A project can supply a `preview.png` in its root (up to 4 MiB and 1920 × 1080). The launcher bounds the preview cache to 16 images and 9,437,184 pixels in total. The inspector leaves more room for settings when no image is available. The **Output** panel keeps the latest 256 messages for this session.

Open **Engines & studios** directly with `nane_launcher.exe --engines`. Selecting an installed version displays its details. **Use version** activates it. To attach a local build, select the product under **Install a version** before choosing **Attach local bin…**. Attaching also activates the build.

On Windows, **Ship** and **--ship** run the selected engine's packaging code in a separate process. A source installation uses its own Windows Release build even when Debug or ASan is active. A prebuilt installation must be Release. Keep **nane_ship.exe** beside **nane_launcher.exe**.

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

## Project plugins on Windows

With a matching NaneTools SDK and a Windows engine that includes standard plugins, new projects
start with the engine's standard providers. Use **Plugins... → Standard plugins** to change the project
selection. **Disable all** leaves separately installed packages alone. Reopen the project to apply changes.

Select a ready project and choose **Team board** to open its tasks, notes and Canvas assets in a separate window. The selected engine must include `nane_board.exe` and the enabled Team plugin. The project stores its data under `team/`.

For external prebuilt plugins, select Nane 0.1.8 or later and extract a [plugin ZIP](https://github.com/nan-engine/nane-plugins)
to a separate folder. In **Plugins → + Add plugin → Prebuilt DLLs**, enter the directory containing
`nane.plugins.json` and `.nane`. Click **Import package**. Check the source of native DLLs before
enabling them. Dependencies activate automatically. Restart the project to use the new selection.
See the [SDK guide](https://github.com/nan-engine/nane/blob/main/docs/PROJECT_PLUGINS.md) for migration.

To install from source, use Nane 0.1.6 or later. Select a project, click **Plugins...** and choose **+ Add plugin**. Pick [Hello](https://github.com/nan-engine/nane-plugin-hello)
or paste an HTTPS Git URL. **Find versions** lists stable tags. An empty version selects the newest one.
Use **Build**, then **Enable**, then launch the project. Review the source URLs and commits before
trusting native builds and DLLs. The editor exposes the same panel in **File → Project plugins...**.

**Pull** refreshes a tracked branch or checks the pinned tag. Use **Update to latest** or enter a version
to switch tags. **Rebuild** cleans first. **Disable** keeps the package installed. **Remove** drops unused
dependencies. Resolve failures leave the previous lock intact. Play always opens the project in place with the selected Release engine.

### Shared Windows runtime

Use Nane 0.1.14 or later for linked Windows projects. Select the Release installation
in **Engines and studios** before building the game. With a prebuilt engine, C++ module
builds require Visual Studio 2022 C++, CMake and Ninja on PATH. The matching Tools SDK
provides Ninja in its `tools` directory.

Pass `--registry FILE` or set `NANE_PROJECT_REGISTRY` to isolate a batch build. A new
explicit registry starts empty. Use `--register` or `--scan` to add projects to it.

Select the project, choose a startup scene in **Scenes**, then click **Open in Editor**.
The equivalent CLI command is `nane_launcher --set-startup-scene DIR scenes/level.json`.
For binary Dev V2 projects these names are logical addresses. The selected engine reads
the catalog and data volumes in `assets/store.nane/`. Keep that directory together with
the V2 `project.naneproject.json`, even when there are no loose files in `assets/scenes/`.

Build Game and `--build-all-games` write a small project executable and the selected absolute
Release bin path to `.nane/engine-bin.txt`. Rebuild the engine in that directory to update all
games on the next start. After switching installations, run Build Game to rebind the project
executable. Play uses the current selection directly. Keep the binding machine-local.

A compatible `nane_engine.dll` placed in the project root overrides the shared core. Build Game
preserves it. Remove it to resume sharing. An invalid override stops startup with a diagnostic.
Only **Ship** packages the engine and renderer in a separate output directory. Set
`NANE_TRACE_RUNTIME=1` to print the resolved module paths.

The built-in catalog is [resources/plugins.json](resources/plugins.json). Add a key for each manifest ID
with `name` and `url`. Launcher copies this catalog to its data directory for the editor.
Projects store their graph in `nane.plugins.json`. Restore sources after cloning, then rebuild.
The source workflow needs a plugin-enabled engine, Git, CMake and Visual Studio 2022 C++.

```bat
nane_launcher.exe --plugins DIR list
nane_launcher.exe --plugins DIR disable-standard
nane_launcher.exe --plugins DIR enable-standard
nane_launcher.exe --plugins DIR import --directory EXTRACTED_FOLDER --id rain
nane_launcher.exe --plugins DIR enable --id rain --trust
nane_launcher.exe --plugins DIR versions --id hello
nane_launcher.exe --plugins DIR add --id hello --version v1.1.0
nane_launcher.exe --plugins DIR build --id hello --trust
nane_launcher.exe --plugins DIR enable --id hello --trust
nane_launcher.exe --plugins DIR update --id hello
nane_launcher.exe --plugins-mcp DIR
```

The MCP stdio server exposes `project.plugins` scoped to DIR. Use `tools/list` for the action schema.
The editor exposes this tool when started with `--project DIR --mcp-stdio`.

## Build and package

The Windows build script uses the Release [tools SDK](https://github.com/nan-engine/nane/blob/main/docs/ENGINE_MODULES.md)
from a built sibling Nane checkout. Set `NaneTools_DIR` to the SDK's `cmake` directory to select an installed SDK.
Use a build with standard plugin support for both project management and Ship.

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
