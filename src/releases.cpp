#include "releases.hpp"
#include "installation_path.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <random>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#else
#include <unistd.h>
#endif

namespace releases {
using namespace catalog;
namespace {
using Version = std::array<unsigned, 3>;
std::optional<Version> version(std::string_view tag) {
    if (tag.starts_with('v'))
        tag.remove_prefix(1);
    Version result{};
    for (std::size_t i = 0; i < result.size(); ++i) {
        const auto end = tag.find('.');
        const auto word = tag.substr(0, end);
        if (word.empty() || (word.size() > 1 && word.front() == '0'))
            return {};
        const auto [next, ec] = std::from_chars(word.data(), word.data() + word.size(), result[i]);
        if (ec != std::errc{} || next != word.data() + word.size())
            return {};
        if (i == 2)
            return end == tag.npos ? std::optional(result) : std::nullopt;
        if (end == tag.npos)
            return {};
        tag.remove_prefix(end + 1);
    }
    return {};
}
#ifdef _WIN32
constexpr auto suffix = ".exe";
#else
constexpr auto suffix = "";
#endif
std::string launcher_name() {
#ifdef _WIN32
    return "nane_launcher.exe";
#else
    return "nane-launcher";
#endif
}
struct Stage {
    fs::path path;
    explicit Stage(const fs::path &parent) {
        fs::create_directories(parent);
        std::random_device random;
        for (unsigned attempt = 0; attempt < 20; ++attempt) {
            auto p = parent / (".nane-stage-" + std::to_string(random()) + "-" + std::to_string(random()));
            if (fs::create_directory(p)) {
                path = p;
                return;
            }
        }
        throw std::runtime_error("Cannot create a staging directory.");
    }
    Stage(const Stage &) = delete;
    ~Stage() {
        if (!path.empty()) {
            std::error_code ec;
            fs::remove_all(installation_path(path), ec);
        }
    }
};
std::string sha256(const fs::path &path) {
#ifdef _WIN32
    struct Provider {
        BCRYPT_ALG_HANDLE h{};
        ~Provider() {
            if (h)
                BCryptCloseAlgorithmProvider(h, 0);
        }
    } provider;
    struct Hash {
        BCRYPT_HASH_HANDLE h{};
        ~Hash() {
            if (h)
                BCryptDestroyHash(h);
        }
    } hash;
    auto check = [](NTSTATUS status) {
        if (status < 0)
            throw std::runtime_error("Windows SHA-256 failed.");
    };
    check(BCryptOpenAlgorithmProvider(&provider.h, BCRYPT_SHA256_ALGORITHM, nullptr, 0));
    check(BCryptCreateHash(provider.h, &hash.h, nullptr, 0, nullptr, 0, 0));
    std::ifstream src(path, std::ios::binary);
    std::array<unsigned char, 65536> buffer{};
    while (src) {
        src.read(reinterpret_cast<char *>(buffer.data()), buffer.size());
        if (src.gcount())
            check(BCryptHashData(hash.h, buffer.data(), static_cast<ULONG>(src.gcount()), 0));
    }
    if (!src.eof())
        throw std::runtime_error("Cannot read downloaded archive.");
    std::array<unsigned char, 32> digest{};
    check(BCryptFinishHash(hash.h, digest.data(), static_cast<ULONG>(digest.size()), 0));
    static constexpr char digits[] = "0123456789abcdef";
    std::string text;
    for (auto byte : digest) {
        text += digits[byte >> 4];
        text += digits[byte & 15];
    }
    return text;
#else
    return run({"sha256sum", "--", "asset.zip"}, path.parent_path()).substr(0, 64);
#endif
}
std::vector<std::string> curl_args() {
    return {"curl",
            "--fail",
            "--silent",
            "--show-error",
            "--location",
            "--proto",
            "=https",
            "--proto-redir",
            "=https",
            "--connect-timeout",
            "15",
            "--retry",
            "2",
            "--max-time",
            "600",
            "--user-agent",
            "nane-launcher/" NANE_LAUNCHER_VERSION};
}
void mark_program(const fs::path &file) {
    if (!fs::is_regular_file(file))
        throw std::runtime_error("Release is missing " + utf8(file.filename()));
#ifndef _WIN32
    fs::permissions(file, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                    fs::perm_options::add);
#endif
}
fs::path download(const Release &release, Stage &stage) {
    auto archive = stage.path / "asset.zip";
    auto args = curl_args();
    args.insert(args.end(),
                {"--max-filesize", std::to_string(release.size), "--output", utf8(archive), release.url});
    run(args);
    if (fs::file_size(archive) != release.size || sha256(archive) != release.digest)
        throw std::runtime_error("Downloaded archive does not match the GitHub release digest.");
    auto tree = stage.path / "unpacked";
    fs::create_directory(tree);
    unpack(archive, tree);
    auto root = tree / from_utf8(fs::path(release.asset).stem().string());
    if (!fs::is_directory(root))
        throw std::runtime_error("Release archive has an unexpected layout.");
    fs::remove(archive);
    return root;
}
void validate_engine(const Release &release, const fs::path &bin) {
    const auto info = Json::parse(std::ifstream(bin / "nane-release.json"));
    if (info.value("product", "") != "nane" || info.value("platform", "") != platform ||
        version(info.value("version", "")) != version(release.tag) ||
        info.value("configuration", "") != "Release")
        throw std::runtime_error("Engine version or platform does not match the selected release.");
    for (const auto *name : {"nane", "nane_editor", "nane_icon_tool", "nane_content_cooker",
                             "nane_asset_lod_cooker", "nane_open_level"})
        mark_program(bin / (std::string(name) + suffix));
}
} // namespace
std::vector<Release> list(bool launcher) {
    const std::string product = launcher ? "nane-launcher" : "nane";
    const std::string repo = "nan-engine/" + product;
    std::vector<Release> result;
    for (unsigned page = 1;; ++page) {
        auto args = curl_args();
        args.push_back("https://api.github.com/repos/" + repo +
                       "/releases?per_page=100&page=" + std::to_string(page));
        const auto data = Json::parse(run(args));
        if (!data.is_array())
            throw std::runtime_error("GitHub returned an invalid list of releases.");
        for (const auto &row : data) {
            if (row.at("draft") == true || row.at("prerelease") == true)
                continue;
            auto tag = row.at("tag_name").get<std::string>();
            const auto number = version(tag);
            if (!number || (launcher && *number <= *version(NANE_LAUNCHER_VERSION)))
                continue;
            auto numeric = tag.starts_with('v') ? tag.substr(1) : tag;
            const std::string asset = product + "-" + numeric + "-" + platform + ".zip";
            const auto url = "https://github.com/" + repo + "/releases/download/" + tag + "/" + asset;
            for (const auto &file : row.at("assets")) {
                if (file.at("name") != asset || file.value("state", "") != "uploaded" ||
                    file.at("browser_download_url") != url)
                    continue;
                if (!file.contains("digest") || !file.at("digest").is_string())
                    continue;
                const auto digest = file.at("digest").get<std::string>();
                const auto size = file.at("size").get<std::uint64_t>();
                if (!digest.starts_with("sha256:") || digest.size() != 71 ||
                    digest.find_first_not_of("0123456789abcdef", 7) != digest.npos || !size ||
                    size > (2ULL << 30))
                    continue;
                result.push_back({tag, asset, url, digest.substr(7), size});
                break;
            }
        }
        if (data.size() < 100)
            break;
    }
    std::sort(result.begin(), result.end(),
              [](const Release &a, const Release &b) { return version(a.tag) > version(b.tag); });
    return result;
}
std::string install_engine(const Release &release) {
    const auto parent = home() / "versions" / "nane" / "releases";
    const auto installed = parent / (release.tag + "-" + platform + "-" + release.digest.substr(0, 12));
    if (!fs::exists(installed)) {
        Stage stage(parent);
        const auto root = download(release, stage);
        validate_engine(release, root / "bin");
        std::error_code ec;
        fs::rename(root, installed, ec);
        if (ec && !fs::is_directory(installed))
            throw fs::filesystem_error("Cannot publish engine", installed, ec);
    }
    validate_engine(release, installed / "bin");
    activate(products[0], release.tag + " / Release", installed / "bin");
    return "Installed and activated nane " + release.tag + ".";
}
void prepare_update(const Release &release) {
    if (version(release.tag) <= version(NANE_LAUNCHER_VERSION))
        throw std::runtime_error("Choose a newer release.");
    const auto root = fs::canonical(from_utf8(SDL_GetBasePath()));
    if (!fs::is_regular_file(root / "launcher-files.txt") || !fs::is_regular_file(root / launcher_name()))
        throw std::runtime_error("Updates require an extracted launcher release.");
    Stage stage(root);
    const auto payload = download(release, stage);
    const auto launcher = payload / launcher_name();
    const auto updater = std::string("nane_updater") + suffix;
    mark_program(launcher);
    mark_program(payload / updater);
    if (!fs::is_regular_file(payload / "launcher-files.txt") ||
        run({utf8(launcher), "--version"}, payload) !=
            "nane Launcher " + (release.tag.starts_with('v') ? release.tag.substr(1) : release.tag))
        throw std::runtime_error("Downloaded launcher failed its version check.");
    // Run the installed helper, outside the files it will replace.
    const auto helper_dir = home() / "updaters" / NANE_LAUNCHER_VERSION;
    fs::create_directories(helper_dir);
    const auto helper = helper_dir / updater;
    std::error_code ec;
    if (!fs::copy_file(root / updater, helper, fs::copy_options::skip_existing, ec) && ec)
        throw fs::filesystem_error("Cannot stage launcher updater", helper, ec);
    mark_program(helper);
#ifdef _WIN32
    auto pid = GetCurrentProcessId();
#else
    auto pid = getpid();
#endif
    run({utf8(helper), std::to_string(pid), utf8(root), utf8(stage.path), utf8(payload)}, helper_dir, {}, {},
        true);
    stage.path.clear();
}
std::optional<int> cli(int argc, char **argv) {
    if (argc < 2)
        return {};
    const std::string cmd = argv[1];
    const bool updates = cmd == "--launcher-updates" || cmd == "--launcher-update";
    if (!updates && cmd != "--engine-releases" && cmd != "--engine-install")
        return {};
    const auto rows = list(updates);
    if (cmd == "--launcher-updates" || cmd == "--engine-releases") {
        for (const auto &r : rows)
            std::cout << r.tag << '\n';
        return 0;
    }
    if (argc != 3)
        throw std::runtime_error("Specify a release version.");
    for (const auto &r : rows)
        if (r.tag == argv[2]) {
            if (updates)
                prepare_update(r);
            else
                std::cout << install_engine(r) << '\n';
            return 0;
        }
    throw std::runtime_error("No matching release archive for this platform.");
}
} // namespace releases
