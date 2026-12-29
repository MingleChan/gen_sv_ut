#include "core/generator.hpp"
#include <iostream>
#include <stdexcept>
using namespace svut;
void require(bool test,const char* msg){if(!test)throw std::runtime_error(msg);}
int main(){
 try{
    DutInfo d;d.module_name="demo";d.dut_file="demo.sv";d.has_clk_port=true;d.clk_name="clk";d.has_rst_port=true;d.rst_name="rst_n";
    for(auto [name,direction]: {std::pair{"clk","input"}, {"rst_n","input"}, {"rq","input"}, {"rs","output"}, {"csr_in","input"}, {"csr_out","output"}}){
        PortInfo p;p.name=name;p.direction=direction;p.data_type="logic";d.ports.push_back(p);
    }
    const auto normal=build_context(d,"frozen");
    require(normal.at("IF_SIGNAL_DECLS").find("ut_drv_csr_in")!=std::string::npos,"legacy input not driven");
    claim_auxiliary(d,"csr_in","csr-demo");claim_auxiliary(d,"csr_out","csr-demo");
    for(const auto* port:{"csr_in","clk","unknown"}){
        bool rejected=false;try{claim_auxiliary(d,port,"other");}catch(const std::invalid_argument&){rejected=true;}
        require(rejected,"overlap or nonexistent physical port accepted");
    }
    const auto aux=build_context(d,"frozen");
    require(aux.at("IF_SIGNAL_DECLS").find("logic csr_in;")!=std::string::npos,"missing auxiliary input declaration");
    require(aux.at("IF_SIGNAL_DECLS").find("logic csr_out;")!=std::string::npos,"missing auxiliary output declaration");
    require(aux.at("IF_SIGNAL_DECLS").find("ut_drv_csr_in")==std::string::npos,"double auxiliary driver");
    for(auto key:{"IF_DRV_CB_SIGNALS","IF_MON_CB_SIGNALS","IF_RESET_SIGS_BODY","SVA_AUTO_CHECKS","DRV_DRIVE_PAYLOAD_BODY"}){
        require(aux.at(key).find("csr_")==std::string::npos,"auxiliary port leaked into generic driver/checker");
    }
    require(aux.at("DUT_PORT_CONNS").find(".csr_in(dut_if_inst.csr_in)")!=std::string::npos,"lost physical input connection");
    require(aux.at("DUT_PORT_CONNS").find(".csr_out(dut_if_inst.csr_out)")!=std::string::npos,"lost physical output connection");
    require(render_template("@@FOR p IN data_inputs@@@@p.name@@ @@ENDFOR@@",d,aux)=="rq ","auxiliary leaked into input loop");
    require(render_template("@@FOR p IN outputs@@@@p.name@@ @@ENDFOR@@",d,aux)=="rs ","auxiliary leaked into output loop");
    d.elastic.mode="ordered";d.elastic.ports={{"request_valid","rq"},{"request_ready","rs"},{"response_valid","rs"},{"response_ready","rq"}};
    bool conflict=false;try{claim_auxiliary(d,"rq","other");}catch(const std::invalid_argument&){conflict=true;}
    require(conflict,"P08 collision accepted");
    const auto elastic=build_context(d,"frozen");
    require(elastic.at("DRV_DRIVE_PAYLOAD_BODY").find("csr_")==std::string::npos,"auxiliary leaked into P08 drive");
    require(elastic.at("S13_SUPPORTED").empty(),"unsupported adapter accepted by S13");
    std::cout<<"auxiliary ownership PASS\n";
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
