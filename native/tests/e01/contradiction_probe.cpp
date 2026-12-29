#include "gui/run_summary.hpp"
#include <iostream>
using namespace svut::desktop;
int main(){
 QString field="[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0";
 QString end="[SVUT_FIELDS_END_V1] COUNT=1";
 QString pass="[TB_TOP] SIMULATION PASS";
 svut::audit::Reader raw; raw.line(field.toStdString());raw.line(end.toStdString());raw.line(pass.toStdString());
 auto file=raw.finish();
 RunRequest req;req.runId="11111111-1111-1111-1111-111111111111";req.kind=RunKind::Single;req.testcase="tc_sanity";req.seed="1";
 for(auto scene:{0,1,2,3}){
  RunLedger led;led.begin(req);led.beginSegment(true);
  led.observeLine(field);led.observeLine(end);led.observeLine(pass);
  if(scene==0)led.observeLine(pass);
  else if(scene==1)led.incompleteLine();
  else if(scene==2)led.observeLine(QStringLiteral("[SVA][a_no_xz_result] bad"));
  led.finish(ProcessDisposition::Success,"probe",0);
  auto before=*led.summary().judgment;
  led.applySingleAudit(file,false);
  auto after=*led.summary().judgment;
  // A consistently measured audit is still nonformal without protected
  // site authority. Neither contradictory nor clean matching raw bytes
  // may turn an unbound Studio request into a qualified pass.
  if(after.formal_pass()||after.context.qualification=="FULL")return 5;
  std::cout<<scene<<" before="<<before.audit<<" after="<<after.audit<<" formal="<<after.formal_pass()<<"\n";
 }
}
