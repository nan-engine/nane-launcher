#pragma once
#include "catalog.hpp"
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
class Panel {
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
    bool window(bool& open); // Returns true when the active installation changes.
};
} // namespace catalog
