#include "core/project_ir.hpp"
#include "core/csr_protocol.hpp"
#include "core/sv_text.hpp"
#include "sim/csr_behavior_evidence.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>

// Test-only bridge: independently bind the S11 manifest from the actual
// canonical project to the actual four-state physical Icarus log. This
// helper never runs/attests a backend or votes on other E01 evidence.
int main(int argc,char** argv){
    using nlohmann::json;
    try{
        if(argc!=3)throw std::invalid_argument("Usage: csr_behavior_evidence_actual PROJECT LOG");
        const auto manifest=svut::csr::behavior_manifest(svut::ir::load(svut::sv::path_from_utf8(argv[1])));
        std::ifstream file(svut::sv::path_from_utf8(argv[2]),std::ios::binary);
        if(!file)throw std::runtime_error("cannot open actual S11 log");
        svut::csr_behavior::Evidence evidence;std::string line,reason;
        while(std::getline(file,line)){
            if(!line.empty()&&line.back()=='\r')line.pop_back();
            evidence.feed(line);
        }
        if(!file.eof()||file.bad())throw std::runtime_error("failed reading actual S11 log");
        const bool ok=svut::csr_behavior::verify(evidence,manifest,reason);
        std::cout<<json({{"schema","svut.s11.independent-proof.v1"},{"verified",ok},
            {"operation_count",evidence.rows.size()},{"reason",reason},
            {"formal_signoff",false}}).dump()<<"\n";
        return ok?0:1;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 2;}
}
