#pragma once
#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

namespace catalog {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Progress = std::function<void(const std::string &)>;
struct Product {
    const char *id;
    const char *name;
    const char *exe;
};
inline constexpr Product products[]{{"nane", "nane Engine", "nane_editor"},
                                    {"nane-character", "Character Studio", "nane_character_studio"},
                                    {"nane-vegetation", "Vegetation Studio", "nane_vegetation_studio"}};
struct Tag {
    std::string name, object;
};
inline fs::path from_utf8(std::string_view text) {
    return fs::path(std::u8string(text.begin(), text.end()));
}
fs::path home();
std::string utf8(const fs::path &path);
Json read_state();
void update(const std::function<void(Json &)> &edit);
std::vector<Tag> tags(const Product &);
void activate(const Product &, const std::string &label, const fs::path &bin);
std::string install(const Product &, const Tag &, const std::vector<std::string> &configs,
                    const Progress &);
void launch(const Product &, const fs::path &project = {}, bool game = false,
            const std::vector<std::string> &options = {});
std::string run(const std::vector<std::string>& args, const fs::path &dir = {}, const fs::path &log = {},
                const std::vector<std::pair<std::string, std::string>>& env = {}, bool detach = false);
void unpack(const fs::path& zip, const fs::path& dest);
std::optional<int> cli(int argc, char **argv);
} // namespace catalog
