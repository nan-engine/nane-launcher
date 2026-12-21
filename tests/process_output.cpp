#include "process_output.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <SDL3/SDL.h>
#include <array>
#include <iostream>

namespace {
using nane::desktop::ProcessOutput;

int child(int argc, char** argv) {
    if (GetConsoleWindow() || argc != 4 || std::string_view(argv[1]) != "two words\\" ||
        std::string_view(argv[2]) != "test\"quote" || *argv[3] != '\0') return 9;
    // Write more than the pipe capacity before the UI consumes anything.
    std::cout << std::string(150000, 'a') << '\n' << "ready\n" << std::flush;
    std::cerr << "warning: startup\n";
    std::cout << "partial" << std::flush;
    SDL_Delay(350);
    std::cout << " line\n";
    std::cerr << "last error";
    return 7;
}

bool exercise(const std::filesystem::path& self) {
    using enum ProcessOutput::Level;
    ProcessOutput output;
    std::string why;
    const std::array<std::string, 3> args{"two words\\", "test\"quote", ""};
    if (output.launch("Missing", self / "missing.exe", args, {}, why) || why.empty()) return false;
    if (!output.launch("Game", self, args, self.parent_path(), why)) {
        std::cerr << why << '\n';
        return false;
    }
    bool ready = false, warned = false, partial = false, tail = false, bounded = false, live = false;
    const auto deadline = SDL_GetTicks() + 5000;
    while (SDL_GetTicks() < deadline) {
        SDL_Event event{};
        if (!SDL_WaitEventTimeout(&event, 200) || event.type != SDL_EVENT_USER) continue;
        for (const auto& line : output.take()) {
            if (!line.source.starts_with("Game ")) return false;
            if (line.text == "ready" && line.level == normal) {
                ready = true;
                const auto id = static_cast<DWORD>(std::stoul(line.source.substr(5)));
                if (HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, id)) {
                    live = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
                    CloseHandle(process);
                }
            }
            if (line.text.size() == 4099 && line.text.ends_with("...")) bounded = true;
            if (line.text == "warning: startup" && line.level == warning) warned = true;
            if (line.text == "partial line" && line.level == normal) partial = true;
            if (line.text == "last error" && line.level == error) tail = true;
            if (line.text == "Exited with code 7." && line.level == error)
                return ready && live && bounded && warned && partial && tail;
        }
    }
    return false;
}

bool local_output() {
    ProcessOutput output;
    output.capture_launcher();
    std::cout << "startup\n";
    std::fprintf(stderr, "warning: renderer\n");
    bool ready = false, warning = false;
    const auto deadline = SDL_GetTicks() + 3000;
    while (SDL_GetTicks() < deadline) {
        SDL_Event event{};
        if (!SDL_WaitEventTimeout(&event, 200) || event.type != SDL_EVENT_USER) continue;
        for (const auto& line : output.take()) {
            if (line.source != "Launcher") return false;
            if (line.text == "startup") ready = true;
            if (line.text == "warning: renderer") warning = true;
        }
        if (ready && warning) return true;
    }
    return false;
}
} // namespace

int main(int argc, char** argv) {
    const bool local = argc == 2 && std::string_view(argv[1]) == "--local";
    if (argc > 1 && !local) return child(argc, argv);
    if (!SDL_Init(SDL_INIT_EVENTS)) return 1;
    const bool ok = local ? local_output() : exercise(std::filesystem::absolute(argv[0]));
    SDL_Quit();
    return ok ? 0 : 1;
}
