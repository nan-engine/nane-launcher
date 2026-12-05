#include "project_view.hpp"
#include <cstdio>

namespace nane::launcher_view {
Action toolbar(EditorUiKit &kit, std::size_t count, std::array<char, 128> &search_buffer_,
               bool &catalog_open_, bool &updates_open, bool &search_changed) {
    Action action = Action::none;
    kit.brand_lockup();
    ImGui::SameLine(0.0F, 10.0F);
    kit.badge("nane Launcher", EditorTone::primary);
    ImGui::SameLine();
    if (ImGui::Button("Engines and studios...")) {
        catalog_open_ = true;
    }

    ImGui::SameLine();
    if (ImGui::Button("Updates...")) updates_open = true;

    char count_label[48U]{};
    std::snprintf(count_label, sizeof(count_label), "%zu PROJECT%s", count, count == 1 ? "" : "S");
    ImGui::SameLine(0.0F, 8.0F);
    kit.badge(count_label, EditorTone::neutral);

    ImGui::SameLine(0.0F, 18.0F);
    ImGui::SetNextItemWidth(205.0F);
    if (ImGui::InputTextWithHint("##SearchProjects", "Search projects...", search_buffer_.data(),
                                 search_buffer_.size())) {
        search_changed = true;
    }

    if (ImGui::GetWindowWidth() >= 1320.0F)
        ImGui::SameLine(0.0F, 14.0F);
    if (kit.action_button("NewProjectBtn", EditorIcon::add, "New Project", EditorButtonStyle::primary)) {
        action = Action::create;
    }

    ImGui::SameLine(0.0F, 8.0F);
    if (kit.action_button("AddExistingBtn", EditorIcon::folder, "Add Existing...")) {
        action = Action::add;
    }

    ImGui::SameLine(0.0F, 8.0F);
    if (kit.action_button("ScanFolderBtn", EditorIcon::search, "Scan Folder...")) {
        action = Action::scan;
    }

    ImGui::SameLine(0.0F, 8.0F);
    if (kit.icon_button("RefreshProjectsBtn", EditorIcon::refresh,
                        "Reload project registry and inspect disk state", EditorButtonStyle::secondary)) {
        action = Action::refresh;
    }
    return action;
}

bool list_header(EditorUiKit &kit, FilterTab &filter_tab_, bool empty) {
    kit.panel_header(EditorIcon::folder, "Registered Projects",
                     "Double-click any ready project to open it in nane Editor");

    if (kit.action_button("TabAll", EditorIcon::folder, "All", EditorButtonStyle::quiet, true,
                          filter_tab_ == FilterTab::all)) {
        filter_tab_ = FilterTab::all;
    }
    ImGui::SameLine(0.0F, 6.0F);
    if (kit.action_button("TabPinned", EditorIcon::eye, "Pinned", EditorButtonStyle::quiet, true,
                          filter_tab_ == FilterTab::pinned)) {
        filter_tab_ = FilterTab::pinned;
    }
    ImGui::SameLine(0.0F, 6.0F);
    if (kit.action_button("TabReady", EditorIcon::play, "Ready", EditorButtonStyle::quiet, true,
                          filter_tab_ == FilterTab::ready)) {
        filter_tab_ = FilterTab::ready;
    }
    ImGui::SameLine(0.0F, 6.0F);
    if (kit.action_button("TabMissing", EditorIcon::revert, "Missing", EditorButtonStyle::quiet, true,
                          filter_tab_ == FilterTab::missing)) {
        filter_tab_ = FilterTab::missing;
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (empty) {
        kit.empty_state(EditorIcon::cube, "No projects registered yet",
                        "Create a project or scan a folder for existing projects.");
        return false;
    }
    return true;
}

Action card(EditorUiKit &kit, const Card &c, bool is_selected, bool busy) {
    Action action = Action::none;
    const ImVec4 card_bg =
        is_selected ? ImVec4(0.019F, 0.032F, 0.052F, 1.0F) : ImGui::GetStyleColorVec4(ImGuiCol_FrameBg);
    const ImVec4 border_col =
        is_selected ? EditorUiKit::color(EditorTone::primary) : EditorUiKit::border_color();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, card_bg);
    ImGui::PushStyleColor(ImGuiCol_Border, border_col);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.0F);

    if (ImGui::BeginChild("##ProjectCard", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
        const ImVec2 card_min = ImGui::GetWindowPos();
        const ImVec2 card_size = ImGui::GetWindowSize();
        const ImVec2 card_max(card_min.x + card_size.x, card_min.y + card_size.y);

        if (c.icon != ImTextureID{}) {
            ImGui::Image(c.icon, ImVec2(36.0F, 36.0F), ImVec2(0.0F, 0.0F), ImVec2(1.0F, 1.0F));
        } else {
            ImGui::Dummy(ImVec2(36.0F, 36.0F));
        }
        ImGui::SameLine(0.0F, 10.0F);
        ImGui::Indent(46.0F);

        ImGui::TextUnformatted(c.name);
        ImGui::SameLine(0.0F, 8.0F);
        kit.badge(c.state, c.ready ? EditorTone::success : EditorTone::danger);

        ImGui::SameLine(0.0F, 6.0F);
        kit.badge(c.project_template, EditorTone::info);

        if (c.ready) {
            ImGui::SameLine(0.0F, 6.0F);
            kit.badge(c.bundled ? "BUNDLED ENGINE" : "NEEDS ENGINE",
                      c.bundled ? EditorTone::success : EditorTone::warning);
            if (c.cpp) {
                ImGui::SameLine(0.0F, 6.0F);
                kit.badge(c.built_module ? "C++ MODULE" : "UNBUILT MODULE",
                          c.built_module ? EditorTone::info : EditorTone::warning);
            }
        }

        if (c.pinned) {
            ImGui::SameLine(0.0F, 6.0F);
            kit.badge("PINNED", EditorTone::warning);
        }

        if (c.ready) {
            char scenes_badge[48U]{};
            std::snprintf(scenes_badge, sizeof(scenes_badge), "%zu SCENE%s", c.scenes,
                          c.scenes == 1U ? "" : "S");
            ImGui::SameLine(0.0F, 6.0F);
            kit.badge(scenes_badge, EditorTone::neutral);
        }

        const float actions_width = 250.0F;
        const float right_x = (std::max)(220.0F, ImGui::GetWindowWidth() - actions_width);
        if (ImGui::GetItemRectMax().x - card_min.x + 8 < right_x) ImGui::SameLine(right_x);
        if (kit.action_button("OpenEditor", EditorIcon::renderer, "Editor", EditorButtonStyle::primary,
                              c.ready)) {
            action = Action::editor;
        }
        ImGui::SameLine(0.0F, 6.0F);
        if (kit.action_button("RunGame", EditorIcon::play, "Play", EditorButtonStyle::secondary, c.ready)) {
            action = Action::play;
        }
        ImGui::SameLine(0.0F, 6.0F);
        if (kit.icon_button("PinBtn", EditorIcon::eye, c.pinned ? "Unpin project" : "Pin project to top",
                            EditorButtonStyle::quiet, true, c.pinned)) {
            action = Action::pin;
        }
        ImGui::SameLine(0.0F, 4.0F);
        if (kit.icon_button("ExplorerBtn", EditorIcon::folder, "Open project folder",
                            EditorButtonStyle::quiet, c.has_directory)) {
            action = Action::folder;
        }

        if (*c.description) {
            ImGui::TextDisabled("%s", c.description);
        } else if (!c.ready && *c.diagnostic) {
            kit.status_text(c.diagnostic, EditorTone::warning);
        } else {
            ImGui::TextDisabled("Startup scene: assets/%s", c.startup);
        }

        ImGui::TextDisabled("%s", c.directory);
        ImGui::Unindent(46.0F);

        const bool hovered_card =
            ImGui::IsMouseHoveringRect(card_min, card_max) && !ImGui::IsAnyItemHovered();
        if (!busy && hovered_card && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            action = Action::select;
        }
        if (!busy && hovered_card && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && c.ready) {
            action = Action::editor;
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    ImGui::Spacing();
    return action;
}

bool details_header(EditorUiKit &kit, bool selected) {
    kit.panel_header(EditorIcon::renderer, "Project Details",
                     "Inspect manifest settings, scenes, and launch options");

    if (!selected) {
        kit.empty_state(EditorIcon::folder, "Select a project", "Select a project to view its settings.");
        return false;
    }
    return true;
}

void overview(EditorUiKit &kit, const Card &c, const char *last_opened) {
    kit.section_header(EditorIcon::brand, "Overview");
    if (kit.begin_property_grid("##OverviewGrid")) {
        kit.property_row("Status");
        kit.badge(c.state, c.ready ? EditorTone::success : EditorTone::danger);

        kit.property_row("Template");
        ImGui::TextUnformatted(c.project_template);

        kit.property_row("Location");
        ImGui::TextWrapped("%s", c.directory);

        if (*last_opened) {
            kit.property_row("Last Opened");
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
    kit.section_header(EditorIcon::play, "Launch Options");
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
    ImGui::Spacing();
    if (kit.action_button("InspectorOpenEditor", EditorIcon::renderer, "Open in Editor",
                          EditorButtonStyle::primary, ready, false, {-1, 34}))
        result = Action::editor;
    ImGui::Spacing();
    if (kit.action_button("InspectorLaunchRuntime", EditorIcon::play, "Launch Runtime",
                          EditorButtonStyle::secondary, ready, false, {-1, 32}))
        result = Action::play;
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (kit.action_button("InspectorOpenFolder", EditorIcon::folder, "Open Project Folder",
                          EditorButtonStyle::secondary, has_directory, false, {-1, 0}))
        result = Action::folder;
    ImGui::Spacing();
    if (kit.action_button("InspectorRemoveBtn", EditorIcon::revert, "Remove from Registry",
                          EditorButtonStyle::danger, true, false, {-1, 0}))
        result = Action::remove;
    return result;
}

void footer(EditorUiKit &kit, const std::string &status, EditorTone tone, const std::string &registry) {
    if (status.empty())
        ImGui::TextDisabled("Registry: %s", registry.c_str());
    else
        kit.status_text(status.c_str(), tone);
}
} // namespace nane::launcher_view
