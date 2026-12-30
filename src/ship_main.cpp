#include "project_system.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <delayimp.h>
#include <nlohmann/json.hpp>
#include <iostream>
#include <memory>

namespace {
// Delay loading keeps the SDK's typed import and reports an incompatible
// engine without raising a Windows missing-entry-point dialog.
bool resolve_ship() {
    __try {
        return SUCCEEDED(__HrLoadAllImportsForDll("nane_engine.dll"));
    } __except (GetExceptionCode() == VcppException(ERROR_SEVERITY_ERROR, ERROR_MOD_NOT_FOUND) ||
                GetExceptionCode() == VcppException(ERROR_SEVERITY_ERROR, ERROR_PROC_NOT_FOUND)
                    ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 4) return 2;
    // A bad installation must fail the CLI job without a modal system dialog.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    try {
        const std::filesystem::path bin(argv[1]);
        if (!bin.is_absolute() || !SetEnvironmentVariableW(L"NANE_ENGINE_BIN", bin.c_str()) ||
            !SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS))
            throw std::runtime_error("Cannot select the Release engine for Ship.");
        std::unique_ptr<void, decltype(&RemoveDllDirectory)> directory(
            AddDllDirectory(bin.c_str()), RemoveDllDirectory);
        if (!directory || !resolve_ship())
            throw std::runtime_error("Cannot load the selected Release engine or its Ship entry point.");

        nane::ShipProjectResult result;
        std::string error;
        nlohmann::json reply;
        if (nane::ship_project(argv[2], argv[3], result, error)) {
            const auto path = result.executable_path.u8string();
            reply["executable"] = std::string(path.begin(), path.end());
            reply["textures"] = result.cooked_textures;
        } else {
            reply["error"] = error;
        }
        // Engine diagnostics may precede the final response on stdout.
        std::cout << '\n' << reply.dump() << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
