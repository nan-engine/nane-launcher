#pragma once
#include <filesystem>
#include <optional>

namespace nane {
void publish_plugin_registry();
std::optional<int> plugin_commands(int argc, char** argv, const std::filesystem::path& bin);
} // namespace nane
