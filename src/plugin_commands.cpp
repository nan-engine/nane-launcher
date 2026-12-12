#include "plugin_commands.hpp"
#include "plugin_manager.hpp"
#include "catalog.hpp"
#include "runtime_assets.hpp"

#include <iostream>

namespace nane {
using plugins::Json;

void publish_plugin_registry() {
    const auto target = plugins::registry_path();
    const auto catalog = plugins::read_json(executable_directory().value() / "resources/plugins.json");
    if (std::filesystem::is_regular_file(target)) {
        try {
            if (plugins::read_json(target) == catalog) return;
        } catch (const std::exception&) {
            // Replace an incomplete copy from the launcher's installed resources.
        }
    }
    plugins::write_json(target, catalog);
}

namespace {
Json dispatch(const plugins::Context& ctx, const Json& request) {
    const auto method = request.at("method").get<std::string>();
    if (method == "initialize") {
        auto protocol = request.at("params").value("protocolVersion", "");
        if (protocol != "2024-11-05" && protocol != "2025-03-26" && protocol != "2025-06-18")
            protocol = "2025-11-25";
        return Json{{"protocolVersion", protocol},
                    {"capabilities", {{"tools", Json::object()}}},
                    {"serverInfo", {{"name", "nane-launcher-plugins"}, {"version", NANE_LAUNCHER_VERSION}}}};
    }
    if (method == "ping") return Json::object();
    if (method == "tools/list") return Json{{"tools", Json::array({plugins::tool_schema()})}};
    if (method != "tools/call" || request.at("params").at("name") != "project.plugins")
        throw std::invalid_argument("Unknown method or tool");
    try {
        const auto data = plugins::manage(ctx, request.at("params").at("arguments"));
        return Json{{"structuredContent", data},
                    {"content", Json::array({Json{{"type", "text"}, {"text", data.dump()}}})}};
    } catch (const std::exception& e) {
        return Json{{"isError", true}, {"content", Json::array({Json{{"type", "text"}, {"text", e.what()}}})}};
    }
}

int serve(const plugins::Context& ctx) {
    std::string line;
    while (std::getline(std::cin, line)) {
        Json reply{{"jsonrpc", "2.0"}, {"id", nullptr}};
        try {
            if (line.size() > 1024 * 1024) throw std::invalid_argument("Request too large");
            const auto request = Json::parse(line);
            if (!request.contains("id")) continue;
            reply["id"] = request.at("id");
            reply["result"] = dispatch(ctx, request);
        } catch (const std::exception& e) {
            reply["error"] = {{"code", -32600}, {"message", e.what()}};
        }
        std::cout << reply.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n' << std::flush;
    }
    return 0;
}
} // namespace

std::optional<int> plugin_commands(int argc, char** argv, const std::filesystem::path& bin) {
    if (argc < 2) return {};
    const std::string_view option = argv[1];
    if (option != "--plugins" && option != "--plugins-mcp") return {};
    if (argc < 3) throw std::invalid_argument("Supply a project directory");
    const plugins::Context ctx{std::filesystem::canonical(catalog::from_utf8(argv[2])), bin};
    if (option == "--plugins-mcp") return serve(ctx);
    Json request{{"action", argc > 3 ? argv[3] : "list"}};
    for (int i = 4; i < argc; ++i) {
        const std::string_view key = argv[i];
        if (key == "--trust")
            request["trust"] = true;
        else if ((key == "--url" || key == "--version" || key == "--id" || key == "--directory") && i + 1 < argc)
            request[std::string(key.substr(2))] = argv[++i];
        else
            throw std::invalid_argument("Expected --directory PATH, --id ID, --url URL, --version VERSION or --trust");
    }
    std::cout << plugins::manage(ctx, request).dump(2) << '\n';
    return 0;
}
} // namespace nane
