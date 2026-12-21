#pragma once

#include <deque>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace nane::desktop {

class ProcessOutput {
public:
    enum class Level { normal, warning, error };
    struct Line {
        std::string source, text;
        Level level;
    };
    ProcessOutput();
    ~ProcessOutput();
    ProcessOutput(const ProcessOutput&) = delete;
    ProcessOutput& operator=(const ProcessOutput&) = delete;

    void capture_launcher();
    [[nodiscard]] bool launch(std::string_view source, const std::filesystem::path& exe,
                              std::span<const std::string> args, const std::filesystem::path& cwd,
                              std::string& error);
    [[nodiscard]] std::deque<Line> take();

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace nane::desktop
