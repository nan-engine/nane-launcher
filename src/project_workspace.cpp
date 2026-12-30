#include "launcher_application.hpp"

#include <algorithm>
#include <string_view>

namespace nane {
using namespace desktop;

const char* LauncherApplication::CachedProjectItem::type() const {
    if (inspection.state != ProjectDiskState::ready) return "-";
    if (inspection.has_cpp_code || !inspection.manifest.game_module.empty()) return "C++";
    return entry.template_id.empty() || entry.template_id == "standard" ? "Standard" : entry.template_id.c_str();
}

const char* LauncherApplication::CachedProjectItem::state() const {
    if (inspection.state != ProjectDiskState::ready) return project_disk_state_label(inspection.state);
    return inspection.has_cpp_code && !inspection.game_module_built ? "Build required" : "Ready";
}

void LauncherApplication::select_project(std::size_t index) {
    if (index >= items_.size() || index == selected_index_) return;
    selected_index_ = index;
    sync_inspector_from_selection();
    if (inspector_ == Inspector::settings) inspector_ = Inspector::project;
}

void LauncherApplication::update_rows() {
    rows_.clear();
    rows_.reserve(items_.size());
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const auto& item = items_[i];
        const bool ready = item.inspection.state == ProjectDiskState::ready;
        if ((filter_tab_ == FilterTab::pinned && !item.entry.pinned) ||
            (filter_tab_ == FilterTab::ready && !ready) || (filter_tab_ == FilterTab::missing && ready))
            continue;
        if (search_lower_.empty() || item.search_haystack_lower.find(search_lower_) != std::string::npos)
            rows_.push_back(i);
    }
    const auto key = [&](const CachedProjectItem& item) -> std::string_view {
        switch (sort_column_) {
        case 2: return item.type();
        case 3: return item.inspection.engine_dll_exists ? "Local" : "Shared";
        case 4: return item.scene_name;
        case 5: return item.entry.last_opened_utc;
        case 6: return item.state();
        default: return item.name_lower;
        }
    };
    std::sort(rows_.begin(), rows_.end(), [&](std::size_t a, std::size_t b) {
        const auto& lhs = items_[a];
        const auto& rhs = items_[b];
        if (lhs.entry.pinned != rhs.entry.pinned) return lhs.entry.pinned;
        const int order = key(lhs).compare(key(rhs));
        if (!order) return lhs.name_lower < rhs.name_lower;
        return sort_descending_ ? order > 0 : order < 0;
    });
    if (rows_.empty()) {
        selected_index_.reset();
        sync_inspector_from_selection();
    } else if (!selected_index_ || std::find(rows_.begin(), rows_.end(), *selected_index_) == rows_.end()) {
        select_project(rows_.front());
    }
    rows_dirty_ = false;
}

void LauncherApplication::build_project_list_panel() {
    {
        Pane filter("##filter", {0, px(36)}, bar, 9, 7);
        int choice = static_cast<int>(filter_tab_);
        ImGui::SetNextItemWidth(px(131));
        if (ImGui::Combo("##collection", &choice, "All projects\0Pinned\0Ready\0Missing / invalid\0")) {
            filter_tab_ = static_cast<FilterTab>(choice);
            rows_dirty_ = true;
        }
        next();
        const float space = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(std::min(px(310), std::max(px(120), space - px(208))));
        if (focus_search_) {
            ImGui::SetKeyboardFocusHere();
            focus_search_ = false;
        }
        const bool open_match = ImGui::InputTextWithHint("##search", "Filter by name or path", search_buffer_.data(),
            search_buffer_.size(), ImGuiInputTextFlags_EscapeClearsAll | ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsItemEdited()) {
            search_lower_ = search_buffer_.data();
            for (auto& ch : search_lower_) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
            rows_dirty_ = true;
        }
        if (rows_dirty_) {
            update_rows();
            reveal_selection_ = true;
        }
        if (open_match && selected_index_) action_ = Action::editor;
        if (space > px(360)) {
            next(2);
            if (button("##pinned", Icon::pin, px(25), filter_tab_ == FilterTab::pinned ? Face::active : Face::flat)) {
                filter_tab_ = filter_tab_ == FilterTab::pinned ? FilterTab::all : FilterTab::pinned;
                update_rows();
                reveal_selection_ = true;
            }
            hint("Show pinned projects");
        }
        right(px(174));
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%zu %s", rows_.size(), rows_.size() == 1 ? "project" : "projects");
        right(px(76));
        if (button("##list", Icon::list, px(30), !grid_view_ ? Face::active : Face::flat)) grid_view_ = false;
        hint("List view");
        next(2);
        if (button("##grid", Icon::grid, px(30), grid_view_ ? Face::active : Face::flat)) grid_view_ = true;
        hint("Thumbnail view");
    }

    if (rows_.empty()) {
        Pane empty("##empty", {0,0}, canvas, 20, 20);
        if (items_.empty()) {
            ImGui::TextUnformatted("No projects yet");
            ImGui::TextDisabled("Create a project or drop a project folder here.");
            if (button("New project", Icon::file, 0, Face::primary)) action_ = Action::create;
            next();
            if (button("Add existing...", Icon::folder)) action_ = Action::add;
        } else {
            ImGui::TextUnformatted("No matching projects");
            if (button("Clear filters")) {
                search_buffer_.fill(0);
                search_lower_.clear();
                filter_tab_ = FilterTab::all;
                update_rows();
            }
        }
        return;
    }

    if (!grid_view_) {
        build_project_table();
        return;
    }
    Pane tiles("##tiles", {0,0}, canvas, 8, 8, true);
    const float width = ImGui::GetContentRegionAvail().x;
    const bool two = width >= px(545);
    for (std::size_t n = 0; n < rows_.size(); ++n) {
        const auto i = rows_[n];
        ImGui::PushID(static_cast<int>(i));
        if (two && n % 2) next(6);
        const auto clicked = launcher_view::card(ui_kit_, card_data(items_[i]), selected_index_ == i,
            shipping_in_progress_, two ? (width - px(6)) * .5f : width);
        if (clicked != Action::none) {
            select_project(i);
            action_ = clicked;
        }
        ImGui::PopID();
    }
}

void LauncherApplication::build_project_table() {
    const float width = ImGui::GetContentRegionAvail().x;
    const bool small = width < px(840), narrow = width < px(730);
    const auto flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
        ImGuiTableFlags_Sortable | ImGuiTableFlags_Hideable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoBordersInBodyUntilResize |
        ImGuiTableFlags_PadOuterX | ImGuiTableFlags_SizingStretchProp;
    const auto stretch = ImGuiTableColumnFlags_WidthStretch;
    const auto fixed = ImGuiTableColumnFlags_WidthFixed;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {px(8), px(5)});
    if (!ImGui::BeginTable("##projects", 7, flags)) {
        ImGui::PopStyleVar();
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("##Pin", fixed | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_NoResize | ImGuiTableColumnFlags_NoHide, px(16));
    ImGui::TableSetupColumn("Project", stretch | ImGuiTableColumnFlags_NoHide, 1.5f);
    ImGui::TableSetupColumn("Type", small ? ImGuiTableColumnFlags_Disabled : fixed, px(79));
    ImGui::TableSetupColumn("Engine", narrow ? ImGuiTableColumnFlags_Disabled : fixed, px(72));
    ImGui::TableSetupColumn("Startup scene", narrow ? ImGuiTableColumnFlags_Disabled : stretch, 1.f);
    ImGui::TableSetupColumn("Last opened (UTC)", fixed | ImGuiTableColumnFlags_DefaultSort |
        ImGuiTableColumnFlags_PreferSortDescending, px(145));
    ImGui::TableSetupColumn("Status", fixed, px(126));
    ImGui::TableHeadersRow();
    if (auto* sort = ImGui::TableGetSortSpecs(); sort && sort->SpecsDirty && sort->SpecsCount) {
        sort_column_ = sort->Specs[0].ColumnIndex;
        sort_descending_ = sort->Specs[0].SortDirection == ImGuiSortDirection_Descending;
        sort->SpecsDirty = false;
        update_rows();
        reveal_selection_ = true;
    }
    const bool keyboard = !shipping_in_progress_ && !ImGui::GetIO().WantTextInput &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) && !ImGui::IsAnyItemActive() &&
        (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) || !ImGui::GetIO().NavVisible);
    if (keyboard && selected_index_) {
        const bool down = ImGui::IsKeyPressed(ImGuiKey_DownArrow);
        if (down || ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
            const auto it = std::find(rows_.begin(), rows_.end(), *selected_index_);
            if (it != rows_.end() && (down ? it + 1 != rows_.end() : it != rows_.begin())) {
                select_project(*(down ? it + 1 : it - 1));
                reveal_selection_ = true;
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
            action_ = Action::editor;
    }
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(rows_.size()));
    if (reveal_selection_ && selected_index_) {
        auto it = std::find(rows_.begin(), rows_.end(), *selected_index_);
        if (it != rows_.end()) clipper.IncludeItemByIndex(static_cast<int>(it - rows_.begin()));
    }
    while (clipper.Step()) {
        for (int n = clipper.DisplayStart; n < clipper.DisplayEnd; ++n) {
            const auto i = rows_[n];
            const auto& item = items_[i];
            const auto& disk = item.inspection;
            const bool ready = disk.state == ProjectDiskState::ready;
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow(0, px(30));
            ImGui::TableSetColumnIndex(0);
            const auto p = ImGui::GetCursorScreenPos();
            const bool click = ImGui::Selectable("##row", selected_index_ == i,
                ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick |
                ImGuiSelectableFlags_NoAutoClosePopups, {0,px(18)});
            if (click || ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                select_project(i);
                if (click && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && ready) action_ = Action::editor;
            }
            if (ImGui::BeginPopupContextItem("##project")) {
                project_context_menu();
                ImGui::EndPopup();
            }
            if (reveal_selection_ && selected_index_ == i) {
                ImGui::SetScrollHereY(.5f);
                reveal_selection_ = false;
            }
            if (selected_index_ == i || ImGui::IsItemHovered())
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,
                    ImGui::GetColorU32(selected_index_ == i ? ImGuiCol_Header : ImGuiCol_HeaderHovered));
            if (item.entry.pinned) icon(Icon::pin, {p.x + px(8), p.y + px(8)});
            if (ImGui::TableSetColumnIndex(1)) {
                const auto q = ImGui::GetCursorScreenPos();
                icon(Icon::box, {q.x + px(7), q.y + px(8)});
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + px(22));
                row_text(item.entry.name.c_str());
            }
            if (ImGui::TableSetColumnIndex(2)) row_text(item.type());
            if (ImGui::TableSetColumnIndex(3))
                row_text(!ready ? "-" : disk.engine_dll_exists ? "Local" : catalog_.engine_version().c_str());
            if (ImGui::TableSetColumnIndex(4)) row_text(!ready || item.scene_name.empty() ? "-" : item.scene_name.c_str());
            if (ImGui::TableSetColumnIndex(5)) row_text(item.opened.empty() ? "-" : item.opened.c_str());
            if (ImGui::TableSetColumnIndex(6)) {
                status(item.state(), !ready ? muted : disk.has_cpp_code && !disk.game_module_built ? warning : good);
            }
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
    ImGui::PopStyleVar();
}


void LauncherApplication::build_inspector_panel() {
    heading("Project properties");
    if (!selected_index_) {
        Pane empty("##none", {0,0}, panel, 10, 10);
        ImGui::TextDisabled("No project selected.");
        return;
    }
    const auto& item = items_[*selected_index_];
    const auto& disk = item.inspection;
    const bool ready = disk.state == ProjectDiskState::ready;
    {
        Pane strip_row("##selected", {0,px(28)}, bar, 10, 3);
        text(item.entry.name.c_str(), ImGui::GetContentRegionAvail().x - px(69), Icon::box);
        next();
        if (button("##pin", Icon::pin, px(28), item.entry.pinned ? Face::active : Face::flat)) action_ = Action::pin;
        hint(item.entry.pinned ? "Unpin" : "Pin");
        next(1);
        if (button("##folder", Icon::folder, px(28), Face::flat, disk.state != ProjectDiskState::missing_directory))
            action_ = Action::folder;
        hint("Open folder");
    }
    const float width = ImGui::GetContentRegionAvail().x;
    const float spare = ImGui::GetContentRegionAvail().y - px(438);
    if (item.cover.valid() && spare >= px(95)) {
        const float height = std::min(spare, width * .43f);
        const float ratio = width / height / item.cover_aspect;
        const ImVec2 uv{.5f * (1 - std::min(ratio, 1.f)), .5f * (1 - std::min(1.f / ratio, 1.f))};
        ImGui::Image(item.cover.imgui_id(), {width, height}, uv, {1 - uv.x, 1 - uv.y});
    }
    {
        Pane run("##launch", {0, px(48)}, panel, 9, 8);
        if (button("Open in Editor", Icon::external, (width - px(24)) * .65f, Face::primary, ready, px(31)))
            action_ = Action::editor;
        next(6);
        if (button("Run game", Icon::play, -1, Face::normal, ready, px(31))) action_ = Action::play;
    }
    if (!ready) {
        Pane info("##diagnostic", {0,0}, panel, 10, 8, true);
        ImGui::TextColored(warning, "%s", item.state());
        ImGui::TextWrapped("%s", item.directory_utf8.c_str());
        ImGui::TextWrapped("%s", disk.diagnostic.c_str());
        if (disk.state == ProjectDiskState::missing_manifest &&
            button("Initialize project.naneproject.json")) action_ = Action::initialize;
        if (button("Remove from list...")) action_ = Action::remove;
        return;
    }
    {
        Pane tabs("##properties", {0,px(26)}, strip);
        const char* names[]{"Project", "Scenes", "Plugins", "Game files"};
        for (int i = 0; i < 4; ++i) {
            if (i) next(1);
            const auto view = static_cast<Inspector>(i);
            if (tab(names[i], inspector_ == view, Icon::none, 26)) inspector_ = view;
        }
    }
    {
        Pane body("##body", {0,-px(41)}, panel, 10, 9, true);
        ImGui::PushID(static_cast<int>(inspector_));
        build_project_properties(item);
        ImGui::PopID();
    }
    {
        Pane footer("##shortcuts", {0,0}, strip, 9, 8);
        if (button("Team board", Icon::list, (width - px(24)) * .47f)) action_ = Action::team;
        next(6);
        if (button("Project settings", Icon::options, -1, inspector_ == Inspector::settings ? Face::primary : Face::normal))
            action_ = Action::settings;
    }
}

void LauncherApplication::build_project_properties(const CachedProjectItem& item) {
    const auto& disk = item.inspection;
    const auto& manifest = disk.manifest;
    const auto scene_picker = [&](bool edit) {
        property("Startup scene");
        if (ImGui::BeginCombo("##scene", (edit ? edit_startup_scene_ : manifest.startup_scene).c_str())) {
            for (const auto& scene : disk.scene_relative_paths) {
                const bool chosen = scene == (edit ? edit_startup_scene_ : manifest.startup_scene);
                if (ImGui::Selectable(scene.c_str(), chosen)) {
                    if (edit) edit_startup_scene_ = scene;
                    else {
                        pending_scene_ = scene;
                        action_ = Action::set_startup;
                    }
                }
                if (chosen) ImGui::SetItemDefaultFocus();
            }
            if (disk.scene_relative_paths.empty()) ImGui::TextDisabled("No scenes found in this project.");
            ImGui::EndCombo();
        }
    };
    switch (inspector_) {
    case Inspector::settings:
        ImGui::TextUnformatted("Project settings");
        ImGui::Separator();
        property("Name");
        ImGui::InputText("##name", edit_name_buffer_.data(), edit_name_buffer_.size());
        property("Description");
        ImGui::InputTextMultiline("##description", edit_description_buffer_.data(), edit_description_buffer_.size(),
                                  {-1,px(85)});
        scene_picker(true);
        if (button("Save changes", Icon::file, 0, Face::primary)) action_ = Action::save_manifest;
        next();
        if (button("Cancel")) {
            sync_inspector_from_selection();
            inspector_ = Inspector::project;
        }
        ImGui::Separator();
        if (button("Remove from list...")) action_ = Action::remove;
        return;
    case Inspector::scenes:
        ImGui::TextDisabled("Choose the scene to open at startup.");
        if (disk.scene_relative_paths.empty()) ImGui::TextDisabled("No scenes found in this project.");
        for (const auto& scene : disk.scene_relative_paths) {
            const bool startup = scene == manifest.startup_scene;
            if (ImGui::Selectable(scene.c_str(), startup) && !startup) {
                pending_scene_ = scene;
                action_ = Action::set_startup;
            }
        }
        return;
    case Inspector::plugins:
        ImGui::TextWrapped("Manage engine plugins and project packages for %s.", item.entry.name.c_str());
        if (button("Manage plugins...", Icon::box, -1, Face::normal, !plugins_.busy())) action_ = Action::plugins;
        return;
    case Inspector::files:
        if (item.icon_preview.valid()) ImGui::Image(item.icon_preview.imgui_id(), {px(64),px(64)});
        field("Executable", manifest.executable.c_str());
        field("Icon", manifest.icon_path.empty() ? "Default" : manifest.icon_path.c_str());
        if (!manifest.icon_path.empty() && !disk.icon_exists) ImGui::TextColored(warning, "Icon file missing.");
        if (button("Change icon...")) action_ = Action::change_icon;
        next();
        if (button("Reset default")) action_ = Action::reset_icon;
        if (button("Icon Utility...", Icon::external, -1)) action_ = Action::icon_utility;
        return;
    case Inspector::project: break;
    }

    field("Location", item.directory_utf8.c_str());
    scene_picker(false);
    field("Engine", disk.engine_dll_exists ? "Local override" :
        catalog_.engine_label().empty() ? "None selected" : catalog_.engine_label().c_str());
    field("Game module", manifest.game_module.empty() ? disk.has_cpp_code ? "CMakeLists.txt" : "-" :
          manifest.game_module.c_str());
    if (disk.has_cpp_code && !disk.game_module_built) ImGui::TextColored(warning, "Game module needs a build.");
    if (!disk.startup_scene_exists && !manifest.startup_scene.empty())
        ImGui::TextColored(warning, "Startup scene not found.");
    if (!item.entry.description.empty()) ImGui::TextWrapped("%s", item.entry.description.c_str());

    ImGui::PushStyleColor(ImGuiCol_Header, strip);
    if (ImGui::CollapsingHeader("Launch options", ImGuiTreeNodeFlags_DefaultOpen)) {
        property("Resolution");
        ImGui::Combo("##resolution", &launch_resolution_preset_,
                     "Default (1280 x 720)\0HD+ (1600 x 900)\0Full HD (1920 x 1080)\0QHD (2560 x 1440)\0");
        property("Validation");
        ImGui::Combo("##validation", &launch_validation_mode_, "Build default\0Force on\0Force off\0");
    }
    if (ImGui::CollapsingHeader("Build & ship", ImGuiTreeNodeFlags_DefaultOpen)) {
        field("Shipping", "Release");
        const float half = (ImGui::GetContentRegionAvail().x - px(6)) * .5f;
        if (button("Build C++ module", Icon::none, half, Face::normal, disk.has_cpp_code)) action_ = Action::compile;
        if (!disk.has_cpp_code) hint("This project does not contain C++ sources.");
        next(6);
        if (button("Ship game...", Icon::external, -1)) action_ = Action::ship;
        hint("Export a Release game to a new directory.");
        if (button("Link game to selected engine", Icon::box, -1)) action_ = Action::bundle;
    }
    ImGui::PopStyleColor();
}

} // namespace nane
