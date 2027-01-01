#include "sim/protocol.hpp"
#include "sim/code_coverage.hpp"
#include "sim/golden_process.hpp"
#include "core/project_ir_sources.hpp"
#include "core/bind.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <charconv>
#include <csignal>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <cstdint>
#include <regex>
#include <sstream>

namespace svut::protocol {
namespace {
using J = ir::Json;
using std::string;
using std::vector;
namespace fs = std::filesystem;
using Dict = std::map<string,string>;

const Dict resources = {
#include "protocol.inc"
};

void require(bool ok, const string& reason) {
    if (!ok) throw std::runtime_error("protocol: " + reason);
}
string read(const fs::path& p) {
    require(fs::is_regular_file(p) && fs::file_size(p) <= 16*1024*1024, "invalid file "+sv::utf8(p));
    std::ifstream f(p,std::ios::binary);
    f.exceptions(std::ios::badbit | std::ios::failbit);
    return string(std::istreambuf_iterator<char>(f), {});
}
void write(const fs::path& p, const string& bytes) {
    require(!fs::exists(fs::symlink_status(p)), "choose a new destination");
    std::ofstream f;
    f.exceptions(std::ios::badbit | std::ios::failbit);
    f.open(p,std::ios::binary);
    f << bytes;
    f.close();
}
vector<string> split(const string& s, char sep=' ') {
    std::istringstream in(s);
    vector<string> result;
    for (string x; std::getline(in,x,sep);) if (!x.empty()) result.push_back(x);
    return result;
}
string join(const vector<string>& xs, const string& sep=", ") {
    string out;
    for (auto& x:xs) { if (!out.empty()) out+=sep; out+=x; }
    return out;
}
struct Profile {
    string id, label, event, engine;
    Dict roles;
    J describe() const {
        return {{"id",id},{"label",label},{"roles",roles},{"engine",engine}};
    }
};
vector<Profile> library() {
    vector<Profile> result;
    for (auto& line:split(resources.at("catalog.tsv"),'\n')) {
        if (line.front()=='#') continue;
        auto f=split(line,'\t');
        require(f.size()==6,"invalid profile "+line);
        Profile p{f[0],f[1],f[4],f[5],{}};
        for (auto& pin:split(f[2])) p.roles[pin]="input";
        for (auto& pin:split(f[3])) p.roles[pin]="output";
        result.push_back(p);
    }
    // Composition reuses the exact bus and stream contracts. One clock,
    // one reset and one RM, with an explicit configuration barrier.
    auto contract=[&](const string& name){
        auto item=std::find_if(result.begin(),result.end(),[&](const auto& p){return p.id==name;});
        require(item!=result.end(),"missing protocol contract "+name);
        return *item;
    };
    const auto stream=contract("ready_valid");
    for(const string bus:{"apb3","axi_lite"}){
        auto control=contract(bus);
        control.id=bus=="apb3"?"apb_rv":"axi_lite_rv";
        control.label=(bus=="apb3"?string("APB3"):string("AXI4-Lite"))+" 配置 + Ready/Valid 数据流";
        control.roles.insert(stream.roles.begin(),stream.roles.end());
        control.event=stream.event;
        result.push_back(control);
    }
    return result;
}
bool combined(const string& id){return id=="apb_rv"||id=="axi_lite_rv";}

struct Setting {string name; int low,high,initial;};
const Setting knobs[]={
    {"count",1,65536,256},{"seed",1,2147483647,107},{"gap",0,1000,1},
    {"stall",0,1000,4},{"timeout",1,1000000,512},{"burst",1,256,8},
    {"outstanding",1,32,4},{"depth",1,4096,4},{"deadline",1,1000,4},{"address",0,127,80},{"burst_kind",0,2,1}
};
struct Options {
    string profile="auto", pattern="mixed", verilator, exporter;
    string access="both", reset="auto";
    std::uint32_t base=0;
    Dict mapping,params;
    string top, reviewedInputs;
    bool four=false;
    std::map<string,int> config;
    string rvMode="elastic", reviewedRtl;
    bool execute=false,strict=false,raw=false;
};
Options parse(const vector<string>& args, size_t first) {
    Options opt;
    for (auto& k:knobs) opt.config[k.name]=k.initial;
    for (size_t i=first;i<args.size();i++) {
        const auto& key=args[i];
        if (key=="--execute") {opt.execute=true; continue;}
        if (key=="--require-raw") {opt.raw=true; continue;}
        if (key=="--four-state") {opt.four=true; continue;}
        if (key=="--strict") {opt.strict=true; continue;}
        require(++i<args.size(),"missing argument for "+key);
        const string& value=args[i];
        if (key=="--profile") opt.profile=value;
        else if (key=="--top") opt.top=value;
        else if (key=="--inputs-sha256") opt.reviewedInputs=value;
        else if (key=="-P"){
            auto pair=split(value,'=');
            require(pair.size()==2&&opt.params.emplace(pair[0],pair[1]).second,"expected unique -P NAME=INTEGER");
        }
        else if (key=="--rv-mode") opt.rvMode=value;
        else if (key=="--rtl-sha256") opt.reviewedRtl=value;
        else if (key=="--pattern") opt.pattern=value;
        else if (key=="--access") opt.access=value;
        else if (key=="--reset") opt.reset=value;
        else if (key=="--base") {
            int radix=value.starts_with("0x") || value.starts_with("0X") ? 16 : 10;
            auto end=value.data()+value.size();
            auto r=std::from_chars(value.data()+(radix==16?2:0),end,opt.base,radix);
            require(r.ec==std::errc{} && r.ptr==end,"invalid 32-bit base address");
        }
        else if (key=="--verilator") opt.verilator=value;
        else if (key=="--coverage-tool") opt.exporter=value;
        else if (key=="--map") {
            require(std::count(value.begin(),value.end(),'=')==1,"expected role=port");
            auto parts=split(value,'=');
            require(parts.size()==2 && opt.mapping.emplace(parts[0],parts[1]).second,"expected unique role=port");
        } else {
            const auto k=std::find_if(std::begin(knobs),std::end(knobs),[&](auto& n){return "--"+n.name==key;});
            require(k!=std::end(knobs),"unknown option "+key);
            int n=0;
            auto v=std::from_chars(value.data(),value.data()+value.size(),n);
            require(v.ec==std::errc{} && v.ptr==value.data()+value.size() && n>=k->low && n<=k->high,"out of range "+key);
            opt.config[k->name]=n;
        }
    }
    require(std::set<string>{"mixed","continuous","random","boundary","exception"}.contains(opt.pattern),"unknown pattern");
    require(opt.rvMode=="elastic"||opt.rvMode=="registered","expected --rv-mode elastic|registered");
    require(opt.access=="both"||opt.access=="read"||opt.access=="write","expected --access both|read|write");
    require(opt.reset=="auto"||opt.reset=="low"||opt.reset=="high","expected --reset auto|low|high");
    return opt;
}

string lower(string s) {
    for (char& c:s) if (c>='A'&&c<='Z') c=char(c-'A'+'a');
    return s;
}
// Exact canonical names outrank aliases and common module/bus prefixes.
// Multiple equally good candidates must be resolved by the engineer.
int score(const string& role,const string& port) {
    static const std::map<string,vector<string>> aliases={
        {"clk",{"clock","aclk","pclk","hclk","clk_i","i_clk"}},
        {"rst_n",{"rstn","aresetn","presetn","hresetn","resetn","reset_n","rst_ni","rst","reset"}},
        {"s_valid",{"in_valid","req_valid","s_axis_tvalid","s_tvalid","tvalid","i_valid"}},
        {"s_ready",{"in_ready","req_ready","s_axis_tready","s_tready","tready","o_ready"}},
        {"s_data",{"in_data","req_data","s_axis_tdata","s_tdata","tdata","din"}},
        {"s_last",{"s_axis_tlast","s_tlast","tlast","in_last"}},
        {"s_keep",{"s_axis_tkeep","s_tkeep","tkeep","in_keep"}},
        {"m_valid",{"out_valid","rsp_valid","m_axis_tvalid","m_tvalid","tvalid","o_valid"}},
        {"m_ready",{"out_ready","rsp_ready","m_axis_tready","m_tready","tready","i_ready"}},
        {"m_data",{"out_data","rsp_data","m_axis_tdata","m_tdata","tdata","dout"}},
        {"m_last",{"m_axis_tlast","m_tlast","tlast","out_last"}},
        {"m_keep",{"m_axis_tkeep","m_tkeep","tkeep","out_keep"}},
        {"push",{"wr_en","write_en","enqueue"}},{"pop",{"rd_en","read_en","dequeue"}},
        {"level",{"count","used","occupancy"}},{"din",{"wr_data","data_in"}},{"dout",{"rd_data","data_out"}},
        {"addr",{"adr","address"}},{"we",{"write_en","wen"}},{"be",{"byte_en","wmask"}},
        {"cs_n",{"ss_n","csn"}},{"sclk",{"sck"}},{"req",{"request"}},{"ack",{"acknowledge"}}
    };
    string s=lower(port);
    if (s==role) return 4;
    for (auto suffix:{"_i","_o","_in","_out"}) if(s.ends_with(suffix)) s.resize(s.size()-string(suffix).size());
    if(s==role) return 3;
    if(aliases.contains(role)) {
        for (auto& a:aliases.at(role)) if(s==a || s.ends_with("_"+a)) return 2;
    }
    if (role.starts_with("aw") || role.starts_with("ar") || role.starts_with("w") ||
        role.starts_with("b") || role.starts_with("r")) {
        const size_t channel=(role.starts_with("aw") || role.starts_with("ar"))?2:1;
        const string separated=role.substr(0,channel)+"_"+role.substr(channel);
        if(s==separated || s.ends_with("_"+separated))return 1;
    }
    return s.ends_with("_"+role) ? 1:0;
}
struct Match {
    Profile profile;
    Dict mapped;
    vector<string> issues;
    int rank=0;
};
int fixedWidth(const string& role) {
    static const std::map<string,int> fixed={
        {"awlock",1},{"arlock",1},{"awcache",4},{"arcache",4},{"awqos",4},{"arqos",4},
        {"awregion",4},{"arregion",4},{"awprot",3},{"arprot",3},{"pprot",3},{"awlen",8},{"arlen",8},{"awburst",2},{"arburst",2},{"awsize",3},{"arsize",3},
        {"bresp",2},{"rresp",2},{"hsize",3},{"htrans",2},{"hburst",3},{"hresp",1}
    };
    static const std::set<string> controls={
        "clk","rst_n","s_valid","s_ready","m_valid","m_ready","s_last","m_last","in_valid","out_ready",
        "in_ready","out_valid","flush","psel","penable","pwrite","pready","pslverr","push","pop","full",
        "empty","ack","start","busy","done","timeout","success","re","we","cyc","stb","err","bit_valid",
        "abort_frame","baud_tick","miso","mosi","cs_n","sclk","tx","scl","sda_i","sda_oe","enable",
        "invert","rise","fall","pin","sampled","periodic","load","sub","clip","div0","wave","valid",
        "hsel","hwrite","hready","hreadyout","awvalid","awready","arvalid","arready","wvalid","wready",
        "bvalid","bready","rvalid","rready","wlast","rlast"
    };
    if (fixed.contains(role)) return fixed.at(role);
    return controls.contains(role)?1:0;
}
Match match(const Profile& p,const J& ports,const Options& opt) {
    Match m{p,{},{},0};
    std::set<string> used;
    std::map<string,int> bits;
    for (auto& [role,dir]:p.roles) {
        string pick;
        bool tied=false;
        int best=0;
        for (auto& item:ports) {
            if(item["direction"]!=dir) continue;
            auto name=item.at("name").get<string>();
            int weight=opt.mapping.contains(role)?(opt.mapping.at(role)==name?10:0):score(role,name);
            if(weight>best) { best=weight;pick=name;tied=false; }
            else if(weight && weight==best) tied=true;
        }
        if (pick.empty()||tied||!used.insert(pick).second) {
            m.issues.push_back(role+" ("+dir+"): missing or ambiguous");
            continue;
        }
        m.mapped[role]=pick;
        m.rank+=100+best;
        auto item=std::find_if(ports.begin(),ports.end(),[&](const auto& x){return x.at("name")==pick;});
        bits[role]=item->at("width").is_null()?0:item->at("width").get<int>();
        if (!bits[role]||bits[role]>1024||(fixedWidth(role)&&bits[role]!=fixedWidth(role)))
            m.issues.push_back(role+": invalid width");
    }
    for(auto& [k,v]:opt.mapping) if(!p.roles.contains(k)&&
        !(k==v && std::any_of(ports.begin(),ports.end(),[&](const J& pin){
            return pin.at("direction")=="output"&&pin.at("name")==k&&!used.contains(k);
        }))) m.issues.push_back("unknown role "+k);
    for(auto& pin:ports) {
        const string name=pin.at("name");
        if(pin.at("direction")!="output" && !used.contains(name)) m.issues.push_back("unbound input "+name);
    }
    auto equal=[&](string a,string b,int ratio=1){
        if(bits.contains(a)&&bits.contains(b)&&bits[a]!=ratio*bits[b]) m.issues.push_back(a+" / "+b+" width mismatch");
    };
    equal("pwdata","prdata"); equal("pwdata","pstrb",8); equal("wdata","wstrb",8);
    equal("wdata","rdata");equal("wdata","be",8);equal("dat_w","dat_r");equal("dat_w","sel",8);
    equal("s_data","s_keep",8);equal("m_data","m_keep",8);equal("awid","bid");equal("arid","rid");
    equal("awid","arid"); equal("awaddr","araddr"); equal("din","dout"); equal("req","grant");
    if(p.id=="axis_width") equal("m_data","s_data",2);
    if(p.id=="ready_valid"||combined(p.id)) equal("m_data","s_data");
    if(p.id=="fallthrough") equal("out_data","in_data");
    if(p.id=="apb3" || p.id=="apb4" || p.id=="apb_rv"){
        const int n=bits["pwdata"];
        if(n!=8 && n!=16 && n!=32) m.issues.push_back("APB requires 8/16/32-bit data");
    }
    if(p.engine=="axi" || p.engine=="apb" || p.engine=="ahb" || p.engine=="wishbone") {
        const string addr=p.engine=="axi"?"awaddr":p.engine=="apb"?"paddr":p.engine=="ahb"?"haddr":"addr";
        const int alignment=p.id=="axi4"?4096:p.engine=="axi"?bits["wdata"]/8:
                            p.engine=="apb"?bits["pwdata"]/8:p.engine=="ahb"?bits["hwdata"]/8:1;
        if(alignment>0 && opt.base%alignment) m.issues.push_back("base address must align to "+std::to_string(alignment)+" bytes");
        if(bits[addr]>0 && bits[addr]<32 && opt.base>>bits[addr])m.issues.push_back("base exceeds address width");
    }
    if(p.id=="axi4"){
        const auto beats=opt.config.at("burst"), kind=opt.config.at("burst_kind");
        if(kind==0 && beats>16) m.issues.push_back("FIXED supports up to 16 beats");
        if(kind==2 && beats!=2 && beats!=4 && beats!=8 && beats!=16)
            m.issues.push_back("WRAP requires 2, 4, 8 or 16 beats");
        if(bits["awid"]<6 && opt.config.at("outstanding")>(1<<bits["awid"]))
            m.issues.push_back("outstanding count exceeds distinct ID space");
    }
    if(p.id=="ahb_lite"){
        equal("hwdata","hrdata");
        if(bits["hwdata"]<8 || (bits["hwdata"]&(bits["hwdata"]-1))) m.issues.push_back("AHB width");
    }
    if(p.id=="axi4"||p.id=="axi_lite"||p.id=="axi_lite_rv"){
        int width=bits["wdata"];
        if(width<8||(width&(width-1))||(p.id=="axi4" && bits["awaddr"]<12)) m.issues.push_back("AXI data or address width");
        if((p.id=="axi_lite"||p.id=="axi_lite_rv") && width!=32 && width!=64) m.issues.push_back("AXI-Lite requires 32/64-bit data");
        if(p.id=="axi4" && opt.config.at("burst")*width>4096*8) m.issues.push_back("burst exceeds 4 KiB");
    }
    return m;
}

string constants(const Options& opt) {
    string s;
    for (auto& [key,n]:opt.config) {
        string name=key;
        for (char& c:name) if(c>='a' && c<='z') c=char(c-'a'+'A');
        s+="    localparam integer "+name+" = "+std::to_string(n)+";\n";
    }
    s+="    localparam logic [31:0] BASE_ADDR = 32'd"+std::to_string(opt.base)+";\n";
    s+="    localparam bit READ_ONLY = "+string(opt.access=="read"?"1":"0")+";\n";
    s+="    localparam bit WRITE_ONLY = "+string(opt.access=="write"?"1":"0")+";\n";
    for (string mode:{"random","continuous","boundary","exception","mixed"}) {
        string name=mode;
        for (char& c:name) if(c>='a' && c<='z') c=char(c-'a'+'A');
        s+="    localparam bit IS_"+name+" = "+(opt.pattern==mode?"1":"0")+";\n";
    }
    return s;
}
string include(const string& file) {return "`include \""+file+"\"\n";}

// Only unconditional, scalar constant drivers in a simple module prefix are
// eligible. A missing observation never changes the scope. Recheck the
// declared constants at run time as independent, non-vacuous properties.
J applicability(const Match& m,const fs::path& path) {
    J fixed=J::object();
    if(m.profile.engine!="apb"||!m.issues.empty())return fixed;
    // Macros/includes and generate constructs require elaboration, so leave
    // those points in scope rather than inferring a capability.
    if(read(path).find('`')!=string::npos)return fixed;
    const auto source=preprocess(path);
    if(source.find('"')!=string::npos || source.find('\\')!=string::npos)return fixed;
    const auto text=sv::normalized(source);
    const std::regex stop(R"(\b(always\w*|initial|begin|if|case|for|generate|function|task|endmodule)\b)");
    std::smatch cut;
    if(!std::regex_search(text,cut,stop))return fixed;
    const auto prefix=text.substr(0,cut.position());
    const std::regex direct(R"(assign ([a-zA-Z_][a-zA-Z_0-9]*) *= *1'[bB]([01]))");
    for(const auto& statement:split(prefix,';')){
        auto stmt=string(sv::trim(statement));
        std::smatch hit;
        if(!std::regex_match(stmt,hit,direct))continue;
        for(const string role:{"pready","pslverr"}){
            if(m.mapped.at(role)!=hit.str(1) || hit.str(2)!=(role=="pready"?"1":"0"))continue;
            const auto port=hit.str(1);
            const std::regex ref("\\b"+port+"\\b");
            // One declaration, one driver. Reject additional references rather
            // than attempting elaboration of conditional/multiple drivers.
            if(std::distance(std::sregex_iterator(text.begin(),text.end(),ref),std::sregex_iterator())==2)
                fixed[role]={{"port",port},{"value",hit.str(2)=="1"?1:0},{"proof",stmt+";"}};
        }
    }
    return fixed;
}

// Sample settled pins at the falling edge before each checked rising edge.
// Only print the bounded window on an error, not once per transaction.
string sampleWindow(const std::map<string,int>& widths) {
    string decl,record,header="time prior_cycles prior_transfers",fmt="%0t %0d %0d",
           args="sample_time[k], sample_cycles[k], sample_transfers[k]";
    for(auto& [role,bits]:widths){
        if(role=="clk")continue;
        decl+="    logic ["+std::to_string(bits-1)+":0] sample_"+role+" [0:11];\n";
        record+="        sample_"+role+"[head] = "+role+";\n";
        header+=" "+role;fmt+=" %h";args+=", sample_"+role+"[k]";
    }
    return decl+
        "    time sample_time [0:11]; integer sample_cycles [0:11], sample_transfers [0:11];\n"
        "    integer head=0, samples=0;\n"
        "    always @(negedge clk) begin\n"
        "        sample_time[head]=$time; sample_cycles[head]=cycles; sample_transfers[head]=transfers;\n"+record+
        "        head=(head+1)%12; if(samples<12) samples++;\n"
        "    end\n"
        "    task automatic show_window;\n"
        "        $display(\"SVUT_PINS "+header+"\");\n"
        "        for (int j=0;j<samples;j++) begin\n"
        "            int k; k=(head+12-samples+j)%12;\n"
        "            $display(\"SVUT_SAMPLE "+fmt+"\", "+args+");\n"
        "        end\n    endtask\n";
}

#include "protocol_checks.inc"

Files generate(const Match& m, const DutInfo& dut, const J& ports, const Options& opt,
               const string& checker, J& manifest) {
    const auto& p=m.profile;
    const auto& id=p.id;
    vector<string> inputs,driverPorts,observePorts,signals,wires;
    string clear;
    driverPorts={"input logic clk","output logic rst_n","output logic finished"};
    observePorts={"input logic clk","input logic rst_n"};
    signals={"logic clk=0, rst_n, finished;"};
    std::map<string,int> widths;
    for (auto& [role,name]:m.mapped) {
        require(std::all_of(name.begin(),name.end(),sv::id_char),"non-simple port "+name);
        const string& dir=p.roles.at(role);
        auto actual=std::find_if(ports.begin(),ports.end(),[&](const auto& x){return x.at("name")==name;});
        int width=widths[role]=actual->at("width").get<int>();
        const auto& pin=*std::find_if(dut.ports.begin(),dut.ports.end(),[&](auto& x){return x.name==name;});
        require(pin.unpacked_dim.empty()&&!pin.is_custom_type(),"only packed logic ports are supported");
        bool invert=role=="rst_n" && manifest.at("reset")=="high";
        wires.push_back("."+name+"("+(invert?"!":"")+role+")");
        if(role=="clk"||role=="rst_n") continue;
        string type=pin.is_signed?"logic signed ":"logic ";
        if(width!=1)type+="["+std::to_string(width-1)+":0] ";
        signals.push_back(type+role+";");
        observePorts.push_back("input "+type+role);
        driverPorts.push_back((dir=="input"?"output ":"input ")+type+role);
        if(dir=="input"){
            inputs.push_back(role);
            clear+="        "+role+" = '0;\n";
        }
    }
    // A partial-width checker can otherwise silently truncate a DUT port
    // under -Wno-fatal. Never credit an unconnected local variable by name.
    ParseOptions rmOptions;
    rmOptions.top_module="svut_rm";
    auto rmFile=sv::path_from_utf8(manifest.at("checker").get<string>());
    auto checkerPins=inspect_bindings(parse_file(rmFile,rmOptions));
    checkOperands(preprocess(rmFile,rmOptions));
    require(sha256_file(rmFile)==sha256(checker),"checker changed during inspection");
    manifest["checker_inputs"]=J::object();
    for(auto& port:checkerPins.at("ports")){
        auto name=port.at("name").get<string>();
        require(port.at("direction")=="input","checker must be passive: "+name);
        require(widths.contains(name)||name=="clk"||name=="rst_n","unbound checker input "+name);
        int bits=widths.contains(name)?widths.at(name):1;
        require(port.at("width")==bits,"checker width mismatch: "+name+" requires "+std::to_string(bits)+" bits");
        manifest["checker_inputs"][name]=bits;
    }
    Files files;
    files["user_rm.sv"]=checker;
    const string portsText=join(observePorts,",\n    ");
    const string section=constants(opt);
    const string driver="module svut_driver(\n    "+join(driverPorts,",\n    ")+"\n);\n";
    string prefix=driver+section;
    if(combined(id))prefix+="`define SVUT_ready_valid\n`define SVUT_joint\n";
    for(string feature:{"ready_valid","axis","axis_width","axis_sink","fallthrough","apb4","axi4"})
        if(id==feature) prefix+="`define SVUT_"+feature+"\n";
    files["driver.sv"]=prefix+resources.at("driver.svh")+"\n"+include("stimulus.svh")+
        "    initial begin\n        finished=0; rst_n=0;\n"+clear+"        repeat(3) tick();\n        rst_n=1;\n"
        "        exercise();\n        rst_n=0;\n"+clear+
        "        repeat(3) tick();\n        rst_n=1;\n        tick();\n"
        "        finished=1;\n    end\nendmodule\n";
    string stimulus=resources.at("patterns/"+p.engine+".svh");
    if (p.engine=="exhaustive") {
        int total=0;
        for(auto& r:inputs) total+=widths.at(r);
        string how=total<=18?"(1 << "+std::to_string(total)+")":"COUNT";
        stimulus=std::regex_replace(stimulus,std::regex("@INPUTS@"),"{"+join(inputs)+"}");
        stimulus=std::regex_replace(stimulus,std::regex("@LIMIT@"),how);
        stimulus=std::regex_replace(stimulus,std::regex("@WIDTH@"),std::to_string(total));
    }
    if(combined(id)){
        const std::regex task("task automatic exercise;");
        stimulus=std::regex_replace(stimulus,task,"task automatic configure_bus;")+
                 "\n"+std::regex_replace(resources.at("patterns/stream.svh"),task,"task automatic stream_data;")+
                 "\n"+resources.at("patterns/"+p.engine+"_csr.svh")+"\n"+resources.at("patterns/joint.svh");
    }
    files["stimulus.svh"]=stimulus;
    const auto history=resources.find("monitor/"+id+".svh");
    files["monitor.sv"]="module svut_monitor(\n    "+portsText+"\n);\n"
        "    integer cycles=0, transfers=0;\n"+sampleWindow(widths)+fieldMonitor(m,checker,manifest)+(history==resources.end()?string{}:history->second)+
        "    always @(posedge clk) if (rst_n) begin\n        cycles++;\n"
        "        if ("+p.event+") transfers++;\n    end\n"
        "    svut_rm rm(.*);\nendmodule\n";
    string sva="module svut_sva(\n    "+portsText+"\n);\n"+section;
    if(combined(id))sva+=resources.at("rules/ready_valid.svh");
    if(resources.contains("rules/"+id+".svh")) sva+=resources.at("rules/"+id+".svh");
    string functional;
    const string sample="@(posedge clk) disable iff (!rst_n) ";
    J expected=J::array();
    std::set<string> unique;
    string rules=combined(id)?
        resources.at(id=="apb_rv"?"rules/apb3.rules":"rules/axi_lite.rules")+"\n"+resources.at("rules/ready_valid.rules"):
        resources.at("rules/"+id+".rules");
    if(combined(id)){
        const string success=id=="apb_rv"?"psel && penable && pready && pwrite && !pslverr":"bvalid && bready && bresp==0";
        sva+="    bit configured;\n"
             "    always @(posedge clk) if (!rst_n) configured<=0; else if ("+success+") configured<=1;\n";
        rules+="\n0 configured_before_data s_valid => configured\nbin configured_transfer configured && s_valid && s_ready\n";
        if(opt.pattern=="mixed"||opt.pattern=="exception"){
            expected.push_back("bin_reset_inflight");
            functional+="    bin_reset_inflight: cover property (@(posedge clk) !rst_n && pending>0);\n";
        }
    }
    for(const auto& [role,claim]:manifest.at("constants").items())
        rules+="\n0 constant_"+role+" psel && penable => "+role+" == 1'b"+claim.at("value").dump()+"\n";
    for(auto& line:split(rules,'\n')){
        if(line[0]=='#')continue;
        auto fields=split(line);
        const auto kind=fields.at(0), key=fields.at(1);
        if((id=="ready_valid"||combined(id)) && key=="push" && opt.rvMode!="registered")continue;
        const auto expression=line.substr(kind.size()+key.size()+2);
        const string cover=(kind=="bin"?"bin_":"active_")+key;
        require(unique.insert(cover).second,"duplicate cover "+cover);
        expected.push_back(cover);
        if(kind=="bin") {
            functional+="    "+cover+": cover property ("+sample+"("+expression+"));\n";
        } else {
            const auto mid=expression.find(" => ");
            require(mid!=string::npos,"bad rule: "+line);
            string trigger="("+expression.substr(0,mid)+")";
            string requirement="("+expression.substr(mid+4)+")";
            string delay=kind=="0"?" |-> ":kind=="1"?" |=> ":" |=> ##1 ";
            sva+="    ap_"+key+": assert property ("+sample+trigger+delay+requirement+
                ") else begin tb.mon.show_window(); $fatal(1,\"ap_"+key+" t=%0t assertion failed\",$time); end\n";
            functional+="    "+cover+": cover property ("+sample+trigger+
                (kind=="0"?"":" ##"+kind+" 1'b1")+");\n";
        }
    }
    files["coverage.svh"]=functional;
    files["assertions.sv"]=sva+include("coverage.svh")+"endmodule\n"
        "bind svut_monitor svut_sva properties_i (.*);\n";
    manifest["expected"]=expected;
    vector<string> overrides;
    for(auto& [name,value]:opt.params)overrides.push_back("."+name+"("+value+")");
    const auto parameters=overrides.empty()?string{}:" #("+join(overrides)+")";
    files["tb.sv"]="`timescale 1ns/1ps\n"
        "`define CHECK(act,refval) begin if ((^(act)) === 1'bx || (^(refval)) === 1'bx) "
        "begin tb.mon.show_window(); $fatal(1,\"%m t=%0t UNKNOWN %s expected=%h got=%h\",$time,`\"act`\",refval,act); end "
        "if ((act) !== (refval)) "
        "begin tb.mon.show_window(); $fatal(1,\"%m t=%0t %s expected=%h got=%h\",$time,`\"act`\",refval,act); end tb.mon.mark(`\"act`\"); checks++; end\n"
        +include("user_rm.sv")+include("driver.sv")+include("monitor.sv")+"`ifndef SVUT_RM_ONLY\n"+include("assertions.sv")+"`endif\n"+
        "module tb;\n    "+join(signals,"\n    ")+"\n"
        "    always #5 clk=~clk;\n    "+dut.module_name+parameters+" dut(\n        "+join(wires,",\n        ")+"\n    );\n"
        "    svut_driver driver(.*);\n    svut_monitor mon(.*);\n"
        "    initial begin\n        wait(finished); @(negedge clk); #1; mon.audit();\n"
        "        if (mon.rm.checks<=0 || mon.transfers<=0) $fatal(1,\"no transfers or checks\");\n"
        "        $display(\"RM_PASS checks=%0d transfers=%0d cycles=%0d\",mon.rm.checks,mon.transfers,mon.cycles);\n"
        "        $finish;\n    end\n"
        "    initial begin repeat(20000000) @(posedge clk); $fatal(1,\"watchdog\"); end\nendmodule\n";
    return files;
}


#include "protocol_sources.inc"

J evaluate(const fs::path& root,const J& manifest,const Options& opt) {
    const auto project=root/"project", session=root/"session";
    const auto rtl=fs::canonical(sv::path_from_utf8(manifest.at("rtl").get<string>()));
    auto command=vector<string>{"project-ir","create",sv::utf8(rtl),sv::utf8(project)};
    for(auto [key,arg]:{std::pair{"clk","--clk"},std::pair{"rst_n","--rst"}}){
        if(manifest.at("bindings").contains(key)){
            command.push_back(arg);command.push_back(manifest.at("bindings").at(key));
        }
    }
    if(manifest.at("bindings").contains("rst_n")){
        command.push_back("--rst_pol");command.push_back(manifest.at("reset"));
    }
    command.insert(command.end(),{"-m",manifest.at("module").get<string>()});
    for(auto& [key,val]:opt.params)command.insert(command.end(),{"-P",key+"="+val});
    ir::create_project(command);
    auto plan=code_coverage::plan_sva(project,root/"tb.sv",opt.verilator,opt.exporter,session);
    const auto& closure=plan.at("native_source_closure").at("files");
    std::set<string> design;
    for(auto& [name,meta]:manifest.at("inputs").items())if(!meta.at("filelist").get<bool>()){
        require(closure.at(name)==meta.at("sha256"),"source changed: "+name);
        design.insert(name);
    }
    require(closure.size()==manifest.at("files").size()+design.size(),"unexpected transitive sources");
    verifyInputs(manifest);
    for(auto& [name,hash]:manifest.at("files").items())
        require(closure.at(sv::utf8(root/name))==hash,"compiled file differs: "+name);
    auto receipt=code_coverage::execute_plan(session,plan.at("plan_sha256").get<string>());
    auto view=code_coverage::inspect(project,{session/"snapshot.json"}).at("snapshots").at(0);
    require(view.at("native_evidence_state")=="VERIFIED","unverified native evidence");
    write(root/"inspect.json",view.dump(2)+"\n");
    auto log=read(session/"runtime.log");
    std::smatch counts;
    require(log.find("%Error")==string::npos && log.find("Assertion failed")==string::npos &&
        std::regex_search(log,counts,std::regex(R"(RM_PASS checks=([1-9]\d*) transfers=([1-9]\d*) cycles=([1-9]\d*))")),
        "missing or failed RM/monitor result");
    auto fields=readFields(log,manifest);
    bool checkedFour=opt.four||opt.strict;
    if(checkedFour)fourState(root,plan,manifest,fields,counts.str());
    verifyInputs(manifest);
    J raw=J::object(),metrics=J::object(),hits=J::object();
    J missingIds=J::array(),missing=J::array(),rawMissing=J::array(),na=J::array();
    const auto& fixed=manifest.at("constants");
    // Classify by pre-run proof and exact point identity, including *hit*
    // transitions (e.g. initialization 0->1 on a tied-high output).
    auto point=[&](const string& metric,const string& label,bool hit,const string& role="",const string& key=""){
        for(auto* target:{&raw,&metrics})
            if(!target->contains(metric))(*target)[metric]={0,0};
        auto count=[&](J& data) {
            auto& row=data[metric];
            row[0]=row[0].get<int>()+int(hit);row[1]=row[1].get<int>()+1;
        };
        count(raw);
        if(!hit)rawMissing.push_back(label);
        if(!opt.raw && !role.empty() && fixed.contains(role)){
            if(metric!="toggle")require(!hit,"constant contradicted by "+label);
            na.push_back({{"metric",metric},{"point",label},{"hit",hit},{"role",role},
                          {"proof",fixed.at(role).at("proof")}});
        } else {
            count(metrics);
            if(!hit){missing.push_back(label);missingIds.push_back(key.empty()?label:key);}
        }
    };
    auto snap=ir::parse(read(session/"snapshot.json"),"native coverage");
    for(auto& pt:snap.at("points")) if(design.contains(pt.at("reported_path").get<string>())){
        require(pt.at("availability")=="MEASURED","unmeasured DUT point");
        auto metric=pt.at("metric").get<string>();
        auto name=pt.at("native_fields").value("o","");
        string role;
        if(metric=="toggle"&&manifest.at("inputs").at(pt.at("reported_path").get<string>()).at("snapshot")==manifest.at("top_source"))for(const auto& [key,val]:fixed.items()){
            const auto pin=val.at("port").get<string>();
            if(name==pin+":0->1"||name==pin+":1->0")role=key;
        }
        bool hit=std::stoull(pt.at("count").get<string>())>=std::stoull(pt.at("threshold").get<string>());
        auto label=metric+" L"+pt.at("line").dump()+" "+name;
        if(metric=="branch"&&name.starts_with("cond_")&&pt.contains("column"))
            label+=" column "+pt.at("column").dump();
        if(design.size()>1)label=sv::path_from_utf8(pt.at("reported_path").get<string>()).filename().string()+" "+label;
        if(metric=="fsm_state"||metric=="fsm_arc")metric="fsm";
        point(metric,label,hit,role,pt.at("point_id").get<string>());
    }
    require(!raw.empty(),"no DUT metrics");
    for(auto& [k,row]:view.at("summary").items()){
        require(row.at("excluded")==0&&row.at("stale")==0,"stale or excluded point");
        if(!raw.contains(k))metrics[k]=raw[k]=J::array({0,0});
        require(raw[k]==J::array({row.at("covered"),row.at("total")}),"DUT denominator mismatch: "+k);
    }
    require(raw.size()==view.at("summary").size(),"unaccounted DUT metric");
    for(auto& item:view.at("user_covers")){
        const string name=item.at("name");
        require(!hits.contains(name),"duplicate activation "+name);
        hits[name]=item.at("count");
    }
    unsigned activations=0;
    for(const string name:manifest.at("expected")){
        require(hits.contains(name),"missing cover "+name);
        const bool assertion=name.starts_with("active_");
        const auto num=hits.at(name).get<unsigned>();
        if(assertion)activations+=num;
        string role;
        if(name=="active_wait_one"||name=="active_wait_hold"||name=="bin_waited")role="pready";
        if(name=="bin_read_err"||name=="bin_write_err")role="pslverr";
        point(assertion?"sva":"functional",name,num!=0,role);
    }
    for(auto key:{"sva","functional"})require(metrics.at(key)[1]>0,"empty coverage category");
    require(hits.size()==manifest.at("expected").size(),"unexpected coverage records");
    // A zero denominator is visible even if all native counters toggled.
    J unverified=J::array();
    for(auto& [name,row]:fields.items())if(row.at("required")==0){
        unverified.push_back(name);
        missing.push_back("unreached check "+name);
        missingIds.push_back("check:"+name);
        rawMissing.push_back("unreached check "+name);
    }
    bool full=missing.empty();
    // All mismatches and assertion failures have already failed the run.
    // A targeted (e.g. read-only) run may legitimately leave bins unvisited.
    const bool passed=full || (!opt.strict && unverified.empty());
    return {{"dut",manifest.at("module")},{"profile",manifest.at("profile")},{"passed",passed},{"full",full},{"strict",opt.strict},
        {"comparisons",std::stoul(counts[1])},{"transfers",std::stoul(counts[2])},{"cycles",std::stoul(counts[3])},
        {"coverage",metrics},{"raw_coverage",raw},{"raw_missing",rawMissing},{"not_applicable",na},
        {"raw_full",rawMissing.empty()},{"hits",hits},{"activations",activations},{"missing",missing},
        {"lcov_status",receipt.at("lcov_status")},{"snapshot_sha256",receipt.at("snapshot_sha256")},
        {"four_state",checkedFour?"PASS":"NOT_RUN"},{"sva_execution","VERILATOR"},
        {"missing_ids",missingIds},{"fields",fields},{"unverified_outputs",unverified},{"evidence","VERIFIED"},{"formal_signoff",false}};
}
} // namespace

int cli(const vector<string>& args) {
    require(args.size()>1,"expected list, detect, generate or run");
    const string cmd=args[1];
    auto profiles=library();
    if (cmd=="list"){
        J result=J::array();
        for(auto& profile:profiles)result.push_back(profile.describe());
        std::cout<<result.dump(2)<<"\n";return 0;
    }
    const bool detect=cmd=="detect",run=cmd=="run";
    require((detect||run||cmd=="generate")&&args.size()>=(detect?3u:5u),"expected RTL [CHECKER NEW_DIR]");
    auto opt=parse(args,detect?3:5);
    require(!run||(opt.execute&&!opt.verilator.empty()&&!opt.exporter.empty()),
            "run requires --execute --verilator ABS --coverage-tool ABS");
    const auto path=fs::canonical(sv::path_from_utf8(args[2]));
    const auto fingerprint=sha256_file(path);
    require(opt.reviewedRtl.empty()||opt.reviewedRtl==fingerprint,"RTL changed since detection; review bindings again");
    auto inputs=designInputs(path,opt.top);
    auto dut=ir::elaborate(inputs,"posedge",opt.params);
    auto graph=describeInputs(inputs,path,dut.dut_file,opt.params);
    require(opt.reviewedInputs.empty()||graph.at("input_sha256")==opt.reviewedInputs,
            "dependencies changed since detection; review bindings again");
    auto inventory=inspect_bindings(dut);
    auto& ports=inventory.at("ports");
    vector<Match> matches;
    for(auto& p:profiles) if(opt.profile=="auto"||p.id==opt.profile) {
        // Sidebands which are legal at zero are initialized by the driver.
        vector<string> optional;
        if(p.id=="apb4") optional={"pprot"};
        if(p.id=="axi_lite"||p.id=="axi4"||p.id=="axi_lite_rv") optional={"awprot","arprot"};
        if(p.id=="axi4") for(string base:{"aw","ar"})
            for(string suffix:{"cache","lock","qos","region"}) optional.push_back(base+suffix);
        for(auto& role:optional) {
            if(opt.mapping.contains(role)||std::any_of(ports.begin(),ports.end(),[&](const J& pin){
                return pin.at("direction")=="input" && score(role,pin.at("name").get<string>())>0;
            })) p.roles[role]="input";
        }
        matches.push_back(match(p,ports,opt));
    }
    require(!matches.empty(),"unknown profile "+opt.profile);
    auto rank=[](const Match& m){return m.rank-static_cast<int>(m.issues.size())*10000;};
    std::stable_sort(matches.begin(),matches.end(),[&](auto& a,auto& b){return rank(a)>rank(b);});
    auto& chosen=matches.front();
    if(matches.size()>1 && rank(matches[1])==rank(chosen))chosen.issues.push_back("ambiguous profiles; select one explicitly");
    J extra=J::array();
    for(auto& pin:ports)if(pin.at("direction")=="output"){
        auto name=pin.at("name").get<string>();
        if(std::any_of(chosen.mapped.begin(),chosen.mapped.end(),[&](auto& kv){return kv.second==name;}))continue;
        if(chosen.profile.roles.contains(name)||name=="finished"||name=="clk"||name=="rst_n"||pin.at("width").is_null()){
            chosen.issues.push_back("unbound output "+name);continue;
        }
        chosen.profile.roles[name]="output";
        chosen.mapped[name]=name;
        extra.push_back(name);
    }
    if(combined(chosen.profile.id) && opt.access!="both")
        chosen.issues.push_back("joint verification requires write and readback");
    string polarity=opt.reset=="auto"?dut.rst_pol:opt.reset;
    if(opt.reset=="auto" && chosen.mapped.contains("rst_n") && chosen.mapped.at("rst_n")!=dut.rst_name){
        auto name=lower(chosen.mapped.at("rst_n"));
        polarity=name.ends_with("_n") || name.ends_with("resetn") || name.ends_with("rstn") || name.ends_with("_ni")?"low":"high";
    }
    if((opt.base || opt.access!="both") && !std::set<string>{"axi","apb","ahb","wishbone"}.contains(chosen.profile.engine))
        chosen.issues.push_back("base and access require a memory-mapped bus");
    J manifest={{"schema","svut.protocol.v1"},{"module",dut.module_name},{"rtl",sv::utf8(path)},{"rtl_sha256",fingerprint},
        {"profile",chosen.profile.id},{"label",chosen.profile.label},{"bindings",chosen.mapped},{"ports",ports},
        {"roles",chosen.profile.roles},{"access",opt.access},{"base",opt.base},{"reset",polarity},{"issues",chosen.issues},{"config",opt.config},{"pattern",opt.pattern}};
    manifest.update(graph);
    manifest["extra_outputs"]=extra;
    manifest["obligations"]=obligations(chosen);
    require(opt.rvMode=="elastic" || combined(chosen.profile.id) || chosen.profile.id=="ready_valid","--rv-mode registered requires ready_valid");
    manifest["rv_mode"]=opt.rvMode;
    manifest["constants"]=applicability(chosen,dut.dut_file);
    manifest["require_raw"]=opt.raw;
    manifest["strict"]=opt.strict;
    manifest["four_state_requested"]=opt.strict||opt.four;
    if (detect) {std::cout<<manifest.dump(2)<<"\n";return 0;}
    require(chosen.issues.empty(),join(chosen.issues));
    auto rm=fs::canonical(sv::path_from_utf8(args[3]));
    const auto checker=read(rm);
    manifest["checker"]=sv::utf8(rm);
    require(std::regex_search(checker,std::regex(R"(\bmodule\s+svut_rm\b)")),"expected a passive module svut_rm");
    auto files=generate(chosen,dut,ports,opt,checker,manifest);
    auto root=fs::weakly_canonical(fs::absolute(sv::path_from_utf8(args[4])));
    require(!fs::exists(fs::symlink_status(root)) && fs::create_directories(root),"choose a new output directory");
    root=fs::canonical(root);
    for(auto& [name,data]:files){
        write(root/name,data);
        manifest["files"][name]=sha256(data);
    }
    archiveInputs(root,inputs,manifest);
    write(root/"protocol.json",manifest.dump(2)+"\n");
    if(!run) {std::cout<<manifest.dump(2)<<"\n";return 0;}
    J report;
    std::signal(SIGTERM,golden::cancel_captures);
    try {
        report=evaluate(root,manifest,opt);
        require(!golden::cancelled(),"simulation cancelled");
    }
    catch(const std::exception& e) {
        string first;
        for(auto filename:{"session/four-runtime.log","session/runtime.log"})if(fs::is_regular_file(root/filename)){
            std::istringstream log(read(root/filename));
            for(string line;std::getline(log,line);)
                if(line.starts_with("SVUT_SKIP ")||line.find("%Fatal:")!=string::npos||line.find("%Error")!=string::npos||line.find("FATAL:")!=string::npos){first=line;break;}
            if(!first.empty())break;
        }
        write(root/"failure.json",J{{"error",e.what()},{"cancelled",golden::cancelled()},{"first_error",first},{"passed",false},
              {"formal_signoff",false},{"rtl_sha256",fingerprint}}.dump(2)+"\n");
        if(!first.empty())std::cerr<<first<<"\n";
        throw;
    }
    write(root/"report.json",report.dump(2)+"\n");
    std::cout<<report.dump(2)<<"\n";
    return report.at("passed")==true?0:1;
}
} // namespace svut::protocol
