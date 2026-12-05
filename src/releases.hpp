#pragma once
#include "catalog.hpp"
#include <array>
namespace releases {
struct Release {
    std::string tag, asset, url, digest;
    std::uint64_t size;
};
inline constexpr const char *platform =
#ifdef _WIN32
    "windows-x64";
#else
    "linux-x86_64";
#endif
std::vector<Release> list(bool launcher);
std::string install_engine(const Release &release);
void prepare_update(const Release &release);
std::optional<int> cli(int argc, char **argv);
} // namespace releases
