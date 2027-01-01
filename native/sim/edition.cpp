#include "sim/edition.hpp"
#include "third_party/json.hpp"

namespace svut::edition {
bool uvs(){
#ifdef SVUT_EDITION_UVS
    return true;
#else
    return false;
#endif
}
std::string describe(){
    using J=nlohmann::json;
    const bool site=uvs();
    J info={{"edition",site?"UVS":"OPEN"},{"architecture",sizeof(void*)==8?"64-bit":"32-bit"},
            {"protocol_tools",site?J::array({"uvs","uvd"}):
                                   J::array({"verilator","verilator_coverage","make","c++","iverilog","vvp"})},
            {"protocol_backend",site?"UVS":"VERILATOR_ICARUS"},
            {"protocol_python_required",false},{"network_required",false},
            {"vendor_tools_bundled",false},{"formal_signoff",false}};
    return info.dump(2);
}
}
