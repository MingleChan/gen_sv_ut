// This separate executable deliberately includes the implementation for
// private mechanism-only checks. No alternate provider or testing override
// is compiled into a product target; public load_site()/authorize() below
// must still refuse a user-mapped namespace even with an exact registry.
#include "sim/formal_authority.cpp"
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace f=svut::formal_authority;
namespace {
using J=f::Json;
void check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
f::Binding controlled(){
    // Synthetic provider identity. No commercial tool was run, and no
    // real qualification record is created by this test binary.
    f::Binding b;
    b.project="/fixture/project";
    b.log="/fixture/project/sim/log/run/synthetic.log";
    b.run_id="controlled-run";
    b.testcase="tc_fixture";
    b.seed="00042";
    b.backend="uvs";b.version="controlled-provider-fixture";
    b.profile="normal/0/1";b.tool="/fixture/bin/uvs";
    b.tool_sha256=std::string(64,'a');b.argv_sha256=std::string(64,'b');
    b.inputs_sha256=std::string(64,'c');b.raw_sha256=std::string(64,'d');
    b.execution="SUCCESS";
    return b;
}
J output(const f::Decision& result){
    return J{{"approved",result.approved},{"reason",result.reason},
             {"record_id",result.record_id},{"registry_sha256",result.registry_sha256}};
}
void reject(const J& value){
    bool rejected=false;
    try{(void)f::parse_binding(value);}catch(const std::exception&){rejected=true;}
    check(rejected,"malformed binding not rejected");
}
void unit(){
    const auto doc=f::binding_json(controlled());
    check(f::binding_json(f::parse_binding(doc))==doc,"binding roundtrip");
    auto change=[&](const char* k,J v){auto copy=doc;copy[k]=v;reject(copy);};
    change("seed",42);change("seed","");change("seed","-1");change("seed","42.0");
    change("seed",std::string(1025,'0'));
    change("project","relative");change("project","/fixture/../project");
    change("log","/fixture//project/sim.log");
    change("tool","https://example.invalid/uvs");
    change("log",std::string("/fixture/")+'\0'+"log");
    change("tool_sha256",std::string(63,'a'));change("argv_sha256",std::string(64,'B'));
    change("inputs_sha256",std::string(64,'x'));change("raw_sha256",nullptr);
    change("execution","SUCCESS\n");
    change("run_id","");change("testcase",false);change("backend",42);change("profile","");
    change("version",std::string(65537,'v'));
    auto missing=doc;missing.erase("raw_sha256");reject(missing);
    auto unknown=doc;unknown["qualification"]="FULL";reject(unknown);
    auto seed=doc;seed["seed"]="42";
    check(f::binding_json(f::parse_binding(seed))!=doc,"raw seed identity collapsed");
    // Expected rejection below does not rely on a writable alternate registry.
    auto bad=controlled();bad.backend="icarus";check(!f::authorize(bad).approved,"known L1 Icarus elevated");
    bad.backend="verilator";check(!f::authorize(bad).approved,"known L1 Verilator elevated");
    bad.backend="unclassified";check(!f::authorize(bad).approved,"unknown backend elevated");
    bad=controlled();bad.execution="FAILED";check(!f::authorize(bad).approved,"failed execution elevated");
    std::cout<<"strict schema/raw seed/hard backend cap unit checks PASS\n";
}
}
int main(int argc,char** argv){
    try{
        if(argc==1){unit();return 0;}
        const std::string mode=argv[1];
        auto b=controlled();
        if(mode=="--fixture"){std::cout<<f::binding_json(b).dump()<<'\n';return 0;}
        if(mode=="--probe"){
            if(argc==3)b=f::parse_binding(J::parse(argv[2]));
            else check(argc==2,"probe arguments");
#ifdef __linux__
            // Internal mechanism only: actual fixed protected file and its
            // exact match, not a SiteSnapshot and not a product grant.
            J observed;
            try{
                const auto policy=f::read_policy();
                observed=J{{"available",true},{"current",f::policy_current(policy)},
                    {"cached",output(f::match_policy(b,policy))},{"fresh",output(f::match_policy(b,f::read_policy()))}};
            }catch(const std::exception& e){
                const auto denied=output(f::Decision{false,e.what(),{}, {}});
                observed=J{{"available",false},{"current",false},{"cached",denied},{"fresh",denied}};
            }
            const auto site=f::load_site();
            observed["product"]=J{{"available",site.available()},{"current",f::still_current(site)},
                {"cached",output(f::authorize(b,site))},{"fresh",output(f::authorize(b))}};
            std::cout<<observed.dump()<<'\n';
            return 0;
#else
            throw std::runtime_error("Linux protection mechanism unavailable");
#endif
        }
        if(mode=="--overlay-probe"){
#ifdef __linux__
            std::cout<<J{{"pid",getpid()}}.dump()<<std::endl;
            std::string signal;check(bool(std::getline(std::cin,signal)),"missing overlay sync");
            const auto site=f::load_site();
            std::cout<<J{{"available",site.available()},{"decision",output(f::authorize(b,site))}}.dump()<<std::endl;
            check(bool(std::getline(std::cin,signal)),"missing overlay cleanup sync");
            return 0;
#else
            throw std::runtime_error("Linux protection mechanism unavailable");
#endif
        }
        if(mode=="--snapshot-change"){
#ifdef __linux__
            const auto before=f::read_policy();
            const auto first=f::match_policy(b,before);
            check(first.approved&&f::policy_current(before),"initial mechanism snapshot unavailable");
            std::cout<<J{{"ready",true},{"record",first.record_id}}.dump()<<std::endl;
            std::string signal;check(bool(std::getline(std::cin,signal)),"missing mutation synchronization");
            const auto fresh=f::match_policy(b,f::read_policy());
            std::cout<<J{{"old_current",f::policy_current(before)},
                         {"old_cached",output(f::match_policy(b,before))},
                         {"fresh",output(fresh)},
                         {"product",output(f::authorize(b))}}.dump()<<std::endl;
            return 0;
#else
            throw std::runtime_error("Linux protection mechanism unavailable");
#endif
        }
        throw std::invalid_argument("unknown test mode");
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
