#include "sim/bitfield.hpp"
#include "sim/events.hpp"
#include "event_value_fixture.hpp"
#include <iostream>
#include <stdexcept>
#include <vector>
using namespace svut::bitfield;
#define CHECK(x) do {if(!(x)){std::cerr<<__LINE__<<": "<<#x<<"\n";return 1;}}while(false)

const std::string packed=R"SV(
package fields;
  parameter int N=9;
  typedef enum logic [1:0] { IDLE=2'b00, BUSY=2'b01 } opcode_t;
  typedef logic signed [N-1:0] crc_t;
  typedef struct packed {
     opcode_t op;
     crc_t crc;
     logic [0:4] asc;
  } header_t;
  typedef struct packed {
     logic [31:0] payload;
     header_t hdr;
     logic signed [15:0] tail;
  } packet64;
  typedef struct packed {
     packet64 upper;
     packet64 lower;
  } packet128;
endpackage
)SV";

int main(int argc,char** argv){
    CHECK(argc==2);
    const Context context{"project-A:parameter-set-A","parameters-rev-A",{{"N",9}}};
    auto a=parse_sv(packed,"fields::packet64",context);
    CHECK(a.state==State::ready&&a.width==64&&a.fields.size()==5);
    auto item=[&](const Descriptor& d,const std::string& name)->const Field*{
        for(const auto& f:d.fields)if(f.name==name)return &f;
        return nullptr;
    };
    auto crc=item(a,"hdr.crc"),asc=item(a,"hdr.asc"),op=item(a,"hdr.op");
    CHECK(crc&&crc->lsb==21&&crc->msb==29&&crc->is_signed&&crc->decl_left==8&&crc->decl_right==0);
    CHECK(asc&&asc->lsb==16&&asc->msb==20&&asc->decl_left==0&&asc->decl_right==4);
    CHECK(op&&op->lsb==30&&op->msb==31&&op->type.find("opcode_t")!=std::string::npos);
    CHECK(item(a,"payload")->msb==63&&item(a,"tail")->lsb==0&&item(a,"tail")->is_signed);
    auto b=parse_sv(packed,"fields::packet128",context);
    CHECK(b.state==State::ready&&b.width==128&&b.fields.size()==10);
    CHECK(item(b,"upper.hdr.crc")->lsb==85&&item(b,"upper.hdr.crc")->msb==93);
    CHECK(item(b,"lower.hdr.crc")->lsb==21&&item(b,"lower.hdr.crc")->msb==29);
    CHECK(b.type_digest!=a.type_digest&&a.raw==packed);
    auto moved=parse_sv(packed,"fields::packet64",Context{"project-A:parameter-set-A","parameters-rev-B",{{"N",10}}});
    CHECK(moved.state==State::ready&&moved.width==65&&moved.parameter_digest!=a.parameter_digest);
    auto enc=export_descriptor(a);
    CHECK(import_descriptor(enc,context,packed).state==State::ready);
    CHECK(import_descriptor(enc,Context{"project-A:parameter-set-A","parameters-rev-B",{{"N",10}}},packed).state==State::invalid);
    CHECK(import_descriptor(enc,Context{"project-A:parameter-set-B","parameters-rev-A",{{"N",9}}},packed).state==State::invalid);
    auto revised=packed;revised.replace(revised.find("crc_t crc;"),10,"crc_t sum;");
    CHECK(import_descriptor(enc,context,revised).state==State::invalid);
    auto tampered=enc;auto pos=tampered.find("hdr.crc");CHECK(pos!=std::string::npos);tampered.replace(pos,7,"hdr.sum");
    CHECK(import_descriptor(tampered,context,packed).state==State::invalid);
    CHECK(import_descriptor(enc,context,{}).state==State::invalid); // independent source required for SV
    CHECK(parse_sv("typedef struct { logic a; } S;","S",context).state==State::unsupported);
    const std::string unknown="typedef struct packed { thing a; logic b; } S;";
    auto raw=parse_sv(unknown,"S",context);
    CHECK(raw.state==State::unsupported&&raw.raw==unknown&&raw.fields.empty()&&raw.width==0);
    CHECK(parse_sv("typedef struct packed { logic [M-1:0] a; } S;","S",context).state==State::unresolved);
    CHECK(parse_sv("typedef struct packed { logic a; logic a; } S;","S",context).state==State::invalid);
    CHECK(parse_sv("typedef struct packed { logic [2:0] a[3]; } S;","S",context).state==State::unsupported);
    CHECK(parse_sv("typedef struct packed { logic [1024:0] a; } S;","S",context).state==State::unsupported);
    const auto arithmetic=parse_sv("parameter int B=4; typedef logic [(B*2)+1:2] word;","word",context);
    CHECK(arithmetic.state==State::ready&&arithmetic.width==8);
    CHECK(parse_sv("typedef logic [3/0:0] bad;","bad",context).state==State::invalid);
    CHECK(parse_sv("typedef logic [3+1:8] legacy;","legacy",context).width==5);
    CHECK(parse_sv("typedef enum { A,B } E;","E",context).width==32);
    CHECK(parse_sv("typedef enum logic [1:0] { A=0,B=1 } E;","E",context).width==2);
    CHECK(parse_sv("typedef struct packed { logic x,y; } S;","S",context).width==2);

    std::vector<ManualField> rules{{"high",15,8,true},{"low",7,0,false}};
    auto manual=manual_descriptor(16,rules,context);
    CHECK(manual.state==State::ready&&manual.width==16&&manual.fields.size()==2);
    CHECK(import_descriptor(export_descriptor(manual),context,{}).state==State::ready);
    CHECK(import_descriptor(export_descriptor(manual),Context{"project-A:parameter-set-A","parameters-rev-B",{{"N",10}}},{}).state==State::invalid);
    CHECK(parse_sv("typedef logic [4\x27hf+4\x27h1:0] X;","X",context).state==State::unsupported);
    CHECK(manual_descriptor(16,{{"a",16,0,false}},context).state==State::invalid);
    CHECK(manual_descriptor(16,{{"a",15,8,false},{"a",7,0,false}},context).state==State::invalid);
    CHECK(manual_descriptor(16,{{"a",15,8,false},{"b",8,0,false}},context).state==State::invalid);
    CHECK(manual_descriptor(16,{{"a",15,9,false},{"b",7,0,false}},context).state==State::invalid);
    CHECK(manual_descriptor(16,{{"a",15,8,false},{"a.b",7,0,false}},context).state==State::invalid);
    CHECK(manual_descriptor(16,{{"a",0,15,false}},context).state==State::invalid);

    // Independent 128-bit raw record: changed CRC, cross-byte X/Z and mask
    // exclusion. Offsets calculated from the language, not from the decoder.
    std::string exp(128,'0'),act=exp,mask(128,'1');
    act[127-93]='1';act[127-88]='x';exp[127-87]='z';mask[127-88]='0';
    mask[127-87]='0';act[127-21]='1';
    auto ev=d03_fixture::event(128,exp,act,mask,"DIFF");
    auto decoded=decode(b,svut::event_values::analyze(ev));
    CHECK(decoded.state==State::ready&&decoded.fields.size()==10&&decoded.source.seq==ev.seq);
    const auto* u=field_at(decoded,93);const auto* l=field_at(decoded,21);
    CHECK(u&&l&&u->field.name=="upper.hdr.crc"&&l->field.name=="lower.hdr.crc");
    CHECK(u->analysis.actual=="10000x000"&&u->analysis.expected=="000000z00"&&u->analysis.mask=="111110011");
    CHECK(u->analysis.counts.known_difference==1&&u->analysis.counts.masked_unknown==2);
    CHECK(u->analysis.counts.selected==7&&l->analysis.counts.known_difference==1);
    CHECK(svut::event_values::format(u->analysis,svut::event_values::Operand::actual,svut::event_values::Format::signed_decimal).state==svut::event_values::FormatState::unknown_value);
    CHECK(decl_index(u->field,93)==8&&decl_index(u->field,85)==0);
    CHECK(decl_index(*asc,20)==0&&decl_index(*asc,16)==4);
    CHECK(decode(a,svut::event_values::analyze(ev)).state==State::invalid);
    auto real=d03_fixture::real_event(argv[1]);
    auto realRules=manual_descriptor(8,{{"hi",7,4,false},{"lo",3,0,false}},context);
    auto realDecoded=decode(realRules,svut::event_values::analyze(real));
    CHECK(realDecoded.state==State::ready&&realDecoded.source.seq==17&&field_at(realDecoded,4)->analysis.actual=="0101");
    auto missing=ev;missing.kind="AVAILABLE";missing.mask.reset();
    CHECK(field_at(decode(b,svut::event_values::analyze(missing)),93)->analysis.counts.mask_missing==9);
    std::cout<<"D09 native descriptors manual/SV, strict import, actual E03 fixture, 64/128 nested CRC/cross-byte four-state PASS\n";
}
