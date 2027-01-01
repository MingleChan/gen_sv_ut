#pragma once
#include "core/parser.hpp"
#include "core/project_ir.hpp"
namespace svut::ir {
struct InputOrigin {
    std::filesystem::path file;
    std::size_t line=0;
};
struct Inputs {
    std::vector<std::filesystem::path> sources, lists, headers;
    ParseOptions options;
    std::map<std::filesystem::path,std::string> fingerprints;
    std::filesystem::path top_file;
    // Original source/list token location, where actually observed.
    std::map<std::filesystem::path,InputOrigin> origins;
    // Keep the import spelling for links, including directory components.
    std::map<std::filesystem::path,std::filesystem::path> links;
    void verify() const;
};
Inputs discover(const std::filesystem::path& root,const ParseOptions& options,
                const std::filesystem::path& invocation_base={},
                bool require_explicit_top=true);
DutInfo elaborate(const Inputs& inputs,const std::string& edge,const std::map<std::string,std::string>& overrides={});
}
