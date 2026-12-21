#include "launcher_application.hpp"

#include <exception>
#include <iostream>
#include <cstdio>
#include <io.h>
#define NOMINMAX
#include <windows.h>

int main(const int argc, char** argv) {
    // A GUI executable can still be a CLI or MCP server. Only reconnect
    // streams the caller didn't explicitly redirect.
    const bool need_out = _fileno(stdout) < 0;
    const bool need_err = _fileno(stderr) < 0;
    const bool need_in = _fileno(stdin) < 0;
    if (argc > 1 && (need_out || need_err || need_in) && AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* stream = nullptr;
        if (need_out) freopen_s(&stream, "CONOUT$", "w", stdout);
        if (need_err) freopen_s(&stream, "CONOUT$", "w", stderr);
        if (need_in) freopen_s(&stream, "CONIN$", "r", stdin);
    }
    const bool report_in_window = _fileno(stderr) < 0;
    try {
        if (auto result = catalog::cli(argc, argv)) return *result;
        nane::LauncherApplication application;
        return application.run(argc, argv);
    } catch (const std::exception& error) {
        if (report_in_window)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "nane Launcher", error.what(), nullptr);
        else
            std::cerr << "fatal exception: " << error.what() << '\n';
        return 1;
    }
}
