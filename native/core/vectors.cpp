#include "core/vectors.hpp"
#include "core/scenario.hpp"
#include "core/sv_text.hpp"

#include <array>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <stdexcept>

namespace svut {
namespace {
using std::string;
using std::to_string;
using View = std::string_view;
using scenario::Word;
namespace fs = std::filesystem;

constexpr auto usage = R"(Usage:
  svut vectors import FILE [--format csv|txt] [--width W] [--signed a|b|a,b]
      [--map clock=tick,reset=rst,valid=en,opcode=op,a=lhs,b=rhs] (--preview | -o NEW.memh)
  svut vectors arithmetic [--width W] [--op all|add|shift|div] [--opcode 0|1]
      [--shift-width B] (--preview | -o NEW.memh)
Width 1..256 (default 16). Import headers default to clock,reset,valid,opcode,a,b.
Clock is an increasing zero-based tick. Gaps insert idle cycles. TXT uses whitespace.
Signed decimal uses two's complement. Unsigned 0x literals specify raw bits.
Arithmetic emits stimuli only. Select the DUT opcode explicitly (default 0).
Shift counts must fit B bits (default W). Division expectations are specification-defined.
Preview validates all rows without writing. Output must be a new file.
)";

[[noreturn]] void reject(const string& message) {
    throw std::invalid_argument(message);
}

struct Position {
    unsigned line, column;
    [[noreturn]] void error(const string& message) const {
        reject("line " + to_string(line) + ", column " + to_string(column) + ": " + message);
    }
};

unsigned number(View text, unsigned maximum, const string& name) {
    unsigned value = 0;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value > maximum)
        reject(name + " must be 0.." + to_string(maximum));
    return value;
}

string hexadecimal(const Word& bits, unsigned width) {
    string out = "0x";
    for (unsigned n = (width+3)/4; n; --n) {
        const auto digit = ((bits >> (4*(n-1))) & Word(15)).to_ulong();
        out += "0123456789abcdef"[digit];
    }
    return out;
}

// A bare hex literal is a bit pattern even for a signed column. Signed
// magnitudes must fit before negation, including the asymmetric minimum.
Word operand(View text, unsigned width, bool isSigned) {
    const bool negative = text.starts_with('-');
    if (negative && !isSigned) reject("negative value in unsigned column");
    if (negative) text.remove_prefix(1);
    const bool hex = text.starts_with("0x") || text.starts_with("0X");
    if (hex) text.remove_prefix(2);
    if (text.empty() || text.size()>256) reject("expected 1..256 digits");

    std::array<unsigned, scenario::max_width/4> digits{};
    const unsigned count = (width+3)/4;
    for (const char ch : text) {
        unsigned carry = 0;
        if (ch>='0' && ch<='9') carry = ch-'0';
        else if (hex && ch>='a' && ch<='f') carry = ch-'a'+10;
        else if (hex && ch>='A' && ch<='F') carry = ch-'A'+10;
        else reject("invalid digit");
        for (unsigned i=0; i<count; ++i) {
            const auto v = digits[i]*(hex?16u:10u) + carry;
            digits[i] = v & 15;
            carry = v >> 4;
        }
        if (carry) reject("value exceeds width");
    }
    Word value;
    for (unsigned i=0; i<count; ++i) value |= Word(digits[i]) << (4*i);
    if ((value >> width).any()) reject("value exceeds width");
    if (isSigned && (!hex || negative) && value[width-1] &&
        (!negative || value.count()!=1)) reject("signed value out of range");
    if (negative && value.any()) {
        // Keep the least significant one and invert all bits above it.
        unsigned first = 0;
        while (!value[first]) ++first;
        for (unsigned i=first+1; i<width; ++i) value.flip(i);
    }
    return value;
}

struct Options {
    unsigned width = 16, shiftWidth = 16, opcode = 0;
    string file, output, group = "all";
    bool csv = false, signedA = false, signedB = false;
    std::map<string,string> columns{{"clock","clock"},{"reset","reset"},{"valid","valid"},
                                    {"opcode","opcode"},{"a","a"},{"b","b"}};
};

Options parse(const std::vector<string>& args) {
    if (args.size()<2 || args[0]!="vectors" || (args[1]!="import" && args[1]!="arithmetic"))
        reject(usage);
    Options o;
    const bool importing = args[1]=="import";
    std::set<string> seen;
    string format;
    for (size_t i=2; i<args.size(); ++i) {
        const auto& key = args[i];
        if (importing && !key.empty() && key.front()!='-' && o.file.empty()) {
            o.file = key;
            continue;
        }
        if (!seen.emplace(key).second) reject("duplicate option: "+key);
        if (key=="--preview") continue;
        if (++i==args.size() || args[i].empty() || args[i].front()=='-')
            reject("missing argument for "+key);
        const auto& val = args[i];
        if (key=="-o") o.output=val;
        else if (key=="--width") o.width=number(val,scenario::max_width,key);
        else if (importing && key=="--format") format=val;
        else if (importing && key=="--signed") {
            if (val!="a" && val!="b" && val!="a,b" && val!="b,a") reject("expected --signed a|b|a,b");
            o.signedA = val!="b";
            o.signedB = val!="a";
        } else if (importing && key=="--map") {
            std::set<string> roles;
            for (size_t start=0;;) {
                const auto comma=val.find(',',start);
                const auto entry=val.substr(start,comma-start);
                const auto eq=entry.find('=');
                const auto role=entry.substr(0,eq);
                if (!o.columns.contains(role) || eq==string::npos || eq+1==entry.size() ||
                    entry.find('=',eq+1)!=string::npos) reject("invalid mapping: "+entry);
                if (!roles.insert(role).second) reject("duplicate mapping for "+role);
                o.columns[role]=entry.substr(eq+1);
                if (comma==string::npos) break;
                start=comma+1;
            }
        } else if (!importing && key=="--op") o.group=val;
        else if (!importing && key=="--opcode") o.opcode=number(val,1,key);
        else if (!importing && key=="--shift-width") o.shiftWidth=number(val,scenario::max_width,key);
        else reject("unexpected argument: "+key);
    }
    if (seen.contains("-o")==seen.contains("--preview")) reject("choose --preview or -o NEW.memh");
    if (!o.width) reject("width must be 1..256");
    if (importing) {
        if (o.file.empty()) reject("input file required");
        if (format.empty()) {
            if (o.file.ends_with(".csv")) format="csv";
            if (o.file.ends_with(".txt")) format="txt";
        }
        if (format!="csv" && format!="txt") reject("expected --format csv|txt");
        o.csv=format=="csv";
    } else {
        if (o.group!="all" && o.group!="add" && o.group!="shift" && o.group!="div")
            reject("expected --op all|add|shift|div");
        if (!seen.contains("--shift-width")) o.shiftWidth=o.width;
        if (!o.shiftWidth || o.shiftWidth>o.width) reject("shift width must be 1..W");
    }
    return o;
}

// Each physical record describes one tick. Embedded newlines in CSV are rejected.
std::vector<string> splitRow(View line, unsigned row, bool csv) {
    std::vector<string> cells;
    for (;;) {
        const Position pos{row,static_cast<unsigned>(cells.size()+1)};
        if (pos.column>128) pos.error("more than 128 columns");
        if (!csv) {
            const auto end=line.find_first_of(" \t");
            cells.emplace_back(line.substr(0,end));
            if (end==View::npos) break;
            line=sv::trim(line.substr(end));
            if (line.empty()) break;
            continue;
        }
        string cell;
        line=sv::trim(line);
        if (line.starts_with('"')) {
            line.remove_prefix(1);
            while (true) {
                const auto end=line.find('"');
                if (end==View::npos) pos.error("unclosed CSV quote");
                cell.append(line.substr(0,end));
                line.remove_prefix(end+1);
                if (!line.starts_with('"')) break;
                cell+='"';
                line.remove_prefix(1);
            }
            line=sv::trim(line);
            if (!line.empty() && !line.starts_with(',')) pos.error("unexpected text after CSV quote");
        } else {
            const auto token=line.substr(0,line.find(','));
            if (token.find('"')!=View::npos) pos.error("unexpected CSV quote");
            cell=sv::trim(token);
            line.remove_prefix(token.size());
        }
        cells.push_back(std::move(cell));
        if (line.empty()) break;
        line.remove_prefix(1);
    }
    return cells;
}

using Index = std::map<string,unsigned>;
Index bindColumns(const std::vector<string>& names, unsigned line, const Options& options) {
    Index index;
    for (unsigned i=0; i<names.size(); ++i) {
        if (names[i].empty()) Position{line,i+1}.error("empty header");
        if (!index.emplace(names[i],i).second) Position{line,i+1}.error("duplicate header "+names[i]);
    }
    Index result;
    std::set<unsigned> used;
    for (const auto& [role,name] : options.columns) {
        const auto it=index.find(name);
        if (it==index.end()) Position{line,static_cast<unsigned>(names.size()+1)}.error("missing column "+name);
        if (!used.insert(it->second).second) Position{line,it->second+1}.error("column mapped twice: "+name);
        result.emplace(role,it->second);
    }
    return result;
}

struct Product {
    scenario::Vectors vectors;
    string preview;

    // Use the same scenario compiler for every deterministic statement. A
    // sparse clock expands into idle words without expanding the input text.
    void append(unsigned width, unsigned tick, const string& statement, const string& label) {
        const unsigned idle=tick-vectors.cycles;
        const auto source=idle?"idle="+to_string(idle)+"\n"+statement:statement;
        const auto compiled=scenario::compile(source,width);
        if (!label.empty()) {
            const auto bytesPerClock=compiled.memh.size()/compiled.cycles;
            const auto word=compiled.memh.substr(compiled.memh.size()-bytesPerClock,bytesPerClock-1);
            preview+=label+" clock="+to_string(tick)+" idle="+to_string(idle)+" "+statement+" memh="+word+"\n";
        }
        vectors.cycles+=compiled.cycles;
        vectors.memh+=compiled.memh;
    }
};

Product importVectors(const Options& o) {
    constexpr unsigned limit = 1024*1024;
    const auto path=sv::path_from_utf8(o.file);
    if (!fs::is_regular_file(path)) throw std::runtime_error("regular input file required");
    std::ifstream in(path,std::ios::binary);
    if (!in) throw std::runtime_error("cannot open "+o.file);
    string data(limit+1,'\0');
    in.read(data.data(),static_cast<std::streamsize>(data.size()));
    if (in.bad() || (in.fail() && !in.eof())) throw std::runtime_error("cannot read "+o.file);
    if (in.gcount()>limit) reject("input exceeds 1 MiB");
    data.resize(static_cast<size_t>(in.gcount()));
    View rest=data;
    if (rest.starts_with("\xef\xbb\xbf")) rest.remove_prefix(3);
    Product product;
    Index index;
    unsigned count=0;
    for (unsigned row=1; !rest.empty(); ++row) {
        const auto end=rest.find('\n');
        const auto raw=rest.substr(0,end);
        rest=end==View::npos?View{}:rest.substr(end+1);
        if (raw.size()>4096) Position{row,1}.error("row exceeds 4096 bytes");
        const auto line=sv::trim(raw);
        if (line.find_first_of(View("\0\r",2))!=View::npos) Position{row,1}.error("invalid control character");
        if (line.empty() || (!o.csv && line.starts_with('#'))) continue;
        const auto cells=splitRow(line,row,o.csv);
        if (index.empty()) {
            index=bindColumns(cells,row,o);
            count=static_cast<unsigned>(cells.size());
            continue;
        }
        if (cells.size()<count)
            Position{row,static_cast<unsigned>(cells.size()+1)}.error("missing column");
        if (cells.size()>count) Position{row,count+1}.error("unexpected extra column");

        auto read=[&](const string& role, auto convert) {
            const unsigned col=index.at(role);
            try {
                if (cells[col].empty()) reject("empty value");
                return convert(cells[col]);
            } catch (const std::invalid_argument& e) {
                Position{row,col+1}.error(o.columns.at(role)+" ("+role+"): "+e.what());
            }
        };
        const auto tick=read("clock",[](View s){return number(s,scenario::max_cycles-1,"clock");});
        if (tick<product.vectors.cycles) Position{row,index.at("clock")+1}.error("clock must increase");
        auto bit=[](View s){return operand(s,1,false).test(0)?'1':'0';};
        string statement="reset=";
        statement+=read("reset",bit);
        statement+=" valid=";
        statement+=read("valid",bit);
        statement+=" opcode=";
        statement+=read("opcode",bit);
        statement+=" a="+read("a",[&](View s){return hexadecimal(operand(s,o.width,o.signedA),o.width);});
        statement+=" b="+read("b",[&](View s){return hexadecimal(operand(s,o.width,o.signedB),o.width);});
        product.append(o.width,tick,statement,o.output.empty()?"line="+to_string(row):"");
    }
    if (!product.vectors.cycles) reject("expected a header and at least one data row");
    return product;
}

Product arithmetic(const Options& o) {
    Product product;
    const auto width=o.width;
    const auto minimum=scenario::pattern(width,"signed_min");
    const auto maximum=scenario::pattern(width,"signed_max");
    const auto ones=scenario::pattern(width,"ones");
    auto add=[&](const string& name, const Word& a, const Word& b) {
        const auto statement="reset=0 valid=1 opcode="+to_string(o.opcode)+
                             " a="+hexadecimal(a,width)+" b="+hexadecimal(b,width);
        product.append(width,product.vectors.cycles,statement,"case="+name);
    };
    if (o.group=="add" || o.group=="all") {
        add("carry",ones,Word(1));
        if (width>1) add("overflow_positive",maximum,Word(1));
        else product.preview+="SKIP case=overflow_positive reason=positive_one_not_signed_at_width_1\n";
        add("overflow_negative",minimum,ones);
    }
    if (o.group=="shift" || o.group=="all") {
        auto shift=[&](const string& name,unsigned amount) {
            if ((Word(amount)>>o.shiftWidth).any()) {
                product.preview+="SKIP case="+name+" count="+to_string(amount)+
                    " shift_width="+to_string(o.shiftWidth)+" reason=unrepresentable\n";
            } else add(name,minimum|Word(1),Word(amount));
        };
        shift("shift_0",0);
        shift("shift_W-1",width-1);
        shift("shift_W",width);
        shift("shift_W+1",width+1);
    }
    if (o.group=="div" || o.group=="all") {
        product.preview+="NOTE division_expected=spec-defined\n";
        add("divide_by_zero",Word(1),Word(0));
        add("min_div_minus_one",minimum,ones);
    }
    return product;
}

// Publish only a completely written file, without replacing an existing name.
void publish(const fs::path& path, const string& data) {
    auto staging=path;
    staging+=".tmp-"+to_string(std::random_device{}());
#ifdef _WIN32
    auto* file=_wfopen(staging.c_str(),L"wbx");
#else
    auto* file=std::fopen(staging.c_str(),"wbx");
#endif
    if (!file) throw std::runtime_error("cannot create temporary output");
    const auto written=std::fwrite(data.data(),1,data.size(),file);
    const bool ok=std::fclose(file)==0 && written==data.size();
    std::error_code linkError,cleanupError;
    if (ok) fs::create_hard_link(staging,path,linkError);
    fs::remove(staging,cleanupError);
    if (!ok) throw std::runtime_error("cannot write output");
    if (linkError) throw std::runtime_error("cannot publish "+sv::utf8(path)+": "+linkError.message());
    if (cleanupError) std::cerr<<"[WARN] temporary output remains: "<<sv::utf8(staging)<<'\n';
}
} // namespace

std::string vector_hex(std::string_view text, unsigned width, bool is_signed) {
    if (!width || width > scenario::max_width) reject("invalid vector width");
    return hexadecimal(operand(text, width, is_signed), width).substr(2);
}

int vectors_cli(const std::vector<string>& args) {
    try {
        if (args.size()==2 && (args[1]=="--help" || args[1]=="-h")) {
            std::cout<<usage;
            return 0;
        }
        const auto options=parse(args);
        const auto result=options.file.empty()?arithmetic(options):importVectors(options);
        if (!options.output.empty()) publish(sv::path_from_utf8(options.output),result.vectors.memh);
        std::cout<<result.preview<<"cycles="<<result.vectors.cycles<<" width="<<options.width<<'\n';
        return 0;
    } catch (const std::invalid_argument& e) {
        std::cerr<<"[ERROR] vectors: "<<e.what()<<'\n';
        return 2;
    } catch (const std::exception& e) {
        std::cerr<<"[ERROR] vectors: "<<e.what()<<'\n';
        return 1;
    }
}
} // namespace svut
