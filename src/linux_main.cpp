#include "catalog_panel.hpp"
#include "project_view.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <ctime>
#include <fstream>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace {
using namespace catalog;
using namespace nane;
namespace view = nane::launcher_view;
fs::path resources() { return fs::path(SDL_GetBasePath()) / "resources"; }
using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;

Texture project_icon(SDL_Renderer *renderer, const fs::path &path) {
    Texture texture(nullptr, SDL_DestroyTexture);
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() <= 0 || file.tellg() > 8 * 1024 * 1024)
        return texture;
    std::vector<unsigned char> bytes(static_cast<std::size_t>(file.tellg()));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char *>(bytes.data()), bytes.size()))
        return texture;
    std::size_t offset = 0, length = bytes.size();
    if (bytes.size() >= 6 && bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 1 && bytes[3] == 0) {
        const auto u32 = [&](std::size_t i) {
            return std::uint32_t(bytes[i]) | (std::uint32_t(bytes[i + 1]) << 8) |
                   (std::uint32_t(bytes[i + 2]) << 16) | (std::uint32_t(bytes[i + 3]) << 24);
        };
        const unsigned count = unsigned(bytes[4]) + (unsigned(bytes[5]) << 8);
        unsigned best = 256;
        length = 0;
        for (unsigned i = 0; i < count && 6 + 16 * (i + 1) <= bytes.size(); ++i) {
            const auto pos = 6 + 16 * i;
            const unsigned size = bytes[pos] ? bytes[pos] : 256;
            const std::size_t n = u32(pos + 8), start = u32(pos + 12);
            if (size >= 36 && size <= best && n >= 8 && start <= bytes.size() &&
                n <= bytes.size() - start && bytes[start] == 0x89) {
                best = size;
                offset = start;
                length = n;
            }
        }
    }
    if (!length)
        return texture;
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> image(
        SDL_LoadPNG_IO(SDL_IOFromConstMem(bytes.data() + offset, length), true), SDL_DestroySurface);
    if (image)
        texture.reset(SDL_CreateTextureFromSurface(renderer, image.get()));
    return texture;
}

struct Projects {
    SDL_Renderer *renderer;
    std::vector<Texture> retired_icons;
    struct Item {
        std::string dir, title, state, project_template, description, startup, problem, search;
        std::vector<std::string> scenes;
        Texture icon{nullptr, SDL_DestroyTexture};
        bool pinned{}, directory{}, bundled{}, cpp{}, built_module{};
        view::Card card() const {
            return {title.c_str(),
                    state.c_str(),
                    project_template.c_str(),
                    description.c_str(),
                    problem.c_str(),
                    startup.c_str(),
                    dir.c_str(),
                    scenes.size(),
                    state == "Ready",
                    pinned,
                    bundled,
                    cpp,
                    built_module,
                    directory,
                    static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(icon.get()))};
        }
    };
    std::vector<Item> items;
    std::array<char, 128> search{};
    std::array<char, 129> edit_name{};
    std::array<char, 1025> edit_description{};
    std::string editing, edit_scene;
    int resolution = 0, validation = 0;
    std::string query;
    const std::string registry = utf8(home() / "catalog.json");
    view::FilterTab filter = view::FilterTab::all;
    view::Action pending = view::Action::none;
    bool scanning = false;
    static std::string lower(std::string value) {
        for (char &c : value)
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
        return value;
    }
    explicit Projects(SDL_Renderer *target) : renderer(target) { refresh(); }
    void refresh() {
        const auto data = read_state();
        const auto rows = data.value("projects", Json::object());
        const auto pins = data.value("pinned_projects", Json::object());
        std::vector<Item> next;
        for (const auto &[dir, title] : rows.items()) {
            Item item{};
            item.dir = dir;
            item.title = title.get<std::string>();
            item.pinned = pins.value(dir, false);
            const auto path = from_utf8(dir);
            std::error_code ec;
            item.directory = fs::is_directory(path, ec);
            item.state = item.directory ? "Missing Manifest" : "Missing Folder";
            if (fs::is_regular_file(path / "project.naneproject.json", ec)) {
                item.state = "Invalid Manifest";
                try {
                    auto manifest = Json::parse(std::ifstream(path / "project.naneproject.json"));
                    if (manifest.at("format") == "nane_project") {
                        item.title = manifest.at("name").get<std::string>();
                        item.description = manifest.value("description", "");
                        item.project_template = manifest.value("template", "standard");
                        item.startup = manifest.value("startup_scene", "");
                        auto icon_path = from_utf8(manifest.value("icon", "icon.ico"));
                        if (icon_path.is_relative())
                            item.icon = project_icon(renderer, path / icon_path);
                        item.cpp = !manifest.value("game_module", "").empty() ||
                                   fs::exists(path / "CMakeLists.txt", ec);
                        const auto module = manifest.value("game_module", "");
                        item.built_module = !module.empty() && fs::is_regular_file(path / module, ec);
                        const auto exe = manifest.value("executable", "");
                        item.bundled = !exe.empty() && fs::is_regular_file(path / exe, ec) &&
                                       (fs::is_regular_file(path / "nane_engine.dll", ec) ||
                                        fs::is_regular_file(path / "libnane_engine.so", ec));
                        item.state = fs::is_directory(path / "assets", ec) ? "Ready" : "Missing Assets";
                        const auto scenes = path / "assets" / "scenes";
                        for (fs::recursive_directory_iterator
                                 it(scenes, fs::directory_options::skip_permission_denied, ec),
                             end;
                             !ec && it != end; it.increment(ec)) {
                            if (it->is_regular_file(ec) && it->path().extension() == ".json")
                                item.scenes.push_back(utf8(it->path().lexically_relative(path / "assets")));
                        }
                        std::sort(item.scenes.begin(), item.scenes.end());
                    }
                } catch (const std::exception &err) {
                    item.problem = err.what();
                }
            }
            item.search =
                lower(item.title + " " + item.description + " " + item.project_template + " " + dir);
            next.push_back(std::move(item));
        }
        std::sort(next.begin(), next.end(), [](const Item &a, const Item &b) {
            return a.pinned != b.pinned ? a.pinned > b.pinned : a.title < b.title;
        });
        for (auto &item : items)
            if (item.icon)
                retired_icons.push_back(std::move(item.icon));
        items.swap(next);
        editing.clear();
        if (std::none_of(items.begin(), items.end(),
                         [&](const Item &item) { return item.dir == selected; }))
            selected = items.empty() ? "" : items.front().dir;
    }
    std::string selected, status;
    bool creating = false;
    std::array<char, 256> name{};
    DirectoryPicker picker;
    fs::path parent;

    void register_project(const fs::path &path) {
        auto p = fs::canonical(path);
        auto manifest = Json::parse(std::ifstream(p / "project.naneproject.json"));
        if (manifest.value("format", "") != "nane_project")
            throw std::runtime_error("Choose a directory containing a nane project.");
        const auto title = manifest.at("name").get<std::string>();
        auto directory = utf8(p);
        update([&](Json &data) {
            data["projects"][directory] = title;
        });
        selected = directory;
        refresh();
    }
    void create() {
        std::string title = name.data();
        auto leaf = from_utf8(title);
        if (title.find_first_not_of(" \t") == std::string::npos || leaf.filename() != leaf || leaf == "." ||
            leaf == ".." || title.find('\\') != std::string::npos)
            throw std::runtime_error("Enter a single project name.");
        auto dir = parent / leaf;
        if (!fs::create_directory(dir))
            throw std::runtime_error("The destination already exists.");
        try {
            fs::copy(resources() / "standard", dir, fs::copy_options::recursive);
            auto path = dir / "project.naneproject.json";
            auto manifest = Json::parse(std::ifstream(path));
            manifest["name"] = title;
            manifest["executable"] = title + ".exe";
            const auto now = std::time(nullptr);
            std::tm utc{};
            gmtime_r(&now, &utc);
            std::array<char, 32> stamp{};
            std::strftime(stamp.data(), stamp.size(), "%FT%TZ", &utc);
            manifest["created_utc"] = stamp.data();
            std::ofstream out(path);
            out.exceptions(std::ios::failbit | std::ios::badbit);
            out << manifest.dump(2) << '\n';
            out.close();
        } catch (...) {
            fs::remove_all(dir);
            throw;
        }
        register_project(dir);
        status = "Project created.";
    }
    void dialogs() {
        const auto request = pending;
        pending = view::Action::none;
        if (request == view::Action::create) {
            creating = true;
            status.clear();
            std::snprintf(name.data(), name.size(), "%s", "My Starter Project");
            parent = user_home() / "Documents";
            if (!fs::is_directory(parent))
                parent = user_home();
            ImGui::OpenPopup("Create New Project");
        } else if (request == view::Action::add || request == view::Action::scan) {
            creating = false;
            scanning = request == view::Action::scan;
            picker.open(user_home());
        } else if (request == view::Action::remove) {
            ImGui::OpenPopup("Remove Project");
        }
        if (!creating) {
            if (auto dir = picker.draw()) {
                try {
                    if (scanning) {
                        std::size_t count = 0;
                        std::error_code ec;
                        for (const auto &child : fs::directory_iterator(*dir)) {
                            if (fs::is_regular_file(child.path() / "project.naneproject.json", ec)) {
                                register_project(child.path());
                                ++count;
                            }
                        }
                        status = "Found " + std::to_string(count) + " project(s).";
                    } else
                        register_project(*dir);
                } catch (const std::exception &err) {
                    status = err.what();
                }
            }
        }
        if (ImGui::BeginPopupModal("Create New Project", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::InputText("Project name", name.data(), name.size());
            ImGui::TextWrapped("Parent directory: %s", utf8(parent).c_str());
            if (ImGui::Button("Browse..."))
                picker.open(parent);
            if (auto dir = picker.draw())
                parent = *dir;
            if (ImGui::Button("Create Project")) {
                try {
                    create();
                    ImGui::CloseCurrentPopup();
                } catch (const std::exception &err) {
                    status = err.what();
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel"))
                ImGui::CloseCurrentPopup();
            ImGui::TextWrapped("%s", status.c_str());
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopupModal("Remove Project", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("Remove this project from the registry? Its files stay on disk.");
            if (ImGui::Button("Remove")) {
                try {
                    update([&](Json &data) {
                        data["projects"].erase(selected);
                        if (data.contains("pinned_projects"))
                            data["pinned_projects"].erase(selected);
                    });
                    refresh();
                    ImGui::CloseCurrentPopup();
                } catch (const std::exception &err) {
                    status = err.what();
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel"))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }
    static fs::path user_home() {
        if (const auto *path = SDL_getenv("HOME"))
            return path;
        return fs::current_path();
    }
    void save_manifest(const Item &item, bool only_scene) {
        const auto file = from_utf8(item.dir) / "project.naneproject.json";
        auto manifest = Json::parse(std::ifstream(file));
        if (!only_scene) {
            if (std::string_view(edit_name.data()).find_first_not_of(" \t") == std::string_view::npos)
                throw std::runtime_error("Enter a project name.");
            manifest["name"] = edit_name.data();
            manifest["description"] = edit_description.data();
        }
        manifest["startup_scene"] = edit_scene;
        auto pattern = (file.parent_path() / ".nane-settings-XXXXXX").string();
        if (!mkdtemp(pattern.data()))
            throw std::runtime_error("Cannot create a temporary manifest.");
        const fs::path stage = fs::path(pattern) / file.filename();
        try {
            std::ofstream out(stage);
            out.exceptions(std::ios::failbit | std::ios::badbit);
            out << manifest.dump(2) << '\n';
            out.close();
            fs::permissions(stage, fs::status(file).permissions());
            fs::rename(stage, file);
        } catch (...) {
            std::error_code ec;
            fs::remove(stage, ec);
            fs::remove(pattern, ec);
            throw;
        }
        fs::remove(pattern);
        register_project(file.parent_path());
        status = "Saved project.naneproject.json.";
    }
    void perform(view::Action action, const Item &item) {
        using enum view::Action;
        switch (action) {
        case select:
            selected = item.dir;
            break;
        case editor:
        case play: {
            selected = item.dir;
            std::vector<std::string> options;
            view::append_launch_options(options, resolution, validation);
            launch(products[0], from_utf8(selected), action == play, options);
            break;
        }
        case view::Action::save_manifest:
            this->save_manifest(item, false);
            break;
        case set_startup:
            this->save_manifest(item, true);
            break;
        case character:
            launch(products[1]);
            break;
        case vegetation:
            launch(products[2]);
            break;
        case folder: {
            std::string uri = "file://";
            constexpr char digits[] = "0123456789ABCDEF";
            for (unsigned char c : item.dir) {
                if (std::isalnum(c) || c == '/' || c == '-' || c == '.' || c == '_' || c == '~')
                    uri += char(c);
                else {
                    uri += '%';
                    uri += digits[c >> 4];
                    uri += digits[c & 15];
                }
            }
            if (!SDL_OpenURL(uri.c_str()))
                throw std::runtime_error(SDL_GetError());
            break;
        }
        case pin:
            update([&](Json &data) { data["pinned_projects"][item.dir] = !item.pinned; });
            this->refresh();
            break;
        case remove:
            pending = remove;
            break;
        default:
            break;
        }
    }
    void draw(EditorUiKit &kit, bool &show_catalog, bool &updates_open) {
        retired_icons.clear();
        view::Action action = view::Action::none;
        const Item *target = nullptr;
        view::window(
            false,
            [&] {
                bool changed = false;
                pending = view::toolbar(kit, items.size(), search, show_catalog, updates_open, changed);
                if (changed)
                    query = lower(search.data());
                if (pending == view::Action::refresh) {
                    try {
                        refresh();
                        status = "Refreshed project list.";
                    } catch (const std::exception &err) {
                        status = err.what();
                    }
                }
            },
            [&] {
                if (!view::list_header(kit, filter, items.empty()))
                    return;
                int count = 0;
                if (ImGui::BeginChild("##ProjectCardsScroll")) {
                    for (const auto &item : items) {
                        auto c = item.card();
                        if ((filter == view::FilterTab::pinned && !c.pinned) ||
                            (filter == view::FilterTab::ready && !c.ready) ||
                            (filter == view::FilterTab::missing && c.ready) ||
                            item.search.find(query) == std::string::npos)
                            continue;
                        ++count;
                        ImGui::PushID(item.dir.c_str());
                        auto click = view::card(kit, c, item.dir == selected);
                        ImGui::PopID();
                        if (click != view::Action::none) {
                            action = click;
                            target = &item;
                        }
                    }
                    if (!count)
                        kit.empty_state(EditorIcon::search, "No matching projects",
                                        "Clear the search filter or switch filter tabs.");
                }
                ImGui::EndChild();
            },
            [&] {
                const auto it = std::find_if(items.begin(), items.end(),
                                             [&](const Item &item) { return item.dir == selected; });
                if (!view::details_header(kit, it != items.end()))
                    return;
                auto c = it->card();
                view::overview(kit, c);
                if (c.ready) {
                    if (editing != it->dir) {
                        editing = it->dir;
                        std::snprintf(edit_name.data(), edit_name.size(), "%s", it->title.c_str());
                        std::snprintf(edit_description.data(), edit_description.size(), "%s",
                                      it->description.c_str());
                        edit_scene = it->startup;
                    }
                    if (view::manifest_settings(kit, edit_name, edit_description, edit_scene, it->scenes)) {
                        action = view::Action::save_manifest;
                        target = &*it;
                    }
                    if (auto *scene = view::scene_list(kit, it->scenes, it->startup)) {
                        edit_scene = *scene;
                        action = view::Action::set_startup;
                        target = &*it;
                    }
                }
                ImGui::Spacing();
                auto clicked = view::studios(kit);
                ImGui::Spacing();
                view::launch_options(kit, resolution, validation);
                auto launch = view::launch_buttons(kit, c.ready, c.has_directory);
                if (launch != view::Action::none)
                    clicked = launch;
                if (clicked != view::Action::none) {
                    action = clicked;
                    target = &*it;
                }
            },
            [&] { view::footer(kit, status, EditorTone::info, registry); });
        if (target) {
            try {
                perform(action, *target);
            } catch (const std::exception &err) {
                status = err.what();
            }
        }
        dialogs();
    }
};

// The Vulkan swapchain encodes linear shader output as sRGB. SDL's 2D backend
// accepts sRGB vertex colors, so encode the shared widget colors before submission.
void encode_vertex_colors(ImDrawData &data) {
    static const auto srgb = [] {
        std::array<unsigned, 256> table{};
        for (unsigned i = 0; i < table.size(); ++i) {
            float v = i / 255.f;
            table[i] = unsigned(std::lround(
                255.f * (v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f)));
        }
        return table;
    }();
    for (ImDrawList *list : data.CmdLists)
        for (auto &vertex : list->VtxBuffer) {
            auto &col = vertex.col;
            col = (col & IM_COL32_A_MASK) | (srgb[(col >> IM_COL32_R_SHIFT) & 255] << IM_COL32_R_SHIFT) |
                  (srgb[(col >> IM_COL32_G_SHIFT) & 255] << IM_COL32_G_SHIFT) |
                  (srgb[(col >> IM_COL32_B_SHIFT) & 255] << IM_COL32_B_SHIFT);
        }
}
int gui(bool smoke, const std::string &screenshot, bool show_catalog) {
    bool updates_open = false;
    if (!SDL_Init(SDL_INIT_VIDEO))
        throw std::runtime_error(SDL_GetError());
    struct Quit {
        ~Quit() { SDL_Quit(); }
    } quit;
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("nane Launcher", 1380, 840,
                         SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                             (smoke ? SDL_WINDOW_HIDDEN : 0)),
        SDL_DestroyWindow);
    if (!window)
        throw std::runtime_error(SDL_GetError());
    SDL_SetWindowMinimumSize(window.get(), 920, 560);
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(
        SDL_CreateRenderer(window.get(), nullptr), SDL_DestroyRenderer);
    if (!renderer)
        throw std::runtime_error(SDL_GetError());
    SDL_SetRenderVSync(renderer.get(), 1);
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> icon(
        SDL_LoadPNG((resources() / "launcher.png").c_str()), SDL_DestroySurface);
    if (icon)
        SDL_SetWindowIcon(window.get(), icon.get());
    ImGui::CreateContext();
    struct Context {
        ~Context() { ImGui::DestroyContext(); }
    } context;
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::GetIO().ConfigDpiScaleFonts = true;
    EditorUiKit kit;
    kit.initialize(16.F);
    kit.use_desktop_style();
    if (!ImGui_ImplSDL3_InitForSDLRenderer(window.get(), renderer.get()))
        throw std::runtime_error("SDL input initialization failed.");
    struct Input {
        ~Input() { ImGui_ImplSDL3_Shutdown(); }
    } input;
    if (!ImGui_ImplSDLRenderer3_Init(renderer.get()))
        throw std::runtime_error("SDL renderer initialization failed.");
    struct Backend {
        ~Backend() { ImGui_ImplSDLRenderer3_Shutdown(); }
    } backend;
    Projects projects(renderer.get());
    Panel panel;
    int frame = 0;
    for (bool running = true; running;) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            ImGui_ImplSDL3_ProcessEvent(&ev);
            if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                running = false;
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        projects.draw(kit, show_catalog, updates_open);
        panel.window(show_catalog, updates_open);
        ImGui::Render();
        encode_vertex_colors(*ImGui::GetDrawData());
        SDL_SetRenderDrawColor(renderer.get(), 25, 29, 35, 255);
        SDL_RenderClear(renderer.get());
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer.get());
        ++frame;
        if (smoke && frame >= 3) {
            if (!screenshot.empty()) {
                std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
                    SDL_RenderReadPixels(renderer.get(), nullptr), SDL_DestroySurface);
                if (!surface || !SDL_SavePNG(surface.get(), screenshot.c_str()))
                    throw std::runtime_error(SDL_GetError());
            }
            running = false;
        }
        SDL_RenderPresent(renderer.get());
        if (!smoke)
            SDL_Delay(10);
    }
    return 0;
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (auto result = catalog::cli(argc, argv))
            return *result;
        bool smoke = false, show_catalog = false;
        std::string shot;
        for (int i = 1; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--list") {
                std::cout << catalog::read_state().value("projects", catalog::Json::object()).dump(2)
                          << '\n';
                return 0;
            }
            if (a == "--smoke-test")
                smoke = true;
            else if (a == "--catalog")
                show_catalog = true;
            else if (a == "--screenshot" && i + 1 < argc) {
                shot = argv[++i];
                smoke = true;
            } else
                throw std::runtime_error("Unknown option: " + a);
        }
        return gui(smoke, shot, show_catalog);
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
