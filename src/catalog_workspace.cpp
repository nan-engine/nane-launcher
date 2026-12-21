#include "catalog_panel.hpp"
#include "project_system.hpp"

#include <algorithm>
#include <fstream>

namespace catalog {
using namespace nane::desktop;

namespace {
constexpr Icon icons[]{Icon::box, Icon::person, Icon::tree};
constexpr auto table_flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
                             ImGuiTableFlags_PadOuterX | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoBordersInBodyUntilResize | ImGuiTableFlags_SizingStretchProp;
constexpr auto fixed = ImGuiTableColumnFlags_WidthFixed;
constexpr auto stretch = ImGuiTableColumnFlags_WidthStretch;

std::string lower(std::string text) {
    for (auto& c : text) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return text;
}

bool row(const char* label, Icon symbol, bool selected) {
    ImGui::TableNextRow(0, px(30));
    ImGui::TableNextColumn();
    const auto p = ImGui::GetCursorScreenPos();
    const auto width = ImGui::GetContentRegionAvail().x;
    const bool pressed = ImGui::Selectable("##row", selected, ImGuiSelectableFlags_SpanAllColumns, {0, px(18)});
    if (selected || ImGui::IsItemHovered())
        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,
            ImGui::GetColorU32(selected ? ImGuiCol_Header : ImGuiCol_HeaderHovered));
    auto& draw = *ImGui::GetWindowDrawList();
    draw.PushClipRect(p, {p.x + width, p.y + px(20)}, true);
    icon(symbol, {p.x + px(8), p.y + px(8)});
    draw.AddText({p.x + px(24), p.y}, ImGui::GetColorU32(ImGuiCol_Text), label);
    draw.PopClipRect();
    return pressed;
}

void cell(const char* label) {
    if (ImGui::TableNextColumn()) row_text(label);
}
} // namespace

void Panel::read_installations() {
    const auto& active = data_.at("active");
    std::vector<Installation> entries;
    std::string label, version;
    for (const auto& r : data_.at("installed")) {
        const auto product = std::find_if(std::begin(products), std::end(products),
            [&](const auto& p) { return r.at("product") == p.id; });
        if (product == std::end(products)) continue;
        Installation x{};
        x.product = static_cast<int>(product - products);
        x.path = r.at("bin").get<std::string>();
        x.active = active.value(product->id, std::string{}) == x.path;
        x.label = r.at("label").get<std::string>();
        const auto split = x.label.find(" / ");
        x.version = x.label.substr(0, split);
        const auto bin = from_utf8(x.path);
        if (x.label == "Local") {
            x.source = "Local";
            const auto tree = lower(utf8(bin.parent_path().filename()));
            if (tree == "windows-release") x.config = "Release";
            else if (tree == "windows-debug") x.config = "Debug";
            else if (tree == "windows-asan") x.config = "ASan";
            else x.config = "-";
            if (x.product == 0) {
                std::ifstream file(bin / "nane-plugin-host.json");
                if (file) {
                    const auto meta = Json::parse(file, nullptr, false);
                    if (meta.is_object() && meta.contains("version") && meta["version"].is_string())
                        x.version = meta["version"].get<std::string>();
                }
            }
        } else {
            x.config = split == std::string::npos ? "Release" : x.label.substr(split + 3);
            x.source = bin.filename() == "binary" || bin.parent_path().parent_path().filename() == "releases"
                     ? "Prebuilt" : split != std::string::npos ? "Source" : "Installed";
        }
        if (x.active && x.product == 0) {
            version = x.version;
            label = version + (x.config == "-" ? "" : " / " + x.config);
        }
        x.search = lower(std::string(product->name) + " " + x.version + " " + x.path + " " + x.config + " " + x.source);
        entries.push_back(std::move(x));
    }
    std::stable_sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
        if (a.product != b.product) return a.product < b.product;
        return a.active > b.active;
    });
    installed_ = std::move(entries);
    engine_version_ = version.empty() ? "-" : std::move(version);
    engine_label_ = std::move(label);
    if (!selected() && !installed_.empty()) {
        selected_bin_ = installed_.front().path;
        selected_product_ = installed_.front().product;
    }
}

const Panel::Installation* Panel::selected() const {
    const auto it = std::find_if(installed_.begin(), installed_.end(),
        [&](const auto& x) { return x.path == selected_bin_ && x.product == selected_product_; });
    return it == installed_.end() ? nullptr : &*it;
}

bool Panel::tick(bool updates, Output& output) {
    const bool changed = poll(updates);
    auto report = [&](const char* source, const std::string& value, std::string& previous, bool build = false) {
        if (previous == value) return;
        previous = value;
        output.add(source, value, nane::EditorTone::info, build);
    };
    {
        std::lock_guard guard(mutex_);
        report("Catalog", job_.valid() ? progress_ : message_, last_result_, true);
    }
    report("Engine", engines_.status_, last_release_, true);
    report("Updates", updates_.status_, last_update_);
    return changed;
}

void Panel::refresh_versions(bool updates) {
    if (updates) updates_.refresh(true);
    else if (prebuilt()) engines_.refresh(false);
    else refresh_tags();
}

void Panel::toolbar(bool updates) {
    if (tool(updates || prebuilt() ? "Refresh releases" : "Refresh tags", Icon::refresh, !busy()))
        refresh_versions(updates);
    if (updates) return;
    next(12);
    if (tool("Attach local bin...", Icon::add, !busy())) attach_ = true;
    hint("Attach and activate a local installation for the product chosen below.");
    next(1);
    if (tool("Open folder", Icon::folder, selected() != nullptr)) folder_ = true;
}

void Panel::installed_list() {
    heading("Installed versions");
    const bool wide = ImGui::GetContentRegionAvail().x >= px(765);
    const bool medium = ImGui::GetContentRegionAvail().x >= px(638);
    {
        Pane header("##filters", {0,px(37)}, bar, 9, 7);
        ImGui::SetNextItemWidth(px(175));
        ImGui::Combo("##product-filter", &filter_, "All products\0nane Engine\0Character Studio\0Vegetation Studio\0");
        next();
        ImGui::SetNextItemWidth(std::min(px(247), ImGui::GetContentRegionAvail().x - px(142)));
        if (ImGui::InputTextWithHint("##filter", "Filter installations", search_.data(), search_.size(),
                                     ImGuiInputTextFlags_EscapeClearsAll)) search_lower_ = lower(search_.data());
        right(px(126));
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%zu installations", installed_.size());
    }
    const auto matches = [&](const auto& x) {
        return (!filter_ || filter_ == x.product + 1) && x.search.find(search_lower_) != std::string::npos;
    };
    const auto* current = selected();
    if (!current || !matches(*current)) {
        const auto first = std::find_if(installed_.begin(), installed_.end(), matches);
        if (first != installed_.end()) {
            selected_bin_ = first->path;
            selected_product_ = first->product;
        } else selected_bin_.clear();
    }
    if (ImGui::BeginTable("##installs", 6, table_flags, {0,-px(30)})) {
        ImGui::TableSetupScrollFreeze(0,1);
        ImGui::TableSetupColumn("Product", stretch, 1.15f);
        ImGui::TableSetupColumn("Version", fixed, px(86));
        ImGui::TableSetupColumn("Configuration", fixed, px(111));
        ImGui::TableSetupColumn("Source", medium ? fixed : ImGuiTableColumnFlags_Disabled, px(90));
        ImGui::TableSetupColumn("Location", wide ? stretch : ImGuiTableColumnFlags_Disabled, 1.f);
        ImGui::TableSetupColumn("Status", fixed, px(96));
        ImGui::TableHeadersRow();
        for (const auto& x : installed_) {
            if (!matches(x)) continue;
            ImGui::PushID(x.product);
            ImGui::PushID(x.path.c_str());
            if (row(products[x.product].name, icons[x.product], selected_product_ == x.product && selected_bin_ == x.path)) {
                selected_bin_ = x.path;
                selected_product_ = x.product;
            }
            cell(x.version.c_str());
            cell(x.config.c_str());
            if (ImGui::TableSetColumnIndex(3)) row_text(x.source.c_str());
            if (ImGui::TableSetColumnIndex(4)) row_text(x.path.c_str());
            if (ImGui::TableSetColumnIndex(5))
                status(x.active ? "Active" : "Installed", x.active ? good : muted);
            ImGui::PopID();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    Pane footer("##path", {0,0}, strip, 10, 3);
    if (const auto* x = selected()) text(x->path.c_str(), 0, icons[x->product]);
    else ImGui::TextDisabled("%s", installed_.empty() ? "Attach a local bin or install a version below." :
                                                       "No matching installations.");
}

void Panel::details(const Installation* x, ProcessOutput& processes) {
    heading("Selected installation");
    if (!x) {
        Pane body("##empty", {0,0}, panel, 10, 8);
        ImGui::TextDisabled("Select an installation.");
        return;
    }
    const auto& product = products[x->product];
    {
        Pane body("##selection", {0,-px(47)}, panel, 10, 7, true);
        text(product.name, 0, icons[x->product]);
        field("Version", x->version.c_str());
        field("Configuration", x->config.c_str());
        field("Platform", "Windows x64");
        field("Location", x->path.c_str());
        field("Source", x->source.c_str());
    }
    Pane actions("##actions", {0,0}, panel, 10, 7);
    const float half = (ImGui::GetContentRegionAvail().x - px(6)) * .6f;
    if (x->product && x->active) {
        if (button("Open studio", icons[x->product], half, Face::primary, !busy(), px(30))) {
            const auto bin = from_utf8(x->path);
            std::string error;
            if (!processes.launch(x->product == 1 ? "Char" : "Veg",
                                  bin / (std::string(product.exe) + ".exe"), {}, bin, error))
                message_ = error;
        }
    } else if (button(x->active ? "Active" : "Use version", Icon::check, half, Face::primary, !x->active && !busy(), px(30)))
        use_ = true;
    next(6);
    if (button("Open folder", Icon::folder, -1, Face::normal, true, px(30))) folder_ = true;

}


void Panel::versions(bool updates) {
    heading(updates ? "Launcher releases" : "Install a version");
    ImGui::BeginDisabled(busy());
    if (!updates) {
        Pane controls("##source", {0,px(37)}, bar, 9, 7);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Product");
        next();
        ImGui::SetNextItemWidth(px(167));
        if (ImGui::BeginCombo("##product", products[product_].name)) {
            for (int i = 0; i < 3; ++i) {
                if (ImGui::Selectable(products[i].name, product_ == i) && product_ != i) {
                    product_ = i;
                    tags_.clear();
                    tag_ = 0;
                    message_.clear();
                }
            }
            ImGui::EndCombo();
        }
        next(14);
        ImGui::TextDisabled("Source");
        next();
        if (!product_) {
            int choice = prebuilt_ ? 0 : 1;
            ImGui::SetNextItemWidth(px(165));
            if (ImGui::Combo("##source", &choice, "Prebuilt release\0Build from source\0")) prebuilt_ = choice == 0;
        } else ImGui::TextUnformatted("Release or source");
        if (ImGui::GetWindowWidth() > px(665) && (!tags_.empty() || !engines_.versions_.empty())) {
            right(px(167));
            if (button(prebuilt() ? "Refresh releases" : "Refresh tags", Icon::refresh, px(158)))
                refresh_versions(false);
        }
    }
    auto& picker = updates ? updates_ : engines_;
    const bool release = updates || prebuilt();
    const auto count = release ? picker.versions_.size() : tags_.size();
    if (count == 0) {
        Pane empty("##available", {0,0}, canvas, 12, 10, true);
        if (busy()) ImGui::TextDisabled("Reading versions...");
        else {
            ImGui::TextDisabled("Load available versions from GitHub.");
            if (button(release ? "Refresh releases" : "Refresh tags", Icon::refresh)) refresh_versions(updates);
        }
        const auto& result = release ? picker.status_ : message_;
        if (!result.empty()) ImGui::TextWrapped("%s", result.c_str());
    } else if (ImGui::BeginTable("##versions", 4, table_flags)) {
        ImGui::TableSetupScrollFreeze(0,1);
        ImGui::TableSetupColumn(release ? "Release" : "Source tag", stretch, .8f);
        ImGui::TableSetupColumn(release ? "Package" : "Installed configurations", stretch, 1.45f);
        ImGui::TableSetupColumn(release ? "Download" : "Product", stretch, 1.f);
        ImGui::TableSetupColumn("Platform", fixed, px(107));
        ImGui::TableHeadersRow();
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(count));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto index = static_cast<std::size_t>(i);
                ImGui::PushID(i);
                if (release) {
                    const auto& r = picker.versions_[index];
                    if (row(r.tag.c_str(), Icon::box, picker.selected_ == index)) picker.selected_ = index;
                    cell(r.asset.c_str());
                    ImGui::TableNextColumn();
                    ImGui::Text("%.1f MiB", static_cast<double>(r.size) / 1048576.);
                } else {
                    const auto& tag = tags_[index];
                    if (row(tag.name.c_str(), Icon::branch, tag_ == i)) tag_ = i;
                    ImGui::TableNextColumn();
                    bool found = false;
                    for (const auto& x : installed_) {
                        if (x.product != product_ || x.version != tag.name) continue;
                        if (found) next(5);
                        ImGui::TextUnformatted(x.config.c_str());
                        found = true;
                    }
                    if (!found) ImGui::TextDisabled("-");
                    cell(products[product_].name);
                }
                cell("Windows x64");
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
    ImGui::EndDisabled();
}

void Panel::options(bool updates) {
    auto& picker = updates ? updates_ : engines_;
    const bool release = updates || prebuilt();
    const bool available = release ? !picker.versions_.empty() : !tags_.empty();
    const auto* label = !available ? "-" : release ? picker.versions_[picker.selected_].tag.c_str()
                                                    : tags_[tag_].name.c_str();
    heading(updates ? "Launcher update" : release ? "Download options" : "Build options");
    {
        Pane fields("##fields", {0,-px(50)}, panel, 10, 10, true);
        if (updates) {
            field("Installed", NANE_LAUNCHER_VERSION);
            if (!previous_update_error_.empty()) ImGui::TextWrapped("%s", previous_update_error_.c_str());
        } else {
            field("Product", products[product_].name);
        }
        field(release ? "Release" : "Selected tag", label);
        field("Platform", "Windows x64");
        if (release && available) field("Package", picker.versions_[picker.selected_].asset.c_str());
        if (!release && !product_) {
            ImGui::PushStyleColor(ImGuiCol_Header, strip);
            if (ImGui::CollapsingHeader("Configurations", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::BeginDisabled(busy());
                const char* names[]{"Release", "Debug", "ASan"};
                for (int i = 0; i < 3; ++i) {
                    ImGui::SetCursorPosX(px(116));
                    ImGui::Checkbox(names[i], &configs_[i]);
                    if (available && std::any_of(installed_.begin(), installed_.end(), [&](const auto& x) {
                        return !x.product && x.version == label && x.config == names[i];
                    })) {
                        next(12);
                        ImGui::TextDisabled("Installed");
                    }
                }
                ImGui::EndDisabled();
            }
            ImGui::PopStyleColor();
        }
        if (updates) ImGui::TextWrapped("The launcher will restart after the package has been verified.");
        else if (!release && product_) ImGui::TextWrapped("Uses the published studio package when available, "
                                                           "otherwise builds Release from the selected tag.");
        const auto& result = release ? picker.status_ : last_result_;
        if (!result.empty()) ImGui::TextWrapped("%s", result.c_str());
    }
    Pane footer("##install", {0,0}, strip, 10, 9);
    const bool configured = release || product_ || configs_[0] || configs_[1] || configs_[2];
    if (button(updates ? "Install and restart" : release ? "Download and use" : "Install selected tag",
               Icon::download, -1, Face::primary, available && configured && !busy(), px(30))) {
        if (release) picker.install_selected(updates);
        else install_tag();
    }
    if (!configured) hint("Select at least one build configuration.");
}

bool Panel::workspace(bool updates, Output& output, ProcessOutput& processes) {
    const auto area = ImGui::GetContentRegionAvail();
    const float inspector = std::clamp(area.x * .288f, px(340), px(496));
    const float top = std::min(px(306), area.y * .425f);
    const float log = output.collapsed ? px(28) : std::clamp(area.y * .225f, px(85), px(170));
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {px(8),px(5)});
    {
        Pane left("##left", {area.x - inspector - 1,0}, canvas);
        if (!updates) {
            Pane table("##installed", {0,top}, canvas);
            installed_list();
        }
        {
            Pane table("##downloads", {0,-log - 1}, canvas);
            versions(updates);
        }
        output.draw(log);
    }
    ImGui::SameLine(0,1);
    {
        Pane right_pane("##right", {0,0}, ImGui::GetStyleColorVec4(ImGuiCol_Border));
        if (!updates) {
            Pane selected_pane("##installed", {0,top}, panel);
            details(selected(), processes);
        }
        Pane config("##options", {0,0}, panel);
        options(updates);
    }
    ImGui::PopStyleVar();
    bool changed = false;
    try {
        if (attach_) picker_.open(fs::current_path());
        if (auto dir = picker_.draw()) {
            activate(products[product_], "Local", *dir);
            selected_bin_ = utf8(fs::canonical(*dir));
            selected_product_ = product_;
            changed = true;
        }
        if (const auto* x = selected()) {
            if (folder_) {
                std::string error;
                if (!nane::open_directory_in_file_explorer(from_utf8(x->path), error)) message_ = error;
            }
            if (use_) {
                activate(products[x->product], x->label, from_utf8(x->path));
                changed = true;
            }
        }
        if (changed) {
            reload();
            message_ = "Activated " + selected_bin_;
        }
    } catch (const std::exception& e) {
        message_ = e.what();
        output.add("Catalog", message_, nane::EditorTone::danger);
        output.collapsed = false;
    }
    attach_ = folder_ = use_ = false;
    return changed;
}

} // namespace catalog
