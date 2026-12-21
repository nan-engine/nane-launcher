#pragma once
#include "catalog.hpp"
#include "releases.hpp"
#include <array>
#include <future>
#include <mutex>
#ifdef _WIN32
#include "desktop_ui.hpp"
#include "process_output.hpp"
#endif

namespace catalog {
class DirectoryPicker {
    std::array<char, 4096> path_{};
    std::vector<fs::path> children_;
    std::string error_;
    void navigate(const fs::path &);

  public:
    void open(const fs::path &initial);
    std::optional<fs::path> draw();
};
class ReleasePicker {
    friend class Panel;
    void install_selected(bool launcher);
    std::vector<releases::Release> versions_;
    std::future<std::vector<releases::Release>> listing_;
    std::future<std::string> install_;
    std::string status_;
    size_t selected_ = 0;
  public:
    bool poll();
    bool busy() const { return listing_.valid() || install_.valid(); }
    void refresh(bool launcher);
    void draw(bool launcher);
};
class Panel {
    ReleasePicker engines_, updates_;
    bool showing_updates_ = false, prebuilt_ = true;
    std::string previous_update_error_;
    int product_ = 0, tag_ = 0;
    bool configs_[3] = {true, false, false};
    std::vector<Tag> tags_;
    Json data_;
    std::string message_, progress_;
    std::mutex mutex_;
    DirectoryPicker picker_;
    struct Result {
        std::optional<std::vector<Tag>> tags;
        std::string message;
    };
    std::future<Result> job_;
    bool poll(bool updates_open);
    void refresh_tags();
    void install_tag();
#ifdef _WIN32
    struct Installation {
        int product;
        std::string label, path, version, config, source, search;
        bool active;
    };
    std::vector<Installation> installed_;
    std::string selected_bin_, engine_label_, engine_version_, search_lower_;
    int selected_product_ = 0;
    std::array<char, 160> search_{};
    int filter_ = 0;
    bool attach_ = false, folder_ = false, use_ = false;
    std::string last_result_, last_release_, last_update_;
    void read_installations();
    void installed_list();
    void details(const Installation*, nane::desktop::ProcessOutput&);
    void versions(bool updates);
    void options(bool updates);
    void refresh_versions(bool updates);
    const Installation* selected() const;
    bool prebuilt() const { return product_ == 0 && prebuilt_; }
#endif
    bool draw();

  public:
    Panel();
    void reload();
#ifdef _WIN32
    bool tick(bool updates, nane::desktop::Output& output);
    void toolbar(bool updates);
    bool workspace(bool updates, nane::desktop::Output& output, nane::desktop::ProcessOutput& processes);
    const std::string& engine_label() const { return engine_label_; }
    const std::string& engine_version() const { return engine_version_; }
#endif
    bool busy() const { return engines_.busy() || updates_.busy() || job_.valid(); }
    bool window(bool& open, bool& updates_open); // Returns true when the active installation changes.
};
} // namespace catalog
