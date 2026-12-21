#include "core/workbench/detail.hpp"
#include <sstream>

namespace svut::wb {
namespace {
string outer(const string& text) {
    const Code c(text);
    return c[0] == "(" && c.close(0)+1 == c.size() ? c.clean(1,c.size()-1) : text;
}

string signals_in(V expr, const Names& names, const string& prefix, bool remove) {
    const Code c(expr);
    string result;
    size_t pos = 0;
    for (size_t i=0; i<c.size(); ++i) {
        if (!names.contains(c[i])) continue;
        const auto p = c.start(i);
        if (remove && (p < prefix.size() || expr.substr(p-prefix.size(), prefix.size()) != prefix)) continue;
        const size_t start = remove ? p-prefix.size() : p;
        if (start && (sv::id_char(expr[start-1]) || V(".'`").find(expr[start-1]) != V::npos)) continue;
        result += expr.substr(pos,start-pos);
        if (!remove) result += prefix;
        pos = p;
    }
    result += expr.substr(pos);
    return result;
}

vector<int> latency(const J& row) {
    auto s = val(row,"lat");
    std::replace(s.begin(),s.end(),',',' ');
    std::istringstream parts(s);
    vector<int> values;
    for (string t; parts >> t;) {
        if (!digits(t)) fail("Invalid latency: "+t);
        values.push_back(std::stoi(t));
    }
    if (values.empty()) values.push_back(0);
    return values;
}

J instruction(const Code& c, size_t i, size_t j) {
    if (c[i] == "'") ++i;
    if (c[i] != "{" || c.close(i)+1 != j) return nullptr;
    const auto fields = c.split(i+1,j-1);
    string name, beats="1", lat="0";
    int pos=0;
    for (auto [a,b] : fields) {
        if (a == b) continue;
        auto key = pos == 0 ? V("name") : pos == 1 ? V("in_beats") : V("out_lat");
        if (c[a+1] == ":") { key = c[a]; a+=2; }
        if (key == "name") {
            if (!quoted(c[a]) || a+1 != b) return nullptr;
            name = unquote(c[a]);
        } else if (key == "in_beats") beats=c.clean(a,b);
        else if (key == "out_lat") {
            if (c[a] == "'") ++a;
            if (c[a] == "{") { ++a; --b; }
            vector<string> nums;
            for (auto [x,y] : c.split(a,b)) if (x<y) nums.push_back(c.clean(x,y));
            if (!nums.empty()) lat=join(nums," ");
        } else return nullptr;
        ++pos;
    }
    if (name.empty()) return nullptr;
    return J{{"name",name},{"beats",beats},{"lat",lat},{"cond",""}};
}

J table_rows(const Code& c) {
    auto m=method(c,"get_instruction_table");
    if (!m) return nullptr;
    J rows=J::array();
    bool recognized=false;
    for (auto i=m->semi+1; i<m->last; ++i) {
        if (c.at(i,{"tbl","=","'","{"})) {
            const auto end=c.close(i+3);
            for (auto [a,b] : c.split(i+4,end)) {
                if (a==b) continue;
                auto row=instruction(c,a,b);
                if (row.is_null()) return nullptr;
                rows.push_back(row);
            }
            recognized=true;
            i=end;
        } else if (c.at(i,{"tbl",".","push_back","("})) {
            const auto end=c.close(i+3);
            auto row=instruction(c,i+4,end);
            if (row.is_null()) return nullptr;
            rows.push_back(row);
            recognized=true;
            i=end;
        } else if (c.at(i,{"tbl",".","delete","(",")"})) {
            recognized=true;
            i+=4;
        } else if (c[i]!=";") return nullptr;
    }
    return recognized ? rows : J(nullptr);
}

bool conditions(J& rows, const Code& c, const Signals& signals) {
    auto m=method(c,"is_kind_head");
    if (!m) return false;
    std::map<string,string> values;
    vector<string> labels;
    string fallback;
    bool recognized=false;
    for (auto i=m->semi+1; i<m->last; ++i) {
        if (quoted(c[i]) && (c[i+1]==":" || c[i+1]==",")) labels.push_back(unquote(c[i]));
        if (c[i]=="if" && c[i+1]=="(") {
            if (c.close(i+1)!=i+5 || (c[i+3]!="==" && c[i+3]!="===")) return false;
            if (c[i+2]=="kind" && quoted(c[i+4])) labels.push_back(unquote(c[i+4]));
            else if (quoted(c[i+2]) && c[i+4]=="kind") labels.push_back(unquote(c[i+2]));
            else return false;
            i+=5;
            continue;
        }
        if (c[i] != "return" && !c.at(i,{"is_kind_head","="})) {
            if (c.at(i,{"case","(","kind",")"})) i+=3;
            else if (!quoted(c[i]) && c[i]!=":" && c[i]!="," && c[i]!="default" &&
                     c[i]!="endcase" && c[i]!="begin" && c[i]!="end" && c[i]!="else" &&
                     c[i]!="unique" && c[i]!="priority") return false;
            continue;
        }
        const auto a=i+(c[i]=="return" ? 1 : 2);
        const auto b=c.find(";",a);
        if (b>=m->last || a==b) return false;
        auto expr=signals_in(outer(c.clean(a,b)),signals.beat,"beat.",true);
        if (labels.empty()) {
            if (expr!="1'b0" && expr!="0" && expr!="'0") fallback=expr;
        } else {
            for (const auto& key : labels) values[key]=expr=="beat.beat_valid" ? "" : expr;
            labels.clear();
        }
        recognized=true;
        i=b;
    }
    for (auto& row : rows) {
        const auto name=val(row,"name");
        row["cond"]=values.contains(name) ? values.at(name) : fallback;
    }
    if (rows.size()==1 && rows[0]["name"]=="default" && rows[0]["beats"]=="0" && rows[0]["lat"]=="0" &&
        (fallback=="kind == \"default\" && beat.beat_valid" || (fallback.empty() && !values.contains("default"))))
        rows.clear();
    return recognized;
}

J handshake(const Code& c, const Signals& signals) {
    const auto m=method(c,"is_in_handshake");
    if (!m) return nullptr;
    auto first=m->semi+1;
    if (c[first]=="return") ++first;
    else if (c.at(first,{"is_in_handshake","="})) first+=2;
    else return nullptr;
    const auto stop=c.find(";",first);
    if (stop+1 != m->last || first==stop) return nullptr;
    auto expr=outer(c.clean(first,stop));
    const Code e(expr);
    vector<string> terms;
    for (auto [a,b] : e.split(0,e.size(),"&&")) {
        auto term=e.clean(a,b);
        auto flat=outer(term);
        flat.erase(std::remove(flat.begin(),flat.end(),' '),flat.end());
        if (flat!="vif.mon_cb.ut_slot_active===1'b1" && flat!="vif.mon_cb.ut_slot_active==1'b1" &&
            flat!="vif.mon_cb.ut_slot_active") terms.push_back(term);
    }
    return signals_in(terms.size()==1 ? outer(terms[0]) : join(terms," && "),signals.all,"vif.mon_cb.",true);
}

void replace_function(string& source, V name, const string& text) {
    const Code code(source);
    const auto span=method(code,name);
    if (!span || code[span->first]!="static") fail("Missing static function " + string(name));
    source.replace(span->begin,span->end-span->begin,text);
}
} // namespace

Models models(const J& rows, bool strict) {
    Models result;
    for (const auto& row : rows) try {
        auto key=val(row,"name"), count=val(row,"beats");
        if (!ident(key) || result.contains(key)) fail("Invalid or duplicate instruction: "+key);
        if (count.empty()) count="1";
        if (!digits(count)) fail("Invalid beats: "+count);
        const auto beats=std::stoi(count);
        const auto lat=latency(row);
        Model model;
        if (beats>1) model={"multicycle","calc_multicycle",beats};
        else if (lat.size()>1 || lat[0]) model={"pipe",lat.size()>1 ? "calc_pipe_expected" : "calc_expected",
                                               *std::max_element(lat.begin(),lat.end())};
        result[key]=model;
    } catch (const std::exception&) { if (strict) throw; }
    return result;
}

void parse_protocol(Disk& disk, const Files& files, const Signals& signals) {
    const Code code(files.at(proto));
    auto rows=table_rows(code);
    if (!rows.is_null() && !conditions(rows,code,signals)) rows=nullptr;
    auto cond=handshake(code,signals);
    disk.meta["proto_unparsed"]={{"instrs",rows.is_null()},{"in_cond",cond.is_null()}};
    disk.gui["instrs"]=rows.is_null() ? J::array() : rows;
    disk.gui["in_cond"]=cond.is_null() ? J("") : cond;
    disk.meta["proto_snapshot"]=disk.gui;
    parse_stim(disk,files.at(txn),signals);
}

void patch_protocol(Files& files, const Signals& signals, const J& gui, const Disk& disk, bool keep_external) {
    auto& source=files.at(proto);
    const auto& rows=gui.at("instrs");
    for (auto key : {"instrs","in_cond"})
        if (disk.meta.at("proto_unparsed").at(key)==true && gui.at(key)!=disk.gui.at(key))
            fail(string("Cannot safely replace unparsed protocol field: ")+key);
    if (rows!=disk.gui.at("instrs")) {
        models(rows,true);
        string table="    static function void get_instruction_table(ref instr_cfg_t tbl[$]);\n";
        string head="    static function bit is_kind_head(string kind, dut_txn beat);\n";
        if (rows.empty()) {
            table+="        tbl = '{ '{\"default\", 0, '{0}} };  // 单指令默认: N=0 跟随 multicycle 构造拍数, 当拍输出\n";
            head+="        return kind == \"default\" && beat.beat_valid;\n";
        } else {
            vector<string> lines;
            head+="        case (kind)\n";
            for (const auto& row : rows) {
                const auto key=val(row,"name"), beats=val(row,"beats");
                vector<string> lat;
                for (auto n : latency(row)) lat.push_back(to_string(n));
                lines.push_back("            '{\""+key+"\", "+(beats.empty()?"1":to_string(std::stoi(beats)))+
                                ", '{"+join(lat,", ")+"}}");
                auto expr=sv::normalized(val(row,"cond"));
                head+="            \""+key+"\": return "+(expr.empty()?"beat.beat_valid":
                    "("+signals_in(expr,signals.beat,"beat.",false)+")")+";\n";
            }
            table+="        tbl = '{\n"+join(lines,",\n")+"\n        };\n";
            head+="            default: return 1'b0;\n        endcase\n";
        }
        replace_function(source,"get_instruction_table",table+"    endfunction\n");
        replace_function(source,"is_kind_head",head+"    endfunction\n");
    }
    if (gui.at("in_cond")!=disk.gui.at("in_cond")) {
        auto expr=sv::normalized(val(gui,"in_cond"));
        if (!expr.empty()) expr=" && ("+signals_in(expr,signals.all,"vif.mon_cb.",false)+")";
        replace_function(source,"is_in_handshake","    static function bit is_in_handshake(dut_vif_t vif);\n"
            "        return (vif.mon_cb.ut_slot_active === 1'b1)"+expr+";\n    endfunction\n");
    }
    if (gui.at("stim")!=disk.gui.at("stim")) write_stim(files.at(txn),gui.at("stim"),signals,keep_external);
}
} // namespace svut::wb
