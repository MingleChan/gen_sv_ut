#include "core/fixed_point.hpp"
#include "core/golden_binding.hpp"
#include "core/generic_scenario.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <map>
#include <tuple>
#include <set>
#include <sstream>
#include <stdexcept>
namespace svut::fixed_point {
namespace {
using std::string;
namespace fs=std::filesystem;
[[noreturn]] void bad(const string& s){throw std::invalid_argument(s);}
string read(const fs::path& p){
    if(!fs::is_regular_file(p)||fs::file_size(p)>16u*1024u*1024u)bad("missing or oversized fixed-point declaration/vector file");
    const auto before=sha256_file(p);
    std::ifstream in(p,std::ios::binary);if(!in)bad("cannot read fixed-point input");
    string bytes{std::istreambuf_iterator<char>(in),{}};
    if(in.bad()||bytes.size()>16u*1024u*1024u||sha256(bytes)!=before||sha256_file(p)!=before)
        bad("fixed-point input changed while reading");
    return bytes;
}
J json(const string& path){return ir::parse(read(sv::path_from_utf8(path)),path);}
void keys(const J& row,std::initializer_list<const char*> expected,const string& at){
    if(!row.is_object()||row.size()!=expected.size())bad(at+" missing / unknown fields");
    for(auto k:expected)if(!row.contains(k))bad(at+" missing "+k);
}
std::uint64_t decimal(const J& j,const string& label){
    if(!j.is_string())bad(label+" must be an exact decimal string");
    const auto& s=j.get_ref<const string&>();std::uint64_t n=0;
    auto p=std::from_chars(s.data(),s.data()+s.size(),n);
    if(s.empty()||p.ec!=std::errc{}||p.ptr!=s.data()+s.size()||(s.size()>1&&s.front()=='0'))
        bad(label+" must be canonical unsigned 64-bit decimal");
    return n;
}
string raw_field(const string& word,unsigned offset,unsigned width){
    if(!width||offset+width>word.size()*4)bad("scene field outside verified packed word");
    string bits(width,'0');
    for(unsigned i=0;i<width;++i){
        const auto bit=offset+i;const char c=word[word.size()-1-bit/4];
        const auto n=c>='0'&&c<='9'?unsigned(c-'0'):c>='a'&&c<='f'?unsigned(c-'a'+10):99u;
        if(n>15)bad("nonhex scene word");
        bits[width-1-i]=((n>>(bit%4))&1u)?'1':'0';
    }
    return bits;
}
const J& one(const J& rows,const char* key,const J& value){
    const auto it=std::find_if(rows.begin(),rows.end(),[&](const auto& x){return x.at(key)==value;});
    if(it==rows.end())bad("unknown canonical "+string(key));
    if(std::find_if(it+1,rows.end(),[&](const auto& x){return x.at(key)==value;})!=rows.end())bad("ambiguous canonical "+string(key));
    return *it;
}
J artifact(const fs::path& project,const fs::path& bundle,const J& spec,const J& vectors){
    keys(vectors,{"schema","parameter_set_id","channel_id","field","port_id","operand_ports","rows"},"fixed-point scene input declaration");
    if(vectors.at("schema")!="svut.fixed-point.scene-input.v1")bad("wrong fixed-point scene input schema");
    const auto proof=golden::binding(project,bundle);const auto scene=scenarios::verify(project,bundle);
    const auto doc=ir::load(project);const auto output=output_format(spec);
    const auto operands=operand_formats(spec);const auto& mapping=vectors.at("operand_ports");
    if(vectors.at("parameter_set_id")!=proof.at("parameter_set_id"))bad("wrong active parameter group");
    const auto& port=one(proof.at("ports"),"port_id",vectors.at("port_id"));
    if(port.at("field")!=vectors.at("field")||port.at("width")!=output.width||port.at("signed")!=true)
        bad("output must be the canonical signed packed port with exact model width");
    const auto& channel=one(doc.at("channels"),"id",vectors.at("channel_id"));
    if(channel.value("opaque",true))bad("channel binding must be a resolved declaration");
    std::set<string> names{"default"};
    if(channel.at("mode")=="fixed_latency"){
        for(const auto& id:channel.at("instruction_ids"))
            names.insert(one(doc.at("instructions"),"id",id).at("name").get<string>());
    }
    if(!mapping.is_object()||mapping.size()!=operands.size())bad("exact model operand mapping required");
    const auto& fields=scene.layout.at("fields");
    std::map<string,std::pair<unsigned,unsigned>> slices;
    for(const auto& operand:operands){
        const auto name=operand.at("id").get<string>();
        const auto& source=one(fields,"port_id",mapping.at(name));
        if(source.at("role")!="data"||source.at("width")!=operand.at("width")||source.at("signed")!=true)
            bad("operand "+name+" must bind exact-width canonical signed input data");
        slices.emplace(name,std::pair{source.at("offset").get<unsigned>(),source.at("width").get<unsigned>()});
    }
    std::vector<string> words;
    std::istringstream in(scene.memh);for(string word;std::getline(in,word);)words.push_back(std::move(word));
    if(words.size()!=scene.layout.at("total_cycles").get<unsigned>())bad("scene row count mismatch");
    const auto control=[&](const string& role){
        return one(fields,"role",J(role)).at("offset").get<unsigned>();
    };
    const auto active=control("drive_slot"),reset=control("reset_active"),present=control("row_present");
    const auto& rows=vectors.at("rows");
    if(!rows.is_array()||rows.empty()||rows.size()>10000)bad("golden row budget 1..10000");
    std::size_t inputBits=0;
    for(const auto& operand:operands)inputBits+=operand.at("width").get<unsigned>();
    // Bound serialized provenance and arithmetic work. An oversized batch
    // can be partitioned by the caller; never partially publish an artifact.
    if(rows.size()*(inputBits+output.width)>8u*1024u*1024u ||
       rows.size()*spec.at("stages").size()>100000)
        bad("golden arithmetic batch exceeds bounded input/stage work budget");
    auto result=proof;result.erase("ports");
    result["rows"]=J::array();
    J provenance=J::array();
    std::set<std::tuple<string,std::uint64_t,std::uint64_t,std::uint64_t>> unique;
    for(const auto& row:rows){
        keys(row,{"channel","epoch","input_seq","beat","scene_row"},"physical-addressed model input");
        const auto ch=row.at("channel").get<string>();
        const auto e=decimal(row.at("epoch"),"epoch"),seq=decimal(row.at("input_seq"),"input_seq"),beat=decimal(row.at("beat"),"beat");
        auto r=decimal(row.at("scene_row"),"scene_row");
        if(!names.contains(ch)||!unique.emplace(ch,e,seq,beat).second||r>=words.size())bad("unknown channel, repeated key or scene row out of range");
        const auto& word=words.at(static_cast<size_t>(r));
        if(raw_field(word,active,1)!="1"||raw_field(word,reset,1)!="0"||raw_field(word,present,1)!="1")
            bad("golden expected row must refer to an active non-reset scene input");
        J inputs=J::object();
        for(const auto& [name,slice]:slices)inputs[name]=raw_field(word,slice.first,slice.second);
        const auto value=evaluate(spec,inputs);
        if(value.at("status")!="OK")bad("golden arithmetic refused at explicit scene row "+row.at("scene_row").get<string>()+": "+value.at("status").get<string>());
        result["rows"].push_back({{"param_group",proof.at("parameter_set_id")},{"channel",ch},
            {"epoch",row.at("epoch")},{"input_seq",row.at("input_seq")},{"beat",row.at("beat")},
            {"field",port.at("field")},{"port_id",port.at("port_id")},{"width",output.width},{"signed",true},
            {"mask",string(output.width,'1')},{"state","required"},{"expected_bits",value.at("expected")},
            {"waiver_reason",nullptr},{"fixed_point",{{"fraction",output.fraction},{"tolerance",spec.at("tolerance")}}}});
        provenance.push_back({{"key",row},{"inputs",inputs},{"expected",value.at("expected")}});
    }
    // This binds the producing declaration and exact decoded scene input
    // material. Runtime keys are supplied by the user, never predicted from
    // clock/latency; F08 must independently match actual physical keys.
    result["producer"]={{"schema","svut.fixed-point.producer.v1"},{"declaration_sha256",sha256(spec.dump())},
        {"input_mapping_sha256",sha256(J{{"selection",vectors},{"decoded",provenance}}.dump())}};
    // Re-read independent canonical identities before exporting any row.
    if(golden::binding(project,bundle)!=proof)bad("canonical project/scenario changed during golden computation");
    if(result.dump(2).size()>16u*1024u*1024u)bad("golden artifact exceeds bounded serialization budget");
    return result;
}
}
int cli(const std::vector<std::string>& args){
    try{
        if(args.size()==4&&args[1]=="evaluate"){
            const auto result=evaluate(json(args[2]),json(args[3]));
            std::cout<<result.dump(2)<<'\n';return result.at("status")=="OK"?0:1;
        }
        if(args.size()==3&&args[1]=="sv"){
            std::cout<<generate_sv(json(args[2]));return 0;
        }
        if(args.size()==5&&args[1]=="compare"){
            const auto spec=json(args[2]);
            const auto result=compare(output_format(spec),args[3],args[4],spec.at("tolerance"));
            std::cout<<J{{"schema","svut.fixed-point.compare.v1"},{"status",result.status},{"known",result.known},
                {"match",result.match},{"difference_ulp",result.known?J(result.difference_ulp):J(nullptr)},
                {"threshold_ulp",result.threshold_ulp}}.dump(2)<<'\n';
            return result.match?0:1;
        }
        if(args.size()==6&&args[1]=="golden"){
            const auto result=artifact(sv::path_from_utf8(args[2]),sv::path_from_utf8(args[3]),json(args[4]),json(args[5]));
            std::cout<<result.dump(2)<<'\n';return 0;
        }
        bad("Usage: svut fixed-point evaluate DECL INPUTS | compare DECL EXPECTED ACTUAL | sv DECL | golden PROJECT SCENE_BUNDLE DECL INPUT_MAPPING");
    }catch(const std::exception& error){
        std::cout<<J{{"status","INVALID"},{"error",error.what()}}.dump(-1,' ',false,J::error_handler_t::replace)<<'\n';return 2;
    }
}
} // namespace svut::fixed_point
