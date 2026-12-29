#pragma once
#include "core/project_ir.hpp"
#include "core/generator.hpp"
namespace svut::dpi_model {
using J=ir::Json;
struct File {std::string path,sha256;};
struct Field {std::string id,name;unsigned width=0,offset=0;};
struct Model {
    std::string signature,platform,binding_sha256;
    File library;
    std::vector<File> dependencies;
    std::vector<Field> inputs,outputs;
    unsigned input_bits=0,output_bits=0;
};
bool enabled(const J& doc);
// Strict user declaration to canonical extension. Reads bytes to verify
// their hashes; does not load a library, spawn a process or touch project.
J declaration(const J& doc,const J& config);
void validate(const J& doc,std::string_view source);
void bind(DutInfo&,const J& doc);
J identity(const J& doc);
void verify_files(const J& doc);
std::vector<std::filesystem::path> dependency_paths(const J& doc);
bool protected_path(const J& doc,std::string_view path);
void context(Context&,const DutInfo&);
}
