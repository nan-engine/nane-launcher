#include "project_view.hpp"
#include <cstdio>

namespace nane::launcher_view {
Action toolbar(EditorUiKit &kit, std::size_t count, std::array<char, 128> &search_buffer_,
               bool &catalog_open_, bool &updates_open, bool &search_changed) {
    Action action = Action::none;
#ifdef _WIN32
    (void)catalog_open_;
    (void)updates_open;
    ImGui::PushFont(nullptr, 23.0F);
    ImGui::TextUnformatted("Projects");
    ImGui::PopFont();
#else
    kit.brand_lockup("Launcher");
    ImGui::SameLine();
    if (ImGui::Button("Engines and studios...")) catalog_open_ = true;
    ImGui::SameLine();
    if (ImGui::Button("Updates...")) updates_open = true;
#endif
    char count_label[32]{};
    std::snprintf(count_label, sizeof(count_label), "%zu", count);
    ImGui::SameLine();
    kit.badge(count_label, EditorTone::neutral);
#ifdef _WIN32
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float gap = right - ImGui::GetItemRectMax().x - 284.0F -
        ImGui::CalcTextSize("Add existingNew project").x;
    if (gap > 8) ImGui::SameLine(0, gap);
#endif
    ImGui::SetNextItemWidth(176.0F);
    search_changed = ImGui::InputTextWithHint("##SearchProjects", "Search projects", search_buffer_.data(),
                                              search_buffer_.size());
    ImGui::SameLine();
    if (kit.action_button("AddExistingBtn", EditorIcon::folder, "Add existing")) action = Action::add;
    ImGui::SameLine();
    if (kit.action_button("NewProjectBtn", EditorIcon::add, "New project", EditorButtonStyle::primary))
        action = Action::create;
#ifndef _WIN32
    if (kit.action_button("ScanFolderBtn", EditorIcon::search, "Scan folder")) action = Action::scan;
    ImGui::SameLine();
    if (kit.icon_button("RefreshProjectsBtn", EditorIcon::refresh, "Reload projects")) action = Action::refresh;
#endif
    return action;
}

bool list_header(EditorUiKit &kit, FilterTab &filter_tab_, bool empty) {
    static constexpr const char* filters[] = {"All projects", "Pinned", "Ready", "Missing"};
    int filter = static_cast<int>(filter_tab_);
    ImGui::SetNextItemWidth(145.0F);
    if (ImGui::Combo("##Filter", &filter, filters, 4)) filter_tab_ = static_cast<FilterTab>(filter);

    if (empty) {
        kit.empty_state(EditorIcon::cube, "No projects registered yet",
                        "Create a project or scan a folder for existing projects.");
        return false;
    }
    return true;
}

namespace {
void cover(const Card& card, ImVec2 origin, ImVec2 size) {
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const ImVec2 end(origin.x + size.x, origin.y + size.y);
    if (card.cover != ImTextureID{}) {
        const float aspect = size.x / size.y;
        const float u = 0.5F * (std::min)(1.0F, aspect / card.aspect);
        const float v = 0.5F * (std::min)(1.0F, card.aspect / aspect);
        draw.AddImageRounded(card.cover, origin, end, {0.5F-u, 0.5F-v}, {0.5F+u, 0.5F+v}, IM_COL32_WHITE, 6);
        return;
    }
    // A deterministic folded landscape keeps unillustrated projects distinguishable.
    unsigned seed = 0;
    for (const char* ch = card.name; *ch; ++ch) seed = seed * 31U + static_cast<unsigned char>(*ch);
    constexpr EditorTone accents[] = {EditorTone::primary, EditorTone::info, EditorTone::purple, EditorTone::warning};
    ImVec4 tint = EditorUiKit::color(accents[seed % 4]);
    const auto shade = [&](float weight) {
        const ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_FrameBg);
        return ImGui::GetColorU32(ImVec4(bg.x + tint.x * weight, bg.y + tint.y * weight,
                                        bg.z + tint.z * weight, 1.0F));
    };
    const auto at = [&](float x, float y){return ImVec2(origin.x + size.x*x, origin.y + size.y*y);};

    draw.AddRectFilledMultiColor(origin, end, shade(0.05F), shade(0.16F), shade(0.46F), shade(0.32F));
    draw.AddCircleFilled(at(0.75F, 0.32F), size.y * 0.105F, shade(0.85F), 24);
    // Overlapping silhouettes, with no per-frame image generation or file access.
    // Adjacent quads share edges. Blending every edge produces vertical seams.
    const auto flags = draw.Flags;
    draw.Flags &= ~ImDrawListFlags_AntiAliasedFill;
    constexpr int segments = 22;
    for (int layer = 0; layer < 3; ++layer) {
        ImVec2 previous{};
        for (int i = 0; i <= segments; ++i) {
            seed = seed * 1664525U + 1013904223U;
            const float x = static_cast<float>(i) / segments;
            const float noise = static_cast<float>(seed >> 24) / 255.0F;
            const float slope = (layer == 1 ? 1.0F - x : x);
            const ImVec2 point = at(x, 0.22F + static_cast<float>(layer) * 0.18F +
                0.22F * slope + noise * 0.15F);
            if (i) draw.AddQuadFilled(previous, point, {point.x, end.y}, {previous.x, end.y},
                shade(layer == 0 ? 0.17F : layer == 1 ? 0.08F : 0.025F));
            previous = point;
        }
    }
    draw.Flags = flags;
    if (card.icon != ImTextureID{}) {
        const float half = (std::min)(size.y * 0.34F, 36.0F);
        ImVec2 mid = at(0.5F, 0.5F);
        draw.AddImage(card.icon, {mid.x-half,mid.y-half}, {mid.x+half,mid.y+half});
    }
}
} // namespace

Action card(EditorUiKit &kit, const Card &c, bool is_selected, bool busy, float tile_width) {
    const bool grid = tile_width > 0;
    const float width = grid ? tile_width : (std::max)(1.0F, ImGui::GetContentRegionAvail().x);
    const float text_height = ImGui::GetTextLineHeightWithSpacing();
    const float cover_height = grid ? (std::min)(128.0F, width * 0.55F) : text_height * 2 + 6;
    const ImVec2 size(width, cover_height + 20 + (grid ? text_height * 2 + 6 : 0));
    const bool clicked = ImGui::InvisibleButton("##card", size, ImGuiButtonFlags_EnableNav);
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    Action action = clicked ? Action::select : Action::none;
    if (hovered && ImGui::IsMouseDoubleClicked(0) && c.ready) action = Action::editor;
    if (ImGui::IsItemVisible()) {
        ImDrawList& draw = *ImGui::GetWindowDrawList();
        const ImGuiCol bg = is_selected ? ImGuiCol_FrameBgActive : hovered ? ImGuiCol_ButtonHovered : ImGuiCol_Button;
        draw.AddRectFilled(a, b, ImGui::GetColorU32(bg), 8);
        draw.AddRect(a, b, ImGui::GetColorU32(is_selected || ImGui::IsItemFocused() ?
            EditorUiKit::color(EditorTone::primary) : EditorUiKit::border_color()), 8);
        draw.PushClipRect(a, b, true);
        const float picture_width = grid ? width-20 : (std::min)(106.0F, width*0.24F);
        cover(c, {a.x+10,a.y+10}, {picture_width,cover_height});
        const ImVec2 text(a.x + (grid ? 10 : picture_width + 22), a.y + (grid ? cover_height+16 : 13));
        draw.AddText(text, ImGui::GetColorU32(ImGuiCol_Text), c.name);
        char info[128]{};
        std::snprintf(info, sizeof(info), "%s%s  /  %s", c.pinned ? "Pinned  /  " : "",
            c.cpp ? "C++" : c.project_template, c.state);
        draw.AddText({text.x, text.y+text_height}, ImGui::GetColorU32(c.ready ?
            kit.muted_text_color() : kit.color(EditorTone::warning)), info);
        draw.PopClipRect();
    }
    if (hovered && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("%s\n%s\n%s", c.name, c.directory, c.ready ? c.description : c.diagnostic);
    if (!busy && ImGui::BeginPopupContextItem("##project-actions")) {
        if (ImGui::MenuItem("Open in Editor", nullptr, false, c.ready)) action = Action::editor;
        if (ImGui::MenuItem("Run game", nullptr, false, c.ready)) action = Action::play;
        if (ImGui::MenuItem(c.pinned ? "Unpin" : "Pin")) action = Action::pin;
        if (ImGui::MenuItem("Open folder", nullptr, false, c.has_directory)) action = Action::folder;
        ImGui::EndPopup();
    }
    return busy ? Action::none : action;
}

bool details_header(EditorUiKit &kit, bool selected) {
    if (!selected) {
        kit.empty_state(EditorIcon::folder, "Select a project", "Select a project to view its settings.");
        return false;
    }
    return true;
}

void overview(EditorUiKit &kit, const Card &c, const char *last_opened) {
    const float width = (std::max)(1.0F, ImGui::GetContentRegionAvail().x);
    const ImVec2 size(width, (std::min)(width * 0.42F, ImGui::GetWindowHeight() * 0.29F));
    cover(c, ImGui::GetCursorScreenPos(), size);
    ImGui::Dummy(size);
    ImGui::PushFont(nullptr, 22.0F);
    ImGui::TextWrapped("%s", c.name);
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, kit.muted_text_color());
    ImGui::TextWrapped("%s", c.directory);
    ImGui::PopStyleColor();
    if (*c.description) ImGui::TextWrapped("%s", c.description);
    if (kit.begin_property_grid("##OverviewGrid")) {
        kit.property_row("Engine");
#ifdef _WIN32
        ImGui::TextColored(kit.color(EditorTone::success), "%s", c.bundled ? "Local" : "Shared");
#else
        ImGui::TextColored(kit.color(c.bundled ? EditorTone::success : EditorTone::warning), "%s",
                           c.bundled ? "Bundled" : "Not bundled");
#endif
        kit.property_row("Startup");
        ImGui::TextWrapped("%s", c.startup);
        kit.property_row("Project");
        ImGui::Text("%s  /  %zu %s", c.cpp ? (c.built_module ? "C++" : "C++ (unbuilt)") : c.project_template,
                    c.scenes, c.scenes == 1 ? "scene" : "scenes");
        if (*last_opened) {
            kit.property_row("Last opened");
            ImGui::TextUnformatted(last_opened);
        }
        kit.end_property_grid();
    }
}

bool manifest_settings(EditorUiKit &kit, std::array<char, 129> &edit_name_buffer_,
                       std::array<char, 1025> &edit_description_buffer_, std::string &edit_startup_scene_,
                       const std::vector<std::string> &scenes) {
    ImGui::Spacing();
    kit.section_header(EditorIcon::save, "Manifest Settings");
    if (kit.begin_property_grid("##ManifestEditGrid")) {
        kit.property_row("Name");
        ImGui::SetNextItemWidth(-1.0F);
        ImGui::InputText("##EditProjName", edit_name_buffer_.data(), edit_name_buffer_.size());

        kit.property_row("Description");
        ImGui::SetNextItemWidth(-1.0F);
        ImGui::InputTextMultiline("##EditProjDesc", edit_description_buffer_.data(),
                                  edit_description_buffer_.size(), ImVec2(0.0F, 56.0F));

        kit.property_row("Startup Scene");
        ImGui::SetNextItemWidth(-1.0F);
        if (ImGui::BeginCombo("##StartupSceneCombo", edit_startup_scene_.c_str())) {
            for (const std::string &scene_rel : scenes) {
                const bool chosen = scene_rel == edit_startup_scene_;
                if (ImGui::Selectable(scene_rel.c_str(), chosen)) {
                    edit_startup_scene_ = scene_rel;
                }
                if (chosen) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        kit.end_property_grid();
    }

    return kit.action_button("SaveManifestBtn", EditorIcon::save, "Save Project Settings",
                             EditorButtonStyle::secondary);
}

const std::string *scene_list(EditorUiKit &kit, const std::vector<std::string> &scenes,
                              const std::string &startup) {
    ImGui::Spacing();
    kit.section_header(EditorIcon::ground, "Project Scenes");
    if (scenes.empty())
        ImGui::TextDisabled("No JSON scenes in assets/scenes/");
    const std::string *choice = nullptr;
    for (const auto &scene : scenes) {
        ImGui::PushID(scene.c_str());
        ImGui::BulletText("%s", scene.c_str());
        ImGui::SameLine();
        if (scene == startup)
            kit.badge("STARTUP", EditorTone::primary);
        else if (ImGui::SmallButton("Set Startup"))
            choice = &scene;
        ImGui::PopID();
    }
    return choice;
}

void launch_options(EditorUiKit &kit, int &launch_resolution_preset_, int &launch_validation_mode_) {

    if (kit.begin_property_grid("##LaunchOptsGrid")) {
        kit.property_row("Resolution");
        ImGui::SetNextItemWidth(-1.0F);
        static constexpr const char *resolution_items[] = {
            "Default (1280x720)",
            "HD+ (1600x900)",
            "Full HD (1920x1080)",
            "QHD (2560x1440)",
        };
        ImGui::Combo("##LaunchRes", &launch_resolution_preset_, resolution_items, 4);

        kit.property_row("Validation");
        ImGui::SetNextItemWidth(-1.0F);
        static constexpr const char *validation_items[] = {
            "Build Default",
            "Force Validation On",
            "Force Validation Off",
        };
        ImGui::Combo("##LaunchVal", &launch_validation_mode_, validation_items, 3);
        kit.end_property_grid();
    }
}

void append_launch_options(std::vector<std::string> &args, int resolution, int validation) {
    constexpr std::array widths{"1280", "1600", "1920", "2560"};
    constexpr std::array heights{"720", "900", "1080", "1440"};
    if (resolution >= 1 && resolution <= 3)
        args.insert(args.end(), {"--width", widths[resolution], "--height", heights[resolution]});
    if (validation == 1)
        args.emplace_back("--validation");
    if (validation == 2)
        args.emplace_back("--no-validation");
}

Action studios(EditorUiKit &kit) {
    kit.section_header(EditorIcon::cube, "Studios");
    if (ImGui::Button("Open Character Studio"))
        return Action::character;
    if (ImGui::Button("Open Vegetation Studio"))
        return Action::vegetation;
    return Action::none;
}

Action launch_buttons(EditorUiKit &kit, bool ready, bool has_directory) {
    Action result = Action::none;
    const bool wide = ImGui::GetContentRegionAvail().x > 285;
    const float primary_width = wide ? ImGui::GetContentRegionAvail().x - 124 : -1.0F;
    if (kit.action_button("InspectorOpenEditor", EditorIcon::renderer, "Open in Editor",
                          EditorButtonStyle::primary, ready, false, {primary_width, 36}))
        result = Action::editor;
    if (wide) ImGui::SameLine();
    if (kit.action_button("InspectorLaunchRuntime", EditorIcon::play, "Run game",
                          EditorButtonStyle::secondary, ready, false, {-1, 36}))
        result = Action::play;
    if (kit.action_button("InspectorOpenFolder", EditorIcon::folder, "Open folder",
                          EditorButtonStyle::quiet, has_directory)) result = Action::folder;
    ImGui::SameLine();
    if (kit.action_button("InspectorRemoveBtn", EditorIcon::revert, "Unregister",
                          EditorButtonStyle::quiet)) result = Action::remove;
    return result;
}

void footer(EditorUiKit &kit, const std::string &status, EditorTone tone, const std::string &registry) {
    if (status.empty())
        ImGui::TextDisabled("Registry: %s", registry.c_str());
    else
        kit.status_text(status.c_str(), tone);
}
} // namespace nane::launcher_view
