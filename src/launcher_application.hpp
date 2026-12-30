#pragma once

#include "gui_window.hpp"
#include "desktop_ui.hpp"
#include "process_output.hpp"
#include "catalog_panel.hpp"
#include "plugin_panel.hpp"
#include "project_view.hpp"
#include "icon_system.hpp"
#include "project_system.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace nane {

struct LauncherCliOptions {
    bool show_engines = false;
    bool show_help = false;
    bool cli_list = false;
    bool cli_create = false;
    bool cli_register = false;
    std::string startup_scene{};
    bool cli_remove = false;
    bool cli_scan = false;
    bool cli_init_manifest = false;
    bool cli_build_game = false;
    bool cli_ship = false;
    std::string migration_action{};
    std::string migration_id{};
    bool cli_build_all_games = false;
    bool cli_set_icon = false;

    std::string registry_path{};
    std::string create_name{};
    std::string create_location{};
    std::string create_folder{};
    std::string create_description{};
    ProjectTemplateKind create_template = ProjectTemplateKind::standard;
    std::string target_directory{};
    std::string ship_output_directory{};
    std::string icon_source_path{};

    std::uint32_t width = 1440U;
    std::uint32_t height = 860U;
    bool validation = NANE_VALIDATION_DEFAULT != 0;
    std::uint32_t smoke_frames = 0U;
};

struct LauncherWindowDeleter {
    void operator()(SDL_Window* window) const noexcept;
};

class LauncherApplication final {
public:
    LauncherApplication() = default;
    ~LauncherApplication() noexcept;

    LauncherApplication(const LauncherApplication&) = delete;
    LauncherApplication& operator=(const LauncherApplication&) = delete;

    [[nodiscard]] int run(int argc, char** argv);

private:
    enum class Page { projects, engines, updates };
    enum class Inspector { project, scenes, plugins, files, settings };
    using Action = launcher_view::Action;
    using FilterTab = launcher_view::FilterTab;

    enum class FolderPickerTarget : std::uint8_t {
        none,
        create_parent,
        add_existing,
        scan_root,
        ship_output,
    };

    struct CachedProjectItem {
        ProjectRegistryEntry entry{};
        ProjectInspection inspection{};
        std::string directory_utf8{};
        std::string search_haystack_lower{};
        std::string opened, scene_name, name_lower;
        const char* type() const;
        const char* state() const;
        RenderPreview icon_preview{};
        RenderPreview cover{};
        float cover_aspect = 1.0F;
    };

    static launcher_view::Card card_data(const CachedProjectItem& item);
    [[nodiscard]] bool parse_cli(
        int argc,
        char** argv,
        LauncherCliOptions& out,
        std::string& error) const;
    [[nodiscard]] int run_cli_action(const LauncherCliOptions& options);

    void initialize_gui(const LauncherCliOptions& options);
    void handle_swapchain_resize();
    void main_loop();
    void process_event(const SDL_Event& event);
    void draw_frame();
    void shutdown() noexcept;

    void reload_registry_and_cache(bool auto_scan_first_time);
    void refresh_cached_inspections();
    void sync_gpu_icon_previews();
    void save_registry();
    void sync_inspector_from_selection();

    void apply_icon_to_selected_project(const std::filesystem::path& source_file);
    void bundle_selected_project_runtime();
    void compile_selected_project_game_module();
    void ship_selected_project(const std::filesystem::path& parent_directory);
    void poll_shipping_result();
    void reset_selected_project_icon();
    void launch_icon_tool_for_selected_project();
    void launch_studio(const char* product, const char* executable);

    void build_ui();
    void build_header_bar();
    void execute_action(Action action);
    void project_context_menu();
    void select_project(std::size_t index);
    void update_rows();
    void build_project_table();
    void build_project_properties(const CachedProjectItem& item);
    void build_project_list_panel();
    void build_inspector_panel();
    void build_create_project_modal();
    void build_add_existing_modal();
    void build_remove_confirm_modal();
    void build_folder_picker_modal();
    void build_icon_file_picker_modal();

    void open_folder_picker(
        FolderPickerTarget target,
        const std::filesystem::path& initial_dir);
    void navigate_folder_picker(const std::filesystem::path& directory);
    void open_icon_file_picker(const std::filesystem::path& initial_dir);
    void navigate_icon_file_picker(const std::filesystem::path& directory);

    void launch_project_in_editor(std::size_t item_index);
    void launch_project_in_runtime(std::size_t item_index);

    LauncherCliOptions options_{};
    std::filesystem::path registry_file_path_{};
    ProjectRegistry registry_{};
    std::vector<CachedProjectItem> items_{};
    std::optional<std::size_t> selected_index_{};

    std::unique_ptr<SDL_Window, LauncherWindowDeleter> window_{};
    GuiWindow surface_{};
    std::vector<RenderPreview> retired_icon_previews_{};
    bool icon_previews_dirty_ = false;
    std::uint32_t rendered_frames_ = 0U;
    bool resize_requested_ = false;
    catalog::Panel catalog_;
    plugins::Panel plugins_;
    Page page_ = Page::projects;
    Inspector inspector_ = Inspector::project;
    Action action_ = Action::none;
    desktop::Output output_;
    std::optional<desktop::ProcessOutput> processes_;
    std::vector<std::size_t> rows_;
    int sort_column_ = 5;
    bool sort_descending_ = true;
    bool rows_dirty_ = true;
    bool reveal_selection_ = false;
    bool focus_search_ = false;
    bool build_message_ = false;
    std::string pending_scene_;
    bool running_ = false;
    bool sdl_initialized_ = false;
    bool gui_initialized_ = false;

    EditorUiKit ui_kit_{};

    // Cached UI state (fixed-size buffers; zero steady-state allocations).
    bool grid_view_ = false;
    FilterTab filter_tab_ = FilterTab::all;
    std::array<char, 128U> search_buffer_{};
    std::string search_lower_{};
    std::string status_message_{};
    EditorTone status_tone_ = EditorTone::neutral;

    // Selected project inspector buffers.
    std::array<char, 129U> edit_name_buffer_{};
    std::array<char, 1025U> edit_description_buffer_{};
    std::string edit_startup_scene_{};
    int launch_resolution_preset_ = 0;
    int launch_validation_mode_ = 0;

    // Create project modal state.
    bool open_create_modal_requested_ = false;
    std::array<char, 129U> create_name_buffer_{};
    std::array<char, 129U> create_folder_buffer_{};
    std::array<char, 512U> create_location_buffer_{};
    std::array<char, 1025U> create_description_buffer_{};
    ProjectTemplateKind create_template_ = ProjectTemplateKind::standard;
    bool create_folder_manually_edited_ = false;
    bool create_open_in_editor_ = true;
    bool create_bundle_runtime_ = true;
    std::string create_modal_error_{};

    // Add existing project modal state.
    bool open_add_existing_requested_ = false;
    std::array<char, 512U> existing_dir_buffer_{};
    std::array<char, 129U> existing_name_buffer_{};
    bool existing_init_manifest_ = false;
    ProjectInspection existing_preview_{};
    std::string existing_modal_error_{};

    // Remove confirmation modal state.
    bool open_remove_confirm_requested_ = false;
    std::optional<std::size_t> pending_remove_index_{};

    // Built-in folder browser modal state.
    bool open_folder_picker_requested_ = false;
    FolderPickerTarget folder_picker_target_ = FolderPickerTarget::none;
    std::filesystem::path folder_picker_current_{};
    std::string folder_picker_current_utf8_{};
    std::vector<std::filesystem::path> folder_picker_drives_{};
    std::vector<std::filesystem::path> folder_picker_subdirs_{};
    std::array<char, 129U> folder_picker_new_dir_buffer_{};
    std::string folder_picker_error_{};

    // Built-in icon file picker modal state.
    bool open_icon_file_picker_requested_ = false;
    std::filesystem::path icon_picker_current_{};
    std::string icon_picker_current_utf8_{};
    std::vector<std::filesystem::path> icon_picker_drives_{};
    std::vector<std::filesystem::path> icon_picker_subdirs_{};
    std::vector<std::filesystem::path> icon_picker_files_{};
    std::string icon_picker_error_{};

    struct ShippingRequest {
        std::filesystem::path project{};
        std::filesystem::path destination{};
        std::filesystem::path release_bin{};
    };
    struct ShippingCompletion {
        ShipProjectResult result{};
        std::string error{};
        bool success = false;
    };
    bool shipping_in_progress_ = false; // Main/UI thread only.
    std::filesystem::path ship_project_directory_{};
    // One persistent, bounded worker; it owns its request while packaging and
    // never accesses the GUI, registry, GPU, or cached project items.
    std::mutex shipping_mutex_{};
    std::condition_variable_any shipping_wake_{};
    std::optional<ShippingRequest> shipping_request_{};
    std::optional<ShippingCompletion> shipping_completion_{};
    std::jthread shipping_worker_{};
};

} // namespace nane
