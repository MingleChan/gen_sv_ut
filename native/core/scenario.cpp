#include "core/scenario.hpp"
#include "core/sv_text.hpp"

#include <array>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>

namespace svut {
namespace {
using scenario::Word;
using std::string;
using View = std::string_view;
constexpr unsigned max_bytes = 1 << 20;

[[noreturn]] void reject(const string& message) {
    throw std::invalid_argument(message);
}

void check_width(unsigned width) {
    if (!width || width > scenario::max_width) reject("width must be 1..256");
}

Word mask(unsigned width) {
    return ~Word{} >> (scenario::max_width - width);
}
} // namespace

Word scenario::pattern(unsigned width, View name, unsigned position) {
    check_width(width);
    if (position >= width) reject("walking position outside width");
    const Word ones = mask(width);
    const Word sign = Word(1) << (width - 1);
    if (name == "zero") return {};
    if (name == "ones") return ones;
    if (name == "signed_min") return sign;
    if (name == "signed_max") return ones ^ sign;
    if (name == "walk1") return Word(1) << position;
    if (name == "walk0") return ones ^ (Word(1) << position);
    if (name == "alt5" || name == "alta") {
        Word result;
        for (unsigned i = name == "alta"; i < width; i += 2) result.set(i);
        return result;
    }
    reject("unknown pattern: " + string(name));
}

namespace {
std::uint64_t number(View text, View field, std::uint64_t limit) {
    std::uint64_t value = 0;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value > limit)
        reject(string(field) + " must be an unsigned decimal <= " + std::to_string(limit));
    return value;
}

// Accumulate in base 256, checking carry before narrowing to the requested width.
Word literal(View text, unsigned width) {
    unsigned base = 10;
    if (text.starts_with("0x") || text.starts_with("0X")) base = 16;
    if (text.starts_with("0b") || text.starts_with("0B")) base = 2;
    if (base != 10) text.remove_prefix(2);
    if (text.empty() || text.size() > 256) reject("expected 1..256 digits");

    std::array<unsigned char, 32> bytes{};
    const unsigned count = (width + 7) / 8;
    for (char c : text) {
        unsigned carry;
        if (c >= '0' && c <= '9') carry = c - '0';
        else if (c >= 'a' && c <= 'f') carry = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') carry = c - 'A' + 10;
        else reject("invalid operand digit");
        if (carry >= base) reject("digit outside operand base");
        for (unsigned i = 0; i < count; ++i) {
            const unsigned next = bytes[i] * base + carry;
            bytes[i] = static_cast<unsigned char>(next);
            carry = next >> 8;
        }
        if (carry) reject("operand exceeds width");
    }
    Word result;
    for (unsigned i = 0; i < count; ++i) result |= Word(bytes[i]) << (8 * i);
    if ((result & ~mask(width)).any()) reject("operand exceeds width");
    return result;
}

struct Operand {
    View name;
    Word fixed;

    Operand(View text, unsigned width) : name(text) {
        if (text == "rand") return;
        fixed = text.front() >= '0' && text.front() <= '9'
            ? literal(text, width) : scenario::pattern(width, text);
    }

    Word sample(unsigned width, unsigned step, std::mt19937_64& rng) const {
        if (name == "walk0" || name == "walk1")
            return scenario::pattern(width, name, step % width);
        if (name != "rand") return fixed;
        Word result;
        for (unsigned i = 0; i < width; i += 64) result |= Word(rng()) << i;
        return result & mask(width);
    }
};

// Pack the entire word before hex encoding. A and B need not be nibble aligned.
void append_cycle(string& out, unsigned width, bool reset, bool valid, bool opcode,
                  const Word& a, const Word& b) {
    const unsigned control = (reset << 2) | (valid << 1) | opcode;
    unsigned nibble = 0;
    for (unsigned i = 2 * width + 3; i > 0; --i) {
        const unsigned k = i - 1;
        const bool bit = k >= 2 * width ? (control >> (k - 2 * width)) & 1u
                        : k >= width ? a[k - width] : b[k];
        nibble = (nibble << 1) | bit;
        if (k % 4 == 0) {
            out += "0123456789abcdef"[nibble];
            nibble = 0;
        }
    }
    out += '\n';
}

void expand(View line, unsigned width, std::mt19937_64& rng, scenario::Vectors& out) {
    std::map<View, View> fields;
    while (!line.empty()) {
        const auto token = line.substr(0, line.find_first_of(sv::spaces));
        const auto eq = token.find('=');
        if (eq == View::npos || !eq || eq + 1 == token.size()) reject("expected key=value");
        const auto key = token.substr(0, eq);
        if (key != "repeat" && key != "idle" && key != "reset" && key != "valid" &&
            key != "opcode" && key != "a" && key != "b") reject("unknown field: " + string(key));
        if (!fields.emplace(key, token.substr(eq + 1)).second)
            reject("duplicate field: " + string(key));
        line = sv::trim(line.substr(token.size()));
    }
    auto get = [&](View key, View fallback) {
        const auto it = fields.find(key);
        return it == fields.end() ? fallback : it->second;
    };
    const auto limit = scenario::max_cycles;
    const auto idle = number(get("idle", "0"), "idle", limit);
    const auto repeat = number(get("repeat", "1"), "repeat", limit);
    if (!repeat) reject("repeat must be positive");
    const bool pause = fields.size() == 1 && fields.contains("idle");
    if (pause && !idle) reject("standalone idle must be positive");
    if (fields.contains("repeat") && fields.size() == 1u + fields.count("idle"))
        reject("repeat requires a data or control field");

    // The two factors are bounded before multiplication, which is done in uint64_t.
    const auto cycles = pause ? idle : repeat * (1 + idle);
    if (cycles > limit - out.cycles) reject("scenario exceeds 65536 cycles");
    const bool reset = number(get("reset", "0"), "reset", 1);
    const bool valid = number(get("valid", reset || pause ? "0" : "1"), "valid", 1);
    const View op = get("opcode", "0");
    const bool opcode = op != "rand" && number(op, "opcode", 1);
    const Operand a(get("a", "0"), width), b(get("b", "0"), width);
    const string bubble((2 * width + 6) / 4, '0');
    for (unsigned i = 0; i < repeat; ++i) {
        if (!pause) {
            // Sequence draws explicitly, independent of argument evaluation order.
            const bool operation = op == "rand" ? (rng() & 1u) : opcode;
            const Word lhs = a.sample(width, i, rng);
            const Word rhs = b.sample(width, i, rng);
            append_cycle(out.memh, width, reset, valid, operation, lhs, rhs);
        }
        for (unsigned j = 0; j < idle; ++j) {
            out.memh += bubble;
            out.memh += '\n';
        }
    }
    out.cycles += static_cast<unsigned>(cycles);
}
} // namespace

scenario::Vectors scenario::compile(View source, unsigned width, std::uint64_t seed) {
    check_width(width);
    if (source.size() > max_bytes) reject("scenario exceeds 1 MiB");
    if (source.find('\0') != View::npos) reject("NUL in scenario");
    Vectors result;
    std::mt19937_64 rng(seed);
    for (unsigned row = 1; !source.empty(); ++row) {
        const auto end = source.find('\n');
        const View raw = source.substr(0, end);
        source = end == View::npos ? View{} : source.substr(end + 1);
        const auto line = sv::trim(raw.substr(0, raw.find('#')));
        if (line.empty()) continue;
        try {
            if (line.size() > 4096) reject("statement exceeds 4096 bytes");
            expand(line, width, rng, result);
        } catch (const std::invalid_argument& e) {
            reject("line " + std::to_string(row) + ": " + e.what());
        }
    }
    if (!result.cycles) reject("empty scenario");
    return result;
}

namespace {
constexpr auto help = R"(Usage: svut scenario INPUT -o NEW.memh [--width 1..256] [--seed UINT64]
Defaults: width=16 seed=1. One statement per line, # comments.
  reset=1 repeat=2
  valid=1 opcode=0 a=ones b=1 idle=2
  repeat=8 opcode=rand a=walk1 b=rand
  idle=3
reset/valid/opcode: 0 or 1. opcode also accepts rand (0 ADD, 1 XOR).
a/b: unsigned decimal, 0x hex, 0b binary, zero, ones, signed_min, signed_max,
     alt5, alta, walk1, walk0 or rand. idle inserts bubbles after each beat.
Limits: 1 MiB input, 4096 bytes per statement, 65536 cycles including idle.
Output: one hex {reset,valid,opcode,a,b} per cycle. Existing files are refused.
)";

string read_source(const std::filesystem::path& file) {
    if (!std::filesystem::is_regular_file(file)) throw std::runtime_error("expected regular input file");
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open scenario");
    string data(max_bytes + 1, '\0');
    in.read(data.data(), static_cast<std::streamsize>(data.size()));
    if (in.bad() || (in.fail() && !in.eof())) throw std::runtime_error("cannot read scenario");
    data.resize(static_cast<std::size_t>(in.gcount()));
    return data;
}

void write_new(const std::filesystem::path& file, const string& data) {
#ifdef _WIN32
    auto* out = _wfopen(file.c_str(), L"wbx");
#else
    auto* out = std::fopen(file.c_str(), "wbx");
#endif
    if (!out) throw std::runtime_error("cannot create new output: " + sv::utf8(file));
    const auto written = std::fwrite(data.data(), 1, data.size(), out);
    if (std::fclose(out) != 0 || written != data.size()) {
        std::error_code error;
        std::filesystem::remove(file, error);
        throw std::runtime_error("cannot write output: " + sv::utf8(file));
    }
}
} // namespace

int scenario_cli(int argc, char** argv) {
    try {
        if (argc == 3 && (View(argv[2]) == "--help" || View(argv[2]) == "-h")) {
            std::cout << help;
            return 0;
        }
        std::map<View, View> options;
        View input;
        for (int i = 2; i < argc; ++i) {
            const View arg(argv[i]);
            if (arg == "-o" || arg == "--width" || arg == "--seed") {
                if (++i >= argc || !*argv[i] || View(argv[i]).starts_with('-'))
                    reject("missing value for " + string(arg));
                if (!options.emplace(arg, argv[i]).second) reject("duplicate option: " + string(arg));
            } else if (!arg.empty() && !arg.starts_with('-') && input.empty()) {
                input = arg;
            } else reject("unexpected argument: " + string(arg));
        }
        if (input.empty() || !options.contains("-o")) reject(help);
        const unsigned width = options.contains("--width")
            ? static_cast<unsigned>(number(options.at("--width"), "width", scenario::max_width)) : 16;
        const auto seed = options.contains("--seed")
            ? number(options.at("--seed"), "seed", UINT64_MAX) : 1;
        check_width(width);
        const auto result = scenario::compile(read_source(sv::path_from_utf8(input)), width, seed);
        write_new(sv::path_from_utf8(options.at("-o")), result.memh);
        std::cout << "cycles=" << result.cycles << " width=" << width << " seed=" << seed << '\n';
        return 0;
    } catch (const std::invalid_argument& e) {
        std::cerr << "[ERROR] scenario: " << e.what() << '\n';
        return 2;
    } catch (const std::exception& e) {
        std::cerr << "[ERROR] scenario: " << e.what() << '\n';
        return 1;
    }
}
} // namespace svut
