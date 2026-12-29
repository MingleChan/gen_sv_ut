#pragma once
#include "core/parser.hpp"
#include "core/project_ir.hpp"
namespace svut::ir {
struct Inputs {
    std::vector<std::filesystem::path> sources, lists, headers;
    ParseOptions options;
    std::map<std::filesystem::path,std::string> fingerprints;
    std::filesystem::path top_file;
    void verify() const;
};
Inputs discover(const std::filesystem::path& root,const ParseOptions& options,
                const std::filesystem::path& invocation_base={});
DutInfo elaborate(const Inputs& inputs,const std::string& edge,const std::map<std::string,std::string>& overrides={});
}
