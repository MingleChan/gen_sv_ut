// Independent consumer of the native (no Qt) audit library. Modes: file / block / line / byte.
#include "sim/audit.hpp"
#include "sim/judge.hpp"
#include "third_party/json.hpp"
#include <fstream>
#include <iostream>
using J=nlohmann::json;
int main(int argc,char**argv){
 if(argc!=3)return 2;
 std::string mode=argv[1];std::ifstream in(argv[2],std::ios::binary);if(!in)return 2;
 svut::audit::Result r;
 if(mode=="file")r=svut::audit::read(in);
 else{
    svut::audit::Reader parser;
    if(mode=="line"){std::string line;while(std::getline(in,line))parser.line(line);}
    else {
      std::string raw{std::istreambuf_iterator<char>{in},{}};
      if(mode=="block")parser.feed(raw);
      else if(mode=="byte")for(char& c:raw)parser.feed(std::string_view(&c,1));
      else return 2;
    }
    r=parser.finish();
 }
 auto fields=J::array(),obs=J::array(),sources=J::array();J issue=nullptr;
 for(const auto& x:r.fields)fields.push_back({x.channel,x.name,x.required,x.checked,x.missed,x.unknown,x.diff});
 for(const auto& x:r.obligations)obs.push_back({x.channel,x.name,x.required,x.checked,x.missed,x.unknown,x.diff,x.beat,x.unreached,x.waived,x.mask,x.reason_hex,x.reason});
 for(const auto& x:r.sources)sources.push_back({x.source,x.kind,x.line,x.count});
 if(r.first){auto& x=*r.first;issue={x.kind,x.channel,x.txn,x.cycle,x.field,x.expected,x.actual};}
 svut::judge::Context c;c.execution=svut::judge::Execution::Success;
 std::cout<<J{{"verdict",r.verdict},{"reason",r.reason},{"fields",fields},{"obligations",obs},{"sources",sources},{"issue",issue},{"timeout",r.timeout},{"terminal",r.saw_terminal},{"judgment",J::parse(svut::judge::evaluate(r,c).json())}}.dump()<<'\n';
}
