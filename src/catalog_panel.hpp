#pragma once
#include "catalog.hpp"
#include "releases.hpp"
#include <array>
#include <future>
#include <mutex>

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
    void reload();
    bool draw();

  public:
    Panel();
    bool busy() const { return engines_.busy() || updates_.busy() || job_.valid(); }
    bool window(bool& open, bool& updates_open); // Returns true when the active installation changes.
};
} // namespace catalog
