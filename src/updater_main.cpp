#include "installation_path.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/file.h>
#include <unistd.h>
extern char **environ;
#endif

namespace {
namespace fs = std::filesystem;
#ifdef _WIN32
constexpr auto launcher = "nane_launcher.exe";
#else
constexpr auto launcher = "nane-launcher";
#endif
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
class UpdateLock {
#ifdef _WIN32
    HANDLE handle{};
#else
    int fd = -1;
#endif
  public:
    explicit UpdateLock(const fs::path &root) {
        const auto lock = root / ".nane-update.lock";
#ifdef _WIN32
        handle = CreateFileW(lock.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS,
                             FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        check(handle != INVALID_HANDLE_VALUE, "Another updater is running or the installation is read-only.");
#else
        fd = open(lock.c_str(), O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
        check(fd >= 0, "Installation is read-only.");
        if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
            close(fd);
            throw std::runtime_error("Another updater is running.");
        }
#endif
    }
    UpdateLock(const UpdateLock &) = delete;
    ~UpdateLock() {
#ifdef _WIN32
        CloseHandle(handle);
#else
        close(fd);
#endif
    }
};
void wait_for_exit(unsigned long pid) {
    check(pid > 1, "Invalid launcher process.");
#ifdef _WIN32
    auto handle = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!handle) {
        check(GetLastError() == ERROR_INVALID_PARAMETER, "Cannot wait for the launcher.");
        return;
    }
    auto result = WaitForSingleObject(handle, 60000);
    CloseHandle(handle);
    check(result == WAIT_OBJECT_0, "Launcher did not exit.");
#else
    for (unsigned n = 0; n < 600; ++n) {
        if (kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH)
            return;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    throw std::runtime_error("Launcher did not exit.");
#endif
}
void restart(const fs::path &root) {
    const auto app = root / launcher;
#ifdef _WIN32
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring args = L"\"" + app.wstring() + L"\"";
    check(
        CreateProcessW(app.c_str(), args.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &si, &pi),
        "Cannot restart the launcher.");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
#else
    std::string file = app.native();
    char *args[] = {file.data(), nullptr};
    pid_t pid{};
    check(posix_spawn(&pid, file.c_str(), nullptr, nullptr, args, environ) == 0,
          "Cannot restart the launcher.");
#endif
}
std::set<fs::path> inventory(const fs::path &root) {
    std::ifstream file(root / "launcher-files.txt");
    check(bool(file), "Missing launcher inventory.");
    std::set<fs::path> result;
    for (std::string s; std::getline(file, s);) {
        if (!s.empty() && s.back() == '\r')
            s.pop_back();
        fs::path rel = fs::u8path(s);
        check(!rel.empty() && !rel.has_root_path() && rel == rel.lexically_normal() && s.front() != '.' &&
                  s.find(':') == s.npos && s.find('\\') == s.npos,
              "Invalid launcher inventory.");
        for (auto &part : rel)
            check(part != ".." && part != ".", "Invalid file path.");
        check(result.insert(rel.make_preferred()).second, "Duplicate inventory entry.");
    }
    check(result.contains(launcher) && result.contains("launcher-files.txt"),
          "Incomplete launcher inventory.");
    return result;
}
void verify_path(const fs::path &root, const fs::path &rel) {
    auto path = root;
    for (auto &part : rel) {
        path /= part;
        check(!fs::is_symlink(fs::symlink_status(path)), "Installation contains a symbolic link.");
#ifdef _WIN32
        auto attr = GetFileAttributesW(path.c_str());
        check(attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_REPARSE_POINT),
              "Installation contains a reparse point.");
#endif
    }
}
int apply(unsigned long pid, const fs::path &root_arg, const fs::path &stage_arg,
          const fs::path &payload_arg) {
    const auto root = catalog::installation_path(fs::canonical(root_arg)),
               stage = catalog::installation_path(fs::canonical(stage_arg)),
               payload = catalog::installation_path(fs::canonical(payload_arg));
    check(stage.parent_path() == root && stage.filename().string().starts_with(".nane-stage-") &&
              payload.parent_path() == stage / "unpacked",
          "Invalid update location.");
    UpdateLock lock(root);
    wait_for_exit(pid);
    const auto backup = stage / "old";
    std::vector<fs::path> saved, placed;
    bool restored = true;
    try {
        const auto old = inventory(root), next = inventory(payload);
        for (auto &rel : old)
            verify_path(root, rel);
        for (auto &rel : next) {
            verify_path(payload, rel);
            verify_path(root, rel);
            check(fs::is_regular_file(payload / rel), "Release file missing.");
            check(old.contains(rel) || !fs::exists(root / rel),
                  "An unrelated local file occupies an update path.");
        }
        saved.reserve(old.size());
        placed.reserve(next.size());
        for (auto &rel : old) {
            if (!fs::exists(root / rel))
                continue;
            check(fs::is_regular_file(root / rel), "An installed file was replaced with a directory.");
            fs::create_directories((backup / rel).parent_path());
            saved.push_back(rel);
            try {
                fs::rename(root / rel, backup / rel);
            } catch (...) {
                saved.pop_back();
                throw;
            }
        }
        for (auto &rel : next) {
            fs::create_directories((root / rel).parent_path());
            placed.push_back(rel);
            try {
                fs::rename(payload / rel, root / rel);
            } catch (...) {
                placed.pop_back();
                throw;
            }
        }
        std::error_code ec;
        fs::remove(root / ".nane-update-error.txt", ec);
        restart(root);
    } catch (const std::exception &err) {
        for (auto it = placed.rbegin(); it != placed.rend(); ++it) {
            std::error_code ec;
            fs::remove(root / *it, ec);
            if (ec)
                restored = false;
        }
        for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
            std::error_code ec;
            fs::rename(backup / *it, root / *it, ec);
            if (ec)
                restored = false;
        }
        std::ofstream log(root / ".nane-update-error.txt");
        log << "Launcher update failed: " << err.what() << "\n";
        if (!restored)
            log << "Backup retained in " << backup.string() << "\n";
        log.close();
        if (restored) {
            std::error_code ec;
            fs::remove_all(stage, ec);
            restart(root);
        }
        return 1;
    }
    std::error_code ec;
    fs::remove_all(stage, ec);
    return 0;
}
} // namespace
#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
#else
int main(int argc, char **argv) {
#endif
    if (argc != 5)
        return 2;
    try {
        return apply(std::stoul(argv[1]), argv[2], argv[3], argv[4]);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
