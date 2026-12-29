#pragma once
#include "sim/event_values.hpp"
#include <map>
#include <string>
#include <string_view>
#include <vector>
namespace svut::bitfield {
inline constexpr std::size_t source_limit=1024*1024;
inline constexpr std::size_t descriptor_limit=2*1024*1024;
enum class State {ready,unresolved,unsupported,invalid};
struct Context {
    std::string owner,parameter_identity;
    std::map<std::string,std::int64_t> parameters;
};
struct Field {
    bool operator==(const Field&) const=default;
    std::string name,type;
    unsigned msb=0,lsb=0;
    std::int64_t decl_left=0,decl_right=0;
    bool is_signed=false;
};
struct ManualField {std::string name;unsigned msb=0,lsb=0;bool is_signed=false;};
struct Descriptor {
    State state=State::invalid;
    unsigned width=0;
    std::string mode,target,raw,reason,type_digest,parameter_digest;
    std::vector<Field> fields;
};
Descriptor parse_sv(std::string_view raw,std::string_view target,const Context&);
struct TypeInventory {State state=State::invalid;std::vector<std::string> names;std::string reason;};
TypeInventory sv_types(std::string_view raw,const Context&);
Descriptor manual_descriptor(unsigned width,const std::vector<ManualField>&,const Context&);
std::string export_descriptor(const Descriptor&);
Descriptor import_descriptor(std::string_view bytes,const Context&,std::string_view current_source);
std::int64_t decl_index(const Field&,unsigned physical_bit);
struct DecodedField {Field field;event_values::Analysis analysis;};
struct Decoded {
    State state=State::invalid;
    std::string reason;
    event_values::Source source;
    std::vector<DecodedField> fields;
};
Decoded decode(const Descriptor&,const event_values::Analysis&);
const DecodedField* field_at(const Decoded&,unsigned physical_bit);
}
