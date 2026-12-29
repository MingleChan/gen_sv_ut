#include "sim/judge.hpp"
#include "core/project.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <random>
using namespace svut;
namespace fs=std::filesystem;
using J=nlohmann::json;
void check(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
void write(const fs::path& p,const std::string& txt){std::ofstream f(p,std::ios::binary);f<<txt;if(!f)throw std::runtime_error("write failed");}
int main(int argc,char** argv){
 try {
    check(argc==2,"test directory required");
    auto parent=fs::path(argv[1]);fs::create_directories(parent);
    auto dir=parent/("aux-scope-"+std::to_string(std::random_device{}()));
    check(fs::create_directory(dir),"new private fixture directory required");
    const std::string id="p10_222222222222222222222222",run="aux-persistence-test";
    judge::Context expected;expected.expected_auxiliaries={{id,"SINK"}};
    expected.expected_event_run=run;
    const auto pairs=J::array({J{{"case","tc_sanity"},{"seed","1"}}});
    auto manifest=J{{"schema","svut.triage.run.v1"},{"run_id",run},{"context",{{"auxiliary_scope",judge::auxiliary_scope(expected)}}},{"pairs",pairs}};
    write(dir/"triage_run.json",manifest.dump()+"\n");
    expected.run_manifest_digest=sha256_file(dir/"triage_run.json");
    auto raw=dir/"sim_tc_sanity_1.log";
    const auto field="[SVUT_FIELD_V1] CH=default FIELD=out REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0\n[SVUT_FIELDS_END_V1] COUNT=1\n[TB_TOP] SIMULATION PASS\n";
    write(raw,"[SVUT_P10_BEGIN_V1] ID="+id+" KIND=SINK\n[SVUT_P10_SUMMARY_V1] ID="+id+" KIND=SINK TICKS=4 STARTED=1 COMPLETED=1 CANCELLED=0 PENDING=0 ERRORS=0\n"+field);
    const auto captured=judge::capture_task(dir,"tc_sanity","1",expected,sha256_file(raw));
    check(captured.audit=="COMPLETE"&&!captured.formal_pass()&&captured.context.qualification=="LIMITED","bound original audit complete, unapproved qualification limited");
    std::string verified;
    const auto reread=judge::read_task(dir,"tc_sanity","1",run,&verified);
    check(reread.audit=="COMPLETE"&&!reread.formal_pass()&&reread.json()==captured.json()&&verified==sha256_file(raw),"bound historical reread exact");
    // A complete original comparison does not excuse a malformed parent.
    // Create a coherent captured digest for a *missing* task inventory
    // rather than only corrupting an already frozen checksum.
    auto incomplete=dir/"missing-pairs";fs::create_directory(incomplete);
    auto missingPairs=manifest;missingPairs.erase("pairs");
    write(incomplete/"triage_run.json",missingPairs.dump()+"\n");
    const auto incompleteRaw=incomplete/"sim_tc_sanity_1.log";
    fs::copy_file(raw,incompleteRaw);
    auto incompleteContext=expected;incompleteContext.run_manifest_digest=sha256_file(incomplete/"triage_run.json");
    const auto originalIncomplete=judge::capture_task(incomplete,"tc_sanity","1",incompleteContext,sha256_file(incompleteRaw));
    verified="old-digest";
    const auto badParent=judge::read_task(incomplete,"tc_sanity","1",run,&verified);
    check(badParent.audit=="INVALID"&&!badParent.formal_pass()&&!badParent.smoke_pass()&&
        verified.empty()&&badParent.archived_claim.has_value()&&badParent.original_json()==originalIncomplete.json(),
        "matching digest with missing parent task inventory is not valid evidence");
    auto proof=dir/"judgment_tc_sanity_1.json";std::ifstream f(proof);J p;f>>p;
    // Internally self-consistent worker erases scope. Parent manifest remains.
    p.erase("expected_auxiliaries");p["original_result"].erase("expected_auxiliaries");
    write(proof,p.dump()+"\n");
    auto altered=judge::read_task(dir,"tc_sanity","1",run);
    check(!altered.formal_pass()&&altered.audit=="INVALID","scope-stripped worker must not pass");
    // P09 pair of independent denominators survives exact Outcome encoding.
    judge::Context csr;const std::string cid="p09_111111111111111111111111";
    csr.expected_auxiliaries={{cid,"APB4"}};csr.expected_csr_counts={{cid,{8,3}}};
    audit::Result missing;missing.verdict="UNVERIFIED";missing.reason="missing";
    const auto out=judge::evaluate(missing,csr);
    const auto round=judge::outcome_from_json(J::parse(out.json()));
    check(judge::same_auxiliary_scope(csr,round.context),"CSR denominators lost at history encoding");
    // New contracts use the same launched immutable scope. This test does
    // not pretend to be a protocol producer: it proves missing physical
    // evidence cannot be promoted by dropping a declared extension.
    judge::Context extension;extension.expected_event_run=run;
    extension.expected_extension_evidence={{"P06",{{"schema","svut.p06.contract.v1"},{"id_width",2},{"same_id_depth",2}}}};
    const auto originalScope=judge::auxiliary_scope(extension);
    check(originalScope.contains("expected_extension_evidence"),"new scope missing");
    auto copy=extension;judge::read_auxiliary_scope(copy,originalScope);
    check(judge::same_auxiliary_scope(extension,copy),"extension scope lost");
    copy.expected_extension_evidence["P06"]["id_width"]=3;
    check(!judge::same_auxiliary_scope(extension,copy),"changed frozen extension accepted");
    auto dir2=dir/"extension";fs::create_directory(dir2);
    auto manifest2=J{{"schema","svut.triage.run.v1"},{"run_id",run},{"context",{{"auxiliary_scope",originalScope}}},{"pairs",pairs}};
    write(dir2/"triage_run.json",manifest2.dump()+"\n");extension.run_manifest_digest=sha256_file(dir2/"triage_run.json");
    auto raw2=dir2/"sim_tc_sanity_1.log";write(raw2,field);
    auto missingExt=judge::capture_task(dir2,"tc_sanity","1",extension,sha256_file(raw2));
    check(missingExt.audit=="INVALID"&&!missingExt.formal_pass(),"missing extension proof promoted");
    auto proof2=dir2/"judgment_tc_sanity_1.json";std::ifstream ef(proof2);J ep;ef>>ep;ef.close();
    ep.erase("expected_extension_evidence");ep["original_result"].erase("expected_extension_evidence");
    write(proof2,ep.dump()+"\n");
    check(judge::read_task(dir2,"tc_sanity","1",run).audit=="INVALID","scope-stripped extension worker accepted");
    fs::remove_all(dir); // Only the fixture directory we just created.
    std::cout<<"frozen scope persistence PASS\n";
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
