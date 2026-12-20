#include "catalog_panel.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <imgui.h>

namespace catalog {
void DirectoryPicker::navigate(const fs::path &dir) {
    std::error_code ec;
    auto path = fs::absolute(dir, ec).lexically_normal();
    if (ec || !fs::is_directory(path, ec)) {
        error_ = "Directory not found.";
        return;
    }
    std::snprintf(path_.data(), path_.size(), "%s", utf8(path).c_str());
    children_.clear();
    error_.clear();
    for (fs::directory_iterator it(path, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec))
            children_.push_back(it->path());
    }
    if (ec)
        error_ = ec.message();
    std::sort(children_.begin(), children_.end());
}
void DirectoryPicker::open(const fs::path &initial) {
    navigate(initial);
    ImGui::OpenPopup("Choose directory");
}
std::optional<fs::path> DirectoryPicker::draw() {
    std::optional<fs::path> result;
    ImGui::SetNextWindowSize({560, 410}, ImGuiCond_FirstUseEver);
    if (!ImGui::BeginPopupModal("Choose directory", nullptr))
        return {};
    if (ImGui::Button("Up"))
        navigate(from_utf8(path_.data()).parent_path());
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputText("##path", path_.data(), path_.size(), ImGuiInputTextFlags_EnterReturnsTrue))
        navigate(from_utf8(path_.data()));
    fs::path next;
    if (ImGui::BeginChild("Folders", {0, -67}, ImGuiChildFlags_Borders))
        for (auto &p : children_)
            if (ImGui::Selectable(utf8(p.filename()).c_str()))
                next = p;
    ImGui::EndChild();
    if (!next.empty())
        navigate(next);
    ImGui::TextUnformatted(error_.c_str());
    if (ImGui::Button("Choose this directory")) {
        auto p = from_utf8(path_.data());
        if (fs::is_directory(p)) {
            result = fs::absolute(p);
            ImGui::CloseCurrentPopup();
        } else
            error_ = "Directory not found.";
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel"))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return result;
}

void ReleasePicker::refresh(bool launcher) {
    if (busy())
        return;
    status_ = "Reading releases from GitHub...";
    listing_ = std::async(std::launch::async, [launcher] { return releases::list(launcher); });
}
bool ReleasePicker::poll() {
    using namespace std::chrono_literals;
    try {
        if (listing_.valid() && listing_.wait_for(0s) == std::future_status::ready) {
            versions_ = listing_.get();
            selected_ = 0;
            status_ = versions_.empty() ? "No compatible releases available." : "";
        }
        if (install_.valid() && install_.wait_for(0s) == std::future_status::ready) {
            status_ = install_.get();
            return true;
        }
    } catch (const std::exception &error) {
        status_ = error.what();
    }
    return false;
}
void ReleasePicker::install_selected(bool launcher) {
    if (busy() || selected_ >= versions_.size()) return;
    status_ = "Downloading and verifying the release...";
    install_ = std::async(std::launch::async, [launcher, release = versions_[selected_]] {
        if (!launcher)
            return releases::install_engine(release);
        releases::prepare_update(release);
        return std::string("Restarting...");
    });
}
void ReleasePicker::draw(bool launcher) {
    ImGui::BeginDisabled(busy());
    if (ImGui::Button("Refresh releases"))
        refresh(launcher);
    ImGui::SameLine();
    if (ImGui::BeginCombo("Version",
                          versions_.empty() ? "Select a release" : versions_[selected_].tag.c_str())) {
        for (size_t i = 0; i < versions_.size(); ++i)
            if (ImGui::Selectable(versions_[i].tag.c_str(), i == selected_))
                selected_ = i;
        ImGui::EndCombo();
    }
    ImGui::BeginDisabled(versions_.empty() || busy());
    if (ImGui::Button(launcher ? "Install and restart" : "Download and use")) {
        install_selected(launcher);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::TextWrapped("%s", status_.c_str());
}

Panel::Panel() { reload(); }
void Panel::reload() {
    try {
        data_ = read_state();
#ifdef _WIN32
        read_installations();
#endif
    } catch (const std::exception &e) {
        message_ = e.what();
    }
}
void Panel::refresh_tags() {
    if (busy()) return;
    const auto *product = &products[product_];
    progress_ = "Reading tags from GitHub...";
    job_ = std::async(std::launch::async, [product] {
        auto list = catalog::tags(*product);
        return Result{list, list.empty() ? "No published tags."
                                         : std::to_string(list.size()) + " available tag(s)."};
    });
}

void Panel::install_tag() {
    if (busy() || tag_ < 0 || static_cast<size_t>(tag_) >= tags_.size()) return;
    const auto *product = &products[product_];
    constexpr const char *names[]{"Release", "Debug", "ASan"};
    std::vector<std::string> cfg;
    if (product_ == 0) {
        for (int i = 0; i < 3; ++i)
            if (configs_[i])
                cfg.emplace_back(names[i]);
    } else
        cfg.emplace_back("Release");
    progress_ = "Starting installation...";
    job_ = std::async(std::launch::async, [this, product, tag = tags_[tag_], cfg] {
        auto status = install(*product, tag, cfg, [this](const std::string &s) {
            std::lock_guard lock(mutex_);
            progress_ = s;
        });
        return Result{{}, status};
    });
}

bool Panel::poll(bool updates_open) {
    if (updates_.poll()) {
        SDL_Event quit{};
        quit.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quit);
    }
    if (updates_open && !showing_updates_) {
        updates_.refresh(true);
        previous_update_error_.clear();
        if (const auto *base = SDL_GetBasePath()) {
            std::ifstream log(from_utf8(base) / ".nane-update-error.txt");
            std::getline(log, previous_update_error_);
        }
    }
    showing_updates_ = updates_open;
    const bool installed = engines_.poll();
    if (installed)
        reload();
    bool changed = false;
    if (job_.valid() && job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            auto r = job_.get();
            message_ = r.message;
            if (r.tags) {
                tags_ = std::move(*r.tags);
                tag_ = 0;
            } else {
                reload();
                changed = true;
            }
        } catch (const std::exception &e) {
            message_ = e.what();
        }
    }
    return installed || changed;
}

bool Panel::window(bool &open, bool &updates_open) {
    const bool installed = poll(updates_open);
    if (updates_open) {
        ImGui::SetNextWindowSize({520, 220}, ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Launcher updates", &updates_open)) {
            ImGui::Text("Installed version: %s  /  %s", NANE_LAUNCHER_VERSION, releases::platform);
            if (!previous_update_error_.empty())
                ImGui::TextWrapped("%s", previous_update_error_.c_str());
            updates_.draw(true);
        }
        ImGui::End();
    }
    if (!open)
        return installed;
    ImGui::SetNextWindowSize({710, 470}, ImGuiCond_FirstUseEver);
    bool changed = ImGui::Begin("Engines and studios", &open) && draw();
    ImGui::End();
    return changed || installed;
}
bool Panel::draw() {
    bool changed = false;
    const bool busy = job_.valid();
    ImGui::SeparatorText("Repository");
    ImGui::BeginDisabled(busy);
    if (ImGui::BeginCombo("Product", products[product_].name)) {
        for (int i = 0; i < 3; ++i)
            if (ImGui::Selectable(products[i].name, product_ == i)) {
                product_ = i;
                tags_.clear();
                tag_ = 0;
                message_.clear();
            }
        ImGui::EndCombo();
    }
    const auto *product = &products[product_];
    if (product_ == 0) {
        if (ImGui::RadioButton("Prebuilt release", prebuilt_))
            prebuilt_ = true;
        ImGui::SameLine();
        if (ImGui::RadioButton("Build from source", !prebuilt_))
            prebuilt_ = false;
    }
    if (product_ == 0 && prebuilt_) {
        engines_.draw(false);
    } else {
        if (ImGui::Button("Refresh tags")) {
            refresh_tags();
        }
        ImGui::SameLine();
        if (ImGui::BeginCombo("Git tag", tags_.empty() ? "Select a tag" : tags_[tag_].name.c_str())) {
            for (size_t i = 0; i < tags_.size(); ++i)
                if (ImGui::Selectable(tags_[i].name.c_str(), tag_ == static_cast<int>(i)))
                    tag_ = static_cast<int>(i);
            ImGui::EndCombo();
        }
        constexpr const char *names[]{"Release", "Debug", "ASan"};
#ifdef _WIN32
        if (product_ == 0)
            for (int i = 0; i < 3; ++i) {
                if (i)
                    ImGui::SameLine();
                ImGui::Checkbox(names[i], &configs_[i]);
            }
#endif
        ImGui::BeginDisabled(tags_.empty());
        if (ImGui::Button("Install selected tag")) {
            install_tag();
        }
        ImGui::EndDisabled();
    }
    if (ImGui::Button("Attach local bin..."))
        picker_.open(fs::current_path());
    try {
        if (auto dir = picker_.draw()) {
            activate(*product, "Local", *dir);
            reload();
            changed = true;
        }
        ImGui::SeparatorText("Installed versions");
        bool any = false;
        for (const auto &r : data_.value("installed", Json::array())) {
            if (r.at("product") != product->id)
                continue;
            any = true;
            auto path = r.at("bin").get<std::string>();
            auto active = data_.at("active").value(product->id, std::string{}) == path;
            ImGui::PushID(path.c_str());
            ImGui::TextUnformatted(r.at("label").get_ref<const std::string &>().c_str());
            ImGui::SameLine();
            if (active)
                ImGui::TextDisabled("Active");
            else if (ImGui::SmallButton("Use version")) {
                try {
                    activate(*product, r.at("label").get<std::string>(), from_utf8(path));
                    changed = true;
                } catch (const std::exception &e) {
                    message_ = e.what();
                }
            }
            ImGui::TextDisabled("%s", path.c_str());
            ImGui::PopID();
        }
        for (const auto &r : data_.value("sources", Json::array()))
            if (r.at("product") == product->id) {
                any = true;
                ImGui::TextWrapped("%s  (source)   %s", r.at("label").get_ref<const std::string &>().c_str(),
                                   r.at("path").get_ref<const std::string &>().c_str());
            }
        if (!any)
            ImGui::TextDisabled("No installations for this product.");
        if (product_ != 0 && data_.value("active", Json::object()).contains(product->id) &&
            ImGui::Button("Open studio"))
            launch(*product);
    } catch (const std::exception &e) {
        message_ = e.what();
    }
    ImGui::EndDisabled();
    ImGui::Spacing();
    {
        std::lock_guard lock(mutex_);
        ImGui::TextWrapped("%s", job_.valid() ? progress_.c_str() : message_.c_str());
    }
    if (changed)
        reload();
    return changed;
}
} // namespace catalog
