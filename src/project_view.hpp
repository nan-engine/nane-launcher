#pragma once
#include <nane/ui_kit.hpp>
#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <vector>
#include <type_traits>

namespace nane::launcher_view {
enum class FilterTab { all, pinned, ready, missing };
enum class Action {
    none,
    create,
    add,
    scan,
    refresh,
    select,
    editor,
    play,
    pin,
    folder,
    character,
    vegetation,
    remove,
    save_manifest,
    settings, plugins, team, ship, bundle, compile, initialize, change_icon, reset_icon, icon_utility,
    set_startup
};

struct Card {
    const char *name, *state, *project_template, *description, *diagnostic, *startup, *directory;
    std::size_t scenes;
    bool ready, pinned, bundled, cpp, built_module, has_directory;
    ImTextureID icon{};
    ImTextureID cover{};
    float aspect = 1.0F;
};
Action toolbar(EditorUiKit &, std::size_t count, std::array<char, 128> &search, bool &catalog,
               bool &updates_open, bool &search_changed);
bool list_header(EditorUiKit &, FilterTab &, bool empty);
Action card(EditorUiKit &, const Card &, bool selected, bool busy = false, float tile_width = 0);
bool details_header(EditorUiKit &, bool selected);
void overview(EditorUiKit &, const Card &, const char *last_opened = "");
bool manifest_settings(EditorUiKit &, std::array<char, 129> &name, std::array<char, 1025> &description,
                       std::string &startup, const std::vector<std::string> &scenes);
const std::string *scene_list(EditorUiKit &, const std::vector<std::string> &, const std::string &startup);
void launch_options(EditorUiKit &, int &resolution, int &validation);
void append_launch_options(std::vector<std::string> &, int resolution, int validation);
Action studios(EditorUiKit &);
Action launch_buttons(EditorUiKit &, bool ready, bool has_directory);
void footer(EditorUiKit &, const std::string &status, EditorTone, const std::string &registry);

template <class Header, class Projects, class Inspector, class Footer, class Sidebar = std::nullptr_t>
void window(bool busy, Header header, Projects projects, Inspector inspector, Footer footer, Sidebar sidebar = nullptr) {
    const ImGuiViewport *const viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    constexpr ImGuiWindowFlags host_flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0F, 14.0F));
    const bool host_open = ImGui::Begin("##LauncherRoot", nullptr, host_flags);
    ImGui::PopStyleVar(2);

    if (host_open) {
        ImGui::BeginDisabled(busy);
        if constexpr (!std::is_same_v<Sidebar, std::nullptr_t>) {
            const float nav_width = viewport->WorkSize.x > 1150 ? 210.0F : 184.0F;
            if (ImGui::BeginChild("##Navigation", {nav_width, 0}, ImGuiChildFlags_Borders)) sidebar();
            ImGui::EndChild();
            ImGui::SameLine(0, 18);
            ImGui::BeginGroup();
        }
        header();
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        const float available_width = ImGui::GetContentRegionAvail().x;
        const float available_height = ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() - 12.0F;
        const float inspector_width = (std::clamp)(available_width * 0.52F, 334.0F, 760.0F);
        const float list_width = (std::max)(280.0F, available_width - inspector_width - 12.0F);

        if (ImGui::BeginChild("##ProjectListPane", ImVec2(list_width, (std::max)(120.0F, available_height)),
                              ImGuiChildFlags_Borders)) {
            projects();
        }
        ImGui::EndChild();

        ImGui::SameLine(0.0F, 12.0F);

        if (ImGui::BeginChild("##ProjectInspectorPane",
                              ImVec2(inspector_width, (std::max)(120.0F, available_height)),
                              ImGuiChildFlags_Borders)) {
            inspector();
        }
        ImGui::EndChild();

        ImGui::EndDisabled();
        ImGui::Spacing();
        footer();
        if constexpr (!std::is_same_v<Sidebar, std::nullptr_t>) ImGui::EndGroup();
    }
    ImGui::End();
}
} // namespace nane::launcher_view
