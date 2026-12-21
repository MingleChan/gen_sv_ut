#include "core/workbench/detail.hpp"

namespace svut::wb {
namespace {
std::optional<R> marked(const Code& c) {
    std::optional<R> result;
    for (auto [a,b] : c.comments) {
        if (indented_start(c.raw,a)!=bol(c.raw,a)) continue;
        const auto line=c.raw.substr(a,b-a);
        if (line.starts_with(begin_key)) {
            if (result) fail("Duplicate GUI-MANAGED block");
            result=R{bol(c.raw,a),0};
        } else if (line.starts_with(end_key)) {
            if (!result || result->second) fail("Unexpected GUI-MANAGED end");
            result->second=eol(c.raw,b);
        }
    }
    if (result && !result->second) fail("Unclosed GUI-MANAGED block");
    return result;
}
void insert_block(string& raw, std::optional<R> block, size_t anchor, V indent, const vector<string>& lines) {
    if (!block && lines.empty()) return;
    string text=string(indent)+begin_key+" (由 ut_gui 生成, 请勿手工修改此区块)\n";
    for (const auto& line : lines) text+=string(indent)+line+"\n";
    text+=string(indent)+end_key+"\n";
    auto [a,b]=block.value_or(R{anchor,anchor});
    raw.replace(a,b-a,text);
}

R constraint(const Code& c) {
    R range{};
    for (size_t i=0; i<c.size(); ++i) {
        if (!c.at(i,{"constraint","c_user_custom","{"})) continue;
        if (range.second) fail("Ambiguous constraint c_user_custom");
        range={i+2,c.close(i+2)};
    }
    return range;
}

J simple(const Code& c, size_t a, size_t b, const Names& inputs) {
    if (b<=a+2 || c[a]=="soft" || c[a]=="if" || c[a]=="else" || c[a]=="foreach") return nullptr;
    if ((c[a+1]=="inside" || c[a+1]=="dist") && inputs.contains(c[a]) &&
        c[a+2]=="{" && c.close(a+2)==b-1 && b>a+4) {
        string value=c.clean(a+3,b-1);
        if (c[a+1]=="dist") {
            vector<string> items;
            for (auto [x,y] : c.split(a+3,b-1)) {
                const auto k=c.find(":=",x);
                if (k<=x || k+1>=y) return nullptr;
                items.push_back(c.clean(x,k)+":"+c.clean(k+1,y));
            }
            value=join(items,",");
        }
        return J{{"sig",c[a]},{"typ",c[a+1]},{"val","("+value+")"}};
    }
    string sig;
    if (c[a+1]=="==" && inputs.contains(c[a])) { sig=c[a]; a+=2; }
    else if (c[b-2]=="==" && inputs.contains(c[b-1])) { sig=c[b-1]; b-=2; }
    else return nullptr;
    static const Names operators{"==","===","!=","!==","<",">","<=",">=","&&","||","->","<->"};
    for (auto i=a; i<b; ++i) {
        if (c[i]=="(" || c[i]=="{" || c[i]=="[") i=c.close(i);
        else if (operators.contains(c[i])) return nullptr;
    }
    return J{{"sig",sig},{"typ","fixed"},{"val",c.clean(a,b)}};
}

struct Stim {
    J rows=J::array();
    vector<R> erase;
    Names external;
    J managed_rows=J::array();
    bool unsupported=false, missing=false;
    Stim(const string& raw, const Names& inputs) {
        const Code c(raw);
        const auto [open,close]=constraint(c);
        if (!close) { missing=true; return; }
        const auto block=marked(c);
        if (block && (block->first<c.end(open) || block->second>c.start(close)))
            fail("GUI constraint block outside c_user_custom");
        const auto managed=[&](size_t pos){return block && pos>=block->first && pos<block->second;};
        std::map<R,J> items;
        const auto mark_external=[&](size_t start,size_t end) {
            if (start>=close || managed(c.start(start))) return;
            for (size_t k=start; k<end; ++k)
                if (inputs.contains(c[k])) external.emplace(c[k]);
        };
        auto start=open+1;
        for (auto i=start; i<close; ++i) {
            if (c[i]=="(" || c[i]=="[" || c[i]=="{") {
                const bool group=c[i]=="{" && (c[start]=="if" || c[start]=="else" ||
                    c[start]=="foreach" || c[i-1]=="->" || c[i-1]=="<->");
                i=c.close(i);
                if (group) {
                    if (managed(c.start(start))) unsupported=true;
                    else mark_external(start,i+1);
                    start=i+1;
                }
            } else if (c[i]==";") {
                auto item=simple(c,start,i,inputs);
                if (!item.is_null()) items[{c.start(start),c.end(i)}]=item;
                else if (managed(c.start(start))) unsupported=true;
                mark_external(start,i);
                start=i+1;
            }
        }
        if (start<close && managed(c.start(start))) unsupported=true;
        for (auto [a,b] : c.comments) {
            if (a<c.end(open) || b>c.start(close) || !V(raw).substr(a).starts_with("//") ||
                indented_start(raw,a)!=bol(raw,a)) continue;
            const Code comment(V(raw).substr(a+2,b-a-2));
            if (comment.at(1,{":","rand"}) && inputs.contains(comment[0]))
                items[{a,b}]=J{{"sig",comment[0]},{"typ","rand"},{"val",""}};
        }
        std::map<string,int> counts;
        std::map<string,size_t> order;
        for (const auto& [span,item] : items) if (!managed(span.first)) ++counts[val(item,"sig")];
        for (const auto& [span,item] : items) {
            const auto key=val(item,"sig");
            auto [a,b]=span;
            if (!managed(a)) {
                external.insert(key);
                if (counts[key]>1) continue;
                const auto line=bol(raw,a), end=eol(raw,b);
                const auto tail=sv::trim(V(raw).substr(b,end-b));
                if (line>=c.end(open) && end<=c.start(close) && indented_start(raw,a)==line &&
                    tail.empty()) { a=line; b=end; }
                erase.emplace_back(a,b);
            } else managed_rows.push_back(item);
            if (!order.contains(key)) order[key]=rows.size();
            rows[order.at(key)]=item;
        }
    }
};

string unwrap(const string& value, V opening) {
    const Code c(value);
    if (c[0]==opening && c.close(0)+1==c.size()) return string(c.slice(1,c.size()-1));
    return value;
}

vector<string> constraints(const J& rows, const Names& inputs) {
    Names seen;
    vector<string> lines;
    for (const auto& row : rows) {
        const auto sig=val(row,"sig"), type=val(row,"typ"), value=val(row,"val");
        if (!inputs.contains(sig) || !seen.insert(sig).second) fail("Invalid or duplicate stimulus: "+sig);
        if (type=="rand") { lines.push_back("// "+sig+": rand (不加约束, 完全随机)"); continue; }
        if (value.empty() || value.find_first_of(";\n\r")!=string::npos) fail("Invalid stimulus value: "+sig);
        auto inner=unwrap(value,"(");
        if (type=="fixed") lines.push_back(sig+" == "+value+";");
        else if (type=="inside") {
            inner=unwrap(inner,"{");
            if (inner.empty()) fail("Empty inside range");
            lines.push_back(sig+" inside {"+inner+"};");
        } else if (type=="dist") {
            vector<string> items;
            const Code c(inner);
            for (auto [a,b] : c.split(0,c.size())) {
                const auto fields=c.split(a,b,":");
                if (fields.size()!=2 || fields[0].first==fields[0].second || fields[1].first==fields[1].second)
                    fail("Expected value:weight for "+sig);
                items.push_back(string(c.slice(a,fields[0].second))+" := "+string(c.slice(fields[1].first,b)));
            }
            if (items.empty()) fail("Empty dist range");
            lines.push_back(sig+" dist { "+join(items,", ")+" };");
        } else fail("Unknown stimulus type: "+type);
    }
    return lines;
}
} // namespace

void parse_stim(Disk& disk, const string& raw, const Signals& signals) {
    const Stim stim(raw,signals.inputs);
    disk.gui["stim"]=stim.rows;
    disk.meta["stim_snapshot"]=stim.rows;
    disk.meta["stim_external"]=J::array();
    for (const auto& pin:stim.external) disk.meta["stim_external"].push_back(pin);
    if (stim.missing || stim.unsupported) disk.meta["stim_unparsed"]=true;
}

void write_stim(string& raw, const J& rows, const Signals& signals, bool keep_external) {
    const Stim stim(raw,signals.inputs);
    if (stim.missing || stim.unsupported) fail("Cannot rewrite unrecognized c_user_custom");
    auto writable=rows;
    if (keep_external) {
        auto by_pin=[](const J& items,const string& pin) -> std::optional<J> {
            std::optional<J> found;
            for (const auto& row:items) if (val(row,"sig")==pin) {
                if (found) fail("Duplicate stimulus: "+pin);
                found=row;
            }
            return found;
        };
        for (const auto& pin:stim.external)
            if (by_pin(stim.rows,pin)!=by_pin(rows,pin))
                fail("Handwritten constraint is read-only: "+pin);
        writable=J::array();
        for (const auto& row:rows)
            if (!stim.external.contains(val(row,"sig"))) writable.push_back(row);
        for (const auto& row:stim.managed_rows)
            if (stim.external.contains(val(row,"sig"))) writable.push_back(row);
    }
    const auto lines=constraints(writable,signals.inputs);
    if (!keep_external)
        for (auto it=stim.erase.rbegin(); it!=stim.erase.rend(); ++it) raw.erase(it->first,it->second-it->first);
    const Code c(raw);
    const auto [open,close]=constraint(c);
    const auto block=marked(c);
    auto pos=eol(raw,c.end(open));
    if (pos>c.start(close) || (open+1<close && c.start(open+1)<pos)) {
        pos=c.end(open);
        raw.insert(pos++,"\n");
    }
    insert_block(raw,block,pos,"        ",lines);
}

void patch_includes(string& text, const vector<string>& names, const Names& removed) {
    const Code c(text);
    const auto block=marked(c);
    Names included;
    vector<R> erase;
    for (size_t i=0; i<c.size(); ++i) {
        if (!c.at(i,{"`","include"}) || !quoted(c[i+2])) continue;
        if (block && c.start(i)>=block->first && c.start(i)<block->second) continue;
        const auto path=unquote(c[i+2]);
        included.insert(path.substr(path.rfind('/')+1));
        if (path.ends_with(".sv") && removed.contains(path.substr(0,path.size()-3)))
            erase.emplace_back(indented_start(text,c.start(i)),eol(text,c.end(i+2)));
    }
    for (auto it=erase.rbegin(); it!=erase.rend(); ++it) text.erase(it->first,it->second-it->first);
    vector<string> includes;
    for (const auto& tc : names) if (!included.contains(tc+".sv")) includes.push_back("`include \""+tc+".sv\"");
    const Code next(text);
    const auto anchor=next.find("endpackage");
    if (anchor==next.size() && !includes.empty()) fail("Missing endpackage in dut_pkg.sv");
    insert_block(text,marked(next),indented_start(text,next.start(anchor)),"    ",includes);
}
} // namespace svut::wb

namespace svut {
std::string preview_stimulus(std::string_view signal,std::string_view type,std::string_view value) {
    const std::string pin(signal);
    const wb::J row{{"sig",pin},{"typ",std::string(type)},{"val",std::string(value)}};
    return wb::constraints(wb::J::array({row}),wb::Names{pin}).front();
}
} // namespace svut
