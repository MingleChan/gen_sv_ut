#include "core/output_beats.hpp"
#include "core/project.hpp"
#include "core/elastic_protocol.hpp"
#include "core/auxiliary_ir.hpp"
#include <charconv>
#include <cctype>
#include <climits>
#include <stdexcept>
#include <vector>
namespace svut::ir::output_beats {
namespace {
using J=Json;
using V=std::string_view;
struct Token {std::size_t begin,end; int value;};
std::vector<Token> tokens(V text) {
    const auto sep=[](char c){return c==','||std::isspace(static_cast<unsigned char>(c));};
    std::vector<Token> result;
    for(std::size_t i=0;i<text.size();) {
        if(sep(text[i])){++i;continue;}
        auto begin=i;while(i<text.size()&&!sep(text[i]))++i;
        int value=0;auto t=text.substr(begin,i-begin);
        const auto parsed=std::from_chars(t.data(),t.data()+t.size(),value);
        if(t.find_first_not_of("0123456789")!=V::npos ||
           parsed.ec!=std::errc{} || parsed.ptr!=t.data()+t.size())
            throw std::runtime_error("output latency must be a nonnegative decimal int");
        result.push_back({begin,i,value});
    }
    if(result.empty())result.push_back({0,0,0});
    return result;
}
const J* channel_for(const J& doc,const J& instruction) {
    if(!instruction.contains("configuration")||instruction.value("opaque",false))return nullptr;
    const J* matched=nullptr;
    for(const auto& channel:doc.at("channels")) {
        if(channel.value("mode","")!="fixed_latency")continue;
        for(const auto& id:channel.value("instruction_ids",J::array()))
            if(id==instruction.at("id")) {
                if(matched)return nullptr; // ambiguous fixed-channel binding
                matched=&channel;
            }
    }
    return matched;
}
std::string beat_id(const J& instruction,const J& channel,std::size_t ordinal) {
    // Stable across project rename/move and schedule modifications. Existing
    // channel and instruction IDs each already carry the project identity.
    return "beat-"+sha256(J::array({channel.at("id"),instruction.at("id"),ordinal}).dump()).substr(0,24);
}
}
Json derive(const Json& doc,const Json& instruction) {
    const auto* channel=channel_for(doc,instruction);
    if(!channel)return J::array();
    const auto& cfg=instruction.at("configuration");
    std::vector<Token> lat;
    try {lat=tokens(cfg.value("lat",std::string{}));}
    catch(const std::exception&) {return J::array();} // legacy nonliteral expression: read-only
    auto result=J::array();
    for(std::size_t i=0;i<lat.size();++i)
        result.push_back({{"channel_id",channel->at("id")},{"ordinal",i},{"id",beat_id(instruction,*channel,i)}});
    return result;
}
void reflect(Json& doc) {
    for(auto& instruction:doc.at("instructions")) {
        auto derived=derive(doc,instruction);
        if(derived.empty())instruction.erase("output_beats");
        else instruction["output_beats"]=std::move(derived);
    }
}
void validate(const Json& doc,V source) {
    // Existing schema-minor-zero files may omit this additive derived
    // metadata. A present record is never authoritative or independently
    // writable; require its exact canonical identities/order.
    std::size_t i=0;
    for(const auto& instruction:doc.at("instructions")) {
        const auto path="/instructions/"+std::to_string(i++)+"/output_beats";
        if(!instruction.contains("output_beats"))continue;
        try {
            const auto expected=derive(doc,instruction);
            if(!expected.empty()&&instruction.at("output_beats")==expected)continue;
        } catch(const std::exception& e) {
            throw std::runtime_error(std::string(source)+":"+path+": "+e.what());
        }
        throw std::runtime_error(std::string(source)+":"+path+": inconsistent fixed-latency beat identity or ordinal");
    }
}
Json editable(const Json& doc) {
    auto result=J::object();
    if(doc.at("schema_minor")!=0||elastic::enabled(doc)||aux_ir::active(doc))return result;
    // Only a parsed fixed source declaration is available for this editor;
    // unrelated, unresolved or opaque generated channels never become editable.
    for(const auto& instruction:doc.at("instructions")) {
        const auto* channel=channel_for(doc,instruction);
        if(!channel||channel->value("opaque",true))continue;
        const auto derived=derive(doc,instruction);
        if(derived.empty())continue;
        result[instruction.at("name").get<std::string>()]={{"instruction_id",instruction.at("id")},
            {"configuration",instruction.at("configuration")},{"output_beats",derived}};
    }
    return result;
}
std::string replace_latency(V current,std::size_t ordinal,int target) {
    if(target<0)throw std::runtime_error("negative output latency");
    const auto parts=tokens(current);
    if(ordinal>=parts.size())throw std::runtime_error("unknown output beat ordinal");
    const auto part=parts[ordinal];
    if(part.value==target)return std::string(current);
    auto result=std::string(current);
    result.replace(part.begin,part.end-part.begin,std::to_string(target));
    return result;
}
}
