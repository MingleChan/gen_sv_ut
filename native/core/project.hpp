#pragma once
#include "core/generator.hpp"

namespace svut {
struct Checklist {
    std::vector<std::string> required, optional;
};

std::string sha256(std::string_view bytes);
Checklist collect_todos(const Files& files);
std::string state_json(const DutInfo& dut, const std::string& created, const Files& files);
void publish_new(const std::filesystem::path& root, const Files& files, const std::string& state);
} // namespace svut
