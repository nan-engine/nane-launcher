#pragma once
#include <filesystem>

namespace catalog {
// Windows staging adds the archive root and version to already deep user directories.
inline std::filesystem::path installation_path(const std::filesystem::path& path) {
#ifdef _WIN32
    auto value = std::filesystem::absolute(path).lexically_normal().make_preferred().native();
    if (value.starts_with(LR"(\\?\)")) return value;
    if (value.starts_with(LR"(\\)")) return LR"(\\?\UNC\)" + value.substr(2);
    return LR"(\\?\)" + value;
#else
    return path;
#endif
}
}
