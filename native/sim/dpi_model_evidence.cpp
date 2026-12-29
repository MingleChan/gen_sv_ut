#include "sim/dpi_model_evidence.hpp"
#include "core/project_ir.hpp"
#include "sim/events.hpp"
#include <charconv>
#include <stdexcept>
namespace svut::dpi_model {
namespace {
using J=nlohmann::json;using S=std::string;using V=std::string_view;
constexpr V tag="[SVUT_DPI_V1] ",error_tag="[SVUT_DPI_TOOL_ERROR] CODE=";
constexpr size_t early_budget=1024,active_budget=65536;
[[noreturn]] void reject(const char* why){throw std::invalid_argument(why);}
uint64_t num(const J& v){if(!v.is_string())reject("expected exact decimal receipt integer");auto s=v.get<S>();uint64_t n=0;
    if(s.empty()||s.size()>20||(s.size()>1&&s.front()=='0'))reject("noncanonical receipt integer");auto r=std::from_chars(s.data(),s.data()+s.size(),n);if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size())reject("invalid receipt integer");return n;}
S text(const J& v){if(!v.is_string())reject("expected receipt string");auto s=v.get<S>();if(s.empty()||s.size()>256||s.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_.-")!=S::npos)reject("invalid receipt string");return s;}
bool hash(V v){return v.size()==64&&v.find_first_not_of("0123456789abcdef")==V::npos;}
}
void EvidenceReader::bad(V why){result.invalid=true;if(result.reason.empty())result.reason=why;}
void EvidenceReader::identify(V run,V task){if(result.run.empty()){result.run=run;result.task=task;}
    else if(result.run!=run||result.task!=task)bad("DPI physical run/task mismatch");}
void EvidenceReader::line(V line){
    if(line.starts_with(error_tag)){
        result.seen=true;result.tool_error=true;auto code=line.substr(error_tag.size());
        if(code.empty()||code.size()>64||code.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789")!=V::npos)bad("malformed DPI tool error");
        if(result.reason.empty())result.reason="reference model tool error";return;
    }
    // Avoid a second general JSON parse for every E03 observation. The root
    // E03 reader remains responsible for full protocol validity/EOF.
    if(line.starts_with(events::row_tag)&&(line.find("\"ACCEPT\"")!=V::npos||line.find("\"CANCEL\"")!=V::npos)){
        auto e=events::parse(line);if(!e)return;
        if(e->kind!="ACCEPT"&&e->kind!="CANCEL")return;
        if(e->channel!="default"||!e->epoch||!e->input_seq||e->domain.empty()){
            if(e->kind=="ACCEPT"&&result.seen)bad("missing physical ACCEPT identity for configured DPI model");return;
        }
        identify(e->run,e->task);if(domain.empty())domain=e->domain;else if(domain!=e->domain)bad("multiple physical DPI domains");
        Key k{*e->epoch,*e->input_seq};
        if(e->kind=="ACCEPT"){
            ++result.accepted;
            if(work.size()>=(result.seen?active_budget:early_budget)){if(result.seen)bad("DPI identity evidence budget exceeded");else pre_overflow=true;return;}
            if(!work.emplace(k,Work{}).second)bad("duplicate physical ACCEPT identity");
        }else{
            auto it=work.find(k);if(it==work.end()){if(result.seen)bad("DPI cancellation without original ACCEPT");return;}
            if(it->second.cancelled){if(result.seen)bad("duplicate DPI cancellation");return;}it->second.cancelled=true;++result.cancelled;
        }
        return;
    }
    if(!line.starts_with(tag))return;
    result.seen=true;if(pre_overflow)bad("pre-BEGIN physical evidence omitted");
    try{
        if(line.size()>4096)reject("oversized receipt");auto j=ir::parse(line.substr(tag.size()),"DPI bridge receipt");
        if(!j.is_object()||j.size()!=10||j.at("schema")!="svut.dpi.receipt.v1")reject("unsupported receipt schema");
        auto run=text(j.at("run_id")),task=text(j.at("task_id")),binding=text(j.at("binding_sha256"));identify(run,task);
        if(!hash(binding))reject("invalid receipt model binding");if(result.binding.empty())result.binding=binding;else if(result.binding!=binding)reject("receipt model binding changed");
        auto seq=num(j.at("receipt_seq"));if(seq!=receipt_seq+1||!seq)reject("nonconsecutive DPI receipts");receipt_seq=seq;
        auto op=text(j.at("op"));auto id=num(j.at("instance")),steps=num(j.at("steps"));if(!id)reject("invalid model instance");
        auto key=[&](){return Key{num(j.at("epoch")),num(j.at("input_seq"))};};
        bool no_key=j.at("epoch").is_null()&&j.at("input_seq").is_null();
        if(op=="BEGIN"){
            if(!no_key||steps||instances.size()>=1024||!instances.emplace(id,Instance{}).second)reject("duplicate/invalid model BEGIN");++result.created;return;
        }
        auto it=instances.find(id);if(it==instances.end()||it->second.ended)reject("model operation outside its lifetime");auto& instance=it->second;
        if(op=="RESET"){
            if(!no_key||steps!=instance.steps)reject("invalid RESET receipt");instance.initialized=true;instance.recent_reset=true;++result.resets;
        }else if(op=="STEP"){
            if(no_key||!instance.initialized||steps!=instance.steps+1||!steps)reject("invalid STEP lifecycle");auto k=key();auto accepted=work.find(k);
            if(accepted==work.end()||accepted->second.stepped||accepted->second.cancelled)reject("STEP not backed by an unconsumed physical ACCEPT");
            if(instance.epoch&&*instance.epoch!=k.first&&!instance.recent_reset)reject("physical epoch changed without model RESET");
            if(instance.epoch&&*instance.epoch==k.first&&instance.recent_reset)reject("model RESET not followed by new physical epoch");
            instance.epoch=k.first;instance.recent_reset=false;instance.steps=steps;accepted->second.stepped=true;++result.steps;
        }else if(op=="END"){
            if(!no_key||steps!=instance.steps||!instance.initialized)reject("invalid END receipt");instance.ended=true;++result.closed;
        }else reject("unknown model receipt operation");
    }catch(const std::exception& e){bad(e.what());}catch(...){bad("invalid DPI receipt");}
}
Evidence EvidenceReader::finish()const{
    Evidence out=result;
    if(!out.seen)return Evidence{}; // no overhead or false evidence on plain legacy
    if(out.invalid||out.tool_error)return out;
    auto missing=[&](V why){out.reason=why;return out;};
    if(out.binding.empty()||!out.created||!out.steps||out.created!=out.closed||out.resets<out.created)return missing("missing real model lifecycle/STEP evidence");
    for(const auto& x:work)if(!x.second.stepped&&!x.second.cancelled)return missing("physical accepted request has no successful model step");
    if(work.size()!=out.accepted||out.steps>out.accepted)return missing("physical/model count mismatch");
    out.complete=true;out.reason="verified actual model lifecycle and physical ACCEPT binding";return out;
}
J as_json(const Evidence& e){return {{"seen",e.seen},{"invalid",e.invalid},{"complete",e.complete},{"tool_error",e.tool_error},{"binding_sha256",e.binding},
    {"run_id",e.run},{"task_id",e.task},{"reason",e.reason},{"accepted",e.accepted},{"steps",e.steps},{"cancelled",e.cancelled},{"created",e.created},{"resets",e.resets},{"closed",e.closed}};}
bool matches(const Evidence& e,V binding,V run,V task){return e.seen&&e.complete&&!e.invalid&&!e.tool_error&&hash(binding)&&e.binding==binding&&!run.empty()&&!task.empty()&&e.run==run&&e.task==task;}
}
