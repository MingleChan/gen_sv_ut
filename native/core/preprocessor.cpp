#include "core/sv_text.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace svut {
namespace {
using namespace sv;
namespace fs = std::filesystem;

// Match the reference reader's utf-8-sig, errors=ignore and universal newlines.
std::string source_text(const fs::path& file) try {
    std::ifstream input(file, std::ios::binary);
    if (!input) throw ParseError("Cannot read RTL file '" + utf8(file) + "'");
    std::string bytes(std::istreambuf_iterator<char>{input}, {});
    if (input.bad()) throw ParseError("Cannot read RTL file '" + utf8(file) + "'");
    std::size_t out = 0;
    for (std::size_t i = bytes.starts_with("\xef\xbb\xbf") ? 3 : 0; i < bytes.size();) {
        const auto c = static_cast<unsigned char>(bytes[i]);
        if (c < 0x80) {
            bytes[out++] = c == '\r' ? '\n' : bytes[i];
            ++i;
            if (c == '\r' && i < bytes.size() && bytes[i] == '\n') ++i;
            continue;
        }
        const unsigned n = c < 0xc2 || c > 0xf4 ? 0 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        bool valid = n && i + n <= bytes.size();
        for (unsigned j = 1; valid && j < n; ++j)
            valid = (bytes[i + j] & 0xc0) == 0x80;
        if (valid) {
            const auto b = static_cast<unsigned char>(bytes[i + 1]);
            valid = !(c == 0xe0 && b < 0xa0) && !(c == 0xed && b >= 0xa0)
                 && !(c == 0xf0 && b < 0x90) && !(c == 0xf4 && b >= 0x90);
        }
        if (!valid) { ++i; continue; }
        for (unsigned j = 0; j < n; ++j) bytes[out++] = bytes[i++];
    }
    bytes.resize(out);
    return bytes;
} catch (const std::ios_base::failure&) {
    throw ParseError("Cannot read RTL file '" + utf8(file) + "'");
}

std::string strip_comments(View source, const fs::path& path) {
    std::string out;
    out.reserve(source.size());
    for (std::size_t i = 0; i < source.size();) {
        const auto end = skip_literal(source, i);
        if (end != i) {
            out += source.substr(i, end - i);
            i = end;
            continue;
        }
        const auto prefix = source.substr(i, 2);
        if (prefix != "/*" && prefix != "//") {
            out += source[i++];
            continue;
        }
        auto stop = prefix == "//" ? source.find('\n', i + 2) : source.find("*/", i + 2);
        if (prefix == "/*") {
            if (stop == View::npos) {
                const auto line = 1 + std::count(source.begin(), source.begin() + i, '\n');
                throw ParseError("Unterminated '/*' block comment at " + utf8(path) + ":" + std::to_string(line));
            }
            stop += 2;
        } else if (stop == View::npos) stop = source.size();
        for (; i < stop; ++i) {
            if ((source[i] & 0xc0) != 0x80) out += source[i] == '\n' ? '\n' : ' ';
        }
    }
    // Splice only after masking comments so a trailing backslash inside // is inert.
    std::size_t write = 0;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] == '\\' && i + 1 < out.size() && out[i + 1] == '\n') ++i;
        else out[write++] = out[i];
    }
    out.resize(write);
    return out;
}

std::string strip_attributes(std::string text) {
    if (text.find("(*") == std::string::npos) return text;
    // @(*) is a wildcard event control. Starting an attribute there would
    // erase everything through the next wildcard, even across design units.
    std::string out;
    std::size_t start = 0;
    bool in_attribute = false;
    for (std::size_t i = 0; i < text.size();) {
        const auto end = skip_literal(text, i);
        if (end != i) { i = end; continue; }
        const auto rest = View(text).substr(i);
        if (!in_attribute && rest.starts_with("(*") && !rest.starts_with("(*)")) {
            out.append(text, start, i - start);
            start = i;
            in_attribute = true;
            i += 2;
        } else if (in_attribute && rest.starts_with("*)")) {
            out += ' ';
            in_attribute = false;
            i += 2;
            start = i;
        } else ++i;
    }
    out.append(text, start);
    return out;
}

struct Macro {
    std::optional<std::vector<std::string>> formals;
    std::string body;

    std::string substitute(const std::vector<View>& values) const {
        std::unordered_map<View, View> pairs;
        for (std::size_t i = 0; i < values.size(); ++i) pairs[(*formals)[i]] = values[i];
        std::string result;
        for (std::size_t pos = 0; pos < body.size();) {
            if (!word(body[pos])) {
                result += body[pos++];
                continue;
            }
            const auto start = pos;
            while (pos < body.size() && word(body[pos])) ++pos;
            const auto token = View(body).substr(start, pos - start);
            const auto it = pairs.find(token);
            result += it == pairs.end() ? token : it->second;
        }
        // The double backtick is the token-pasting operator.
        std::size_t write = 0;
        for (std::size_t i = 0; i < result.size(); ++i) {
            if (result[i] == '`' && i + 1 < result.size() && result[i+1] == '`') ++i;
            else result[write++] = result[i];
        }
        result.resize(write);
        return result;
    }
};

class Preprocessor {
public:
    explicit Preprocessor(const ParseOptions& opts) : options(opts) {
        for (const auto& d : options.defines) {
            const auto eq = d.find('=');
            const auto name = d.substr(0, eq);
            if (name.empty() || identifier(name) != name)
                throw ParseError("Invalid -D macro definition '" + d + "'; expected NAME or NAME=VALUE");
            macros[name].body = eq == std::string::npos ? "1" : d.substr(eq + 1);
        }
    }

    std::string read(const fs::path& file, unsigned depth);

private:
    const ParseOptions& options;
    std::unordered_map<std::string, Macro> macros;
    std::vector<View> active;

    void define(View arg) {
        const auto name = identifier(arg);
        if (name.empty()) return;
        arg.remove_prefix(name.size());
        Macro m;
        if (arg.starts_with('(')) {
            std::size_t pos = 0;
            m.formals.emplace();
            for (auto key : split(balanced(arg, pos))) m.formals->emplace_back(key);
            arg.remove_prefix(pos);
        }
        m.body = trim(arg);
        macros[std::string(name)] = std::move(m);
    }

    std::string expand(View text) {
        if (text.find('`') == View::npos) return std::string(text);
        std::string out;
        std::size_t start = 0;
        for (std::size_t pos = 0; pos < text.size();) {
            const auto end = skip_literal(text, pos);
            if (end != pos) { pos = end; continue; }
            if (text[pos++] != '`') continue;
            const auto mark = pos - 1;
            const auto name = identifier(text, pos);
            pos += name.size();
            const auto it = macros.find(std::string(name));
            if (it == macros.end() || std::find(active.begin(), active.end(), name) != active.end())
                continue;
            const auto& macro = it->second;
            View body = macro.body;
            std::string substitution;
            if (macro.formals) {
                if (pos == text.size() || text[pos] != '(') continue;
                const auto values = split(balanced(text, pos));
                if (values.size() != macro.formals->size())
                    throw ParseError("Invalid argument count for macro " + std::string(name));
                substitution = macro.substitute(values);
                body = substitution;
            }
            out += text.substr(start, mark - start);
            if (active.size() >= 256) throw ParseError("Macro expansion nesting exceeded 256 levels");
            active.push_back(name);
            out += expand(body);
            active.pop_back();
            start = pos;
        }
        out += text.substr(start);
        return out;
    }

    std::optional<fs::path> include_path(const fs::path& file, const std::string& name) const {
        std::error_code ec;
        const auto relative = path_from_utf8(name);
        auto candidate = file.parent_path() / relative;
        if (fs::is_regular_file(candidate, ec)) return candidate;
        for (const auto& dir : options.include_dirs) {
            candidate = dir / relative;
            if (fs::is_regular_file(candidate, ec)) return candidate;
        }
        return std::nullopt;
    }
};

std::string Preprocessor::read(const fs::path& file, unsigned depth) {
    if (depth > 64) throw ParseError("Include nesting exceeded 64 levels at '" + utf8(file) + "'");
    static const std::unordered_set<View> ignored{
        "timescale", "default_nettype", "resetall", "celldefine", "endcelldefine",
        "begin_keywords", "end_keywords", "line", "pragma", "unconnected_drive", "nounconnected_drive"
    };
    const auto source = strip_comments(source_text(file), file);
    struct Branch { bool parent, taken; };
    std::vector<Branch> stack;
    bool enabled = true;
    std::string output;
    bool first = true;
    auto emit = [&](View line) {
        if (!first) output += '\n';
        first = false;
        output += line;
    };
    std::size_t lineno = 0;
    auto location = [&] { return utf8(file) + ":" + std::to_string(lineno); };
    View rest = source;
    while (!rest.empty()) {
        ++lineno;
        const auto eol = rest.find('\n');
        const auto line = rest.substr(0, eol);
        rest.remove_prefix(eol == View::npos ? rest.size() : eol + 1);
        const auto stripped = trim(line);
        const auto op = stripped.starts_with('`') ? identifier(stripped, 1) : View{};
        const auto arg = op.empty() ? View{} : trim(stripped.substr(1 + op.size()));
        auto symbol = [&] { return std::string(arg.substr(0, arg.find_first_of(spaces))); };
        if (op == "ifdef" || op == "ifndef") {
            const bool take = macros.contains(symbol()) == (op == "ifdef");
            stack.push_back({enabled, take});
            enabled = enabled && take;
        } else if (op == "else" || op == "elsif" || op == "endif") {
            if (stack.empty())
                throw ParseError(location() + ": unexpected '`" + std::string(op) + "' without matching `ifdef");
            auto& branch = stack.back();
            if (op == "endif") {
                enabled = branch.parent;
                stack.pop_back();
            } else {
                const bool take = !branch.taken && (op == "else" || macros.contains(symbol()));
                branch.taken |= take;
                enabled = branch.parent && take;
            }
        } else if (!enabled || ignored.contains(op)) {
            continue;
        } else if (op == "define") {
            define(arg);
        } else if (op == "undef") {
            macros.erase(symbol());
        } else if (op == "include") {
            const auto value = expand(arg);
            const auto stop = value.find('"', 1);
            if (!value.starts_with('"') || stop == std::string::npos || stop == 1) continue;
            const auto name = value.substr(1, stop - 1);
            if (auto found = include_path(file, name)) emit(read(*found, depth + 1));
            else warning(options, location() + ": `include \"" + name +
                         "\" not found (pass -I <dir> to resolve if needed).");
        } else {
            emit(expand(line));
        }
    }
    if (!stack.empty()) throw ParseError(utf8(file) + ": missing `endif for conditional directive");
    return output;
}

} // namespace

std::string preprocess(const fs::path& file, const ParseOptions& options) {
    return strip_attributes(Preprocessor(options).read(file, 0));
}

} // namespace svut
