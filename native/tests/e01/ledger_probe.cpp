// Drives the actual Studio business adapter (not a UI or real process acceptance).
#include "gui/run_summary.hpp"
#include <fstream>
#include <iostream>
#include <string>
using namespace svut::desktop;
int main(int argc,char** argv){
  if(argc<2)return 2;
  RunRequest r; r.kind=RunKind::Single; r.runId="a0000000-0000-0000-0000-000000000001";r.testcase="caseA";r.seed="9";
  RunLedger q;q.begin(r);q.beginSegment(true);
  std::ifstream f(argv[1]);if(!f)return 2;
  for(std::string line;std::getline(f,line);){auto s=QString::fromStdString(line);q.observeLine(s);}
  q.finish(argc>2&&std::string(argv[2])!="0"?ProcessDisposition::Nonzero:ProcessDisposition::Success,"fixture",1);
  const auto& out=q.summary(); if(out.tasks.empty())return 3;
#if SVUT_QA_RESULT
  if(!out.tasks[0].judgment)return 4;
  std::cout<<out.tasks[0].judgment->json()<<"\n";
#else
  std::cout<<taskStateKey(out.tasks[0].state).toStdString()<<"\n";
#endif
  return 0;
}
