#pragma once
#include "core/project_ir.hpp"
#include "core/scenario.hpp"
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
namespace svut::scenarios {
inline constexpr unsigned max_word_bits=4096;
inline constexpr unsigned max_cycles=65536;
inline constexpr char layout_name[]="scenario.layout.json";
inline constexpr char source_name[]="scenario.stim";
inline constexpr char memh_name[]="scenario.memh";
inline constexpr char program_name[]="scenario.program.memh";
struct Field {
    std::string name,port_id,role;
    unsigned width=0,offset=0;
    bool signed_value=false;
};
// Transient editor metadata. It is deliberately not serialized: a scenario
// artifact remains byte-identical to the existing CLI contract.
struct Port {std::string id,name,direction;unsigned width=0;};
struct Origin {unsigned line=0,first=0,count=0;bool expanded=false;};
struct Binding {ir::Json layout;std::vector<Field> inputs;unsigned width=0;std::string response_valid;std::vector<std::string> cancellation_pins;std::vector<Port> ports;};
struct Bundle {ir::Json layout;std::string source,memh,program;std::vector<Origin> origins;std::vector<Port> ports;};
scenario::Word literal_bits(std::string_view literal,const Field& field);
Binding binding(const std::filesystem::path& project);
Bundle compile(const std::filesystem::path& project,std::string_view source,std::string_view seed="1");
Bundle import_table(const std::filesystem::path& project,std::string_view source,bool csv,std::string_view mapping={},std::string_view seed="1");
void publish(const std::filesystem::path& directory,const Bundle& product);
Bundle verify(const std::filesystem::path& project,const std::filesystem::path& directory);
int cli(const std::vector<std::string>& args);
}
