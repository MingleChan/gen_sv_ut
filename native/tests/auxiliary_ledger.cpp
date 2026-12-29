#include "gui/run_summary.hpp"
#include <QCoreApplication>
#include <iostream>
using namespace svut;
using namespace svut::desktop;
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    const std::string id="p10_222222222222222222222222";
    RunRequest r;r.kind=RunKind::Regression;r.target="regress";r.runId="77777777-7777-7777-7777-777777777777";
    r.pairs={{"tc_sanity","1"}};r.authoritativeEvents=true;r.requireAudit=true;
    r.auditContext.expected_auxiliaries={{id,"SINK"}};
    RunLedger q;q.begin(r);q.beginSegment(true);
    q.observeLine(QString("[SVUT_RUN_V1] ")+r.runId+" START tc_sanity 1");
    q.observeLine(QString("[SVUT_RUN_V1] ")+r.runId+" END tc_sanity 1 PASS");
    audit::Reader raw;
    raw.line("[SVUT_FIELD_V1] CH=default FIELD=out REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0");
    raw.line("[SVUT_FIELDS_END_V1] COUNT=1");raw.line("[TB_TOP] SIMULATION PASS");
    auto worker=judge::evaluate(raw.finish(),{});
    if(worker.audit!="COMPLETE"||worker.formal_pass()||worker.context.qualification!="LIMITED"){
        std::cerr<<"fixture comparison incomplete or unapproved authority acquired";return 1;
    }
    q.applyTaskAudit(r.pairs[0],std::move(worker),false);
    if(q.summary().counts.passed!=0||!q.summary().tasks[0].judgment||
       q.summary().tasks[0].judgment->formal_pass()||q.summary().tasks[0].judgment->audit!="INVALID"){
         std::cerr<<"RED: primary-only regression worker escaped frozen auxiliary inventory\n";return 1;
    }
    std::cout<<"frozen regression scope PASS\n";
}
