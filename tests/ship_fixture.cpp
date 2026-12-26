#include "project_system.hpp"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <iostream>

namespace nane {
bool ship_project(
    const std::filesystem::path& project, const std::filesystem::path& destination,
    ShipProjectResult& result, std::string& error) {
    wchar_t bin[4096]{};
    const DWORD length = GetEnvironmentVariableW(L"NANE_ENGINE_BIN", bin, 4096);
    if (!length || length >= 4096 ||
        !std::filesystem::is_regular_file(std::filesystem::path(bin) / "release.marker")) {
        error = "Wrong engine environment";
        return false;
    }
    std::cout << "Engine diagnostic\n";
    if (project.filename() != "test game") {
        error = "Test engine rejected this project";
        return false;
    }
    result.executable_path = destination / "result.exe";
    result.cooked_textures = 37;
    return true;
}
} // namespace nane
