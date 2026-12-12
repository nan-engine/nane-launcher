#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>

int main(int argc, char **argv) {
    namespace fs = std::filesystem;
    if (fs::path(argv[0]).stem() == "curl") {
        for (int i = 1; i + 1 < argc; ++i) {
            if (std::string_view(argv[i]) == "--output") {
                fs::copy_file(std::getenv("NANE_TEST_ARCHIVE"), fs::u8path(argv[i + 1]));
                return 0;
            }
        }
        std::cout << std::ifstream(std::getenv("NANE_TEST_API")).rdbuf();
    } else if (argc == 2 && std::string_view(argv[1]) == "--version") {
        std::cout << "nane Launcher " FIXTURE_VERSION "\n";
    } else {
        std::ofstream(std::getenv("NANE_TEST_RESTARTED")) << "started\n";
    }
    return 0;
}
