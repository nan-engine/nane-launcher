#include "catalog.hpp"
#include "installation_path.hpp"
#include "releases.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <miniz.h>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace catalog {
using namespace std::string_literals;
using Args = std::vector<std::string>;
std::string utf8(const fs::path &p) {
    auto u = p.u8string();
    return {u.begin(), u.end()};
}
static fs::path envpath(const char *name) {
    auto value = SDL_getenv(name);
    return value && *value ? from_utf8(value) : fs::path{};
}
fs::path home() {
    if (auto p = envpath("NANE_LAUNCHER_HOME"); !p.empty())
        return p;
#ifdef _WIN32
    auto dir = envpath("LOCALAPPDATA");
#else
    auto dir = envpath("XDG_DATA_HOME");
    if (dir.empty())
        dir = envpath("HOME") / ".local/share";
#endif
    return dir / "nane/launcher";
}

class Lock {
#ifdef _WIN32
    HANDLE handle_;
#else
    int handle_;
#endif
  public:
    explicit Lock(const std::string &key) {
        fs::create_directories(home());
        auto path = home() / (key + ".lock");
#ifdef _WIN32
        handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE)
            throw std::runtime_error("Catalog is busy or not writable.");
#else
        handle_ = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (handle_ < 0)
            throw std::runtime_error("Cannot open catalog lock.");
        if (flock(handle_, LOCK_EX | LOCK_NB)) {
            close(handle_);
            throw std::runtime_error("Catalog is busy.");
        }
#endif
    }
    Lock(const Lock &) = delete;
    ~Lock() {
#ifdef _WIN32
        CloseHandle(handle_);
#else
        close(handle_);
#endif
    }
};
Json read_state() {
    auto path = home() / "catalog.json";
    if (!fs::exists(path))
        return {{"installed", Json::array()}, {"active", Json::object()}};
    return Json::parse(std::ifstream(path));
}
void update(const std::function<void(Json &)> &edit) {
    Lock lock("catalog");
    auto data = read_state();
    edit(data);
    auto tmp = home() / "catalog.json.tmp", dest = home() / "catalog.json";
    std::ofstream file(tmp, std::ios::binary);
    file.exceptions(std::ios::badbit | std::ios::failbit);
    file << data.dump(2);
    file.close();
#ifdef _WIN32
    if (!MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Could not save the installation catalog.");
#else
    fs::rename(tmp, dest);
#endif
}

struct Props {
    SDL_PropertiesID id = SDL_CreateProperties();
    ~Props() { SDL_DestroyProperties(id); }
};
static void check(bool ok) {
    if (!ok)
        throw std::runtime_error(SDL_GetError());
}
std::string run(const Args &args, const fs::path &dir, const fs::path &log,
                const std::vector<std::pair<std::string, std::string>> &env, bool detach) {
    Props props;
    std::vector<const char *> argv;
    for (auto &a : args)
        argv.push_back(a.c_str());
    argv.push_back(nullptr);
    check(SDL_SetPointerProperty(props.id, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data()));
    if (!dir.empty())
        check(SDL_SetStringProperty(props.id, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING,
                                    utf8(dir).c_str()));
    std::unique_ptr<SDL_Environment, decltype(&SDL_DestroyEnvironment)> vars(SDL_CreateEnvironment(true),
                                                                             SDL_DestroyEnvironment);
    check(vars != nullptr);
    for (const auto &[k, v] : env)
        check(SDL_SetEnvironmentVariable(vars.get(), k.c_str(), v.c_str(), true));
    check(SDL_SetEnvironmentVariable(vars.get(), "GIT_TERMINAL_PROMPT", "0", true));
    check(SDL_SetEnvironmentVariable(vars.get(), "GCM_INTERACTIVE", "never", true));
    check(SDL_SetPointerProperty(props.id, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, vars.get()));
    std::unique_ptr<SDL_IOStream, decltype(&SDL_CloseIO)> stream(nullptr, SDL_CloseIO);
#ifdef _WIN32
    // SDL sets CREATE_NO_WINDOW only for background processes on Windows.
    check(SDL_SetBooleanProperty(props.id, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true));
#else
    check(SDL_SetBooleanProperty(props.id, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, detach));
#endif
    if (!detach) {
        if (!log.empty()) {
            stream.reset(SDL_IOFromFile(utf8(log).c_str(), "ab"));
            check(stream != nullptr);
            check(SDL_SetNumberProperty(props.id, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,
                                        SDL_PROCESS_STDIO_REDIRECT));
            check(SDL_SetPointerProperty(props.id, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, stream.get()));
        } else {
            check(SDL_SetNumberProperty(props.id, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,
                                        SDL_PROCESS_STDIO_APP));
        }
        check(SDL_SetBooleanProperty(props.id, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true));
    }
    std::unique_ptr<SDL_Process, decltype(&SDL_DestroyProcess)> child(
        SDL_CreateProcessWithProperties(props.id), SDL_DestroyProcess);
    check(child != nullptr);
    if (detach)
        return {};
    int code = -1;
    std::string result;
    if (log.empty()) {
        size_t n = 0;
        std::unique_ptr<void, decltype(&SDL_free)> output(SDL_ReadProcess(child.get(), &n, &code),
                                                          SDL_free);
        if (output)
            result.assign(static_cast<const char *>(output.get()), n);
        while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
            result.pop_back();
    } else
        check(SDL_WaitProcess(child.get(), true, &code));
#ifdef _WIN32
    // SDL reports zero for a background process. Its live process handle
    // keeps the PID reserved until SDL_DestroyProcess, even after exit.
    const auto pid = SDL_GetNumberProperty(SDL_GetProcessProperties(child.get()), SDL_PROP_PROCESS_PID_NUMBER, 0);
    std::unique_ptr<void, decltype(&CloseHandle)> process(
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid)), CloseHandle);
    DWORD status = 0;
    if (!process || !GetExitCodeProcess(process.get(), &status))
        throw std::runtime_error("Cannot read exit code for " + args.front());
    code = static_cast<int>(status);
#endif
    if (code)
        throw std::runtime_error(args.front() + " failed (" + std::to_string(code) + "). " +
                                 (log.empty() ? result : utf8(log)));
    return result;
}
static std::string repo(const Product &p) { return "https://github.com/nan-engine/"s + p.id; }
std::vector<Tag> tags(const Product &p) {
    std::istringstream lines(
        run({"git", "ls-remote", "--sort=-version:refname", "--refs", "--tags", repo(p) + ".git"}));
    std::vector<Tag> rows;
    for (std::string line; std::getline(lines, line);) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        auto split = line.find("\trefs/tags/");
        if (split != std::string::npos)
            rows.push_back({line.substr(split + 11), line.substr(0, split)});
    }
    return rows;
}
static fs::path executable(const fs::path &dir, const std::string &name) {
#ifndef _WIN32
    if (fs::is_regular_file(dir / name) && access((dir / name).c_str(), X_OK) == 0)
        return dir / name;
#endif
    auto exe = dir / (name + ".exe");
    if (!fs::is_regular_file(exe))
        throw std::runtime_error("Missing " + name + " in " + utf8(dir));
    return exe;
}
void activate(const Product &p, const std::string &label, const fs::path &folder) {
    auto bin = fs::canonical(folder);
    executable(bin, p.exe);
    if (&p == &products[0])
        executable(bin, "nane");
    update([&](Json &j) {
        auto path = utf8(bin);
        auto &installed = j["installed"];
        for (auto it = installed.begin(); it != installed.end();) {
            if (it->at("product") == p.id && it->at("bin") == path)
                it = installed.erase(it);
            else
                ++it;
        }
        installed.push_back({{"product", p.id}, {"label", label}, {"bin", path}});
        j["active"][p.id] = path;
    });
}
static std::string url_component(const std::string &value) {
    std::ostringstream encoded;
    for (unsigned char c : value) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '_' || c == '.')
            encoded << c;
        else
            encoded << '%' << std::uppercase << std::hex << std::setw(2) << std::setfill('0') << int(c);
    }
    return encoded.str();
}
struct Archive {
    mz_zip_archive handle{};
    ~Archive() { mz_zip_reader_end(&handle); }
};
void unpack(const fs::path &zip, const fs::path &dest) {
    // Keep filenames in UTF-8 across both platforms, including the outer archive.
    std::ifstream file(zip, std::ios::binary | std::ios::ate);
    auto size = file.tellg();
    if (size <= 0 || size > std::streamoff(2ULL << 30))
        throw std::runtime_error("Invalid studio archive size.");
    file.seekg(0);
    Archive archive;
    archive.handle.m_pIO_opaque = &file;
    archive.handle.m_pRead = [](void *ctx, mz_uint64 offset, void *dst, size_t n) -> size_t {
        auto &in = *static_cast<std::ifstream *>(ctx);
        in.clear();
        in.seekg(static_cast<std::streamoff>(offset));
        in.read(static_cast<char *>(dst), n);
        return static_cast<size_t>(in.gcount());
    };
    if (!mz_zip_reader_init(&archive.handle, static_cast<mz_uint64>(size), 0))
        throw std::runtime_error("Invalid studio ZIP.");
    const auto target = installation_path(dest);
    std::uint64_t expanded = 0;
    const auto count = mz_zip_reader_get_num_files(&archive.handle);
    if (count > 50000) throw std::runtime_error("Archive contains too many files.");
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&archive.handle); ++i) {
        mz_zip_archive_file_stat st{};
        if (!mz_zip_reader_file_stat(&archive.handle, i, &st))
            throw std::runtime_error("Invalid ZIP entry.");
        if (st.m_uncomp_size > (2ULL << 30) || (expanded += st.m_uncomp_size) > (4ULL << 30))
            throw std::runtime_error("Archive exceeds the installation size limit.");
        if (mz_zip_reader_get_filename(&archive.handle, i, nullptr, 0) != std::strlen(st.m_filename) + 1 ||
            std::strchr(st.m_filename, '\\') || ((st.m_external_attr >> 16) & 0170000) == 0120000)
            throw std::runtime_error("Unsupported archive entry.");
        auto rel = from_utf8(st.m_filename);
        if (rel.empty() || rel.has_root_path() ||
            std::find(rel.begin(), rel.end(), fs::path("..")) != rel.end() ||
            std::string(st.m_filename).find(':') != std::string::npos)
            throw std::runtime_error("Invalid studio asset path.");
        auto path = (target / rel).make_preferred();
        if (st.m_is_directory) {
            fs::create_directories(path);
            continue;
        }
        fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);
        auto write = [](void *ctx, mz_uint64, const void *buf, size_t n) -> size_t {
            auto &stream = *static_cast<std::ofstream *>(ctx);
            return stream.write(static_cast<const char *>(buf), n) ? n : 0;
        };
        if (!mz_zip_reader_extract_to_callback(&archive.handle, i, write, &out, 0))
            throw std::runtime_error("Failed to extract " + utf8(rel));
        out.close();
        if (!out)
            throw std::runtime_error("Cannot save " + utf8(path));
    }
}
std::string install(const Product &p, const Tag &tag, const Args &configs, const Progress &progress) {
    if (tag.object.size() != 40 || tag.object.find_first_not_of("0123456789abcdef") != std::string::npos)
        throw std::runtime_error("Invalid tag identity. Refresh tags.");
    if (configs.empty())
        throw std::runtime_error("Select a build configuration.");
    for (auto &c : configs)
        if (c != "Release" && c != "Debug" && c != "ASan")
            throw std::runtime_error("Unknown configuration.");
    Lock lock(std::string(p.id) + "-install");
    auto folder = home() / "versions" / p.id / tag.object.substr(0, 16), source = folder / "source",
         bin = folder / "binary";
    fs::create_directories(folder);
    if (&p != &products[0]) {
        if (!fs::exists(bin)) {
            progress("Checking the tagged studio release...");
            auto archive = folder / "download.zip";
            auto status = run({"curl", "--silent", "--show-error", "--location", "--max-time", "600",
                               "--output", utf8(archive), "--write-out", "%{http_code}",
                               repo(p) + "/releases/download/" + url_component(tag.name) + "/" + p.id +
                                   "-windows-x64.zip"});
            if (status == "200") {
                auto stage = folder / "binary.partial";
                fs::remove_all(stage);
                fs::create_directories(stage);
                try {
                    unpack(archive, stage);
                    executable(stage, p.exe);
                    fs::rename(stage, bin);
                } catch (...) {
                    fs::remove_all(stage);
                    fs::remove(archive);
                    throw;
                }
            }
            fs::remove(archive);
            if (status != "404" && status != "200")
                throw std::runtime_error("Studio download returned HTTP " + status);
        }
        if (fs::exists(bin)) {
            activate(p, tag.name, bin);
            return "Studio installed and active.";
        }
    }
    progress("Fetching " + std::string(p.name) + " at " + tag.name + "...");
    fs::create_directories(source);
    run({"git", "init", "--quiet"}, source);
    run({"git", "fetch", "--depth=1", "--no-tags", repo(p) + ".git", "refs/tags/" + tag.name}, source);
    if (run({"git", "rev-parse", "FETCH_HEAD"}, source) != tag.object)
        throw std::runtime_error("Tag changed. Refresh and retry.");
    run({"git", "checkout", "--quiet", "--detach", "FETCH_HEAD"}, source);
#ifdef _WIN32
    for (const auto &config : configs) {
        auto log = folder / ("build-" + config + ".log");
        progress("Building " + std::string(p.name) + " (" + config + "). Log: " + utf8(log));
        std::vector<std::pair<std::string, std::string>> env;
        if (envpath("NANE_DEPENDENCY_CACHE").empty())
            env.emplace_back("NANE_DEPENDENCY_CACHE", utf8(home() / "deps"));
        if (&p != &products[0]) {
            auto sdk = envpath("NaneTools_DIR");
            if (sdk.empty())
                sdk = envpath("LOCALAPPDATA") / "nane/SDK/windows-release/cmake";
            if (!fs::exists(sdk / "NaneToolsConfig.cmake")) {
                auto active = read_state().at("active").value("nane", std::string{});
                if (active.empty())
                    throw std::runtime_error(
                        "Install a Release engine or set NaneTools_DIR to its tools SDK.");
                auto tree = from_utf8(active).parent_path().parent_path() / "windows-release";
                run({"cmake", "--install", utf8(tree), "--component", "NaneTools", "--prefix",
                     utf8(folder / "sdk")},
                    source, log);
                sdk = folder / "sdk/cmake";
            }
            env.emplace_back("NaneTools_DIR", utf8(sdk));
        }
        run({"cmd.exe", "/d", "/c", "scripts\\build_windows.cmd", config}, source, log, env);
        const std::string tree = config == "ASan" ? "asan" : config == "Debug" ? "debug" : "release";
        activate(p, tag.name + " / " + config, source / "build" / ("windows-" + tree) / "bin");
    }
    return "Installed and active.";
#else
    if (&p == &products[0] && fs::is_regular_file(source / "scripts/build_linux.sh")) {
        progress("Building the Linux Release engine...");
        run({"bash", "scripts/build_linux.sh", "Release"}, source, folder / "build.log");
        activate(p, tag.name + " / Release", source / "build/linux-release/bin");
        return "Installed and active.";
    }
    update([&](Json &j) {
        Json row = {{"product", p.id}, {"label", tag.name}, {"path", utf8(source)}};
        auto &entries = j["sources"];
        if (std::find(entries.begin(), entries.end(), row) == entries.end())
            entries.push_back(row);
    });
    return "Source downloaded to " + utf8(source) + ". This tag builds on Windows.";
#endif
}
void launch(const Product &p, const fs::path &project, bool game, const std::vector<std::string> &options) {
    const auto bin = read_state().at("active").value(p.id, std::string{});
    if (bin.empty())
        throw std::runtime_error("Choose an installation in Engines and studios.");
    auto exe = executable(from_utf8(bin), game ? "nane" : p.exe);
    Args args{utf8(exe)};
    auto path = utf8(project);
#ifndef _WIN32
    if (exe.extension() == ".exe") {
        args.insert(args.begin(), "wine");
        if (!project.empty()) {
            std::replace(path.begin(), path.end(), '/', '\\');
            path = "Z:" + path;
        }
    }
#endif
    if (&p == &products[0] && !project.empty()) {
        args.push_back("--project");
        args.push_back(path);
    }
    args.insert(args.end(), options.begin(), options.end());
    run(args, project.empty() ? exe.parent_path() : project, {}, {}, true);
}
std::optional<int> cli(int argc, char **argv) {
    if (argc < 2)
        return {};
    if (auto result = releases::cli(argc, argv)) return result;
    const std::string cmd = argv[1];
    if (cmd == "--version") {
        std::cout << "nane Launcher " << NANE_LAUNCHER_VERSION << '\n';
        return 0;
    }
    if (cmd != "--catalog-tags" && cmd != "--catalog-install" && cmd != "--catalog-attach")
        return {};
    if (argc < 3)
        throw std::runtime_error("Specify nane, nane-character or nane-vegetation.");
    auto it = std::find_if(std::begin(products), std::end(products),
                           [&](auto &p) { return p.id == std::string(argv[2]); });
    if (it == std::end(products))
        throw std::runtime_error("Unknown product.");
    if (cmd == "--catalog-attach") {
        if (argc != 4)
            throw std::runtime_error("Specify a bin directory.");
        activate(*it, "Local", from_utf8(argv[3]));
        return 0;
    }
    auto rows = tags(*it);
    if (cmd == "--catalog-tags") {
        for (auto &row : rows)
            std::cout << row.name << '\n';
        return 0;
    }
    if (argc < 4)
        throw std::runtime_error("Specify a tag.");
    auto tag = std::find_if(rows.begin(), rows.end(), [&](auto &row) { return row.name == argv[3]; });
    if (tag == rows.end())
        throw std::runtime_error("Tag not found.");
    Args configs = argc > 4 && it == products ? Args(argv + 4, argv + argc) : Args{"Release"};
    std::cout << install(*it, *tag, configs, [](auto &s) { std::cerr << s << '\n'; }) << '\n';
    return 0;
}
} // namespace catalog
