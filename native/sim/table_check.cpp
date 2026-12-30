#include "sim/table_check.hpp"
#include "core/auxiliary_ir.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "core/vectors.hpp"
#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace svut::table_check {
namespace {
using std::string;
[[noreturn]] void reject(const string& error) { throw std::invalid_argument(error); }

bool signed_type(const string& declaration) {
    std::size_t pos = 0;
    bool sign = false;
    while (pos < declaration.size()) {
        const auto word = sv::next_identifier(declaration, pos);
        if (word.empty()) break;
        if (word == "unsigned") return false;
        if (word == "signed" || word == "byte" || word == "shortint" ||
            word == "int" || word == "integer" || word == "longint") sign = true;
    }
    return sign;
}

string value(const Json& row, const Column& col, const string& label, bool mask = false) {
    const auto it = row.find(col.name);
    if (it == row.end() || !it->is_string() || it->get_ref<const string&>().empty())
        reject(label + " · " + col.name + " 缺少数值");
    try {
        return vector_hex(it->get_ref<const string&>(), col.bits, !mask && col.is_signed);
    } catch (const std::invalid_argument&) {
        reject(label + " · " + col.name + " 需要 " + std::to_string(col.bits) +
               (mask || !col.is_signed ? " 位无符号值" : " 位有符号值") + "或 0x 位模式");
    }
}
}

Layout layout(const Json& doc) {
    if (doc.at("clock_domains").size() != 1 || doc.at("resets").size() != 1 ||
        aux_ir::active(doc)) reject("输入与期望仅支持单时钟、单复位、无外设适配器的工程");
    for (const auto& channel : doc.at("channels"))
        if (channel.at("mode") != "fixed_latency") reject("请使用固定延迟通道，暂不支持弹性握手");
    const auto& clk = doc.at("clock_domains")[0];
    const auto& rst = doc.at("resets")[0];
    if (clk.at("port_id").is_null() || rst.at("port_id").is_null())
        reject("请先绑定实际时钟和复位");
    Layout result;
    Json signature = Json::array({doc.at("dut").at("module"), clk.at("name"), clk.at("edge"),
                                  rst.at("name"), rst.at("polarity")});
    for (const auto& set : doc.at("parameter_sets"))
        if (set.at("id") == doc.at("dut").at("parameter_set_id")) signature.push_back(set.at("values"));
    for (const auto& p : doc.at("ports")) {
        if (p.at("id") == clk.at("port_id") || p.at("id") == rst.at("port_id")) continue;
        const auto& width = p.at("width").at("bits");
        auto name = p.at("name").get<string>();
        if (!width.is_number_unsigned() || width < 1 || width > 256 ||
            (p.at("direction") != "input" && p.at("direction") != "output") ||
            name.empty() || !sv::alpha(name.front()) || !std::all_of(name.begin(),name.end(),sv::word))
            reject("不支持的端口名、方向或位宽 · " + name);
        const bool sign = signed_type(p.at("declaration").get<string>());
        result.columns.push_back({name,width.get<unsigned>(),p.at("direction") == "input",sign});
        signature.push_back({name, width, p.at("direction"), sign});
    }
    if (result.columns.size() > 128) reject("当前表格最多支持 128 个端口");
    result.binding = sha256(signature.dump());
    return result;
}

Plan compile(const Json& doc, const Json& table) {
    const auto spec = layout(doc);
    if (!table.is_object() || table.size() != 7 || table.value("schema","") != "svut.table.v1" ||
        table.value("binding","") != spec.binding) reject("表格接口或参数不匹配，请重新核对端口和位宽");
    const auto iv = table.at("input_valid").get<string>();
    const auto ov = table.at("output_valid").get<string>();
    const auto& delay = table.at("latency");
    const auto& rows = table.at("rows");
    const auto& masks = table.at("masks");
    if (!delay.is_number_integer() || delay < 0 || delay > 1024) reject("比较延迟必须为 0–1024 拍");
    if (!rows.is_array() || rows.empty() || rows.size() > 1024 ||
        rows.size() * spec.columns.size() > 16384) reject("请填写 1–1024 拍，最多 16384 个单元格");
    Plan plan;
    bool has_input = false, has_output = false;
    for (const auto& c : spec.columns) {
        if (c.name == iv) has_input = c.input && c.bits == 1;
        else if (c.name == ov) has_output = !c.input && c.bits == 1;
        else if (!c.input) {
            auto mask = value(masks,c,"掩码",true);
            if (mask.find_first_not_of('0') == string::npos) reject(c.name + " 的掩码不能全为零");
            plan.masks.emplace(c.name,mask);
        }
    }
    if (!has_input || !has_output) reject("请选择一位输入有效与输出有效信号");
    if (!masks.is_object() || masks.size() != plan.masks.size() || plan.masks.empty())
        reject("每个数据输出都需要独立期望和掩码");

    // Build obligations only from the input schedule, never from observed DUT valid.
    const unsigned latency = delay.get<unsigned>();
    std::vector<unsigned> txn(rows.size() + latency + 2);
    std::vector<std::map<string,string>> data(rows.size());
    for (std::size_t i=0; i<rows.size(); ++i) {
        const auto& row = rows[i];
        const auto label = "第 " + std::to_string(i+1) + " 行";
        if (!row.is_object() || !row.contains(iv) || (row.at(iv)!="1" && row.at(iv)!="0"))
            reject(label + " · " + iv + " 必须为 0 或 1");
        const bool valid = row.at(iv) == "1";
        if (valid) txn[i+latency] = ++plan.required;
        for (const auto& c : spec.columns) {
            if (c.name == ov) continue;
            if (!c.input && !valid) {
                if (row.contains(c.name)) reject(label + " 为空拍，不能指定期望 · " + c.name);
                continue;
            }
            data[i][c.name] = value(row,c,label);
        }
        if (row.size()!=data[i].size()) reject(label + " 含未绑定字段");
    }
    if (!plan.required) reject("至少需要一笔有效输入和对应的功能检查");

    const auto& clk = doc.at("clock_domains")[0];
    const auto edge = clk.at("edge").get<string>();
    const auto clock = "q_" + clk.at("name").get<string>();
    std::ostringstream s;
    // One result per field per valid beat. A missing valid leaves all field
    // counters untouched, so the shared audit reports REQUIRED - CHECKED.
    // An explicit fixed seed identifies the deterministic table task. The
    // independent vectors are not generated by a random-number source.
    s << R"SV(begin : table_case
integer checked_count, table_seed, event_seq;
string table_run, check_result;
)SV";
    for (const auto& [name,mask] : plan.masks) s << "integer diff_"<<name<<", unknown_"<<name<<";\n";
    s << R"SV(if (!$value$plusargs("SVUT_TABLE_SEED=%d",table_seed) || table_seed!==1 ||
    !$value$plusargs("SVUT_TABLE_RUN=%s",table_run)) $fatal(1,"missing table identity");
$display("[SVUT_TABLE_V1] SEED=%0d RUN=%s",table_seed,table_run);
$display("[SVUT_EVENTS_BEGIN_V2]");
event_seq=0; checked_count=0;
)SV";
    // One timed physical sample on every tick, including drain. Bound
    // optional per-field detail separately from mandatory checker counts.
    const bool detail=plan.required*plan.masks.size()<=1536;
    auto event=[&](const string& name,unsigned bits,unsigned input,const string& expected={},const string& mask={}){
        const bool compare=input!=0;
        const auto nullable=compare?R"SV(\"%b\")SV":"null";
        s << "event_seq=event_seq+1; $display(\"[SVUT_EVENT_V2] {"
          << R"SV(\"schema\":\"svut.event.v2\",\"run_id\":\"%s\",\"task_id\":\"table_1\",\"event_seq\":%0d,)SV"
          << R"SV(\"domain\":\")SV"<<clk.at("name").get<string>()<<R"SV(\",\"epoch\":0,\"tick\":%0d,\"sim_time_fs\":\"%0d\",)SV"
          << R"SV(\"sample_region\":\"edge_plus_1ns\",\"channel\":\"quick\",\"input_seq\":)SV"<<(compare?std::to_string(input):"null")
          << R"SV(,\"beat\":0,\"event\":\")SV"<<(compare?"COMPARE":"SAMPLE")<<R"SV(\",\"field\":\")SV"<<name
          << R"SV(\",\"width\":)SV"<<bits<<R"SV(,\"expected\":)SV"<<nullable<<R"SV(,\"actual\":\"%b\",\"compare_mask\":)SV"<<nullable
          << R"SV(,\"result\":\")SV"<<(compare?"%s":"NONE")<<R"SV(\"}",table_run,event_seq,cycle,$time*64'd1000000,)SV";
        if(compare)s<<expected<<",";
        s<<"q_"<<name;
        if(compare)s<<","<<mask<<",check_result";
        s<<");\n";
    };
    for (const auto& [name,mask] : plan.masks) s << "diff_"<<name<<"=0; unknown_"<<name<<"=0;\n";
    s << "for(cycle=0;cycle<"<<txn.size()<<";cycle=cycle+1) begin\ncase (cycle)\n";
    for (std::size_t i=0;i<data.size();++i) {
        s << i << ": begin\n";
        for (const auto& c:spec.columns) if (c.input)
            s << "q_"<<c.name<<"="<<c.bits<<"'h"<<data[i].at(c.name)<<";\n";
        s << "end\n";
    }
    s << "default: q_"<<iv<<"=0;\nendcase\n@("<<edge<<" "<<clock<<"); #1;\n";
    event(ov,1,0);
    s << "case (cycle)\n";
    for (std::size_t i=latency;i<txn.size();++i) if (txn[i]) {
        s << i << ": begin\nif (q_"<<ov<<"!==1'b1) begin\n"
          << "$display(\"[SVUT_ISSUE_V1] KIND=MISSING CH=quick TXN="<<txn[i]<<" CYCLE="<<i
          << " FIELD="<<ov<<" EXP=1 ACT=%h\",q_"<<ov<<"); errors=errors+1;\n"
          << "end else begin\nchecked_count=checked_count+1;\n";
        for (const auto& c:spec.columns) if (!c.input && c.name!=ov) {
            const auto& n = c.name;
            const auto& exp = data[i-latency].at(n);
            const auto literal = std::to_string(c.bits)+"'h";
            const auto mask = literal+plan.masks.at(n);
            const auto emit = [&](const char* kind,const char* counter){
                s << "begin check_result=\""<<kind<<"\"; "<<counter<<n<<"="<<counter<<n<<"+1; errors=errors+1;\n"
                  << "$display(\"[SVUT_ISSUE_V1] KIND="<<kind<<" CH=quick TXN="<<txn[i]
                  << " CYCLE="<<i<<" FIELD="<<n<<" EXP="<<exp<<" ACT=%h\",q_"<<n<<"); end\n";
            };
            s << "check_result=\"MATCH\"; if (^(q_"<<n<<" & "<<mask<<")===1'bx) ";
            emit("UNKNOWN","unknown_");
            s << "else if (((q_"<<n<<" ^ "<<literal<<exp<<") & "<<mask<<")!=='0) ";
            emit("DIFF","diff_");
            if(detail)event(n,c.bits,txn[i],literal+exp,mask);
        }
        s << "end end\n";
    }
    s << "default: if(q_"<<ov<<"!==1'b0) begin errors=errors+1;\n"
      << "$display(\"[SVUT_ISSUE_V1] KIND=EXTRA CH=quick TXN=- CYCLE=%0d FIELD="<<ov
      << " EXP=0 ACT=%h\",cycle,q_"<<ov<<"); end\nendcase\n"
      << "@("<<(edge=="posedge"?"negedge":"posedge")<<" "<<clock<<"); #1;\nend\n";
    s << "$display(\"[SVUT_EVENTS_END_V2] COUNT=%0d\",event_seq);\n";
    for (const auto& [n,m] : plan.masks)
        s << "$display(\"[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD="<<n<<" REQUIRED="<<plan.required
          << " CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d UNREACHED=0 WAIVED=0 MASK="<<m
          << " REASON=-\",checked_count,"<<plan.required<<"-checked_count,unknown_"<<n<<",diff_"<<n<<");\n";
    s << "$display(\"[SVUT_OBLIGATIONS_END_V1] COUNT="<<plan.masks.size()<<"\");\n"
      << "if(checked_count!="<<plan.required<<") errors=errors+1;\nend\n";
    plan.body = s.str();
    return plan;
}
}
