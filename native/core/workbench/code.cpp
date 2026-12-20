#include "core/workbench/detail.hpp"

namespace svut::wb {
Signals::Signals(const J& dut) {
    for (const auto& p : dut.at("ports")) {
        const auto name = val(p,"name");
        if ((dut.value("has_clk_port", false) && name == val(dut,"clk_name")) ||
            (dut.value("has_rst_port", false) && name == val(dut,"rst_name"))) continue;
        all.insert(name);
        if (p.at("direction") == "input") {
            inputs.insert(name);
            beat.insert({name,name+"_drv",name+"_oe"});
        }
    }
}

Code::Code(V source) : raw(source) {
    for (size_t i = 0; i < raw.size();) {
        const size_t start = i;
        if (sv::spaces.find(raw[i]) != V::npos) { ++i; continue; }
        const auto pair = raw.substr(i,2);
        if (pair == "//" || pair == "/*") {
            if (pair == "//") i = std::min(raw.find('\n',i+2), raw.size());
            else {
                const auto stop = raw.find("*/",i+2);
                if (stop == V::npos) fail("Unterminated block comment");
                i = stop+2;
            }
            comments.emplace_back(start,i);
            continue;
        }
        if (raw[i] == '"' || raw[i] == '\\') {
            i = sv::skip_literal(raw, i);
            if (i == start) fail("Unterminated SV literal");
        } else if (sv::id_char(raw[i])) {
            while (i < raw.size() && sv::id_char(raw[i])) ++i;
        } else if (raw.substr(i,3) == "===" || raw.substr(i,3) == "!==" || raw.substr(i,3) == "<->") i += 3;
        else if (pair == "==" || pair == "!=" || pair == ">=" || pair == "<=" || pair == "::" ||
                 pair == "&&" || pair == "||" || pair == "->" || pair == ":=" || pair == ":/") i += 2;
        else ++i;
        spans.emplace_back(start,i);
    }
}

bool Code::at(size_t i, std::initializer_list<V> seq) const {
    for (const auto s : seq) if ((*this)[i++] != s) return false;
    return true;
}
size_t Code::find(V word, size_t pos) const {
    for (; pos < size(); ++pos) if ((*this)[pos] == word) return pos;
    return size();
}
size_t Code::close(size_t i) const {
    string stack;
    for (size_t j=i; j<size(); ++j) {
        auto t = (*this)[j];
        if (t == "(" || t == "[" || t == "{") stack+=t=="(" ? ')' : t=="[" ? ']' : '}';
        else if (t == ")" || t == "]" || t == "}") {
            if (stack.empty() || stack.back()!=t.front()) break;
            stack.pop_back();
            if (stack.empty()) return j;
        }
    }
    fail("Unbalanced SV delimiter at byte " + to_string(start(i)));
}

vector<R> Code::split(size_t i, size_t j, V sep) const {
    vector<R> ranges;
    size_t first = i;
    for (; i<j; ++i) {
        auto t = (*this)[i];
        if (t == "(" || t == "[" || t == "{") i = close(i);
        else if (t == sep) { ranges.emplace_back(first,i); first = i+1; }
    }
    if (first < j) ranges.emplace_back(first,j);
    return ranges;
}

string Code::clean(size_t i, size_t j) const {
    string result;
    for (auto k=i; k<j; ++k) {
        if (k != i && start(k) != end(k-1)) result += ' ';
        result += (*this)[k];
    }
    return result;
}

std::optional<Method> method(const Code& code, V name) {
    std::optional<Method> result;
    for (size_t i=0; i<code.size(); ++i) {
        if (code[i] != "function") continue;
        auto j=i+1;
        while (j < code.size() && code[j] != ";" && code[j] != "(" && code[j] != "function") ++j;
        if (code[j-1] != name) continue;
        const auto semi = code[j] == "(" ? code.close(j)+1 : j;
        if (code[semi] != ";") continue;
        auto first = i;
        while (first && (code[first-1] == "static" || code[first-1] == "virtual" ||
                         code[first-1] == "protected" || code[first-1] == "local")) --first;
        if (first && (code[first-1] == "pure" || code[first-1] == "extern")) continue;
        auto last=code.find("endfunction",semi+1);
        if (result || last == code.size() || code.find("function",semi+1) < last)
            fail("Missing endfunction or ambiguous method: " + string(name));
        size_t finish = last;
        if (code[last+1] == ":" && code[last+2] == name) finish += 2;
        auto end = code.end(finish);
        const auto newline = eol(code.raw,end);
        if (sv::trim(code.raw.substr(end,newline-end)).empty()) end = newline;
        result = Method{first,j-1,semi,last,indented_start(code.raw,code.start(first)),end};
        i = finish;
    }
    return result;
}

size_t leading(V raw, size_t start) {
    while (start && raw[start-1] == '\n') {
        const auto prev = bol(raw,start-1);
        if (!sv::trim(raw.substr(prev,start-prev)).starts_with("//")) break;
        start = prev;
    }
    return start;
}

string reindent(V raw, const string& indent) {
    while (raw.starts_with('\n')) raw.remove_prefix(1);
    while (raw.ends_with('\n')) raw.remove_suffix(1);
    vector<V> lines;
    size_t margin = V::npos;
    while (!raw.empty()) {
        const auto nl = raw.find('\n');
        auto line = raw.substr(0,nl);
        lines.push_back(line);
        margin = std::min(margin,line.find_first_not_of(" \t"));
        if (nl == V::npos) break;
        raw.remove_prefix(nl+1);
    }
    string result;
    for (size_t i=0; i<lines.size(); ++i) {
        if (i) result += '\n';
        if (!sv::trim(lines[i]).empty()) { result += indent; result += lines[i].substr(margin); }
    }
    return result;
}

Index::Index(const Files& files) {
    Names registered;
    for (const auto& [file,text] : files) {
        if (text.find("class") == string::npos) continue;
        const Code c(text);
        vector<string> local;
        for (size_t i=0; i<c.size(); ++i) {
            if (c[i] != "class" || c[i-1] == "typedef" || c[i-1] == "interface") continue;
            if (c[i+1] == "static" || c[i+1] == "automatic") ++i;
            Class cl;
            cl.file=file;
            cl.name=string(c[++i]);
            if (!ident(cl.name)) continue;
            for (++i; i<c.size() && c[i] != ";"; ++i) {
                if (c[i] == "(") i=c.close(i);
                else if (c[i] == "extends") {
                    ++i;
                    while (c[i+1] == "::") i+=2;
                    cl.parent=string(c[i]);
                    if (c.at(i+1,{"#","("}) && digits(c[i+3])) cl.param=std::stoi(string(c[i+3]));
                }
            }
            const auto end = c.find("endclass",i+1);
            if (end == c.size()) fail(file + ": missing endclass for " + cl.name);
            cl.begin = c.end(i);
            if (cl.begin < text.size() && text[cl.begin] == '\n') ++cl.begin;
            cl.end = indented_start(text,c.start(end));
            cl.body = V(text).substr(cl.begin,cl.end-cl.begin);
            for (auto j=i+1; j<end; ++j) {
                if (!c.at(j,{"`","DUT_REGISTER_TEST","("}) || !ident(c[j+3]) || c[j+4] != ")") continue;
                if (!cl.reg.empty()) fail("Multiple registrations in " + cl.name);
                cl.reg = string(c[j+3]);
            }
            if (classes.contains(cl.name)) fail("Ambiguous class " + cl.name + " in " + file);
            if (!cl.reg.empty() && file.starts_with("tb/tests/")) {
                if (!registered.insert(cl.reg).second) fail("Duplicate test registration: " + cl.reg);
                if (cl.reg == "tc_sanity") {
                    sanity.insert(cl.reg);
                    sanity_class=cl.name;
                }
                else registrations.push_back(cl.name);
                local.push_back(cl.reg);
            }
            classes.emplace(cl.name,cl);
            i = end;
        }
        if (local.size() == 1 && local.front().starts_with("tc_") && local.front() != "tc_sanity" &&
            file == "tb/tests/"+local.front()+".sv" && classes.contains(local.front()) &&
            classes.at(local.front()).reg == local.front() && local.front() == lower(local.front()) &&
            std::count_if(c.comments.begin(),c.comments.end(),[&](R span) {
                auto [a,b]=span;
                return indented_start(text,a)==bol(text,a) && sv::trim(V(text).substr(a,b-a))==mark;
            })==1)
            managed.insert(local.front());
    }
}
vector<const Class*> Index::chain(const string& name) const {
    vector<const Class*> chain;
    Names visited;
    for (auto key=name; classes.contains(key); key=classes.at(key).parent) {
        if (!visited.insert(key).second) fail("Inheritance cycle: " + key);
        chain.push_back(&classes.at(key));
    }
    return chain;
}
} // namespace svut::wb
