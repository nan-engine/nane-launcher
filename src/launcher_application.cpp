#include "launcher_application.hpp"
#include "plugin_commands.hpp"

#include "fatal.hpp"
#include "runtime_assets.hpp"

#include <fstream>
#include "window_icon_sdl.hpp"

#include <imgui_impl_sdl3.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <string_view>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace nane {
namespace {

using Json = nlohmann::json;

[[nodiscard]] std::string path_to_utf8_str(const std::filesystem::path& path) {
    const std::u8string u8 = path.u8string();
    std::string out(u8.size(), '\0');
    std::transform(
        u8.begin(),
        u8.end(),
        out.begin(),
        [](const char8_t ch) { return static_cast<char>(ch); });
    return out;
}

[[nodiscard]] std::filesystem::path path_from_utf8_str(
    const std::string_view text) {
    std::u8string u8(text.size(), u8'\0');
    std::transform(
        text.begin(),
        text.end(),
        u8.begin(),
        [](const char ch) {
            return static_cast<char8_t>(static_cast<unsigned char>(ch));
        });
    return std::filesystem::path(u8);
}

std::filesystem::path environment_path(const wchar_t* name) {
    std::wstring value(32768, L'\0');
    const DWORD size = GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size()));
    if (!size || size >= value.size()) return {};
    value.resize(size);
    return value;
}

std::filesystem::path launcher_home() {
    const auto custom = environment_path(L"NANE_LAUNCHER_HOME");
    return custom.empty() ? environment_path(L"LOCALAPPDATA") / "nane" / "launcher" : custom;
}

std::filesystem::path projects_root() {
    if (auto path = environment_path(L"NANE_PROJECTS_ROOT"); !path.empty()) return path;
    return environment_path(L"USERPROFILE") / "Documents" / "nane" / "Projects";
}

bool use_default_registry(const LauncherCliOptions& options) {
    return options.registry_path.empty() && environment_path(L"NANE_PROJECT_REGISTRY").empty();
}

std::filesystem::path active_bin(const char* product) {
    std::ifstream stream(launcher_home() / "catalog.json");
    if (!stream) return {};
    const Json catalog = Json::parse(stream, nullptr, false);
    if (!catalog.is_object() || !catalog.contains("active")) return {};
    const auto& active = catalog.at("active");
    if (!active.is_object() || !active.contains(product) || !active.at(product).is_string()) return {};
    return path_from_utf8_str(active.at(product).get<std::string>());
}

void select_engine() {
    const auto dir = active_bin("nane");
    // An empty catalog must also suppress auto-discovery from the invoking shell's directory.
    const auto selected = dir.empty() ? launcher_home() / "no-engine-selected" : dir;
    SetEnvironmentVariableW(L"NANE_ENGINE_BIN", selected.c_str());
}

// Snapshot the selection before queuing a job. A focus change can reload
// the catalog and change NANE_ENGINE_BIN while the worker is running.
std::filesystem::path shipping_bin() {
    const auto selected = configured_engine_bin();
    if (!selected) return {};
    std::error_code ec;
    if (std::filesystem::is_regular_file(*selected / "nane-release.json", ec)) {
        std::ifstream stream(*selected / "nane-release.json");
        const auto info = Json::parse(stream, nullptr, false);
        if (info.is_object() && info.contains("product") && info["product"] == "nane" &&
            info.contains("configuration") && info["configuration"] == "Release")
            return *selected;
        return {};
    }
    if (const auto workspace = find_engine_workspace_root())
        return *workspace / "build" / "windows-release" / "bin";
    return {};
}

// The launcher may still be linked to a V1 Tools SDK. The selected engine
// validates V2 and owns its DDC, module and runtime packaging.
Json storage_manifest(const std::filesystem::path& root) {
    std::error_code ec;
    const auto file=root/project_manifest_filename;
    if (std::filesystem::file_size(file,ec)>maximum_project_manifest_bytes || ec) return {};
    std::ifstream stream(file,std::ios::binary);
    const auto doc=Json::parse(stream,nullptr,false);
    if (!doc.is_object() || !doc.contains("version") || doc.at("version")!=2) return {};
    return doc;
}
Json storage_command(const std::filesystem::path& root,const char* action) {
    const auto bin=shipping_bin();
    if (bin.empty() || !std::filesystem::is_regular_file(bin/"nane_content_cooker.exe"))
        throw std::runtime_error("Select a Release engine with V2 support.");
    const auto output=catalog::run({path_to_utf8_str(bin/"nane_content_cooker.exe"),action,
        path_to_utf8_str(std::filesystem::absolute(root))});
    return Json::parse(output.substr(output.rfind('\n')+1));
}
ProjectInspection inspect_selected_project(const std::filesystem::path& root) {
    auto info=inspect_project_directory(root);
    std::error_code ec;
    const bool binary = std::filesystem::is_regular_file(root / "assets/store.nane/catalog.naneidx", ec);
    if (!binary && info.state==ProjectDiskState::ready) return info;
    const auto doc=storage_manifest(root);
    if (doc.empty()) {
        if (binary) {
            info.state = ProjectDiskState::invalid_manifest;
            info.scene_relative_paths.clear();
            info.startup_scene_exists = false;
            info.diagnostic = "Found a binary scene catalog. Restore the Dev V2 project.naneproject.json "
                              "from a backup or version control. Keep assets/store.nane intact.";
        }
        return info;
    }
    if (info.state==ProjectDiskState::ready && info.startup_scene_exists) return info;
    info.state=ProjectDiskState::invalid_manifest;
    try {
        const auto data=storage_command(root,"--inspect-storage");
        auto path=[&](const char* key){return path_from_utf8_str(data.at(key).get<std::string>());};
        info.project_directory=path("project_directory");
        info.assets_directory=path("assets_directory");
        info.executable_path=path("executable_path");
        info.engine_dll_path=path("engine_dll_path");
        info.game_module_path=path("game_module_path");
        info.cmake_lists_path=path("cmake_lists_path");
        info.icon_file_path=path("icon_file_path");
        info.scene_relative_paths=data.at("scene_relative_paths").get<std::vector<std::string>>();
        info.startup_scene_exists=data.at("startup_scene_exists");
        info.runtime_bundled=data.at("runtime_bundled");
        info.engine_dll_exists=data.at("engine_dll_exists");
        info.has_cpp_code=data.at("has_cpp_code");
        info.game_module_built=data.at("game_module_built");
        info.icon_exists=data.at("icon_exists");
        info.manifest.name=doc.at("name");
        info.manifest.description=doc.value("description","");
        info.manifest.startup_scene=doc.value("startup_scene","scenes/editor_scene.json");
        info.manifest.game_module=doc.value("game_module","");
        info.manifest.executable=doc.value("executable","");
        info.manifest.icon_path=doc.value("icon","icon.ico");
        info.manifest.template_id=doc.value("template","standard");
        info.diagnostic.clear();
        info.state=ProjectDiskState::ready;
    } catch(const std::exception& e) {info.diagnostic=e.what();}
    return info;
}

// The registry SDK may predate the selected engine. Reuse the engine's
// inspection instead of asking the SDK to interpret the manifest again.
bool remember_project(ProjectRegistry& registry, const ProjectInspection& info,
                      std::string& error, bool opened = false) {
    if (info.state != ProjectDiskState::ready) {
        error = info.diagnostic.empty() ? "Project directory is not valid." : info.diagnostic;
        return false;
    }
    return registry.upsert_entry({
        .name = info.manifest.name,
        .description = info.manifest.description,
        .project_directory = info.project_directory,
        .template_id = info.manifest.template_id,
        .startup_scene = info.manifest.startup_scene,
        .last_opened_utc = opened ? current_utc_iso8601() : std::string{},
    }, error);
}

std::size_t scan_projects(ProjectRegistry& registry, const std::filesystem::path& parent,
                          std::string& error) {
    error.clear();
    std::error_code ec;
    std::size_t count = 0;
    for (std::filesystem::directory_iterator it(parent, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code child_error;
        if (!std::filesystem::is_directory(it->symlink_status(child_error)) || child_error) continue;
        const auto info = inspect_selected_project(it->path());
        if (info.state != ProjectDiskState::ready) continue;
        if (!remember_project(registry, info, error)) break;
        ++count;
    }
    if (ec) error = "Cannot scan project directory: " + ec.message();
    return count;
}

// ProjectInspection is a display model. Serializing it through an older
// SDK loses the storage version and any fields unknown to that SDK.
bool edit_project(const ProjectInspection& selected, const ProjectManifest& update,
                  std::string& error) {
    try {
        if (selected.state != ProjectDiskState::ready) throw std::runtime_error(selected.diagnostic);
        const auto& root = selected.project_directory;
        const auto file = plugins::checked_child(root, project_manifest_filename);
        const auto original = plugins::read_json(file);
        if (original.at("format").get<std::string_view>() != project_manifest_format ||
            (original.at("version") != 1 && original.at("version") != 2))
            throw std::runtime_error("Unsupported project manifest.");
        if (original.at("version") == 2 && original.at("storage").at("mode") != "dev")
            throw std::runtime_error("Edit the Dev project before shipping.");
        const auto& before = selected.manifest;
        if (original.at("name") != before.name || original.value("description", "") != before.description ||
            original.value("startup_scene", "scenes/editor_scene.json") != before.startup_scene)
            throw std::runtime_error("Project settings changed. Refresh the project and try again.");
        if (update.name.empty() || update.name.size() > maximum_project_name_bytes ||
            update.description.size() > maximum_project_description_bytes)
            throw std::runtime_error("Use 1-128 bytes for the name and up to 1024 for the description.");
        auto doc = original;
        if (update.name != before.name) doc["name"] = update.name;
        if (update.description != before.description) doc["description"] = update.description;
        const auto current = inspect_selected_project(root);
        if (current.state != ProjectDiskState::ready) throw std::runtime_error(current.diagnostic);
        if (update.startup_scene != before.startup_scene) {
            if (!valid_project_scene_relative_path(update.startup_scene) ||
                std::ranges::find(current.scene_relative_paths, update.startup_scene) ==
                    current.scene_relative_paths.end())
                throw std::runtime_error("Scene is missing from this project. Refresh the scene list.");
            doc["startup_scene"] = update.startup_scene;
        }
        if (doc == original) return true;
        if (plugins::read_json(file) != original)
            throw std::runtime_error("Project changed while editing. Refresh the project and try again.");
        plugins::write_json(file, doc);
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

bool bundle_selected_engine(const std::filesystem::path& root,BundleProjectRuntimeResult& result,std::string& error) {
    if (storage_manifest(root).empty()) return bundle_project_runtime(root,result,error);
    try {
        const auto data=storage_command(root,"--bundle-dev");
        auto path=[&](const char* key){return path_from_utf8_str(data.at(key).get<std::string>());};
        result.project_directory=path("project_directory");
        result.executable_path=path("executable_path");
        result.engine_dll_path=path("engine_dll_path");
        result.icon_path=path("icon_path");
        result.copied_shaders=data.at("copied_shaders");
        result.copied_engine_dll=data.at("copied_engine_dll");
        result.copied_fsr3_dll=data.at("copied_fsr3_dll");
        result.icon_embedded=data.at("icon_embedded");
        return true;
    } catch(const std::exception& e) {error=e.what();return false;}
}
bool compile_selected_engine(const std::filesystem::path& root,CompileProjectModuleResult& result,std::string& error) {
    if (storage_manifest(root).empty()) return compile_project_game_module(root,result,error);
    try {
        const auto data=storage_command(root,"--compile-dev");
        result.project_directory=root;
        result.build_directory=path_from_utf8_str(data.at("build_directory").get<std::string>());
        result.module_path=path_from_utf8_str(data.at("module_path").get<std::string>());
        result.built=data.at("built");
        return true;
    } catch(const std::exception& e) {error=e.what();return false;}
}

bool ship_with_engine(const std::filesystem::path& bin, const std::filesystem::path& project,
                      const std::filesystem::path& destination, ShipProjectResult& result,
                      std::string& error) {
    try {
        if (bin.empty()) throw std::runtime_error("Select a Release engine in Engines and studios.");
        if (!std::filesystem::is_regular_file(bin / "nane.exe") ||
            !std::filesystem::is_regular_file(bin / engine_shared_library_filename))
            throw std::runtime_error("Missing Release engine in " + path_to_utf8_str(bin));
        const auto worker = executable_directory().value() / "nane_ship.exe";
        const auto output = catalog::run({path_to_utf8_str(worker), path_to_utf8_str(bin),
            path_to_utf8_str(std::filesystem::absolute(project)),
            path_to_utf8_str(std::filesystem::absolute(destination))});
        const auto reply = Json::parse(output.substr(output.rfind('\n') + 1));
        if (reply.contains("error")) {
            error = reply.at("error").get<std::string>();
            return false;
        }
        result.output_directory = destination;
        result.executable_path = path_from_utf8_str(reply.at("executable").get<std::string>());
        result.cooked_textures = reply.at("textures").get<std::size_t>();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

[[nodiscard]] std::string ascii_lowercase(const std::string_view input) {
    std::string out(input.size(), '\0');
    for (std::size_t i = 0U; i < input.size(); ++i) {
        const auto ch = static_cast<unsigned char>(input[i]);
        if (ch >= 'A' && ch <= 'Z') {
            out[i] = static_cast<char>(ch - 'A' + 'a');
        } else {
            out[i] = static_cast<char>(ch);
        }
    }
    return out;
}

template <std::size_t Capacity>
void copy_to_cstr_buffer(
    std::array<char, Capacity>& dest,
    const std::string_view src) noexcept {
    static_assert(Capacity > 0U);
    dest.fill('\0');
    const std::size_t count = (std::min)(src.size(), Capacity - 1U);
    if (count > 0U) {
        std::memcpy(dest.data(), src.data(), count);
    }
}

[[nodiscard]] bool parse_u32_arg(
    const std::string_view text,
    std::uint32_t& out) noexcept {
    if (text.empty()) {
        return false;
    }
    std::uint32_t parsed = 0U;
    const auto [ptr, ec] =
        std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return false;
    }
    out = parsed;
    return true;
}

void print_pm_usage() {
    std::cout
        << "nane Launcher\n\n"
        << "Usage:\n"
        << "  nane_launcher [options]\n\n"
        << "GUI Options:\n"
        << "  --width N               Initial window width (default: 1440)\n"
        << "  --height N              Initial window height (default: 860)\n"
        << "  --present MODE          Launcher always uses FIFO (legacy mode names accepted)\n"
        << "  --validation            Enable VK_LAYER_KHRONOS_validation\n"
        << "  --no-validation         Disable validation layer\n"
        << "  --engines               Open Engines & studios on startup\n"
        << "  --smoke-frames N        Render N UI frames and exit cleanly\n\n"
        << "Registry & Headless CLI Commands:\n"
        << "  --registry PATH         Override project_registry.json in the launcher catalog\n"
        << "  --plugins DIR ACTION    Manage project plugins (--id, --url, --directory, --version, --trust)\n"
        << "  --plugins-mcp DIR       Serve project.plugins over MCP stdio\n"
        << "  --list                  Print JSON list of registered projects\n"
        << "  --create NAME           Create a new project and register it\n"
        << "    --location DIR        Parent folder (default: projects beside the engine directory)\n"
        << "    --folder SLUG         Override project directory name\n"
        << "    --template KIND       standard | empty | cpp_module (default: standard)\n"
        << "    --description TEXT    Optional project description\n"
        << "  --register DIR          Register an existing project directory\n"
        << "  --set-startup-scene DIR SCENE   Select an existing scene by its project-relative name\n"
        << "    --init-manifest       Create project.naneproject.json if missing\n"
        << "  --remove DIR            Remove a project from registry (keeps files)\n"
        << "  --scan DIR              Scan immediate subfolders for projects\n"
        << "  --build-game DIR        Link game to selected engine and compile C++ module in DIR\n"
        << "  --migrate-storage DIR   Follow with --dry-run, --verify, --apply, --resume or --rollback ID\n"
        << "  --ship DIR              Export a standalone Release game from DIR\n"
        << "    --output DIR          New destination folder (must not exist)\n"
        << "  --build-all-games       Link all ready games to the selected engine and compile modules\n"
        << "  --set-icon DIR          Apply --icon image/.ico to project DIR\n"
        << "    --icon FILE           Source .png/.ico/.jpg/.bmp/.tga for --set-icon\n"
        << "  -h, --help              Show this help text\n";
}

[[nodiscard]] bool is_supported_pm_icon_extension(
    const std::filesystem::path& path) {
    const std::string ext = ascii_lowercase(path_to_utf8_str(path.extension()));
    return ext == ".png" || ext == ".ico" || ext == ".jpg" ||
           ext == ".jpeg" || ext == ".bmp" || ext == ".tga";
}

#if defined(_WIN32)
[[nodiscard]] std::string executable_name_editor() noexcept {
    return "nane_editor.exe";
}
[[nodiscard]] std::string executable_name_runtime() noexcept {
    return "nane.exe";
}
[[nodiscard]] std::string executable_name_icon_tool() noexcept {
    return "nane_icon_tool.exe";
}
#else
[[nodiscard]] std::string executable_name_editor() noexcept {
    return "nane_editor";
}
[[nodiscard]] std::string executable_name_runtime() noexcept {
    return "nane";
}
[[nodiscard]] std::string executable_name_icon_tool() noexcept {
    return "nane_icon_tool";
}
#endif

} // namespace

void LauncherWindowDeleter::operator()(SDL_Window* const window) const noexcept {
    if (window != nullptr) {
        SDL_DestroyWindow(window);
    }
}

LauncherApplication::~LauncherApplication() noexcept {
    shutdown();
}

bool LauncherApplication::parse_cli(
    const int argc,
    char** const argv,
    LauncherCliOptions& out,
    std::string& error) const {
    error.clear();
    out = LauncherCliOptions{};

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        const auto require_value = [&](std::string_view& value_out) -> bool {
            if (i + 1 >= argc) {
                error = "Missing value after " + std::string(arg);
                return false;
            }
            value_out = argv[++i];
            return true;
        };

        if (arg == "-h" || arg == "--help") {
            out.show_help = true;
            return true;
        }
        if (arg == "--engines") {
            out.show_engines = true;
            continue;
        }
        if (arg == "--list") {
            out.cli_list = true;
            continue;
        }
        if (arg == "--init-manifest") {
            out.cli_init_manifest = true;
            continue;
        }
        if (arg == "--validation") {
            out.validation = true;
            continue;
        }
        if (arg == "--no-validation") {
            out.validation = false;
            continue;
        }
        if (arg == "--registry") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            out.registry_path = std::string(val);
            continue;
        }
        if (arg == "--create") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            out.cli_create = true;
            out.create_name = std::string(val);
            continue;
        }
        if (arg == "--location") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            out.create_location = std::string(val);
            continue;
        }
        if (arg == "--folder") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            out.create_folder = std::string(val);
            continue;
        }
        if (arg == "--description") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            out.create_description = std::string(val);
            continue;
        }
        if (arg == "--template") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            const auto parsed_tpl = parse_project_template_kind(val);
            if (!parsed_tpl) {
                error = "Unknown --template '" + std::string(val) +
                        "' (expected standard, empty, or cpp_module).";
                return false;
            }
            out.create_template = *parsed_tpl;
            continue;
        }
        if (arg == "--set-startup-scene") {
            std::string_view dir, scene;
            if (!require_value(dir) || !require_value(scene)) return false;
            if (dir.empty() || !valid_project_scene_relative_path(scene)) {
                error = "Expected a project directory and a relative scene name under assets/.";
                return false;
            }
            out.target_directory = dir;
            out.startup_scene = scene;
            continue;
        }
        if (arg == "--register") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            out.cli_register = true;
            out.target_directory = std::string(val);
            continue;
        }
        if (arg == "--remove") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            out.cli_remove = true;
            out.target_directory = std::string(val);
            continue;
        }
        if (arg == "--scan") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            out.cli_scan = true;
            out.target_directory = std::string(val);
            continue;
        }
        if (arg == "--migrate-storage") {
            std::string_view path, operation;
            if (!require_value(path) || !require_value(operation)) return false;
            if (!out.migration_action.empty() ||
                (operation != "--dry-run" && operation != "--apply" && operation != "--resume" &&
                 operation != "--verify" && operation != "--rollback")) {
                error = "Invalid storage migration command.";
                return false;
            }
            out.migration_action = operation;
            out.target_directory = path;
            if (operation == "--rollback") {
                std::string_view id;
                if (!require_value(id)) return false;
                out.migration_id = id;
            }
            continue;
        }
        if (arg == "--build-game") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            out.cli_build_game = true;
            out.target_directory = std::string(val);
            continue;
        }
        if (arg == "--build-all-games") {
            out.cli_build_all_games = true;
            continue;
        }
        if (arg == "--ship" || arg == "--output") {
            std::string_view val;
            if (!require_value(val)) return false;
            if (arg == "--ship") {
                out.cli_ship = true;
                out.target_directory = std::string(val);
            } else {
                out.ship_output_directory = std::string(val);
            }
            continue;
        }
        if (arg == "--set-icon") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            out.cli_set_icon = true;
            out.target_directory = std::string(val);
            continue;
        }
        if (arg == "--icon") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            out.icon_source_path = std::string(val);
            continue;
        }
        if (arg == "--width") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            std::uint32_t parsed = 0U;
            if (!parse_u32_arg(val, parsed) || parsed < 640U || parsed > 8192U) {
                error = "--width must be between 640 and 8192.";
                return false;
            }
            out.width = parsed;
            continue;
        }
        if (arg == "--height") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            std::uint32_t parsed = 0U;
            if (!parse_u32_arg(val, parsed) || parsed < 480U || parsed > 8192U) {
                error = "--height must be between 480 and 8192.";
                return false;
            }
            out.height = parsed;
            continue;
        }
        if (arg == "--smoke-frames") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            std::uint32_t parsed = 0U;
            if (!parse_u32_arg(val, parsed) || parsed == 0U || parsed > 100000U) {
                error = "--smoke-frames must be between 1 and 100000.";
                return false;
            }
            out.smoke_frames = parsed;
            continue;
        }
        if (arg == "--present") {
            std::string_view val;
            if (!require_value(val)) {
                return false;
            }
            if (val != "auto" && val != "immediate" && val != "mailbox" && val != "fifo") {
                error = "Unknown --present mode: " + std::string(val);
                return false;
            }
            continue;
        }

        error = "Unknown option: " + std::string(arg);
        return false;
    }

    const int action_count =
        (out.cli_list ? 1 : 0) +
        (out.cli_create ? 1 : 0) +
        (out.cli_register ? 1 : 0) +
        (!out.startup_scene.empty() ? 1 : 0) +
        (out.cli_remove ? 1 : 0) +
        (out.cli_scan ? 1 : 0) +
        (out.cli_build_game ? 1 : 0) +
        (!out.migration_action.empty() ? 1 : 0) +
        (out.cli_ship ? 1 : 0) +
        (out.cli_build_all_games ? 1 : 0) +
        (out.cli_set_icon ? 1 : 0);
    if (action_count > 1) {
        error = "Specify only one CLI action. See --help for supported actions.";
        return false;
    }
    if (out.cli_set_icon && out.icon_source_path.empty()) {
        error = "--set-icon requires --icon <image_or_ico>.";
        return false;
    }
    if (!out.icon_source_path.empty() && !out.cli_set_icon) {
        error = "--icon can only be used together with --set-icon <DIR>.";
        return false;
    }
    if (out.cli_ship != !out.ship_output_directory.empty()) {
        error = "Use --ship <project> together with --output <new destination folder>.";
        return false;
    }
    return true;
}

int LauncherApplication::run(const int argc, char** const argv) {
    std::filesystem::create_directories(launcher_home());
    publish_plugin_registry();
    if (const auto result = plugin_commands(argc, argv, active_bin("nane"))) return *result;
    std::string cli_error;
    if (!parse_cli(argc, argv, options_, cli_error)) {
        std::cerr << "Error: " << cli_error << "\n\n";
        print_pm_usage();
        return 1;
    }
    if (options_.show_help) {
        print_pm_usage();
        return 0;
    }

    select_engine();
    registry_file_path_ = use_default_registry(options_)
        ? launcher_home() / "project_registry.json" : default_project_registry_path(options_.registry_path);

    if (options_.cli_list || options_.cli_create ||
        options_.cli_register || !options_.startup_scene.empty() || options_.cli_remove || options_.cli_scan ||
        options_.cli_build_game || options_.cli_build_all_games ||
        options_.cli_ship || !options_.migration_action.empty() ||
        options_.cli_set_icon) {
        return run_cli_action(options_);
    }

    initialize_gui(options_);
    main_loop();
    shutdown();
    return 0;
}

int LauncherApplication::run_cli_action(
    const LauncherCliOptions& options) {
    if (!options.startup_scene.empty()) {
        const auto info = inspect_selected_project(path_from_utf8_str(options.target_directory));
        auto updated = info.manifest;
        updated.startup_scene = options.startup_scene;
        std::string error;
        if (!edit_project(info, updated, error)) {
            std::cerr << "Cannot set startup scene: " << error << '\n';
            return 1;
        }
        std::cout << "Startup scene set to " << updated.startup_scene << '\n';
        return 0;
    }
    if (!options.migration_action.empty()) {
        try {
            const auto bin = shipping_bin();
            if (bin.empty() || !std::filesystem::is_regular_file(bin / "nane_content_cooker.exe"))
                throw std::runtime_error("Select a Release engine with storage migration support.");
            std::vector<std::string> args{path_to_utf8_str(bin / "nane_content_cooker.exe"),
                "--migrate-storage", path_to_utf8_str(std::filesystem::absolute(
                    path_from_utf8_str(options.target_directory))), options.migration_action};
            if (!options.migration_id.empty()) args.push_back(options.migration_id);
            std::cout << catalog::run(args) << '\n';
            return 0;
        } catch (const std::exception& ex) {
            std::cerr << ex.what() << '\n';
            return 1;
        }
    }
    if (options.cli_ship) {
        ShipProjectResult result;
        std::string error;
        if (!ship_with_engine(shipping_bin(), path_from_utf8_str(options.target_directory),
                path_from_utf8_str(options.ship_output_directory), result, error)) {
            std::cerr << "Ship failed: " << error << '\n';
            return 1;
        }
        std::cout << "Shipped game: " << path_to_utf8_str(result.executable_path)
                  << " (cooked textures: " << result.cooked_textures << ")\n";
        return 0;
    }
    std::error_code ec;
    const bool registry_existed =
        std::filesystem::is_regular_file(registry_file_path_, ec) && !ec;

    std::string error;
    if (!registry_.load_or_initialize(registry_file_path_, error)) {
        std::cerr << "Registry load error: " << error << '\n';
        return 1;
    }
    // Never let a fresh, explicitly selected registry pick up unrelated projects
    // before a batch command such as --build-all-games.
    if (!registry_existed && use_default_registry(options)) {
        const std::filesystem::path default_root =
            projects_root();
        if (std::filesystem::is_directory(default_root, ec) && !ec) {
            std::string scan_err;
            if (scan_projects(registry_, default_root, scan_err) > 0U) {
                static_cast<void>(registry_.save(registry_file_path_, scan_err));
            }
        }
    }

    if (options.cli_list) {
        Json root = Json::object();
        root["registry_path"] = path_to_utf8_str(registry_file_path_);
        Json list = Json::array();
        for (const ProjectRegistryEntry& entry : registry_.entries()) {
            const ProjectInspection insp =
                inspect_selected_project(entry.project_directory);
            Json item = Json::object();
            item["name"] =
                insp.state == ProjectDiskState::ready ? insp.manifest.name : entry.name;
            item["description"] =
                insp.state == ProjectDiskState::ready
                    ? insp.manifest.description
                    : entry.description;
            item["project_directory"] = path_to_utf8_str(entry.project_directory);
            item["template"] =
                insp.state == ProjectDiskState::ready
                    ? insp.manifest.template_id
                    : entry.template_id;
            item["startup_scene"] =
                insp.state == ProjectDiskState::ready
                    ? insp.manifest.startup_scene
                    : entry.startup_scene;
            item["scenes"] = insp.scene_relative_paths;
            item["status"] = project_disk_state_label(insp.state);
            if (!insp.diagnostic.empty()) item["diagnostic"] = insp.diagnostic;
            item["ready"] = insp.state == ProjectDiskState::ready;
            item["executable"] =
                insp.state == ProjectDiskState::ready
                    ? insp.manifest.executable
                    : std::string{};
            item["runtime_bundled"] = insp.runtime_bundled;
            item["engine_mode"] = insp.engine_dll_exists ? "local" : "shared";
            item["engine_dll_exists"] = insp.engine_dll_exists;
            item["game_module"] =
                insp.state == ProjectDiskState::ready
                    ? insp.manifest.game_module
                    : std::string{};
            item["has_cpp_code"] = insp.has_cpp_code;
            item["game_module_built"] = insp.game_module_built;
            item["icon"] =
                insp.state == ProjectDiskState::ready
                    ? insp.manifest.icon_path
                    : std::string{};
            item["icon_exists"] = insp.icon_exists;
            item["pinned"] = entry.pinned;
            item["last_opened_utc"] = entry.last_opened_utc;
            list.push_back(std::move(item));
        }
        root["projects"] = std::move(list);
        std::cout << root.dump(2) << '\n';
        return 0;
    }

    if (options.cli_create) {
        const std::filesystem::path parent_dir =
            options.create_location.empty()
                ? projects_root()
                : path_from_utf8_str(options.create_location);
        CreateProjectResult created{};
        if (!create_project_on_disk(
                CreateProjectOptions{
                    .name = options.create_name,
                    .description = options.create_description,
                    .parent_directory = parent_dir,
                    .folder_name = options.create_folder,
                    .template_kind = options.create_template,
                },
                created,
                error)) {
            std::cerr << "Create project failed: " << error << '\n';
            return 1;
        }
        if (!registry_.register_project_directory(
                created.project_directory, error, true) ||
            !registry_.save(registry_file_path_, error)) {
            std::cerr << "Project created, but registry update failed: "
                      << error << '\n';
            return 1;
        }
        Json out = Json::object();
        out["name"] = created.manifest.name;
        out["project_directory"] = path_to_utf8_str(created.project_directory);
        out["template"] = created.manifest.template_id;
        out["startup_scene"] = created.manifest.startup_scene;
        out["executable"] = created.manifest.executable;
        if (!created.manifest.game_module.empty()) {
            out["game_module"] = created.manifest.game_module;
        }
        out["runtime_bundled"] = created.runtime_bundled;
        out["engine_mode"] = inspect_selected_project(created.project_directory).engine_dll_exists
            ? "local" : "shared";
        if (!created.bundle_warning.empty()) {
            out["bundle_warning"] = created.bundle_warning;
        }
        std::cout << out.dump(2) << '\n';
        return 0;
    }

    if (options.cli_register) {
        const std::filesystem::path dir =
            path_from_utf8_str(options.target_directory);
        if (options.cli_init_manifest) {
            const ProjectInspection check = inspect_selected_project(dir);
            if (check.state == ProjectDiskState::missing_manifest) {
                if (!initialize_manifest_for_existing_directory(dir, {}, error)) {
                    std::cerr << "Failed to initialize manifest: " << error << '\n';
                    return 1;
                }
            }
        }
        if (!remember_project(registry_, inspect_selected_project(dir), error) ||
            !registry_.save(registry_file_path_, error)) {
            std::cerr << "Register project failed: " << error << '\n';
            return 1;
        }
        std::cout << "Registered project: " << options.target_directory << '\n';
        return 0;
    }

    if (options.cli_remove) {
        const std::filesystem::path dir =
            path_from_utf8_str(options.target_directory);
        if (!registry_.remove_by_directory(dir)) {
            std::cerr << "Project was not registered: "
                      << options.target_directory << '\n';
            return 1;
        }
        if (!registry_.save(registry_file_path_, error)) {
            std::cerr << "Failed to save registry: " << error << '\n';
            return 1;
        }
        std::cout << "Removed from registry: " << options.target_directory << '\n';
        return 0;
    }

    if (options.cli_scan) {
        const std::filesystem::path dir =
            path_from_utf8_str(options.target_directory);
        const std::size_t count = scan_projects(registry_, dir, error);
        if (!error.empty()) {
            std::cerr << "Scan failed: " << error << '\n';
            return 1;
        }
        if (!registry_.save(registry_file_path_, error)) {
            std::cerr << "Failed to save registry: " << error << '\n';
            return 1;
        }
        std::cout << "Scanned " << options.target_directory
                  << ": registered " << count << " project(s).\n";
        return 0;
    }

    if (options.cli_build_game) {
        const std::filesystem::path dir =
            path_from_utf8_str(options.target_directory);
        const ProjectInspection insp = inspect_selected_project(dir);
        BundleProjectRuntimeResult res{};
        if (!bundle_selected_engine(dir, res, error)) {
            std::cerr << "Build game failed: " << error << '\n';
            return 1;
        }
        CompileProjectModuleResult mod_res{};
        bool compiled_module = false;
        if (insp.has_cpp_code) {
            if (!compile_selected_engine(dir, mod_res, error)) {
                std::cerr << "Compile game module failed: " << error << '\n';
                return 1;
            }
            compiled_module = true;
        }
        Json out = Json::object();
        out["project_directory"] = path_to_utf8_str(res.project_directory);
        out["executable_path"] = path_to_utf8_str(res.executable_path);
        out["engine_dll_path"] = path_to_utf8_str(res.engine_dll_path);
        out["engine_mode"] = insp.engine_dll_exists ? "local" : "shared";
        out["copied_engine_dll"] = res.copied_engine_dll;
        out["icon_path"] = path_to_utf8_str(res.icon_path);
        out["copied_shaders"] = res.copied_shaders;
        out["copied_fsr3_dll"] = res.copied_fsr3_dll;
        out["icon_embedded"] = res.icon_embedded;
        out["compiled_game_module"] = compiled_module;
        if (compiled_module && !mod_res.module_path.empty()) {
            out["game_module_path"] = path_to_utf8_str(mod_res.module_path);
        }
        std::cout << out.dump(2) << '\n';
        return 0;
    }

    if (options.cli_build_all_games) {
        Json built = Json::array();
        Json failed = Json::array();
        std::size_t ready_count = 0U;
        for (const ProjectRegistryEntry& entry : registry_.entries()) {
            const ProjectInspection insp =
                inspect_selected_project(entry.project_directory);
            if (insp.state != ProjectDiskState::ready) {
                continue;
            }
            ++ready_count;
            BundleProjectRuntimeResult res{};
            std::string build_err;
            if (!bundle_selected_engine(entry.project_directory, res, build_err)) {
                Json row = Json::object();
                row["name"] = insp.manifest.name;
                row["project_directory"] =
                    path_to_utf8_str(entry.project_directory);
                row["error"] = build_err;
                failed.push_back(std::move(row));
                continue;
            }
            CompileProjectModuleResult mod_res{};
            bool compiled_module = false;
            if (insp.has_cpp_code) {
                if (!compile_selected_engine(
                        entry.project_directory, mod_res, build_err)) {
                    Json row = Json::object();
                    row["name"] = insp.manifest.name;
                    row["project_directory"] =
                        path_to_utf8_str(entry.project_directory);
                    row["error"] = build_err;
                    failed.push_back(std::move(row));
                    continue;
                }
                compiled_module = true;
            }
            Json row = Json::object();
            row["name"] = insp.manifest.name;
            row["executable_path"] = path_to_utf8_str(res.executable_path);
            row["engine_dll_path"] = path_to_utf8_str(res.engine_dll_path);
            row["engine_mode"] = insp.engine_dll_exists ? "local" : "shared";
            row["copied_engine_dll"] = res.copied_engine_dll;
            row["compiled_game_module"] = compiled_module;
            if (compiled_module && !mod_res.module_path.empty()) {
                row["game_module_path"] = path_to_utf8_str(mod_res.module_path);
            }
            row["icon_embedded"] = res.icon_embedded;
            row["copied_shaders"] = res.copied_shaders;
            built.push_back(std::move(row));
        }
        Json out = Json::object();
        out["ready_projects"] = ready_count;
        out["built"] = built;
        out["failed"] = failed;
        std::cout << out.dump(2) << '\n';
        return (ready_count > 0U && failed.empty()) ? 0 : 1;
    }

    if (options.cli_set_icon) {
        const std::filesystem::path dir =
            path_from_utf8_str(options.target_directory);
        const std::filesystem::path src =
            path_from_utf8_str(options.icon_source_path);
        if (!set_project_icon(dir, src, error)) {
            std::cerr << "Set project icon failed: " << error << '\n';
            return 1;
        }
        const ProjectInspection insp = inspect_selected_project(dir);
        Json out = Json::object();
        out["project_directory"] = path_to_utf8_str(insp.project_directory);
        out["icon_path"] = path_to_utf8_str(insp.icon_file_path);
        out["runtime_bundled"] = insp.runtime_bundled;
        out["executable_path"] = path_to_utf8_str(insp.executable_path);
        std::cout << out.dump(2) << '\n';
        return 0;
    }

    return 0;
}

void LauncherApplication::initialize_gui(
    const LauncherCliOptions& options) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fatal(SDL_GetError());
    }
    sdl_initialized_ = true;
    processes_.emplace().capture_launcher();

    window_.reset(SDL_CreateWindow(
        "nane Launcher",
        static_cast<int>(options.width),
        static_cast<int>(options.height),
        Renderer::window_flags() |
            SDL_WINDOW_RESIZABLE |
            SDL_WINDOW_HIGH_PIXEL_DENSITY));
    if (!window_) {
        fatal(SDL_GetError());
    }
    SDL_SetWindowMinimumSize(window_.get(), 920, 560);
    // SDL on Windows uses the first icon group in this EXE, as does Explorer.
    // A bundled SDK can carry an older copy of the tool artwork.
#ifndef _WIN32
    apply_window_builtin_icon(
        window_.get(), BuiltinIconKind::project_manager);
#endif

    surface_.initialize(window_.get(), options.validation, PresentPreference::fifo);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigDpiScaleFonts = true;
    io.IniFilename = nullptr;

    ui_kit_.initialize(16.0F);
    ui_kit_.set_compact(true);
    desktop::theme();
    if (options.show_engines) page_ = Page::engines;
    if (!RenderGui::initialize_platform(window_.get())) {
        fatal("Unable to initialize Dear ImGui SDL3 backend.");
    }
    surface_.initialize_gui();
    gui_initialized_ = true;

    copy_to_cstr_buffer(
        create_location_buffer_,
        path_to_utf8_str(projects_root()));
    copy_to_cstr_buffer(create_name_buffer_, "My Starter Project");
    copy_to_cstr_buffer(
        create_folder_buffer_,
        make_project_folder_slug("My Starter Project"));

    reload_registry_and_cache(true);
    output_.add("Launcher", "Loaded " + std::to_string(items_.size()) + " projects from the registry.");
    if (catalog_.engine_label().empty())
        output_.add("Engine", "Choose an engine in Engines & studios.", EditorTone::warning);
    else
        output_.add("Engine", "Using nane " + catalog_.engine_label() + " (Windows x64).");
    for (const auto& item : items_)
        if (item.inspection.state != ProjectDiskState::ready)
            output_.add("Project", item.entry.name + ": " + item.inspection.diagnostic, EditorTone::warning);
    if (selected_index_) {
        const auto& project = items_[*selected_index_];
        if (project.inspection.state == ProjectDiskState::ready)
            output_.add("Scenes", project.entry.name + " - " +
                std::to_string(project.inspection.scene_relative_paths.size()) + " scenes. Startup scene: " +
                project.entry.startup_scene);
    }
    running_ = true;
}

void LauncherApplication::handle_swapchain_resize() {
    int pixel_w = 0;
    int pixel_h = 0;
    SDL_GetWindowSizeInPixels(window_.get(), &pixel_w, &pixel_h);
    if (pixel_w <= 0 || pixel_h <= 0) {
        return;
    }

    const auto result = surface_.resize();
    if (result == GuiWindow::Resize::deferred) return;
    resize_requested_ = false;
    if (result == GuiWindow::Resize::format_changed) {
        for (RenderPreview& old : retired_icon_previews_) {
            old.destroy(gui_initialized_);
        }
        retired_icon_previews_.clear();
        for (CachedProjectItem& item : items_) {
            item.icon_preview.destroy(gui_initialized_);
            item.cover.destroy(gui_initialized_);
        }
        surface_.shutdown_gui();
        gui_initialized_ = false;
        surface_.initialize_gui();
        gui_initialized_ = true;
        icon_previews_dirty_ = true;
    }
}

void LauncherApplication::main_loop() {
    constexpr Uint64 frame_interval = SDL_NS_PER_SECOND / 60;
    Uint64 next_frame = 0;
    Uint64 interactive_until = 0;
    while (running_) {
        bool received_event = false;
        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            process_event(event);
            received_event = true;
        }
        if (!running_) {
            break;
        }

        int pixel_width = 0;
        int pixel_height = 0;
        SDL_GetWindowSizeInPixels(window_.get(), &pixel_width, &pixel_height);
        if (pixel_width <= 0 || pixel_height <= 0 ||
            (SDL_GetWindowFlags(window_.get()) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN))) {
            SDL_WaitEvent(nullptr);
            continue;
        }
        const Uint64 now = SDL_GetTicksNS();
        if (received_event) interactive_until = now + SDL_MS_TO_NS(750);
        if (now < next_frame) {
            SDL_DelayNS(next_frame - now);
            continue;
        }
        next_frame = now + frame_interval;
        if (resize_requested_) {
            handle_swapchain_resize();
        }
        const bool had_job = shipping_in_progress_ || catalog_.busy() || plugins_.busy();
        draw_frame();
        const bool has_job = shipping_in_progress_ || catalog_.busy() || plugins_.busy();
        if (had_job && !has_job) interactive_until = now + SDL_MS_TO_NS(750);
        if (running_ && now >= interactive_until && !resize_requested_ &&
            options_.smoke_frames == 0 && !ImGui::IsAnyItemActive()) {
            // A static window needs no frames. Workers publish results outside the SDL event queue.
            if (has_job) SDL_WaitEventTimeout(nullptr, 250);
            else SDL_WaitEvent(nullptr);
        }
    }
}

void LauncherApplication::process_event(const SDL_Event& event) {
    ImGui_ImplSDL3_ProcessEvent(&event);
    switch (event.type) {
    case SDL_EVENT_USER:
        for (const auto& line : processes_->take()) {
            using enum desktop::ProcessOutput::Level;
            const auto tone = line.level == error ? EditorTone::danger :
                              line.level == warning ? EditorTone::warning : EditorTone::neutral;
            output_.add(line.source, line.text, tone);
            if (tone == EditorTone::danger) output_.collapsed = false;
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        catalog_.reload();
        select_engine();
        break;
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        running_ = false;
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_RESIZED:
        resize_requested_ = true;
        break;
    case SDL_EVENT_DROP_FILE:
        if (event.drop.data != nullptr) {
            const std::filesystem::path dropped =
                path_from_utf8_str(event.drop.data);
            std::error_code ec;
            if (std::filesystem::is_directory(dropped, ec) && !ec) {
                const ProjectInspection insp =
                    inspect_selected_project(dropped);
                if (insp.state == ProjectDiskState::ready) {
                    std::string err;
                    if (remember_project(registry_, insp, err)) {
                        save_registry();
                        refresh_cached_inspections();
                        for (std::size_t i = 0U; i < items_.size(); ++i) {
                            std::error_code eq_ec;
                            if (items_[i].entry.project_directory == dropped ||
                                std::filesystem::equivalent(
                                    items_[i].entry.project_directory,
                                    dropped,
                                    eq_ec)) {
                                selected_index_ = i;
                                sync_inspector_from_selection();
                                break;
                            }
                        }
                        status_message_ =
                            "Registered and selected dropped project.";
                        status_tone_ = EditorTone::success;
                    } else {
                        status_message_ = "Drop register failed: " + err;
                        status_tone_ = EditorTone::danger;
                    }
                } else {
                    status_message_ =
                        "Dropped directory is not a ready project.";
                    status_tone_ = EditorTone::warning;
                }
            } else if (is_supported_pm_icon_extension(dropped)) {
                apply_icon_to_selected_project(dropped);
            } else {
                status_message_ =
                    "Drop a .png/.ico/.jpg/.bmp/.tga icon onto a selected project, or a project folder.";
                status_tone_ = EditorTone::warning;
            }
        }
        break;
    default:
        break;
    }
}

void LauncherApplication::draw_frame() {
    sync_gpu_icon_previews();
    if (!surface_.begin_frame()) {
        resize_requested_ = true;
        return;
    }
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    build_ui();
    ImGui::Render();
    resize_requested_ = surface_.end_frame(ImGui::GetDrawData(), {0.045F, 0.052F, 0.065F, 1.0F});
    ++rendered_frames_;
    if (options_.smoke_frames > 0U &&
        rendered_frames_ >= options_.smoke_frames) {
        running_ = false;
    }
}

void LauncherApplication::shutdown() noexcept {
    plugins_.shutdown();
    running_ = false;
    if (shipping_worker_.joinable()) {
        shipping_worker_.request_stop();
        shipping_wake_.notify_all();
        shipping_worker_.join();
    }
    static_cast<void>(surface_.wait_idle());
    for (RenderPreview& old : retired_icon_previews_) {
        old.destroy(gui_initialized_);
    }
    retired_icon_previews_.clear();
    for (CachedProjectItem& item : items_) {
        item.icon_preview.destroy(gui_initialized_);
        item.cover.destroy(gui_initialized_);
    }
    surface_.shutdown_gui();
    gui_initialized_ = false;
    ui_kit_.shutdown();
    if (ImGui::GetCurrentContext() != nullptr) {
        if (ImGui::GetIO().BackendPlatformUserData != nullptr) {
            ImGui_ImplSDL3_Shutdown();
        }
        ImGui::DestroyContext();
    }
    surface_.shutdown();
    window_.reset();
    processes_.reset(); // Join the pipe reader before shutting down the SDL event queue.
    if (sdl_initialized_) {
        SDL_Quit();
        sdl_initialized_ = false;
    }
}

void LauncherApplication::reload_registry_and_cache(
    const bool auto_scan_first_time) {
    std::error_code ec;
    const bool existed =
        std::filesystem::is_regular_file(registry_file_path_, ec) && !ec;

    std::string error;
    if (!registry_.load_or_initialize(registry_file_path_, error)) {
        status_message_ = "Registry load failed: " + error;
        status_tone_ = EditorTone::danger;
    } else if (auto_scan_first_time && !existed && use_default_registry(options_)) {
        const std::filesystem::path default_dir =
            projects_root();
        if (std::filesystem::is_directory(default_dir, ec) && !ec) {
            std::string scan_err;
            const std::size_t found =
                scan_projects(registry_, default_dir, scan_err);
            if (found > 0U) {
                save_registry();
                status_message_ =
                    "Discovered " + std::to_string(found) +
                    " project(s) in " + path_to_utf8_str(default_dir);
                status_tone_ = EditorTone::success;
            }
        }
    }
    refresh_cached_inspections();
}

void LauncherApplication::refresh_cached_inspections() {
    std::optional<std::filesystem::path> prev_selected_dir;
    if (selected_index_ && *selected_index_ < items_.size()) {
        prev_selected_dir = items_[*selected_index_].entry.project_directory;
    }

    for (CachedProjectItem& old_item : items_) {
        if (old_item.cover.valid()) retired_icon_previews_.push_back(std::move(old_item.cover));
        if (old_item.icon_preview.valid()) {
            retired_icon_previews_.push_back(std::move(old_item.icon_preview));
        }
    }
    items_.clear();
    rows_dirty_ = true;
    const auto entries = registry_.entries();
    items_.reserve(entries.size());
    for (const ProjectRegistryEntry& entry : entries) {
        CachedProjectItem item{};
        item.entry = entry;
        item.inspection = inspect_selected_project(entry.project_directory);
        if (item.inspection.state == ProjectDiskState::ready) {
            item.entry.name = item.inspection.manifest.name;
            item.entry.description = item.inspection.manifest.description;
            item.entry.template_id = item.inspection.manifest.template_id;
            item.entry.startup_scene = item.inspection.manifest.startup_scene;
        }
        item.directory_utf8 = path_to_utf8_str(entry.project_directory);
        item.name_lower = ascii_lowercase(item.entry.name);
        item.opened = entry.last_opened_utc.substr(0, 16);
        if (item.opened.size() > 10 && item.opened[10] == 'T') item.opened[10] = ' ';
        item.scene_name = path_to_utf8_str(path_from_utf8_str(item.entry.startup_scene).stem());
        item.search_haystack_lower = ascii_lowercase(
            item.entry.name + " " +
            item.entry.description + " " +
            item.entry.template_id + " " + item.scene_name + " " +
            item.directory_utf8);
        items_.push_back(std::move(item));
    }

    std::sort(
        items_.begin(),
        items_.end(),
        [](const CachedProjectItem& lhs, const CachedProjectItem& rhs) {
            if (lhs.entry.pinned != rhs.entry.pinned) {
                return lhs.entry.pinned > rhs.entry.pinned;
            }
            if (lhs.entry.last_opened_utc != rhs.entry.last_opened_utc) {
                return lhs.entry.last_opened_utc > rhs.entry.last_opened_utc;
            }
            return lhs.entry.name < rhs.entry.name;
        });

    selected_index_.reset();
    if (prev_selected_dir) {
        for (std::size_t i = 0U; i < items_.size(); ++i) {
            if (items_[i].entry.project_directory == *prev_selected_dir) {
                selected_index_ = i;
                break;
            }
        }
    }
    if (!selected_index_ && !items_.empty()) {
        selected_index_ = 0U;
    }
    if (surface_.ready()) {
        icon_previews_dirty_ = true;
    }
    sync_inspector_from_selection();
}

void LauncherApplication::sync_gpu_icon_previews() {
    if (retired_icon_previews_.empty() && !icon_previews_dirty_) {
        return;
    }
    if (!surface_.ready()) {
        return;
    }

    if (!surface_.wait_idle()) throw std::runtime_error("Unable to wait for in-flight UI resources");
    for (RenderPreview& old : retired_icon_previews_) {
        old.destroy(gui_initialized_);
    }
    retired_icon_previews_.clear();

    if (icon_previews_dirty_) {
        const IconRgbaImage fallback_icon =
            generate_builtin_icon_rgba(BuiltinIconKind::project_default, 64U);
        // Only inspect covers on registry changes. Keep a bounded set, independent
        // of icon uploads, so a missing or oversize cover always has a fallback.
        std::size_t remaining_covers = 16;
        // Accept full HD captures while preserving the existing total texture budget.
        std::uint32_t remaining_pixels = 16U * 1024U * 576U;
        for (CachedProjectItem& item : items_) {
            if (item.icon_preview.valid()) {
                continue;
            }
            IconRgbaImage preview_rgba{};
            std::string load_err;
            if (item.inspection.icon_exists &&
                load_icon_source_image(
                    item.inspection.icon_file_path, preview_rgba, load_err)) {
                if (preview_rgba.width > 128U ||
                    preview_rgba.height > 128U ||
                    preview_rgba.width != preview_rgba.height) {
                    preview_rgba =
                        resize_rgba_square_icon(preview_rgba, 64U);
                }
            } else {
                preview_rgba = fallback_icon;
            }
            std::string upload_err;
            static_cast<void>(surface_.upload(item.icon_preview,
                preview_rgba,
                "LauncherCardIcon",
                upload_err));
            if (remaining_covers && item.inspection.state == ProjectDiskState::ready) {
                const auto path = item.entry.project_directory / "preview.png";
                std::error_code ec;
                IconRgbaImage image{};
                if (std::filesystem::file_size(path, ec) <= 4U * 1024U * 1024U && !ec &&
                    load_icon_source_image(path, image, load_err) && image.valid() &&
                    image.width <= 1920 && image.height <= 1080 &&
                    image.width * image.height <= remaining_pixels &&
                    surface_.upload(item.cover, image, "ProjectCover", upload_err)) {
                    item.cover_aspect = static_cast<float>(image.width) / static_cast<float>(image.height);
                    --remaining_covers;
                    remaining_pixels -= image.width * image.height;
                }
            }
        }
        icon_previews_dirty_ = false;
    }
}

void LauncherApplication::save_registry() {
    std::string error;
    if (!registry_.save(registry_file_path_, error)) {
        status_message_ = "Registry save error: " + error;
        status_tone_ = EditorTone::danger;
    }
}

void LauncherApplication::sync_inspector_from_selection() {
    if (!selected_index_ || *selected_index_ >= items_.size()) {
        edit_name_buffer_.fill('\0');
        edit_description_buffer_.fill('\0');
        edit_startup_scene_.clear();
        return;
    }
    const CachedProjectItem& selected = items_[*selected_index_];
    copy_to_cstr_buffer(edit_name_buffer_, selected.entry.name);
    copy_to_cstr_buffer(edit_description_buffer_, selected.entry.description);
    edit_startup_scene_ = selected.entry.startup_scene;
}

void LauncherApplication::build_ui() {
    using namespace desktop;
    poll_shipping_result();
    plugins_.poll();
    if (catalog_.tick(page_ == Page::updates, output_)) select_engine();
    if (rows_dirty_) update_rows();

    const auto& viewport = *ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport.WorkPos);
    ImGui::SetNextWindowSize(viewport.WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_Border));
    ImGui::Begin("##LauncherRoot", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_MenuBar);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::BeginDisabled(shipping_in_progress_);
    build_header_bar();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {1, 1});
    const float height = ImGui::GetContentRegionAvail().y - px(23) - 1;
    if (page_ == Page::projects) {
        const float width = ImGui::GetContentRegionAvail().x;
        const float inspector = std::clamp(width * .288f, px(340), px(496));
        {
            Pane left("##projects", {width - inspector - 1, height}, canvas);
            const auto log_height = output_.collapsed ? px(28) : std::clamp(height * .225f, px(85), px(170));
            {
                Pane projects("##library", {0, -log_height - 1}, canvas);
                build_project_list_panel();
            }
            output_.draw(log_height);
        }
        ImGui::SameLine(0, 1);
        Pane properties("##inspector", {0, height}, panel);
        build_inspector_panel();
    } else {
        Pane workspace("##catalog", {0, height}, ImGui::GetStyleColorVec4(ImGuiCol_Border));
        if (catalog_.workspace(page_ == Page::updates, output_, *processes_)) select_engine();
    }
    ImGui::EndDisabled();
    {
        Pane statusbar("##status", {0, 0}, strip, 10, 1);
        ImGui::AlignTextToFramePadding();
        const bool shipping = shipping_in_progress_;
        status(shipping ? "Shipping..." : catalog_.busy() || plugins_.busy() ? "Working..." : "Ready",
               shipping || catalog_.busy() || plugins_.busy() ? warning : good);
        if (page_ == Page::projects && selected_index_) {
            next(20);
            const auto& name = items_[*selected_index_].entry.name;
            text(name.c_str(), std::min(px(200), ImGui::CalcTextSize(name.c_str()).x));
            if (ImGui::GetWindowWidth() > px(1020)) {
                next(24);
                ImGui::TextDisabled("Double-click a project or press Enter to open it");
            }
        }
        const auto& engine = catalog_.engine_label();
        right(px(348));
        ImGui::TextDisabled("Active engine");
        next(12);
        text(engine.empty() ? "None selected" : engine.c_str(), px(132));
        right(px(104));
        ImGui::TextDisabled("Windows x64");
    }
    ImGui::PopStyleVar();
    ImGui::End();
    if (action_ != Action::none && !shipping_in_progress_) execute_action(action_);
    action_ = Action::none;
    plugins_.draw();
    build_create_project_modal();
    build_add_existing_modal();
    build_remove_confirm_modal();
    build_folder_picker_modal();
    build_icon_file_picker_modal();
    if (!status_message_.empty()) {
        output_.add(build_message_ ? "Build" : "Launcher", status_message_, status_tone_, build_message_);
        if (status_tone_ == EditorTone::danger || status_tone_ == EditorTone::warning) output_.collapsed = false;
        status_message_.clear();
    }
    build_message_ = false;
}

void LauncherApplication::build_header_bar() {
    using namespace desktop;
    using enum Action;
    const auto* item = selected_index_ ? &items_[*selected_index_] : nullptr;
    const bool ready = item && item->inspection.state == ProjectDiskState::ready;
    const bool directory = item && item->inspection.state != ProjectDiskState::missing_directory;
    const bool projects = page_ == Page::projects;
    if (ImGui::BeginMenuBar()) {
        // Center on the menu line and on the first toolbar glyph below it.
        const auto cursor = ImGui::GetCursorScreenPos();
        const float height = ImGui::GetFrameHeight();
        const float side = ImGui::GetFontSize();
        const float center = ImGui::GetWindowPos().x + px(24);
        ImGui::Dummy({center - cursor.x + side * .5F + px(3), height});
        const float left = center - side * .5F;
        const float top = cursor.y + (height - side) * .5F;
        auto& draw = *ImGui::GetWindowDrawList();
        const auto point = [=](float x, float y) { return ImVec2{left + side*x, top + side*y}; };
        const auto stem = ImGui::GetColorU32(ImVec4{.125F,.39F,.68F,1});
        draw.AddRectFilled(point(0,0), point(.3F,1), stem);
        draw.AddRectFilled(point(.7F,0), point(1,1), stem);
        draw.AddQuadFilled(point(0,0), point(.35F,0), point(1,1), point(.65F,1),
                           ImGui::GetColorU32(ImVec4{.61F,.82F,1,1}));
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("New project...", "Ctrl+N")) action_ = create;
            if (ImGui::MenuItem("Add existing...", "Ctrl+O")) action_ = add;
            if (ImGui::MenuItem("Scan folder...")) action_ = scan;
            if (ImGui::MenuItem("Refresh projects", "F5")) action_ = refresh;
            ImGui::Separator();
            if (ImGui::MenuItem("Exit")) running_ = false;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Project", projects && item)) {
            project_context_menu();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Build", projects && ready)) {
            if (ImGui::MenuItem("Build C++ module", nullptr, false, item->inspection.has_cpp_code)) action_ = compile;
            if (ImGui::MenuItem("Link game to selected engine")) action_ = bundle;
            if (ImGui::MenuItem("Ship game...")) action_ = ship;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Tools")) {
            if (ImGui::MenuItem("Character Studio")) action_ = character;
            if (ImGui::MenuItem("Vegetation Studio")) action_ = vegetation;
            if (ImGui::MenuItem("Icon Utility...", nullptr, false, projects && ready)) action_ = icon_utility;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            if (ImGui::MenuItem("Projects", nullptr, projects)) page_ = Page::projects;
            if (ImGui::MenuItem("Engines & studios", nullptr, page_ == Page::engines)) page_ = Page::engines;
            if (ImGui::MenuItem("Updates", nullptr, page_ == Page::updates)) page_ = Page::updates;
            ImGui::Separator();
            if (ImGui::MenuItem("Output", nullptr, !output_.collapsed)) output_.collapsed = !output_.collapsed;
            if (ImGui::MenuItem("Project thumbnails", nullptr, grid_view_)) grid_view_ = !grid_view_;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Help")) {
            ImGui::TextDisabled("nane Launcher " NANE_LAUNCHER_VERSION);
            if (ImGui::MenuItem("Check for updates")) page_ = Page::updates;
            if (ImGui::MenuItem("Copy registry path")) ImGui::SetClipboardText(path_to_utf8_str(registry_file_path_).c_str());
            ImGui::EndMenu();
        }
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - px(160));
        if (ImGui::MenuItem("nane Launcher    " NANE_LAUNCHER_VERSION)) page_ = Page::updates;
        ImGui::EndMenuBar();
    }
    if (!shipping_in_progress_ && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) &&
        !ImGui::GetIO().WantTextInput) {
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_N, ImGuiInputFlags_RouteGlobal)) action_ = create;
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_O, ImGuiInputFlags_RouteGlobal)) action_ = add;
        if (ImGui::Shortcut(ImGuiKey_F5, ImGuiInputFlags_RouteGlobal)) action_ = refresh;
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_F, ImGuiInputFlags_RouteGlobal)) {
            page_ = Page::projects;
            focus_search_ = true;
        }
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {1, 1});
    {
        Pane tools("##toolbar", {0, px(36)}, bar, 8, 4);
        if (page_ == Page::projects) {
            if (tool("New project", Icon::file)) action_ = create;
            next(1);
            if (tool("Add existing", Icon::folder)) action_ = add;
            next(1);
            if (tool("Scan folder", Icon::search)) action_ = scan;
            next(8);
            if (tool("##reload", Icon::refresh)) action_ = refresh;
            hint("Refresh projects (F5)");
            next(10);
            if (tool("Open folder", Icon::folder, directory)) action_ = folder;
            next(1);
            if (tool(item && item->entry.pinned ? "Unpin" : "Pin", Icon::pin, item != nullptr)) action_ = pin;
        } else catalog_.toolbar(page_ == Page::updates);
        const bool compact = ImGui::GetWindowWidth() < px(1010);
        right(px(compact ? 84.f : 329.f));
        if (tool(compact ? "##character" : "Character Studio", Icon::person)) action_ = character;
        hint("Open Character Studio");
        next(2);
        if (tool(compact ? "##vegetation" : "Vegetation Studio", Icon::tree)) action_ = vegetation;
        hint("Open Vegetation Studio");
    }
    {
        Pane tabs("##pages", {0, px(32)}, {.022f,.022f,.022f,1});
        if (tab("Projects", page_ == Page::projects, Icon::grid, 32)) page_ = Page::projects;
        next(1);
        if (tab("Engines & studios", page_ == Page::engines, Icon::box, 32)) page_ = Page::engines;
        next(1);
        if (tab("Updates", page_ == Page::updates, Icon::download, 32)) page_ = Page::updates;
    }
    ImGui::PopStyleVar();
}

void LauncherApplication::project_context_menu() {
    using enum Action;
    if (!selected_index_) return;
    const auto& item = items_[*selected_index_];
    const bool ready = item.inspection.state == ProjectDiskState::ready;
    if (ImGui::MenuItem("Open in Editor", "Enter", false, ready)) action_ = editor;
    if (ImGui::MenuItem("Run game", nullptr, false, ready)) action_ = play;
    if (ImGui::MenuItem("Open folder", nullptr, false, item.inspection.state != ProjectDiskState::missing_directory))
        action_ = folder;
    if (ImGui::MenuItem(item.entry.pinned ? "Unpin" : "Pin")) action_ = pin;
    ImGui::Separator();
    if (ImGui::MenuItem("Project settings", nullptr, false, ready)) action_ = settings;
    if (ImGui::MenuItem("Plugins...", nullptr, false, ready && !plugins_.busy())) action_ = plugins;
    if (ImGui::MenuItem("Remove from list...")) action_ = remove;
}

// Registry edits can retire GPU previews and reorder the list. Dispatch after
// all tables and property panes have finished using this frame's references.
void LauncherApplication::execute_action(Action action) {
    using enum Action;
    if (action == create || action == add || action == scan || action == refresh) page_ = Page::projects;
    switch (action) {
    case create:
        create_modal_error_.clear();
        open_create_modal_requested_ = true;
        break;
    case add:
        existing_modal_error_.clear();
        existing_init_manifest_ = false;
        existing_preview_ = {};
        open_add_existing_requested_ = true;
        break;
    case scan: open_folder_picker(FolderPickerTarget::scan_root, projects_root()); break;
    case refresh:
        catalog_.reload();
        reload_registry_and_cache(false);
        if (status_tone_ == EditorTone::danger && !status_message_.empty()) break;
        status_message_ = "Refreshed project list.";
        status_tone_ = EditorTone::info;
        break;
    case character: launch_studio("nane-character", "nane_character_studio.exe"); break;
    case vegetation: launch_studio("nane-vegetation", "nane_vegetation_studio.exe"); break;
    default: break;
    }
    if (!selected_index_ || *selected_index_ >= items_.size()) return;
    const auto idx = *selected_index_;
    const auto& selected = items_[idx];
    const auto& dir = selected.entry.project_directory;
    switch (action) {
    case pin:
        if (registry_.set_pinned(dir, !selected.entry.pinned)) {
            save_registry();
            refresh_cached_inspections();
            reveal_selection_ = true;
        }
        return;
    case folder:
        if (!open_directory_in_file_explorer(dir, status_message_)) status_tone_ = EditorTone::danger;
        return;
    case remove:
        pending_remove_index_ = idx;
        open_remove_confirm_requested_ = true;
        return;
    case initialize: {
        std::string err;
        if (initialize_manifest_for_existing_directory(dir, selected.entry.name, err) &&
            registry_.register_project_directory(dir, err, false)) {
            status_message_ = "Initialized project manifest.";
            status_tone_ = EditorTone::success;
            save_registry();
            refresh_cached_inspections();
        } else {
            status_message_ = "Manifest init failed: " + err;
            status_tone_ = EditorTone::danger;
        }
        return;
    }
    default: break;
    }
    if (selected.inspection.state != ProjectDiskState::ready) return;
    switch (action) {
    case editor: launch_project_in_editor(idx); break;
    case play: launch_project_in_runtime(idx); break;
    case plugins: plugins_.open({dir, active_bin("nane")}); break;
    case team:
        try {
            const auto bin = active_bin("nane");
            const auto& root = selected.entry.project_directory;
            const auto packages = plugins::resolve(plugins::read_project(root), bin);
            if (bin.empty() || !std::filesystem::is_regular_file(bin / "nane_board.exe") ||
                !packages.contains("team") || !packages.at("team").value("standard", false))
                throw std::runtime_error("Choose an engine with the standard Team plugin.");
            if (!packages.at("team").value("enabled", false))
                throw std::runtime_error("Enable Team on the Plugins tab.");
            std::string error;
            const std::array<std::string,2> args{"--project",selected.directory_utf8};
            if (!processes_->launch("Board", bin / "nane_board.exe", args, root, error))
                throw std::runtime_error(error);
            status_message_ = "Opened Team board for " + selected.entry.name;
            status_tone_ = EditorTone::info;
        } catch (const std::exception& e) {
            status_message_ = e.what();
            status_tone_ = EditorTone::warning;
        }
        break;
    case ship:
        ship_project_directory_ = dir;
        open_folder_picker(FolderPickerTarget::ship_output, dir.parent_path().parent_path());
        break;
    case bundle: build_message_ = true; bundle_selected_project_runtime(); break;
    case compile: build_message_ = true; compile_selected_project_game_module(); break;
    case change_icon: open_icon_file_picker(dir); break;
    case reset_icon: reset_selected_project_icon(); break;
    case icon_utility: launch_icon_tool_for_selected_project(); break;
    case settings: inspector_ = Inspector::settings; break;
    case set_startup:
    case save_manifest: {
        auto updated = selected.inspection.manifest;
        if (action == set_startup) {
            updated.startup_scene = pending_scene_;
        } else {
            updated.name = edit_name_buffer_.data();
            updated.description = edit_description_buffer_.data();
            if (!edit_startup_scene_.empty()) updated.startup_scene = edit_startup_scene_;
        }
        std::string err;
        if (edit_project(selected.inspection, updated, err)) {
            status_message_ = action == set_startup ? "Startup scene set to " + pending_scene_ + "." :
                                                      "Saved project.naneproject.json.";
            status_tone_ = EditorTone::success;
            auto saved = selected.inspection;
            saved.manifest = std::move(updated);
            if (remember_project(registry_, saved, err)) {
                save_registry();
            } else {
                status_message_ = "Project saved, but registry refresh failed: " + err;
                status_tone_ = EditorTone::warning;
            }
            refresh_cached_inspections();
        } else {
            status_message_ = "Failed to save manifest: " + err;
            status_tone_ = EditorTone::danger;
        }
        break;
    }
    default: break;
    }
}

launcher_view::Card LauncherApplication::card_data(const CachedProjectItem& item) {
    const auto& entry = item.entry;
    const auto& disk = item.inspection;
    return {entry.name.c_str(), project_disk_state_label(disk.state), entry.template_id.c_str(),
        entry.description.c_str(), disk.diagnostic.c_str(), entry.startup_scene.c_str(), item.directory_utf8.c_str(),
        disk.scene_relative_paths.size(), disk.state == ProjectDiskState::ready, entry.pinned, disk.engine_dll_exists,
        disk.has_cpp_code || !disk.manifest.game_module.empty(), disk.game_module_built,
        disk.state != ProjectDiskState::missing_directory, item.icon_preview.valid() ? item.icon_preview.imgui_id() : ImTextureID{},
        item.cover.valid() ? item.cover.imgui_id() : ImTextureID{}, item.cover_aspect};
}


void LauncherApplication::build_create_project_modal() {
    if (open_create_modal_requested_) {
        ImGui::OpenPopup("Create New Project");
        open_create_modal_requested_ = false;
    }

    ImGui::SetNextWindowSize(ImVec2(620.0F, 0.0F), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(
            "Create New Project",
            nullptr,
            ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }

    ImGui::SeparatorText("Project template");
    const std::array<ProjectTemplateKind, 3U> templates{
        ProjectTemplateKind::standard,
        ProjectTemplateKind::empty,
        ProjectTemplateKind::cpp_module,
    };
    for (std::size_t t = 0U; t < templates.size(); ++t) {
        const ProjectTemplateKind kind = templates[t];
        if (t) ImGui::SameLine(0, 14);
        if (ImGui::RadioButton(project_template_display_name(kind), create_template_ == kind))
            create_template_ = kind;
    }
    ImGui::TextWrapped("%s", project_template_description(create_template_));
    ImGui::SeparatorText("Identity and location");
    {
        desktop::property("Project name");
        ImGui::SetNextItemWidth(-1.0F);
        if (ImGui::InputText(
                "##CreateName",
                create_name_buffer_.data(),
                create_name_buffer_.size())) {
            if (!create_folder_manually_edited_) {
                copy_to_cstr_buffer(
                    create_folder_buffer_,
                    make_project_folder_slug(create_name_buffer_.data()));
            }
        }

        desktop::property("Folder Name");
        ImGui::SetNextItemWidth(-1.0F);
        if (ImGui::InputText(
                "##CreateFolder",
                create_folder_buffer_.data(),
                create_folder_buffer_.size())) {
            create_folder_manually_edited_ =
                create_folder_buffer_[0] != '\0';
        }

        desktop::property("Parent Folder");
        ImGui::SetNextItemWidth(-96.0F);
        ImGui::InputText(
            "##CreateLocation",
            create_location_buffer_.data(),
            create_location_buffer_.size());
        ImGui::SameLine(0.0F, 6.0F);
        if (ImGui::Button("Browse...", ImVec2(88.0F, 0.0F))) {
            open_folder_picker(
                FolderPickerTarget::create_parent,
                path_from_utf8_str(create_location_buffer_.data()));
        }

        desktop::property("Description");
        ImGui::SetNextItemWidth(-1.0F);
        ImGui::InputText(
            "##CreateDesc",
            create_description_buffer_.data(),
            create_description_buffer_.size());
    }

    const std::filesystem::path preview_target =
        path_from_utf8_str(create_location_buffer_.data()) /
        path_from_utf8_str(create_folder_buffer_.data());
    ImGui::TextDisabled(
        "Target path: %s",
        path_to_utf8_str(preview_target).c_str());

    ImGui::Checkbox(
        "Create game executable linked to the selected engine",
        &create_bundle_runtime_);

    ImGui::Checkbox(
        "Open in Editor immediately after creation",
        &create_open_in_editor_);

    if (!create_modal_error_.empty()) {
        ImGui::Spacing();
        ui_kit_.status_text(create_modal_error_.c_str(), EditorTone::danger);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (desktop::button("Create Project", desktop::Icon::add, 0, desktop::Face::primary)) {
        CreateProjectResult created{};
        std::string err;
        if (!create_project_on_disk(
                CreateProjectOptions{
                    .name = create_name_buffer_.data(),
                    .description = create_description_buffer_.data(),
                    .parent_directory =
                        path_from_utf8_str(create_location_buffer_.data()),
                    .folder_name = create_folder_buffer_.data(),
                    .template_kind = create_template_,
                    .bundle_runtime = create_bundle_runtime_,
                },
                created,
                err)) {
            create_modal_error_ = err;
        } else if (!registry_.register_project_directory(
                       created.project_directory, err, true)) {
            create_modal_error_ = err;
        } else {
            save_registry();
            refresh_cached_inspections();
            for (std::size_t i = 0U; i < items_.size(); ++i) {
                if (items_[i].entry.project_directory ==
                    created.project_directory) {
                    selected_index_ = i;
                    sync_inspector_from_selection();
                    if (create_open_in_editor_) {
                        launch_project_in_editor(i);
                    }
                    break;
                }
            }
            if (!created.bundle_warning.empty()) {
                status_message_ =
                    "Created '" + created.manifest.name +
                    "' (bundle warning: " + created.bundle_warning + ")";
                status_tone_ = EditorTone::warning;
            } else {
                status_message_ =
                    "Created project '" + created.manifest.name + "'.";
                status_tone_ = EditorTone::success;
            }
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine(0.0F, 8.0F);
    if (ImGui::Button("Cancel", ImVec2(100.0F, 0.0F))) {
        ImGui::CloseCurrentPopup();
    }

    build_folder_picker_modal();
    ImGui::EndPopup();
}

void LauncherApplication::build_add_existing_modal() {
    if (open_add_existing_requested_) {
        ImGui::OpenPopup("Add Existing Project");
        open_add_existing_requested_ = false;
    }

    ImGui::SetNextWindowSize(ImVec2(580.0F, 0.0F), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(
            "Add Existing Project",
            nullptr,
            ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }

    ImGui::TextWrapped(
        "Select a directory containing project.naneproject.json (or an "
        "existing folder with an assets/ directory to initialize a manifest).");
    ImGui::Spacing();

    ImGui::SetNextItemWidth(450.0F);
    if (ImGui::InputTextWithHint(
            "##ExistingDirInput",
            "Path to project folder...",
            existing_dir_buffer_.data(),
            existing_dir_buffer_.size())) {
        existing_preview_ = inspect_selected_project(
            path_from_utf8_str(existing_dir_buffer_.data()));
    }
    ImGui::SameLine(0.0F, 6.0F);
    if (ImGui::Button("Browse...", ImVec2(92.0F, 0.0F))) {
        const std::filesystem::path start =
            existing_dir_buffer_[0] != '\0'
                ? path_from_utf8_str(existing_dir_buffer_.data())
                : projects_root();
        open_folder_picker(FolderPickerTarget::add_existing, start);
    }

    if (existing_dir_buffer_[0] != '\0') {
        ImGui::Spacing();
        desktop::status(project_disk_state_label(existing_preview_.state),
            existing_preview_.state == ProjectDiskState::ready ? desktop::good : desktop::warning);
        if (existing_preview_.state == ProjectDiskState::ready) {
            ImGui::SameLine(0.0F, 8.0F);
            ImGui::Text(
                "%s (%zu scene(s))",
                existing_preview_.manifest.name.c_str(),
                existing_preview_.scene_relative_paths.size());
        } else if (
            existing_preview_.state == ProjectDiskState::missing_manifest) {
            ImGui::Spacing();
            ImGui::Checkbox(
                "Initialize project.naneproject.json in this folder",
                &existing_init_manifest_);
            if (existing_init_manifest_) {
                ImGui::SetNextItemWidth(-1.0F);
                ImGui::InputTextWithHint(
                    "##ExistingInitName",
                    "Display name (optional)...",
                    existing_name_buffer_.data(),
                    existing_name_buffer_.size());
            }
        } else if (!existing_preview_.diagnostic.empty()) {
            ImGui::TextDisabled("%s", existing_preview_.diagnostic.c_str());
        }
    }

    if (!existing_modal_error_.empty()) {
        ImGui::Spacing();
        ui_kit_.status_text(existing_modal_error_.c_str(), EditorTone::danger);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (desktop::button("Register Project", desktop::Icon::add, 0, desktop::Face::primary)) {
        const std::filesystem::path candidate =
            path_from_utf8_str(existing_dir_buffer_.data());
        std::string err;
        bool ok = true;
        if (existing_init_manifest_ &&
            existing_preview_.state == ProjectDiskState::missing_manifest) {
            ok = initialize_manifest_for_existing_directory(
                candidate, existing_name_buffer_.data(), err);
        }
        if (ok) {
            ok = remember_project(registry_, inspect_selected_project(candidate), err, true);
        }
        if (!ok) {
            existing_modal_error_ = err;
        } else {
            save_registry();
            refresh_cached_inspections();
            status_message_ = "Registered project folder.";
            status_tone_ = EditorTone::success;
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine(0.0F, 8.0F);
    if (ImGui::Button("Cancel", ImVec2(100.0F, 0.0F))) {
        ImGui::CloseCurrentPopup();
    }

    build_folder_picker_modal();
    ImGui::EndPopup();
}

void LauncherApplication::build_remove_confirm_modal() {
    if (open_remove_confirm_requested_) {
        ImGui::OpenPopup("Remove Project from Registry?");
        open_remove_confirm_requested_ = false;
    }

    if (!ImGui::BeginPopupModal(
            "Remove Project from Registry?",
            nullptr,
            ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }

    if (!pending_remove_index_ || *pending_remove_index_ >= items_.size()) {
        pending_remove_index_.reset();
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    const CachedProjectItem& target = items_[*pending_remove_index_];
    ImGui::Text("Remove \"%s\" from the nane Launcher list?", target.entry.name.c_str());
    ImGui::TextDisabled("%s", target.directory_utf8.c_str());
    ImGui::Spacing();
    ui_kit_.status_text(
        "Project files and scenes on disk will NOT be deleted.",
        EditorTone::info);
    ImGui::Spacing();

    if (desktop::button("Remove from List", desktop::Icon::clear)) {
        const std::filesystem::path dir = target.entry.project_directory;
        const std::string removed_name = target.entry.name;
        pending_remove_index_.reset();
        if (registry_.remove_by_directory(dir)) {
            save_registry();
            refresh_cached_inspections();
            status_message_ =
                "Removed '" + removed_name + "' from registry.";
            status_tone_ = EditorTone::neutral;
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine(0.0F, 8.0F);
    if (ImGui::Button("Cancel", ImVec2(100.0F, 0.0F))) {
        pending_remove_index_.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void LauncherApplication::open_folder_picker(
    const FolderPickerTarget target,
    const std::filesystem::path& initial_dir) {
    folder_picker_target_ = target;
    folder_picker_new_dir_buffer_.fill('\0');
    folder_picker_error_.clear();

    folder_picker_drives_.clear();
#if defined(_WIN32)
    const DWORD drives_mask = GetLogicalDrives();
    for (unsigned int bit = 0U; bit < 26U; ++bit) {
        if ((drives_mask & (1UL << bit)) != 0UL) {
            char root[4U]{
                static_cast<char>('A' + bit),
                ':',
                '\\',
                '\0',
            };
            folder_picker_drives_.emplace_back(root);
        }
    }
#endif

    std::error_code ec;
    std::filesystem::path start = initial_dir;
    if (start.empty() || !std::filesystem::is_directory(start, ec) || ec) {
        ec.clear();
        start = projects_root();
        if (!std::filesystem::is_directory(start, ec) || ec) {
            ec.clear();
            start = std::filesystem::current_path(ec);
        }
    }
    navigate_folder_picker(start);
    open_folder_picker_requested_ = true;
}

void LauncherApplication::navigate_folder_picker(
    const std::filesystem::path& directory) {
    folder_picker_error_.clear();
    std::error_code ec;
    if (!std::filesystem::is_directory(directory, ec) || ec) {
        folder_picker_error_ = "Directory is not accessible.";
        return;
    }
    const auto canonical_or_abs =
        std::filesystem::weakly_canonical(directory, ec);
    folder_picker_current_ =
        (!ec && !canonical_or_abs.empty()) ? canonical_or_abs : directory;
    folder_picker_current_utf8_ = path_to_utf8_str(folder_picker_current_);

    folder_picker_subdirs_.clear();
    ec.clear();
    for (const auto& entry :
         std::filesystem::directory_iterator(folder_picker_current_, ec)) {
        if (ec) {
            break;
        }
        std::error_code item_ec;
        if (entry.is_directory(item_ec) && !item_ec) {
            folder_picker_subdirs_.push_back(entry.path());
        }
    }
    std::sort(folder_picker_subdirs_.begin(), folder_picker_subdirs_.end());
}

void LauncherApplication::build_folder_picker_modal() {
    if (open_folder_picker_requested_) {
        ImGui::OpenPopup("Select Directory");
        open_folder_picker_requested_ = false;
    }

    ImGui::SetNextWindowSize(ImVec2(560.0F, 440.0F), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Select Directory", nullptr)) {
        return;
    }

    if (!folder_picker_drives_.empty()) {
        for (std::size_t d = 0U; d < folder_picker_drives_.size(); ++d) {
            if (d > 0U) {
                ImGui::SameLine(0.0F, 4.0F);
            }
            const std::string drive_label =
                path_to_utf8_str(folder_picker_drives_[d]);
            if (ImGui::SmallButton(drive_label.c_str())) {
                navigate_folder_picker(folder_picker_drives_[d]);
            }
        }
    }

    const std::filesystem::path parent = folder_picker_current_.parent_path();
    const bool can_go_up =
        !parent.empty() && parent != folder_picker_current_;
    if (!can_go_up) {
        ImGui::BeginDisabled();
    }
    if (ImGui::Button("Up")) {
        navigate_folder_picker(parent);
    }
    if (!can_go_up) {
        ImGui::EndDisabled();
    }
    ImGui::SameLine(0.0F, 8.0F);
    ImGui::TextWrapped("%s", folder_picker_current_utf8_.c_str());

    ImGui::Separator();

    if (folder_picker_target_ == FolderPickerTarget::ship_output) {
        const auto folder = make_project_folder_slug(path_to_utf8_str(ship_project_directory_.filename()));
        ImGui::TextWrapped("Ship destination: %s/%s", folder_picker_current_utf8_.c_str(), folder.c_str());
    }
    const float list_height = ImGui::GetContentRegionAvail().y - 76.0F;
    if (ImGui::BeginChild(
            "##DirEntries",
            ImVec2(0.0F, (std::max)(100.0F, list_height)),
            ImGuiChildFlags_Borders)) {
        std::optional<std::filesystem::path> next_dir;
        for (std::size_t i = 0U; i < folder_picker_subdirs_.size(); ++i) {
            const std::filesystem::path& subdir = folder_picker_subdirs_[i];
            const std::string name = path_to_utf8_str(subdir.filename());
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(name.c_str(), false)) {
                next_dir = subdir;
            }
            ImGui::PopID();
        }
        if (folder_picker_subdirs_.empty()) {
            ImGui::TextDisabled("(No subdirectories)");
        }
        if (next_dir) {
            navigate_folder_picker(*next_dir);
        }
    }
    ImGui::EndChild();

    ImGui::SetNextItemWidth(240.0F);
    ImGui::InputTextWithHint(
        "##NewSubfolderName",
        "New folder name...",
        folder_picker_new_dir_buffer_.data(),
        folder_picker_new_dir_buffer_.size());
    ImGui::SameLine(0.0F, 6.0F);
    if (ImGui::Button("Create Folder") &&
        folder_picker_new_dir_buffer_[0] != '\0') {
        std::error_code ec;
        const std::filesystem::path created =
            folder_picker_current_ /
            path_from_utf8_str(folder_picker_new_dir_buffer_.data());
        std::filesystem::create_directories(created, ec);
        if (ec) {
            folder_picker_error_ = "Failed to create folder.";
        } else {
            folder_picker_new_dir_buffer_.fill('\0');
            navigate_folder_picker(created);
        }
    }

    if (!folder_picker_error_.empty()) {
        ui_kit_.status_text(folder_picker_error_.c_str(), EditorTone::danger);
    }

    ImGui::Spacing();
    if (desktop::button(
            folder_picker_target_ == FolderPickerTarget::ship_output ? "Ship Here" : "Select Current Folder",
            desktop::Icon::folder, 0, desktop::Face::primary)) {
        if (folder_picker_target_ == FolderPickerTarget::ship_output) {
            ship_selected_project(folder_picker_current_);
        } else if (folder_picker_target_ == FolderPickerTarget::create_parent) {
            copy_to_cstr_buffer(
                create_location_buffer_, folder_picker_current_utf8_);
        } else if (folder_picker_target_ == FolderPickerTarget::add_existing) {
            copy_to_cstr_buffer(
                existing_dir_buffer_, folder_picker_current_utf8_);
            existing_preview_ =
                inspect_selected_project(folder_picker_current_);
        } else if (folder_picker_target_ == FolderPickerTarget::scan_root) {
            std::string scan_err;
            const std::size_t count =
                scan_projects(registry_, folder_picker_current_, scan_err);
            if (!scan_err.empty()) {
                status_message_ = "Scan failed: " + scan_err;
                status_tone_ = EditorTone::danger;
            } else {
                save_registry();
                refresh_cached_inspections();
                status_message_ =
                    "Scanned '" + folder_picker_current_utf8_ +
                    "': registered " + std::to_string(count) + " project(s).";
                status_tone_ = EditorTone::success;
            }
        }
        folder_picker_target_ = FolderPickerTarget::none;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine(0.0F, 8.0F);
    if (ImGui::Button("Cancel", ImVec2(100.0F, 0.0F))) {
        folder_picker_target_ = FolderPickerTarget::none;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void LauncherApplication::launch_project_in_editor(
    const std::size_t item_index) {
    if (item_index >= items_.size()) {
        return;
    }
    const CachedProjectItem& item = items_[item_index];
    if (item.inspection.state != ProjectDiskState::ready) {
        status_message_ = "Project is not ready on disk.";
        status_tone_ = EditorTone::danger;
        return;
    }
    const auto editor_exe = find_sibling_executable(executable_name_editor());
    if (!editor_exe) {
        status_message_ =
            "Could not find " + executable_name_editor() +
            " in the active engine. Choose an engine in Engines and studios.";
        status_tone_ = EditorTone::danger;
        return;
    }

    try {
        const auto packages = plugins::resolve(plugins::read_project(item.entry.project_directory),
                                               editor_exe->parent_path());
        const auto enabled = plugins::active(packages);
        if (!enabled.empty())
            plugins::check_engine(packages, enabled, plugins::host_version(editor_exe->parent_path()));
    } catch (const std::exception& error) {
        status_message_ = std::string("Check Plugins: ") + error.what();
        status_tone_ = EditorTone::danger;
        return;
    }
    std::vector<std::string> args;
    args.emplace_back("--project");
    args.push_back(item.directory_utf8);
    launcher_view::append_launch_options(args, launch_resolution_preset_, launch_validation_mode_);

    std::string launch_err;
    if (!processes_->launch("Editor",
            *editor_exe,
            args,
            item.entry.project_directory,
            launch_err)) {
        status_message_ = "Editor launch failed: " + launch_err;
        status_tone_ = EditorTone::danger;
        return;
    }
    status_message_ = "Opened '" + item.entry.name + "' in nane Editor.";
    if (registry_.touch_last_opened(item.entry.project_directory)) {
        save_registry();
        refresh_cached_inspections();
    }
    status_tone_ = EditorTone::success;
}

void LauncherApplication::launch_project_in_runtime(
    const std::size_t item_index) {
    if (item_index >= items_.size()) {
        return;
    }
    const std::filesystem::path project_dir =
        items_[item_index].entry.project_directory;
    const std::string project_name = items_[item_index].entry.name;
    const std::string dir_utf8 = items_[item_index].directory_utf8;
    if (items_[item_index].inspection.state != ProjectDiskState::ready) {
        status_message_ = "Project is not ready on disk.";
        status_tone_ = EditorTone::danger;
        return;
    }

    // Always start the selected host. Its bootstrap resolves a project DLL
    // override before loading the game module, also for standard plugins.
    try {
        const auto bin = active_bin("nane");
        const auto packages = plugins::resolve(plugins::read_project(project_dir), bin);
        const auto enabled = plugins::active(packages);
        if (!enabled.empty())
            plugins::check_engine(packages, enabled, plugins::host_version(bin));
    } catch (const std::exception& error) {
        status_message_ = std::string("Check Plugins: ") + error.what();
        status_tone_ = EditorTone::danger;
        return;
    }
    const auto& current_insp = items_[item_index].inspection;
    if (current_insp.has_cpp_code && !current_insp.game_module_built) {
        CompileProjectModuleResult mod_res{};
        std::string mod_err;
        if (!compile_selected_engine(project_dir, mod_res, mod_err)) {
            status_message_ = "Game module compile failed: " + mod_err;
            status_tone_ = EditorTone::danger;
            return;
        }
        refresh_cached_inspections();
    }

    const auto runtime = find_sibling_executable(executable_name_runtime());
    if (!runtime) {
        status_message_ = "Select a built engine in Engines and studios.";
        status_tone_ = EditorTone::danger;
        return;
    }
    const auto& launch_exe = *runtime;
    std::vector<std::string> args{"--project", dir_utf8};
    launcher_view::append_launch_options(args, launch_resolution_preset_, launch_validation_mode_);

    std::string launch_err;
    if (!processes_->launch("Game",
            launch_exe,
            args,
            project_dir,
            launch_err)) {
        status_message_ = "Runtime launch failed: " + launch_err;
        status_tone_ = EditorTone::danger;
        return;
    }
    if (registry_.touch_last_opened(project_dir)) {
        save_registry();
        refresh_cached_inspections();
    }
    status_message_ =
        "Launched '" + project_name + "' (" +
        path_to_utf8_str(launch_exe.filename()) + ").";
    status_tone_ = EditorTone::success;
}

void LauncherApplication::apply_icon_to_selected_project(
    const std::filesystem::path& source_file) {
    if (!selected_index_ || *selected_index_ >= items_.size()) {
        status_message_ = "Select a project first to change its icon.";
        status_tone_ = EditorTone::warning;
        return;
    }
    const CachedProjectItem& selected = items_[*selected_index_];
    if (selected.inspection.state != ProjectDiskState::ready) {
        status_message_ = "Selected project is not ready on disk.";
        status_tone_ = EditorTone::danger;
        return;
    }
    std::string err;
    if (!set_project_icon(selected.entry.project_directory, source_file, err)) {
        status_message_ = "Change icon failed: " + err;
        status_tone_ = EditorTone::danger;
        return;
    }
    refresh_cached_inspections();
    status_message_ =
        "Updated icon for '" + selected.entry.name + "'.";
    status_tone_ = EditorTone::success;
}

void LauncherApplication::ship_selected_project(
    const std::filesystem::path& parent_directory) {
    if (shipping_in_progress_ || ship_project_directory_.empty()) return;
    const auto destination = parent_directory / path_from_utf8_str(
        make_project_folder_slug(path_to_utf8_str(ship_project_directory_.filename())));
    if (!shipping_worker_.joinable()) {
        shipping_worker_ = std::jthread([this](const std::stop_token stop) {
            for (;;) {
                ShippingRequest request;
                {
                    std::unique_lock lock(shipping_mutex_);
                    if (!shipping_wake_.wait(lock, stop,
                            [this] { return shipping_request_.has_value(); })) return;
                    request = std::move(*shipping_request_);
                    shipping_request_.reset();
                }
                ShippingCompletion completion;
                completion.success = ship_with_engine(request.release_bin, request.project, request.destination,
                    completion.result, completion.error);
                {
                    std::lock_guard lock(shipping_mutex_);
                    shipping_completion_ = std::move(completion);
                }
            }
        });
    }
    build_message_ = true;
    status_message_ = "Shipping Release game to " + path_to_utf8_str(destination) + "...";
    status_tone_ = EditorTone::primary;
    shipping_in_progress_ = true;
    {
        std::lock_guard lock(shipping_mutex_);
        shipping_request_ = ShippingRequest{ship_project_directory_, destination, shipping_bin()};
    }
    shipping_wake_.notify_one();
}

void LauncherApplication::poll_shipping_result() {
    if (!shipping_in_progress_) return;
    std::optional<ShippingCompletion> completion;
    {
        std::lock_guard lock(shipping_mutex_);
        if (!shipping_completion_) return;
        completion = std::move(shipping_completion_);
        shipping_completion_.reset();
    }
    build_message_ = true;
    shipping_in_progress_ = false;
    if (completion->success) {
        status_message_ = "Shipped game: " + path_to_utf8_str(completion->result.executable_path);
        status_tone_ = EditorTone::success;
        refresh_cached_inspections();
    } else {
        status_message_ = "Ship failed: " + completion->error;
        status_tone_ = EditorTone::danger;
    }
}

void LauncherApplication::bundle_selected_project_runtime() {
    if (!selected_index_ || *selected_index_ >= items_.size()) {
        return;
    }
    const CachedProjectItem& selected = items_[*selected_index_];
    if (selected.inspection.state != ProjectDiskState::ready) {
        status_message_ = "Selected project is not ready on disk.";
        status_tone_ = EditorTone::danger;
        return;
    }
    BundleProjectRuntimeResult res{};
    std::string err;
    if (!bundle_selected_engine(selected.entry.project_directory, res, err)) {
        status_message_ = "Game build failed: " + err;
        status_tone_ = EditorTone::danger;
        return;
    }
    refresh_cached_inspections();
    status_message_ = "Game uses " + path_to_utf8_str(res.engine_dll_path);
    status_tone_ = EditorTone::success;
}

void LauncherApplication::compile_selected_project_game_module() {
    if (!selected_index_ || *selected_index_ >= items_.size()) {
        return;
    }
    const CachedProjectItem& selected = items_[*selected_index_];
    if (selected.inspection.state != ProjectDiskState::ready) {
        status_message_ = "Selected project is not ready on disk.";
        status_tone_ = EditorTone::danger;
        return;
    }
    CompileProjectModuleResult res{};
    std::string err;
    if (!compile_selected_engine(selected.entry.project_directory, res, err)) {
        status_message_ = "Game module compile failed: " + err;
        status_tone_ = EditorTone::danger;
        return;
    }
    refresh_cached_inspections();
    status_message_ =
        "Compiled game module '" +
        (res.module_path.empty()
             ? selected.entry.name
             : path_to_utf8_str(res.module_path.filename())) +
        "'.";
    status_tone_ = EditorTone::success;
}

void LauncherApplication::reset_selected_project_icon() {
    if (!selected_index_ || *selected_index_ >= items_.size()) {
        return;
    }
    const CachedProjectItem& selected = items_[*selected_index_];
    if (selected.inspection.state != ProjectDiskState::ready) {
        return;
    }
    std::string err;
    if (!reset_project_icon_to_default(selected.entry.project_directory, err)) {
        status_message_ = "Reset default icon failed: " + err;
        status_tone_ = EditorTone::danger;
        return;
    }
    refresh_cached_inspections();
    status_message_ =
        "Restored default icon for '" + selected.entry.name + "'.";
    status_tone_ = EditorTone::success;
}

void LauncherApplication::launch_icon_tool_for_selected_project() {
    if (!selected_index_ || *selected_index_ >= items_.size()) {
        return;
    }
    const CachedProjectItem& selected = items_[*selected_index_];
    const auto tool_exe = find_sibling_executable(executable_name_icon_tool());
    if (!tool_exe) {
        status_message_ =
            "Could not find " + executable_name_icon_tool() +
            " in the active engine. Choose an engine in Engines and studios.";
        status_tone_ = EditorTone::danger;
        return;
    }
    const std::vector<std::string> args{
        "--project",
        selected.directory_utf8,
    };
    std::string launch_err;
    if (!processes_->launch("Icon",
            *tool_exe, args, selected.entry.project_directory, launch_err)) {
        status_message_ = "Icon Utility launch failed: " + launch_err;
        status_tone_ = EditorTone::danger;
        return;
    }
    status_message_ =
        "Opened Icon Utility for '" + selected.entry.name + "'.";
    status_tone_ = EditorTone::info;
}

void LauncherApplication::launch_studio(const char* product, const char* executable) {
    const auto bin = active_bin(product);
    if (bin.empty()) {
        status_message_ = "Choose an installation in Engines and studios.";
        status_tone_ = EditorTone::warning;
        return;
    }
    std::string error;
    const bool character_studio = std::string_view(product) == "nane-character";
    std::vector<std::string> args;
    if (character_studio && selected_index_ && *selected_index_ < items_.size()) {
        const auto& selected = items_[*selected_index_];
        std::error_code ec;
        if (!std::filesystem::is_directory(selected.entry.project_directory, ec)) {
            status_message_ = "The selected project directory is unavailable.";
            status_tone_ = EditorTone::warning;
            return;
        }
        args = {"--project", selected.directory_utf8};
    }
    if (!processes_->launch(character_studio ? "Char" : "Veg", bin / executable, args, bin, error)) {
        status_message_ = error;
        status_tone_ = EditorTone::danger;
        return;
    }
    status_message_ = std::string("Opened ") + executable;
    status_tone_ = EditorTone::info;
}

void LauncherApplication::open_icon_file_picker(
    const std::filesystem::path& initial_dir) {
    icon_picker_error_.clear();
    icon_picker_drives_.clear();

#if defined(_WIN32)
    const DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if ((mask & (1U << i)) != 0U) {
            const char drive_letter = static_cast<char>('A' + i);
            const std::string root = std::string(1U, drive_letter) + ":\\";
            icon_picker_drives_.push_back(path_from_utf8_str(root));
        }
    }
#endif

    std::error_code ec;
    std::filesystem::path start = initial_dir;
    if (start.empty() || !std::filesystem::is_directory(start, ec) || ec) {
        ec.clear();
        start = std::filesystem::current_path(ec);
    }
    navigate_icon_file_picker(start);
    open_icon_file_picker_requested_ = true;
}

void LauncherApplication::navigate_icon_file_picker(
    const std::filesystem::path& directory) {
    icon_picker_error_.clear();
    std::error_code ec;
    if (!std::filesystem::is_directory(directory, ec) || ec) {
        icon_picker_error_ = "Directory is not accessible.";
        return;
    }
    const auto canonical_or_abs =
        std::filesystem::weakly_canonical(directory, ec);
    icon_picker_current_ =
        (!ec && !canonical_or_abs.empty()) ? canonical_or_abs : directory;
    icon_picker_current_utf8_ = path_to_utf8_str(icon_picker_current_);

    icon_picker_subdirs_.clear();
    icon_picker_files_.clear();
    ec.clear();
    for (const auto& entry :
         std::filesystem::directory_iterator(icon_picker_current_, ec)) {
        if (ec) {
            break;
        }
        std::error_code item_ec;
        if (entry.is_directory(item_ec) && !item_ec) {
            icon_picker_subdirs_.push_back(entry.path());
        } else {
            item_ec.clear();
            if (entry.is_regular_file(item_ec) && !item_ec &&
                is_supported_pm_icon_extension(entry.path())) {
                icon_picker_files_.push_back(entry.path());
            }
        }
    }
    std::sort(icon_picker_subdirs_.begin(), icon_picker_subdirs_.end());
    std::sort(icon_picker_files_.begin(), icon_picker_files_.end());
}

void LauncherApplication::build_icon_file_picker_modal() {
    if (open_icon_file_picker_requested_) {
        ImGui::OpenPopup("Choose Project Icon");
        open_icon_file_picker_requested_ = false;
    }

    ImGui::SetNextWindowSize(ImVec2(580.0F, 450.0F), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Choose Project Icon", nullptr)) {
        return;
    }

    if (!icon_picker_drives_.empty()) {
        for (std::size_t d = 0U; d < icon_picker_drives_.size(); ++d) {
            if (d > 0U) {
                ImGui::SameLine(0.0F, 4.0F);
            }
            const std::string drive_label =
                path_to_utf8_str(icon_picker_drives_[d]);
            if (ImGui::SmallButton(drive_label.c_str())) {
                navigate_icon_file_picker(icon_picker_drives_[d]);
            }
        }
    }

    const std::filesystem::path parent = icon_picker_current_.parent_path();
    const bool can_go_up =
        !parent.empty() && parent != icon_picker_current_;
    if (!can_go_up) {
        ImGui::BeginDisabled();
    }
    if (ImGui::Button("Up")) {
        navigate_icon_file_picker(parent);
    }
    if (!can_go_up) {
        ImGui::EndDisabled();
    }
    ImGui::SameLine(0.0F, 8.0F);
    ImGui::TextWrapped("%s", icon_picker_current_utf8_.c_str());

    ImGui::Separator();

    const float list_height = ImGui::GetContentRegionAvail().y - 54.0F;
    if (ImGui::BeginChild(
            "##IconPickerEntries",
            ImVec2(0.0F, (std::max)(100.0F, list_height)),
            ImGuiChildFlags_Borders)) {
        std::optional<std::filesystem::path> next_dir;
        for (std::size_t i = 0U; i < icon_picker_subdirs_.size(); ++i) {
            const std::string label =
                "[DIR] " + path_to_utf8_str(icon_picker_subdirs_[i].filename());
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(label.c_str(), false)) {
                next_dir = icon_picker_subdirs_[i];
            }
            ImGui::PopID();
        }
        std::optional<std::filesystem::path> picked_file;
        for (std::size_t i = 0U; i < icon_picker_files_.size(); ++i) {
            const std::string label =
                path_to_utf8_str(icon_picker_files_[i].filename());
            ImGui::PushID(static_cast<int>(100000U + i));
            if (ImGui::Selectable(label.c_str(), false)) {
                picked_file = icon_picker_files_[i];
            }
            ImGui::PopID();
        }
        if (icon_picker_subdirs_.empty() && icon_picker_files_.empty()) {
            ImGui::TextDisabled(
                "(No subdirectories or .png/.ico/.jpg/.bmp/.tga files)");
        }
        if (next_dir) {
            navigate_icon_file_picker(*next_dir);
        } else if (picked_file) {
            apply_icon_to_selected_project(*picked_file);
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::EndChild();

    if (!icon_picker_error_.empty()) {
        ui_kit_.status_text(icon_picker_error_.c_str(), EditorTone::danger);
    }
    if (ImGui::Button("Cancel", ImVec2(100.0F, 0.0F))) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

} // namespace nane
