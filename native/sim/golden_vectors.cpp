#include "sim/golden_vectors.hpp"
#include "core/project_ir.hpp"
#include "core/generic_scenario.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#if __has_include("core/fixed_point.hpp")
#include "core/fixed_point.hpp"
#define SVUT_F08_FIXED_POINT_AVAILABLE 1
#endif
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
namespace svut::golden {
namespace {
namespace fs=std::filesystem;using std::string;using std::string_view;using std::uint64_t;using J=Json;
inline constexpr std::size_t max_vectors_bytes=64*1024*1024,max_capture_bytes=128*1024*1024,max_keys=262144,max_records=3*max_keys;
inline constexpr string_view begin_tag="[SVUT_F08_BEGIN_V1] ",row_tag="[SVUT_F08_ROW_V1] ",end_tag="[SVUT_F08_END_V1] COUNT=";
[[noreturn]] void bad(const string& what){throw std::invalid_argument("F08: "+what);}
bool digest(const string& s){return s.size()==64&&s.find_first_not_of("0123456789abcdef")==s.npos;}
bool token(const string& s){return !s.empty()&&s.size()<=1024&&sv::alpha(s[0])&&std::all_of(s.begin(),s.end(),sv::id_char);}
string field(const J& j,const char* key){
    auto s=j.at(key).get<string>();if(s.empty()||s.size()>4096||s.find_first_of("\r\n")!=s.npos||s.find('\0')!=s.npos)bad("invalid string "+string(key));return s;
}
uint64_t decimal(string_view s){
    uint64_t v=0;auto p=std::from_chars(s.data(),s.data()+s.size(),v);
    if(s.empty()||p.ec!=std::errc{}||p.ptr!=s.data()+s.size())bad("key is not a lossless nonnegative decimal string");
    return v;
}
unsigned width(const J& j){
    if(!j.is_number_unsigned()||!j.get<uint64_t>()||j.get<uint64_t>()>1024)bad("invalid exact packed width");
    return j.get<unsigned>();
}
void allowed_keys(const J& j,const std::set<string>& allowed){
    if(!j.is_object())bad("expected object");
    for(auto it=j.begin();it!=j.end();++it)if(!allowed.contains(it.key()))bad("unknown field "+it.key());
}
Key key(const J& j,const string& group){
    Key k{field(j,"param_group"),field(j,"channel"),field(j,"field"),
          decimal(field(j,"epoch")),decimal(field(j,"input_seq")),decimal(field(j,"beat"))};
    if(k.param_group!=group||!token(k.channel)||!token(k.field)||k.beat>0xffffffffull)
        bad("key does not belong to active parameter/channel/field/beat");
    return k;
}
J key_json(const Key& k){return {{"param_group",k.param_group},{"channel",k.channel},{"epoch",std::to_string(k.epoch)},
    {"input_seq",std::to_string(k.input_seq)},{"beat",std::to_string(k.beat)},{"field",k.field}};}
const J& port_for(const J& ports,const string& name){
    for(const auto& p:ports)if(p.at("field")==J(name))return p;bad("unknown or unsupported canonical output field "+name);
}
void valid_bits(const string& bits,unsigned w,string_view alphabet,string_view why){
    if(bits.size()!=w||bits.find_first_not_of(alphabet)!=bits.npos)bad("invalid "+string(why)+" exact-width bits");
}
string mask_of(const J& j,unsigned w){
    auto mask=field(j,"mask");valid_bits(mask,w,"01","mask");if(mask.find('1')==mask.npos)bad("zero mask cannot excuse obligation");return mask;
}
string reason(const J& j){
    if(j.is_null())return {};
    auto s=j.get<string>();if(s.empty()||s.size()>1024||s.find('\0')!=s.npos||
        std::none_of(s.begin(),s.end(),[](unsigned char c){return c>0x20;}))bad("empty or oversized waiver reason");
    sv::check_utf8(s,"F08 waiver");return s;
}
string reason_hex(const string& reason){
    if(reason.empty())return "-";
    string out;for(unsigned char c:reason){out+="0123456789abcdef"[c>>4];out+="0123456789abcdef"[c&15];}return out;
}
string decode_reason(const string& hex){
    if(hex=="-")return {};
    if(hex.empty()||hex.size()>2048||hex.size()%2)bad("invalid runtime waiver reason");
    string out;for(std::size_t i=0;i<hex.size();i+=2){
        auto a=string_view("0123456789abcdef").find(hex[i]),b=string_view("0123456789abcdef").find(hex[i+1]);
        if(a==string_view::npos||b==string_view::npos)bad("invalid runtime waiver hex");out+=static_cast<char>(a*16+b);
    }
    return reason(J(out));
}
string hex_mask(const string& bits){
    string out;unsigned nib=0,count=0;
    for(auto it=bits.rbegin();it!=bits.rend();++it){
        nib|=unsigned(*it=='1')<<count;if(++count==4){out+="0123456789abcdef"[nib];nib=0;count=0;}
    }
    if(count)out+="0123456789abcdef"[nib];
    while(out.size()>1&&out.back()=='0')out.pop_back();
    std::reverse(out.begin(),out.end());return out;
}
void validate_fixed(const J& f,unsigned w,bool sign,const string& mask){
    allowed_keys(f,{"fraction","tolerance"});
    if(!sign||mask.find('0')!=mask.npos||!f.at("fraction").is_number_unsigned()||f.at("fraction").get<uint64_t>()>=w||!f.at("tolerance").is_object())
        bad("fixed point tolerance requires explicit signed format and full-width mask");
#ifdef SVUT_F08_FIXED_POINT_AVAILABLE
    const auto zeros=string(w,'0');
    (void)fixed_point::compare({w,f.at("fraction").get<unsigned>()},zeros,zeros,f.at("tolerance"));
#else
    bad("F07 fixed point comparison capability unavailable");
#endif
}
string read_file(const fs::path& path,std::size_t limit){
    auto abs=fs::absolute(path).lexically_normal();
    if(!fs::is_regular_file(fs::symlink_status(abs))||fs::canonical(abs)!=abs||fs::file_size(abs)>limit)bad("golden file not canonical or outside bound");
    auto identity=events::file_identity(sv::utf8(abs));std::ifstream in(abs,std::ios::binary);
    if(!in)bad("cannot read golden vectors");
    string data((std::istreambuf_iterator<char>(in)),{});
    if(in.bad()||data.size()>limit||events::file_identity(sv::utf8(abs))!=identity)bad("golden file changed during read");
    return data;
}
struct Registered {
    unsigned width=0;string mask,state,reason;
    bool cancelled=false;
    std::optional<string> actual;
};
using RuleKey=std::tuple<string,uint64_t,string>;
struct MatchResult { bool unknown=false,diff=false;string details; };
MatchResult match_value(const Row& row,const string& actual){
    MatchResult m;valid_bits(actual,row.width,"01xz","actual");
    for(unsigned i=0;i<row.width;++i){
        if(row.mask[i]=='0')continue;
        const char a=actual[i],e=row.bits[i];
        m.unknown|=(a=='x'||a=='z'||e=='x'||e=='z');m.diff|=a!=e;
    }
    if(row.fixed_point&&!m.unknown){
#ifdef SVUT_F08_FIXED_POINT_AVAILABLE
        const auto& f=*row.fixed_point;
        auto cmp=fixed_point::compare({row.width,f.at("fraction").get<unsigned>()},row.bits,actual,f.at("tolerance"));
        m.diff=!cmp.match;m.unknown=!cmp.known;
        m.details=cmp.status+" diff_ulp="+cmp.difference_ulp+" threshold_ulp="+cmp.threshold_ulp;
#else
        bad("F07 not linked for declared tolerance");
#endif
    }
    return m;
}
}
Vectors load(const fs::path& project,const fs::path& sceneBundle,const fs::path& vectorFile){
    Vectors out;auto identity=binding(project,sceneBundle);out.ports=identity.at("ports");identity.erase("ports");out.identity=identity;
    const auto bytes=read_file(vectorFile,max_vectors_bytes);out.file_sha256=sha256(bytes);
    auto doc=ir::parse(bytes,"F08 offline golden vectors");
    auto supported=std::set<string>{"rows","producer"};
    for(auto it=identity.begin();it!=identity.end();++it){
        supported.insert(it.key());if(!doc.contains(it.key())||doc.at(it.key())!=it.value())bad("golden project/parameter/scene identity mismatch: "+it.key());
    }
    allowed_keys(doc,supported);
    if(doc.contains("producer")){
        auto p=doc.at("producer");allowed_keys(p,{"schema","declaration_sha256","input_mapping_sha256"});
        if(p.at("schema")!="svut.fixed-point.producer.v1"||!digest(field(p,"declaration_sha256"))||!digest(field(p,"input_mapping_sha256")))
            bad("malformed optional fixed-point producer provenance");
    }
    auto group=identity.at("parameter_set_id").get<string>();
    const auto& rows=doc.at("rows");
    if(!rows.is_array()||rows.empty()||rows.size()>max_keys)bad("golden row count outside bound");
    for(const auto& j:rows){
        allowed_keys(j,{"param_group","channel","epoch","input_seq","beat","field","port_id","width","signed","mask",
            "state","expected_bits","waiver_reason","fixed_point"});
        Row r;r.key=key(j,group);r.port_id=field(j,"port_id");r.width=width(j.at("width"));
        if(!j.at("signed").is_boolean())bad("output signedness must be explicit");
        r.signed_value=j.at("signed").get<bool>();r.mask=mask_of(j,r.width);r.state=field(j,"state");r.waiver=reason(j.at("waiver_reason"));
        const auto& p=port_for(out.ports,r.key.field);
        if(p.at("port_id")!=J(r.port_id)||p.at("width")!=r.width||p.at("signed")!=r.signed_value)
            bad("golden stable port id/width/signedness does not match canonical DUT");
        if(r.state=="required"){
            if(!r.waiver.empty())bad("golden cannot waive a required row");
            r.bits=field(j,"expected_bits");valid_bits(r.bits,r.width,"01xz","expected");
            if(j.contains("fixed_point")){validate_fixed(j.at("fixed_point"),r.width,r.signed_value,r.mask);r.fixed_point=j.at("fixed_point");}
        }else if(r.state=="waived"){
            if(r.waiver.empty()||!j.at("expected_bits").is_null()||j.contains("fixed_point"))bad("waiver must explicitly contain reason and no expected/fixed-point value");
        }else bad("golden row must be required or explicitly waived");
        auto rowKey=r.key;
        if(!out.rows.emplace(std::move(rowKey),std::move(r)).second)bad("duplicate six-key golden row");
    }
    return out;
}
CaptureResult compare_capture(const Vectors& vectors,std::istream& log,const std::optional<RunIdentity>& expected,const std::optional<string>& physical_domain,bool physical_fixed,const std::optional<string>& deferred_binding){
    CaptureResult out;
    auto& report=out.report;report={{"schema","svut.golden.capture-result.v1"},{"formal_signoff",false},{"golden_sha256",vectors.file_sha256},
        {"audit","INVALID"},{"issues",J::array()},{"samples",J::array()}};
    std::map<Key,Registered> registered;std::map<RuleKey,audit::Obligation> rules;std::set<Key> used;
    // Retain bounded independent physical head/beat lifecycle keys, not
    // complete event objects. P08 accepts unit beat zero; fixed latency
    // records actual scheduler positions separately from sampled COMPLETE.
    // Neither the external vector nor F08 sideband may create these keys.
    using PhysicalKey=std::tuple<string,uint64_t,uint64_t>; // channel, epoch, input_seq
    enum class Terminal {Pending,Complete,Cancelled};
    struct PhysicalBeat {Terminal terminal=Terminal::Pending;std::size_t registered=0;};
    struct PhysicalHead {std::map<uint64_t,PhysicalBeat> beats;};
    std::map<PhysicalKey,PhysicalHead> physical;
    std::size_t physicalScheduled=0,physicalCompleted=0,physicalCancelled=0,physicalOfferCancelled=0;
    bool physicalInvalid=false,physicalIncomplete=false;
    uint64_t sequence=0,required=0,checked=0,missed=0,unknown=0,diff=0,waived=0,unreached=0,cancelled=0,unused=0;
    bool began=false,ended=false,invalid=false,incomplete=false,failed=false;string run,task,line;
    std::size_t total=0;
    const auto group=vectors.identity.at("parameter_set_id").get<string>();
    auto issue=[&](const string& kind,const string& why,const Key* k=nullptr){
        if(report["issues"].size()<128){
            J j={{"kind",kind},{"reason",why}};if(k)j["key"]=key_json(*k);report["issues"].push_back(std::move(j));
        }
        report["issue_count"]=report.value("issue_count",0ull)+1;
    };
    auto physical_issue=[&](const string& why,const Key* k=nullptr){
        physicalInvalid=true;issue("PHYSICAL_KEY_MISMATCH",why,k);
    };
    auto physical_event=[&](const string& line){
        if(!physical_domain||!line.starts_with(events::row_tag))return;
        const auto event=events::parse(line);
        if(!event){physical_issue("invalid independent E03 event");return;}
        const auto& e=*event;
        const bool scheduled=physical_fixed&&e.kind=="EXPECT"&&e.field=="F08_SCHEDULED_BEAT";
        if(e.kind!="ACCEPT"&&e.kind!="COMPLETE"&&e.kind!="CANCEL"&&!scheduled)return;
        if(e.result!=(scheduled?"NONE":"OK")||!expected||e.run!=expected->run||e.task!=expected->task){
            physical_issue("physical lifecycle result or launch identity differs from original run/task");return;
        }
        if(!physical_fixed&&e.kind=="CANCEL"&&e.field=="OFFER_RESET"&&!e.input_seq&&!e.epoch&&!e.beat&&e.channel=="default"){
            ++physicalOfferCancelled;return; // unaccepted offer owns no F06 row
        }
        const bool validChannel=physical_fixed?token(e.channel):e.channel=="default";
        if(e.domain!=*physical_domain||!validChannel||!e.epoch||!e.input_seq||
           (e.kind=="ACCEPT"?e.beat.has_value():(!e.beat||*e.beat>0xffffffffull||(!physical_fixed&&*e.beat!=0)))){
            physical_issue("physical lifecycle lacks exact canonical clock/channel/epoch/input_seq/beat");return;
        }
        const PhysicalKey key{e.channel,*e.epoch,*e.input_seq};
        if(e.kind=="ACCEPT"){
            if(physical.size()>=max_keys){physical_issue("oversized independent physical ACCEPT keys");return;}
            auto [head,inserted]=physical.emplace(key,PhysicalHead{});
            if(!inserted){physical_issue("duplicate independent physical ACCEPT key");return;}
            if(!physical_fixed){
                if(physicalScheduled>=max_keys){physical_issue("oversized independent physical beat keys");return;}
                head->second.beats.emplace(0,PhysicalBeat{});++physicalScheduled;
            }
            return;
        }
        auto it=physical.find(key);
        if(it==physical.end()){physical_issue("physical scheduled beat/terminal lacks exact ACCEPT");return;}
        if(scheduled){
            if(physicalScheduled>=max_keys||!it->second.beats.emplace(*e.beat,PhysicalBeat{}).second){
                physical_issue("duplicate or oversized independent fixed schedule beat");return;
            }
            ++physicalScheduled;return;
        }
        auto phase=it->second.beats.find(*e.beat);
        if(phase==it->second.beats.end()||phase->second.terminal!=Terminal::Pending){
            physical_issue("physical terminal lacks live unique scheduled beat");return;
        }
        if(e.kind=="COMPLETE"){
            phase->second.terminal=Terminal::Complete;++physicalCompleted;
        }else{
            if(e.field!="RESET"&&(physical_fixed||(e.field!="KILL"&&e.field!="FLUSH"))){
                physical_issue("independent accepted-work cancellation reason unknown");return;
            }
            phase->second.terminal=Terminal::Cancelled;++physicalCancelled;
        }
    };
    auto physical_beat=[&](const Key& k)->PhysicalBeat*{
        const auto head=physical.find({k.channel,k.epoch,k.input_seq});
        if(head==physical.end())return nullptr;
        const auto beat=head->second.beats.find(k.beat);
        return beat==head->second.beats.end()?nullptr:&beat->second;
    };
    try{
        while(std::getline(log,line)){
            total+=line.size()+1;if(total>max_capture_bytes||line.size()>events::max_line)bad("offline capture log exceeds bounded input");
            if(!line.empty()&&line.back()=='\r')line.pop_back();
            if(line.find('\0')!=line.npos)bad("capture contains NUL");
            physical_event(line);
            if(line.starts_with(begin_tag)){
                if(began||ended)bad("duplicate F08 begin");
                auto j=ir::parse(string_view(line).substr(begin_tag.size()),"actual F08 begin");
                if(deferred_binding){
                    allowed_keys(j,{"run_id","task_id","param_group","scene_layout_sha256","comparison_binding_kind","comparison_binding_sha256"});
                    if(!digest(*deferred_binding)||j.at("comparison_binding_kind")!="script_plan"||
                       j.at("comparison_binding_sha256")!=J(*deferred_binding))
                        bad("capture deferred script plan identity mismatch");
                }else{
                    allowed_keys(j,{"run_id","task_id","param_group","scene_layout_sha256","golden_sha256"});
                    if(j.at("golden_sha256")!=J(vectors.file_sha256))bad("capture golden identity mismatch");
                }
                run=field(j,"run_id");task=field(j,"task_id");
                if(j.at("param_group")!=J(group)||j.at("scene_layout_sha256")!=vectors.identity.at("scene_layout_sha256")||
                   (expected&&(run!=expected->run||task!=expected->task)))
                    bad("capture run/task/parameter/scene identity mismatch");
                began=true;continue;
            }
            if(line.starts_with(end_tag)){
                if(!began||ended||decimal(string_view(line).substr(end_tag.size()))!=sequence)bad("missing/contradictory F08 end record count");
                ended=true;continue;
            }
            if(!line.starts_with(row_tag)){
                if(line.find("[SVUT_F08_")!=line.npos)bad("malformed reserved F08 capture record");
                continue;
            }
            if(!began||ended||sequence>=max_records)bad("F08 record outside complete bounded capture");
            auto j=ir::parse(string_view(line).substr(row_tag.size()),"actual F08 row");
            if(!j.at("record_seq").is_number_unsigned()||j.at("record_seq").get<uint64_t>()!=++sequence)bad("F08 record_seq missing, repeated or reordered");
            auto k=key(j,group);auto w=width(j.at("width"));auto mask=mask_of(j,w);auto kind=field(j,"kind");
            if(physical_domain){
                auto* phase=physical_beat(k);
                if(!phase)
                    physical_issue("F08 row has no exact independently observed physical ACCEPT/scheduled beat",&k);
                else if(kind=="REGISTER"){
                    if(phase->terminal!=Terminal::Pending)
                        physical_issue("F08 registration is after physical terminal",&k);
                    ++phase->registered;
                }else if(kind=="ACTUAL"&&phase->terminal!=Terminal::Complete)
                    physical_issue("F08 ACTUAL does not follow exact physical COMPLETE",&k);
                else if(kind=="CANCEL"&&phase->terminal!=Terminal::Pending)
                    physical_issue("F08 CANCEL disagrees with live physical request",&k);
            }
            if(port_for(vectors.ports,k.field).at("width")!=w)bad("physical capture field width does not match canonical output");
            if(kind=="REGISTER"){
                allowed_keys(j,{"record_seq","kind","param_group","channel","epoch","input_seq","beat","field","width","mask","state","reason_hex"});
                auto state=field(j,"state"),why=decode_reason(field(j,"reason_hex"));
                if(state!="required"&&state!="waived"&&state!="unreached")bad("unknown independent registration state");
                if((state=="required"&&!why.empty())||(state=="waived"&&why.empty()))bad("runtime waiver contradicts registration state");
                if(registered.size()>=max_keys||!registered.emplace(k,Registered{w,mask,state,why,false,{}}).second)bad("duplicate or oversized independent obligation keys");
            }else{
                auto at=registered.find(k);if(at==registered.end()||at->second.cancelled||at->second.width!=w||at->second.mask!=mask)
                    bad("capture references unregistered/cancelled/different-mask obligation");
                auto& reg=at->second;
                if(kind=="CANCEL"){
                    allowed_keys(j,{"record_seq","kind","param_group","channel","epoch","input_seq","beat","field","width","mask"});
                    if(reg.actual)bad("cannot cancel an already observed field");
                    reg.cancelled=true;
                }else if(kind=="ACTUAL"){
                    allowed_keys(j,{"record_seq","kind","param_group","channel","epoch","input_seq","beat","field","width","mask","actual_bits"});
                    if(reg.state!="required"||reg.actual)bad("duplicate ACTUAL or unexpected actual for waived/unreached field");
                    auto bits=field(j,"actual_bits");valid_bits(bits,w,"01xz","physical actual value");reg.actual=std::move(bits);
                }else bad("unknown capture row kind");
            }
        }
        if(log.bad()||!began||!ended)bad("capture stream missing valid F08 begin/end");
        for(const auto& [k,reg]:registered){
            if(physical_domain){
                if(const auto* phase=physical_beat(k)){
                    const auto terminal=phase->terminal;
                    if(reg.cancelled!=(terminal==Terminal::Cancelled))
                        physical_issue("F08 cancellation does not match exact independent E03 cancellation",&k);
                    if(reg.actual&&terminal!=Terminal::Complete)
                        physical_issue("F08 sampled value has no exact independent E03 COMPLETE",&k);
                    if(terminal==Terminal::Pending)physicalIncomplete=true;
                    if(terminal==Terminal::Complete&&reg.state=="required"&&!reg.actual)physicalIncomplete=true;
                }
            }
            RuleKey rk{k.channel,k.beat,k.field};auto found=rules.find(rk);
            if(found==rules.end()){
                audit::Obligation o{};o.channel=k.channel;o.beat=k.beat;o.name=k.field;o.mask=hex_mask(reg.mask);o.reason=reg.reason;o.reason_hex=reason_hex(reg.reason);
                found=rules.emplace(rk,std::move(o)).first;
            }
            auto& o=found->second;
            if(o.mask!=hex_mask(reg.mask)||o.reason!=reg.reason)bad("runtime changed mask or waiver within one canonical field obligation");
            if(reg.cancelled){++cancelled;continue;}
            if(reg.state=="unreached"){++unreached;++o.unreached;continue;}
            auto at=vectors.rows.find(k);
            if(reg.state=="waived"){
                ++waived;++o.waived;
                if(at==vectors.rows.end()||at->second.state!="waived"||at->second.waiver!=reg.reason||at->second.mask!=reg.mask){
                    invalid=true;issue("WAIVER_MISMATCH","required explicit golden waiver differs from independent specification",&k);
                }else used.insert(k);
                continue;
            }
            ++required;++o.required;
            if(at==vectors.rows.end()){++missed;++o.missed;incomplete=true;issue("MISSING_GOLDEN","independent obligation has no golden key",&k);continue;}
            const auto& row=at->second;
            if(row.state!="required"||row.width!=reg.width||row.mask!=reg.mask||!row.waiver.empty()){
                ++missed;++o.missed;invalid=true;issue("MASK_OR_WAIVER_MISMATCH","external vector cannot change obligation width/mask/waiver",&k);continue;
            }
            if(!reg.actual){++missed;++o.missed;incomplete=true;issue("MISSING_ACTUAL","no physical output observation",&k);continue;}
            used.insert(k);++checked;++o.checked;
            const auto comparison=match_value(row,*reg.actual);
            if(comparison.unknown){++unknown;++o.unknown;failed=true;issue("UNKNOWN","masked-in four-state value cannot certify match",&k);}
            if(comparison.diff){++diff;++o.diff;failed=true;issue("DIFF","physical actual does not meet external golden policy",&k);}
            if(report["samples"].size()<128){
                auto sample=key_json(k);sample["expected_bits"]=row.bits;sample["actual_bits"]=*reg.actual;sample["mask"]=row.mask;
                sample["status"]=comparison.unknown?"UNKNOWN":comparison.diff?"DIFF":row.fixed_point?"TOLERANCE_MATCH":"EXACT_MASK_MATCH";
                if(!comparison.details.empty())sample["numeric_details"]=comparison.details;report["samples"].push_back(std::move(sample));
            }
        }
        for(const auto& [k,row]:vectors.rows)if(!used.contains(k)){++unused;invalid=true;issue("UNCONSUMED_GOLDEN","golden row has no matching exercised requirement/explicit waiver",&k);}
        if(!required){incomplete=true;issue("NO_REQUIRED_OBLIGATION","no active checked obligations; no vacuous success");}
        for(const auto& [k,o]:rules){
            if(!o.required&&!o.waived){incomplete=true;issue("UNREACHED_RULE","field rule never independently exercised");}
            out.obligations.push_back(o);
        }
        if(physical_domain){
            // The scenario runner cross-checks rule inventory against the
            // independent F06 trailer. Each actual accepted head must cover
            // every declared rule for its channel/beat, including waiver,
            // predicate-false and cancelled rules. A planned beat without
            // field obligations still needs physical COMPLETE or CANCEL.
            std::map<string,std::map<uint64_t,std::size_t>> fieldsByChannel;
            for(const auto& [rule,counts]:rules)++fieldsByChannel[std::get<0>(rule)][std::get<1>(rule)];
            for(const auto& [key,head]:physical){
                const auto channel=fieldsByChannel.find(std::get<0>(key));
                if(channel==fieldsByChannel.end()||head.beats.empty()){
                    physical_issue("independent accepted head lacks channel obligations or physical scheduled beats");continue;
                }
                for(const auto& [beat,count]:channel->second)
                    if(!head.beats.contains(beat))
                        physical_issue("accepted head lacks independently scheduled declared F06 beat");
                for(const auto& [beat,phase]:head.beats){
                    auto rule=channel->second.find(beat);
                    const auto expectedFields=rule==channel->second.end()?0:rule->second;
                    if(phase.registered!=expectedFields)
                        physical_issue("independent scheduled beat lacks complete per-channel/beat F08 rule registration");
                    if(phase.terminal==Terminal::Pending)physicalIncomplete=true;
                }
            }
            if(physical.empty()||physicalIncomplete){
                incomplete=true;issue("PHYSICAL_LIFECYCLE_INCOMPLETE","independently accepted physical work or actual field is incomplete");
            }
            invalid|=physicalInvalid;
            out.physical_identity_verified=!physicalInvalid&&!physicalIncomplete&&!physical.empty();
        }
        report["audit"]=invalid?"INVALID":failed?"FAIL":incomplete?"INCOMPLETE":"COMPLETE";
        out.complete=!invalid&&!failed&&!incomplete&&(!physical_domain||out.physical_identity_verified);
    }catch(const std::exception& e){invalid=true;issue("INVALID_CAPTURE",e.what());report["audit"]="INVALID";}
    report["run_id"]=run;report["task_id"]=task;report["registered"]=registered.size();report["required"]=required;
    report["checked"]=checked;report["missed"]=missed;report["unknown"]=unknown;report["diff"]=diff;report["waived"]=waived;
    report["unreached"]=unreached;report["cancelled"]=cancelled;report["unconsumed"]=unused;
    report["capture_records"]=sequence;report["capture_complete"]=began&&ended;
    if(physical_domain){
        report["physical_identity_verified"]=out.physical_identity_verified;
        report["physical_identity_mismatch"]=physicalInvalid;
        report["physical_domain"]=*physical_domain;
        report["physical_accepted"]=physical.size();report["physical_scheduled_beats"]=physicalScheduled;report["physical_completed"]=physicalCompleted;
        report["physical_cancelled"]=physicalCancelled;report["physical_offer_cancelled"]=physicalOfferCancelled;
    }
    report["counts"]=J::object();for(auto name:{"registered","required","checked","missed","unknown","diff","waived","unreached","cancelled","unconsumed","capture_records"})report["counts"][name]=report.at(name);
    if(deferred_binding){report["comparison_binding_kind"]="script_plan";report["comparison_binding_sha256"]=*deferred_binding;}
    return out;
}
Json script_input_evidence(const fs::path& project,const fs::path& sceneBundle,std::istream& capture,
        const RunIdentity& run,const string& deferred_binding){
    if(!digest(deferred_binding))bad("invalid F11 deferred binding");
    const auto scene=scenarios::verify(project,sceneBundle);const auto canonical=scenarios::binding(project);
    auto goldenBinding=binding(project,sceneBundle);const auto outputPorts=goldenBinding.at("ports");
    const auto group=goldenBinding.at("parameter_set_id").get<string>();
    const auto domain=scene.layout.at("clock").at("name").get<string>();
    const bool fixed=scene.layout.at("handshake").at("mode")=="fixed_latency";
    J inputPorts=J::array();
    std::map<string,scenarios::Field> byName;
    for(const auto& port:canonical.inputs){
        if(!byName.emplace(port.name,port).second)bad("duplicate F11 canonical input");
        inputPorts.push_back({{"name",port.name},{"port_id",port.port_id},{"width",port.width},{"signed",port.signed_value}});
    }
    if(byName.empty())bad("F11 physical input snapshot requires at least one canonical input port");
    using SampleKey=std::pair<uint64_t,uint64_t>;
    using HeadKey=std::tuple<string,uint64_t,uint64_t>;
    using BeatKey=std::tuple<string,uint64_t,uint64_t,uint64_t>;
    struct InputSample{J values=J::object();uint64_t time=0;};
    struct RequestRule {unsigned width=0;string mask,state,why;bool cancelled=false,actualSeen=false;};
    std::map<SampleKey,InputSample> samples;
    std::map<HeadKey,SampleKey> accepts;
    std::set<BeatKey> scheduled;
    std::map<Key,RequestRule> registrations;
    J lifecycle=J::array();
    events::Reader eventReader;
    bool began=false,ended=false;
    uint64_t seq=0,inputRecords=0;
    std::size_t total=0;string line;
    auto event_identity=[&](const events::Event& e){
        if(e.run!=run.run||e.task!=run.task||e.domain!=domain||!e.epoch)
            bad("F11 actual input/lifecycle identity does not belong to run");
    };
    auto number_json=[](const std::optional<uint64_t>& n)->J{return n?J(std::to_string(*n)):J(nullptr);};
    while(std::getline(capture,line)){
        total+=line.size()+1;
        if(total>max_capture_bytes||line.size()>events::max_line)bad("F11 actual capture outside bounded evidence");
        if(!line.empty()&&line.back()=='\r')line.pop_back();
        if(line.find('\0')!=line.npos)bad("F11 capture contains NUL");
        if(events::is_protocol(line)){
            eventReader.line(line);
            if(eventReader.summary().invalid)bad("F11 invalid original E03 event stream");
            if(!line.starts_with(events::row_tag))continue;
            auto event=events::parse(line);if(!event)bad("F11 malformed original event");
            const auto& e=*event;
            if(e.kind=="SAMPLE"&&e.channel=="f11_input"){
                event_identity(e);
                if(e.result!="NONE"||!e.tick||!e.time_fs||e.region!="clocking_1step"||e.input_seq||e.beat||e.expected||e.mask||
                   !e.actual||!e.width||++inputRecords>max_keys)
                    bad("F11 input sample is unbound, non-input or oversized");
                auto input=byName.find(e.field);
                if(input==byName.end()||*e.width!=input->second.width)bad("F11 input sample is not an exact canonical input field");
                valid_bits(*e.actual,input->second.width,"01xz","F11 actual input");
                const SampleKey k{*e.epoch,*e.tick};
                auto [point,inserted]=samples.emplace(k,InputSample{J::object(),*e.time_fs});
                if(point->second.time!=*e.time_fs||point->second.values.contains(input->second.port_id))
                    bad("F11 duplicate or inconsistent actual input sample");
                point->second.values[input->second.port_id]=*e.actual;
            }else if(e.kind=="ACCEPT"||e.kind=="COMPLETE"||e.kind=="CANCEL"||
                     (fixed&&e.kind=="EXPECT"&&e.field=="F08_SCHEDULED_BEAT")){
                const bool schedule=e.kind=="EXPECT";
                if(e.run!=run.run||e.task!=run.task||e.result!=(schedule?"NONE":"OK")||lifecycle.size()>=max_records)
                    bad("F11 invalid or oversized original lifecycle");
                if(e.kind=="CANCEL"&&e.field=="OFFER_RESET"&&!e.input_seq&&!e.epoch&&!fixed){
                    // Identity-less unaccepted offer cancellation owns no request.
                }else{
                    event_identity(e);
                    if(!token(e.channel)||!e.input_seq)bad("F11 lifecycle lacks accepted key");
                    const HeadKey h{e.channel,*e.epoch,*e.input_seq};
                    if(e.kind=="ACCEPT"){
                        if(!e.tick||e.beat||accepts.size()>=max_keys||!accepts.emplace(h,SampleKey{*e.epoch,*e.tick}).second)
                            bad("F11 invalid or duplicate original ACCEPT");
                        if(!fixed)scheduled.emplace(e.channel,*e.epoch,*e.input_seq,0);
                    }else{
                        if(!e.beat||*e.beat>0xffffffffull||!accepts.contains(h))
                            bad("F11 physical beat lacks original ACCEPT");
                        if(schedule&&!scheduled.emplace(e.channel,*e.epoch,*e.input_seq,*e.beat).second)
                            bad("F11 repeated original scheduler beat");
                    }
                    if(scheduled.size()>max_keys)bad("F11 too many physical beats");
                }
                lifecycle.push_back({{"kind",e.kind},{"channel",e.channel},{"epoch",number_json(e.epoch)},
                    {"input_seq",number_json(e.input_seq)},{"beat",number_json(e.beat)},{"tick",number_json(e.tick)},
                    {"reason",e.field.empty()?J(nullptr):J(e.field)}});
            }
            continue;
        }
        if(line.starts_with(begin_tag)){
            if(began||ended)bad("F11 duplicate begin");
            const auto j=ir::parse(string_view(line).substr(begin_tag.size()),"F11 deferred beginning");
            allowed_keys(j,{"run_id","task_id","param_group","scene_layout_sha256","comparison_binding_kind","comparison_binding_sha256"});
            if(j.at("run_id")!=run.run||j.at("task_id")!=run.task||j.at("param_group")!=group||
               j.at("scene_layout_sha256")!=goldenBinding.at("scene_layout_sha256")||
               j.at("comparison_binding_kind")!="script_plan"||j.at("comparison_binding_sha256")!=deferred_binding)
                bad("F11 original capture binding mismatch");
            began=true;continue;
        }
        if(line.starts_with(end_tag)){
            if(!began||ended||decimal(string_view(line).substr(end_tag.size()))!=seq)bad("F11 original capture end mismatch");
            ended=true;continue;
        }
        if(!line.starts_with(row_tag)){
            if(line.find("[SVUT_F08_")!=line.npos)bad("F11 malformed reserved physical record");
            continue;
        }
        if(!began||ended||seq>=max_records)bad("F11 original physical row outside bounded capture");
        const auto j=ir::parse(string_view(line).substr(row_tag.size()),"F11 original F06 registration");
        if(!j.at("record_seq").is_number_unsigned()||j.at("record_seq").get<uint64_t>()!=++seq)bad("F11 original F06 records reordered");
        const auto k=key(j,group);const auto w=width(j.at("width"));const auto mask=mask_of(j,w);const auto kind=field(j,"kind");
        if(port_for(outputPorts,k.field).at("width")!=w||!scheduled.contains({k.channel,k.epoch,k.input_seq,k.beat}))
            bad("F11 F06 key or width lacks actual scheduled physical identity");
        if(kind=="REGISTER"){
            allowed_keys(j,{"record_seq","kind","param_group","channel","epoch","input_seq","beat","field","width","mask","state","reason_hex"});
            auto state=field(j,"state"),why=decode_reason(field(j,"reason_hex"));
            if((state!="required"&&state!="waived"&&state!="unreached")||(state=="required"&&!why.empty())||
               (state=="waived"&&why.empty())||registrations.size()>=max_keys||
               !registrations.emplace(k,RequestRule{w,mask,state,why,false,false}).second)
                bad("F11 invalid or duplicate independent F06 registration");
        }else{
            auto it=registrations.find(k);
            if(it==registrations.end()||it->second.cancelled||it->second.width!=w||it->second.mask!=mask)
                bad("F11 output evidence has no matching registered F06 key");
            if(kind=="CANCEL"){
                allowed_keys(j,{"record_seq","kind","param_group","channel","epoch","input_seq","beat","field","width","mask"});
                if(it->second.actualSeen)bad("F11 cannot cancel observed output");
                it->second.cancelled=true;
            }else if(kind=="ACTUAL"){
                allowed_keys(j,{"record_seq","kind","param_group","channel","epoch","input_seq","beat","field","width","mask","actual_bits"});
                if(it->second.actualSeen||it->second.state!="required")bad("F11 duplicate/unrequired actual");
                // Validate original bits without retaining or exporting them.
                valid_bits(field(j,"actual_bits"),w,"01xz","F11 original output");
                it->second.actualSeen=true;
            }else bad("F11 unknown physical record kind");
        }
    }
    if(capture.bad()||!began||!ended||!eventReader.summary().complete()||
       eventReader.summary().run!=run.run||eventReader.summary().task!=run.task||samples.empty()||accepts.empty()||registrations.empty())
        bad("F11 missing complete original input/physical evidence");
    J inputSamples=J::array(),acceptedKeys=J::array(),obligations=J::array();
    for(const auto& [k,sample]:samples){
        if(sample.values.size()!=byName.size())bad("F11 incomplete actual input snapshot");
        inputSamples.push_back({{"domain",domain},{"epoch",std::to_string(k.first)},{"tick",std::to_string(k.second)},
            {"time_fs",std::to_string(sample.time)},{"values",sample.values}});
    }
    for(const auto& [h,k]:accepts){
        if(!samples.contains(k))bad("F11 actual ACCEPT has no physical input snapshot");
        acceptedKeys.push_back({{"channel",std::get<0>(h)},{"epoch",std::to_string(std::get<1>(h))},
            {"input_seq",std::to_string(std::get<2>(h))},{"tick",std::to_string(k.second)}});
    }
    for(const auto& [k,r]:registrations){
        auto item=key_json(k);item["width"]=r.width;item["mask"]=r.mask;item["state"]=r.state;
        item["waiver_reason"]=r.why.empty()?J(nullptr):J(r.why);item["cancelled"]=r.cancelled;
        obligations.push_back(std::move(item));
    }
    return J{{"golden_binding",std::move(goldenBinding)},{"input_ports",std::move(inputPorts)},
        {"samples",std::move(inputSamples)},{"accepts",std::move(acceptedKeys)},{"lifecycle",std::move(lifecycle)},
        {"obligations",std::move(obligations)}};
}
int cli(const std::vector<string>& args){
    if(args.size()<4)bad("golden binding PROJECT SCENE | validate PROJECT SCENE VECTORS | compare-log PROJECT SCENE VECTORS CAPTURE --run R --task T");
    const auto project=sv::path_from_utf8(args[2]),scene=sv::path_from_utf8(args[3]);
    if(args[1]=="binding"&&args.size()==4){std::cout<<binding(project,scene).dump(2)<<"\n";return 0;}
    if(args.size()<5)bad("external golden file required");
    auto vectors=load(project,scene,sv::path_from_utf8(args[4]));
    if(args[1]=="validate"&&args.size()==5){
        std::cout<<J{{"schema","svut.golden.validation.v1"},{"golden_sha256",vectors.file_sha256},{"rows",vectors.rows.size()},{"formal_signoff",false}}.dump(2)<<"\n";return 0;
    }
    if(args[1]=="compare-log"&&args.size()==10&&args[6]=="--run"&&args[8]=="--task"){
        const auto p=fs::absolute(sv::path_from_utf8(args[5])).lexically_normal();
        if(!fs::is_regular_file(fs::symlink_status(p))||fs::canonical(p)!=p||fs::file_size(p)>max_capture_bytes)bad("capture log outside bound or not canonical");
        auto id=events::file_identity(sv::utf8(p));std::ifstream stream(p,std::ios::binary);if(!stream)bad("cannot read capture");
        auto out=compare_capture(vectors,stream,RunIdentity{args[7],args[9]});
        if(events::file_identity(sv::utf8(p))!=id)bad("capture changed during diagnostic compare");
        out.report["qualification"]="diagnostic_capture_only";
        std::cout<<out.report.dump(2)<<"\n";return out.complete?0:1;
    }
    bad("invalid golden command");
}
}
