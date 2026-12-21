#pragma once
#include "core/workbench.hpp"
#include "core/workbench/graph.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "third_party/json.hpp"

#include <algorithm>
#include <functional>
#include <set>

namespace svut::wb {
using J = nlohmann::json;
using std::string;
using V = std::string_view;
using std::vector;
using std::size_t;
using std::to_string;
using Names = std::set<string, std::less<>>;
using R = std::pair<size_t, size_t>;
constexpr auto proto = "tb/env/dut_protocol.sv";
constexpr auto txn = "tb/env/dut_txn.sv";
constexpr auto pkg = "tb/env/dut_pkg.sv";
constexpr auto config = "ut_gui_config.json";
constexpr auto mark = "// GUI-GENERATED-TESTCASE (ut_gui)";
constexpr auto begin_key = "// >>> GUI-MANAGED BEGIN";
constexpr auto end_key = "// <<< GUI-MANAGED END";
inline const Names builtins{"dut_rm_base","dut_rm_pipe","dut_rm_comb","dut_rm_multicycle"};

[[noreturn]] inline void fail(const string& why) { throw std::runtime_error(why); }
inline string trim(V s) { return string(sv::trim(s)); }
inline string field(const J& obj, const string& key) {
    if (!obj.contains(key) || obj.at(key).is_null()) return {};
    return obj.at(key).get<string>();
}
inline string val(const J& obj, const string& key) { return trim(field(obj, key)); }
inline bool ident(V s) { return !s.empty() && sv::alpha(s.front()) && std::all_of(s.begin(), s.end(), sv::word); }
inline bool digits(V s) { return !s.empty() && s.find_first_not_of("0123456789") == V::npos; }
inline bool quoted(V s) { return s.size() >= 2 && s.front() == '"' && s.back() == '"'; }
inline string unquote(V s) { return string(s.substr(1, s.size()-2)); }
inline string lower(string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return s;
}
inline string join(const vector<string>& v, V sep) {
    string result;
    for (const auto& s : v) { if (!result.empty()) result += sep; result += s; }
    return result;
}
inline string tc_name(string name) {
    name = lower(trim(name));
    if (name.starts_with("tc_")) name.erase(0,3);
    if (!ident(name) || name.front() == '_') fail("Invalid case name: " + name);
    return "tc_" + name;
}
inline size_t bol(V raw, size_t pos) { return pos ? raw.rfind('\n', pos-1) + 1 : 0; }
inline size_t eol(V raw, size_t pos) {
    const auto end = raw.find('\n', pos);
    return end == V::npos ? raw.size() : end+1;
}
inline size_t indented_start(V raw, size_t pos) {
    const auto line = bol(raw, pos);
    return sv::trim(raw.substr(line,pos-line)).empty() ? line : pos;
}

J document(const string& raw);
int schema(const J& cfg);
void legacy_schema(const J& cfg);
GroupPreview convert_on_snapshot(ProjectTree& tree, const GroupIdFactory& make_id);

struct Signals {
    Names inputs, all, beat;
    explicit Signals(const J& dut);
};

// A token range [i,j) always refers to the original UTF-8 bytes. Comments
// are skipped, strings remain single tokens, delimiters are paired on demand.
struct Code {
    V raw;
    vector<R> spans;
    vector<R> comments;
    explicit Code(V source);
    size_t size() const { return spans.size(); }
    V operator[](size_t i) const {
        if (i >= size()) return {};
        auto [a,b] = spans[i];
        return raw.substr(a,b-a);
    }
    size_t start(size_t i) const { return i < size() ? spans[i].first : raw.size(); }
    size_t end(size_t i) const { return i < size() ? spans[i].second : raw.size(); }
    V slice(size_t i, size_t j) const {
        return i < j ? raw.substr(start(i), end(j-1)-start(i)) : V{};
    }
    bool at(size_t i, std::initializer_list<V> seq) const;
    size_t find(V word, size_t pos = 0) const;
    size_t close(size_t i) const;
    vector<R> split(size_t i, size_t j, V sep = ",") const;
    string clean(size_t i, size_t j) const;
};
struct Method {
    size_t first, name, semi, last; // token indexes
    size_t begin, end;            // byte range including indentation
};
std::optional<Method> method(const Code& code, V name);
size_t leading(V raw, size_t start);
string reindent(V raw, const string& indent = "");
struct Model {
    string base = "comb", fn = "calc_expected";
    int param = 0;
};
using Models = std::map<string, Model>;
Models models(const J& rows, bool strict);
string default_code(const string& fn, const string& kind);

struct Class {
    string name, parent, file, reg;
    int param = -1;
    size_t begin = 0, end = 0;
    V body;
};
struct Index {
    std::map<string, Class> classes;
    vector<string> registrations;
    Names managed, sanity;
    string sanity_class;
    explicit Index(const Files& files);
    vector<const Class*> chain(const string& name) const;
};
struct Disk {
    J gui = J::object(), meta = J::object();
    vector<string> managed;
};
J cases(const Index& index, const Signals& signals, const Models& by_name, J* identities);
void parse_stim(Disk& disk, const string& raw, const Signals& signals);
void write_stim(string& raw, const J& rows, const Signals& signals, bool keep_external=false);
void parse_protocol(Disk& disk, const Files& files, const Signals& signals);
void patch_protocol(Files& files, const Signals& signals, const J& gui, const Disk& disk, bool keep_external=false);
// These renderers share the validated v4 class and RM emitters; v5 marks
// ownership explicitly without changing the legacy managed-file marker.
string render_v4_case(const string& top, const string& tc, const J& row,
                      const Model& model, const Signals& signals);
string render_group_file(const string& owner, const string& key, const J& rm_row,
                         const Model& model, const Signals& signals, const vector<J>& cases);
struct CaseOwnership {
    string digest, reason;
    J row;
    bool safe() const {return !digest.empty() && row.is_object() && reason.empty();}
};
using CaseOwnerships = std::map<string,CaseOwnership>;
using CaseBytes = std::function<FileImage(const string&)>;
CaseOwnerships verify_managed_cases(const Files& files, const Signals& signals, const Disk& disk,
                                   const Index& index, const string& top, const CaseBytes& raw);
void patch_cases(Files& files, const Signals& signals, const J& gui, const Disk& disk,
                 const Index& index, const string& top, const CaseOwnerships& ownership,
                 EditResult& result);
void patch_includes(string& text, const vector<string>& names, const Names& removed);
} // namespace svut::wb
