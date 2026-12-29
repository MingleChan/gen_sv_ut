#pragma once
#include "core/model.hpp"
#include <functional>
#include <stdexcept>

namespace svut {

struct ParseOptions {
    std::string top_module, clk_override, rst_override, rst_pol_override;
    std::vector<std::filesystem::path> include_dirs;
    std::vector<std::string> defines;
    // Deliver warnings in source order, even if a later error aborts parsing.
    std::function<void(const std::string&)> warn;
    // Optional exact dependency observer. Legacy parsing stays permissive;
    // canonical IR imports require all actually consumed includes.
    std::function<void(const std::filesystem::path&)> dependency;
    bool strict_includes=false;
};

class ParseError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Each call creates an independent macro table. Include files share it with the root.
std::string preprocess(const std::filesystem::path& file, const ParseOptions& options = {});
DutInfo parse_file(const std::filesystem::path& file, const ParseOptions& options = {});

} // namespace svut
