#include <iostream>
#include <string_view>

int main(int argc, char** argv) {
    const std::string_view arg = argc == 2 ? argv[1] : "";
    if (arg == "--version") {
        std::cout << "gen_sv_ut " SVUT_VERSION "\n";
        return 0;
    }
    if (arg == "--help" || arg == "-h") {
        std::cout << "Usage: gen_sv_ut [--help | --version]\n"
                     "Native preview. Use gen_sv_ut.py for RTL generation and GUI.\n";
        return 0;
    }
    std::cerr << "Unsupported invocation. See gen_sv_ut --help.\n";
    return 2;
}
