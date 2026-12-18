// Toolchain smoke test only. No product code or GUI dependencies.
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <span>
#include <string>
#include <thread>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const std::filesystem::path path(argv[1]);
    std::string name;
    std::thread worker([&] { name = path.lexically_normal().filename().string(); });
    worker.join();
    const std::span<const char> bytes(name);
    if (!name.ends_with(".sv") || std::ranges::count(bytes, '.') != 1) return 1;
    std::cout << name << '\n';
}
