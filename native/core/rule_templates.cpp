#include "core/rule_templates.hpp"
#include <algorithm>
#include <array>
#include <compare>
#include <cctype>
#include <limits>
#include <memory>
#include <set>
#include <sstream>

namespace svut::rules {

namespace {

#if defined(__SIZEOF_INT128__) && !defined(SVUT_PORTABLE_RULES)
using i128 = __int128_t;
#else
// MSVC x64 has no signed 128-bit scalar. Keep both halves of the
// two's-complement intermediate until the requested saturation or wrap.
// This is the subset of integer operations used by the rule evaluator.
struct i128 {
    uint64_t hi, lo;
    constexpr i128(int64_t v) : hi(v < 0 ? UINT64_MAX : 0), lo(static_cast<uint64_t>(v)) {}
    constexpr i128(uint64_t h, uint64_t l) : hi(h), lo(l) {}
    constexpr explicit operator int64_t() const { return static_cast<int64_t>(lo); }
    constexpr bool operator==(const i128&) const = default;
    constexpr std::strong_ordering operator<=>(const i128& b) const {
        if (hi != b.hi) return static_cast<int64_t>(hi) <=> static_cast<int64_t>(b.hi);
        return lo <=> b.lo;
    }
    friend constexpr i128 operator+(i128 a, i128 b) {
        const auto sum = a.lo + b.lo;
        return {a.hi + b.hi + (sum < a.lo), sum};
    }
    friend constexpr i128 operator-(i128 a, i128 b) {
        return {a.hi - b.hi - (a.lo < b.lo), a.lo - b.lo};
    }
    friend constexpr i128 operator-(i128 a) { return i128(0) - a; }
    friend constexpr i128 operator&(i128 a, i128 b) { return {a.hi & b.hi, a.lo & b.lo}; }
    friend constexpr i128 operator<<(i128 a, int n) {
        // All shifts are powers of two for port widths in [0, 64].
        if (n == 0) return a;
        if (n == 64) return {a.lo, 0};
        return {(a.hi << n) | (a.lo >> (64 - n)), a.lo << n};
    }
    friend constexpr i128 operator*(i128 a, i128 b) {
        // Four 32-bit limbs keep a product plus carry in uint64_t.
        auto limbs = [](i128 x) {
            return std::array<uint32_t, 4>{uint32_t(x.lo), uint32_t(x.lo >> 32),
                                           uint32_t(x.hi), uint32_t(x.hi >> 32)};
        };
        auto x = limbs(a), y = limbs(b);
        std::array<uint32_t, 4> product{};
        for (int i = 0; i < 4; ++i) {
            uint64_t carry = 0;
            for (int j = 0; j < 4 - i; ++j) {
                const uint64_t t = uint64_t(x[i]) * y[j] + product[i+j] + carry;
                product[i+j] = uint32_t(t);
                carry = t >> 32;
            }
        }
        return {(uint64_t(product[3]) << 32) | product[2], (uint64_t(product[1]) << 32) | product[0]};
    }
};
#endif

i128 signed_min_for(int w) {
    if (w <= 1) return -1;
    if (w >= 64) return std::numeric_limits<int64_t>::min();
    return -(i128(1) << (w - 1));
}
i128 signed_max_for(int w) {
    if (w <= 1) return 0;
    if (w >= 64) return std::numeric_limits<int64_t>::max();
    return (i128(1) << (w - 1)) - 1;
}
i128 unsigned_max_for(int w) {
    if (w <= 0) return 0;
    if (w >= 63) return std::numeric_limits<int64_t>::max();
    return (i128(1) << w) - 1;
}

int bits_needed_for_range(i128 lo, i128 hi, bool& is_signed) {
    is_signed = lo < 0;
    for (int w = 1; w <= 64; ++w) {
        if (is_signed) {
            if (lo >= signed_min_for(w) && hi <= signed_max_for(w)) return w;
        } else {
            if (hi <= unsigned_max_for(w)) return w;
        }
    }
    return 64;
}

int64_t clamp_i64(i128 v) {
    if (v < std::numeric_limits<int64_t>::min()) return std::numeric_limits<int64_t>::min();
    if (v > std::numeric_limits<int64_t>::max()) return std::numeric_limits<int64_t>::max();
    return static_cast<int64_t>(v);
}

enum class TokKind { End, Ident, Number, Plus, Minus, Star, LParen, RParen, Comma, Invalid };

struct Token {
    TokKind kind = TokKind::End;
    std::string text;
    int column = 0;
};

std::vector<Token> tokenize(const std::string& src) {
    std::vector<Token> out;
    size_t i = 0;
    while (i < src.size()) {
        if (std::isspace(static_cast<unsigned char>(src[i]))) { ++i; continue; }
        const int col = static_cast<int>(i) + 1;
        const char c = src[i];
        if (c == '+') { out.push_back({TokKind::Plus, "+", col}); ++i; }
        else if (c == '-') { out.push_back({TokKind::Minus, "-", col}); ++i; }
        else if (c == '*') { out.push_back({TokKind::Star, "*", col}); ++i; }
        else if (c == '(') { out.push_back({TokKind::LParen, "(", col}); ++i; }
        else if (c == ')') { out.push_back({TokKind::RParen, ")", col}); ++i; }
        else if (c == ',') { out.push_back({TokKind::Comma, ",", col}); ++i; }
        else if (std::isdigit(static_cast<unsigned char>(c))) {
            size_t j = i;
            if (src[j] == '0' && j + 1 < src.size() && (src[j + 1] == 'x' || src[j + 1] == 'X')) {
                j += 2;
                while (j < src.size() && std::isxdigit(static_cast<unsigned char>(src[j]))) ++j;
            } else {
                while (j < src.size() && std::isdigit(static_cast<unsigned char>(src[j]))) ++j;
            }
            out.push_back({TokKind::Number, src.substr(i, j - i), col});
            i = j;
        } else if (std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$') {
            size_t j = i + 1;
            while (j < src.size() && (std::isalnum(static_cast<unsigned char>(src[j])) || src[j] == '_')) ++j;
            out.push_back({TokKind::Ident, src.substr(i, j - i), col});
            i = j;
        } else {
            out.push_back({TokKind::Invalid, std::string(1, c), col});
            ++i;
        }
    }
    out.push_back({TokKind::End, "", static_cast<int>(src.size()) + 1});
    return out;
}

struct Node {
    enum Kind { Num, Var, UnaryNeg, BinOp, Call } kind = Num;
    int64_t num = 0;
    std::string name;
    char op = 0;
    int call_width = 0;
    int column = 0;
    std::unique_ptr<Node> left, right;
};

struct Interval {
    i128 lo = 0, hi = 0;
    int width = 1;
    bool is_signed = false;
    bool explicit_width_op = false;
    std::string mode = "exact";
    int inner_width = 1;
    bool inner_signed = false;
    i128 inner_lo = 0, inner_hi = 0;
};

const std::set<std::string> kWhitelistFunctions{
    "sat_signed", "sat_unsigned", "wrap_signed", "wrap_unsigned"
};

class Parser {
public:
    Parser(const std::vector<Token>& toks, const std::map<std::string, PortSpec>& ports)
        : toks_(toks), ports_(ports) {}

    std::unique_ptr<Node> parse(ExprDiagnostic& diag) {
        auto root = parse_expr(diag);
        if (!diag.code.empty()) return nullptr;
        if (peek().kind != TokKind::End) {
            set_err(diag, "SYNTAX_ERROR", "表达式尾部存在未解析标记: " + peek().text, peek().text, peek().column);
            return nullptr;
        }
        return root;
    }

private:
    const std::vector<Token>& toks_;
    const std::map<std::string, PortSpec>& ports_;
    size_t pos_ = 0;

    const Token& peek() const { return toks_[std::min(pos_, toks_.size() - 1)]; }
    const Token& next() { return toks_[pos_ < toks_.size() - 1 ? pos_++ : pos_]; }

    static void set_err(ExprDiagnostic& d, const std::string& code, const std::string& msg,
                        const std::string& tok, int col) {
        if (d.code.empty()) { d.ok = false; d.code = code; d.message = msg; d.token = tok; d.column = col; }
    }

    std::unique_ptr<Node> parse_expr(ExprDiagnostic& d) {
        auto lhs = parse_term(d);
        if (!lhs) return nullptr;
        while (peek().kind == TokKind::Plus || peek().kind == TokKind::Minus) {
            auto t = next();
            auto rhs = parse_term(d);
            if (!rhs) return nullptr;
            auto n = std::make_unique<Node>();
            n->kind = Node::BinOp;
            n->op = t.text[0];
            n->column = t.column;
            n->left = std::move(lhs);
            n->right = std::move(rhs);
            lhs = std::move(n);
        }
        return lhs;
    }

    std::unique_ptr<Node> parse_term(ExprDiagnostic& d) {
        auto lhs = parse_unary(d);
        if (!lhs) return nullptr;
        while (peek().kind == TokKind::Star) {
            auto t = next();
            auto rhs = parse_unary(d);
            if (!rhs) return nullptr;
            auto n = std::make_unique<Node>();
            n->kind = Node::BinOp;
            n->op = '*';
            n->column = t.column;
            n->left = std::move(lhs);
            n->right = std::move(rhs);
            lhs = std::move(n);
        }
        return lhs;
    }

    std::unique_ptr<Node> parse_unary(ExprDiagnostic& d) {
        if (peek().kind == TokKind::Minus) {
            auto t = next();
            auto sub = parse_unary(d);
            if (!sub) return nullptr;
            auto n = std::make_unique<Node>();
            n->kind = Node::UnaryNeg;
            n->column = t.column;
            n->left = std::move(sub);
            return n;
        }
        return parse_primary(d);
    }

    std::unique_ptr<Node> parse_primary(ExprDiagnostic& d) {
        const auto t = peek();
        if (t.kind == TokKind::Invalid) {
            set_err(d, "SYNTAX_ERROR", "非法字符: " + t.text, t.text, t.column);
            return nullptr;
        }
        if (t.kind == TokKind::Number) {
            next();
            auto n = std::make_unique<Node>();
            n->kind = Node::Num;
            n->column = t.column;
            try {
                n->num = std::stoll(t.text, nullptr, 0);
            } catch (...) {
                set_err(d, "SYNTAX_ERROR", "整数字面量越界: " + t.text, t.text, t.column);
                return nullptr;
            }
            return n;
        }
        if (t.kind == TokKind::LParen) {
            next();
            auto sub = parse_expr(d);
            if (!sub) return nullptr;
            if (peek().kind != TokKind::RParen) {
                set_err(d, "SYNTAX_ERROR", "缺少右括号 ')'", peek().text, peek().column);
                return nullptr;
            }
            next();
            return sub;
        }
        if (t.kind == TokKind::Ident) {
            next();
            if (peek().kind == TokKind::LParen) {
                // Function call: strict whitelist check (EV02-02)
                if (!kWhitelistFunctions.contains(t.text)) {
                    set_err(d, "NON_WHITELIST_FUNCTION",
                            "拒绝非白名单函数 '" + t.text + "'（列 " + std::to_string(t.column) +
                                "）；仅允许 sat_signed / sat_unsigned / wrap_signed / wrap_unsigned",
                            t.text, t.column);
                    return nullptr;
                }
                next(); // consume '('
                auto arg = parse_expr(d);
                if (!arg) return nullptr;
                if (peek().kind != TokKind::Comma) {
                    set_err(d, "SYNTAX_ERROR", "函数 " + t.text + " 需要两个参数 (expr, width)",
                            peek().text, peek().column);
                    return nullptr;
                }
                next(); // consume ','
                const auto wt = peek();
                if (wt.kind != TokKind::Number) {
                    set_err(d, "SYNTAX_ERROR", "函数 " + t.text + " 第二个参数必须为正整数位宽",
                            wt.text, wt.column);
                    return nullptr;
                }
                next();
                int w = 0;
                try { w = std::stoi(wt.text, nullptr, 0); } catch (...) { w = -1; }
                if (w < 1 || w > 64) {
                    set_err(d, "SYNTAX_ERROR", "无效的目标位宽: " + wt.text, wt.text, wt.column);
                    return nullptr;
                }
                if (peek().kind != TokKind::RParen) {
                    set_err(d, "SYNTAX_ERROR", "函数 " + t.text + " 缺少右括号 ')'",
                            peek().text, peek().column);
                    return nullptr;
                }
                next();
                auto n = std::make_unique<Node>();
                n->kind = Node::Call;
                n->name = t.text;
                n->call_width = w;
                n->column = t.column;
                n->left = std::move(arg);
                return n;
            }
            // Port identifier: must exist in bound inputs (EV02-02)
            if (!ports_.contains(t.text)) {
                set_err(d, "UNKNOWN_FIELD",
                        "未知输入字段 '" + t.text + "'（列 " + std::to_string(t.column) + "）",
                        t.text, t.column);
                return nullptr;
            }
            auto n = std::make_unique<Node>();
            n->kind = Node::Var;
            n->name = t.text;
            n->column = t.column;
            return n;
        }
        set_err(d, "SYNTAX_ERROR", "意外标记: " + t.text, t.text, t.column);
        return nullptr;
    }
};

Interval infer(const Node* n, const std::map<std::string, PortSpec>& ports) {
    Interval res;
    switch (n->kind) {
    case Node::Num:
        res.lo = res.hi = n->num;
        res.width = bits_needed_for_range(res.lo, res.hi, res.is_signed);
        res.inner_width = res.width;
        res.inner_signed = res.is_signed;
        res.inner_lo = res.lo;
        res.inner_hi = res.hi;
        return res;
    case Node::Var: {
        const auto& p = ports.at(n->name);
        res.width = p.width;
        res.is_signed = p.is_signed;
        res.lo = p.is_signed ? signed_min_for(p.width) : i128(0);
        res.hi = p.is_signed ? signed_max_for(p.width) : unsigned_max_for(p.width);
        res.inner_width = res.width;
        res.inner_signed = res.is_signed;
        res.inner_lo = res.lo;
        res.inner_hi = res.hi;
        return res;
    }
    case Node::UnaryNeg: {
        auto s = infer(n->left.get(), ports);
        res.lo = -s.hi;
        res.hi = -s.lo;
        res.width = bits_needed_for_range(res.lo, res.hi, res.is_signed);
        res.inner_width = res.width;
        res.inner_signed = res.is_signed;
        res.inner_lo = res.lo;
        res.inner_hi = res.hi;
        return res;
    }
    case Node::BinOp: {
        auto l = infer(n->left.get(), ports);
        auto r = infer(n->right.get(), ports);
        if (n->op == '+') {
            res.lo = l.lo + r.lo;
            res.hi = l.hi + r.hi;
        } else if (n->op == '-') {
            res.lo = l.lo - r.hi;
            res.hi = l.hi - r.lo;
        } else {
            const i128 c[4] = {l.lo * r.lo, l.lo * r.hi, l.hi * r.lo, l.hi * r.hi};
            res.lo = std::min({c[0], c[1], c[2], c[3]});
            res.hi = std::max({c[0], c[1], c[2], c[3]});
        }
        res.width = bits_needed_for_range(res.lo, res.hi, res.is_signed);
        res.inner_width = res.width;
        res.inner_signed = res.is_signed;
        res.inner_lo = res.lo;
        res.inner_hi = res.hi;
        return res;
    }
    case Node::Call: {
        auto s = infer(n->left.get(), ports);
        res.explicit_width_op = true;
        res.mode = n->name;
        res.width = n->call_width;
        res.is_signed = (n->name == "sat_signed" || n->name == "wrap_signed");
        res.lo = res.is_signed ? signed_min_for(res.width) : i128(0);
        res.hi = res.is_signed ? signed_max_for(res.width) : unsigned_max_for(res.width);
        res.inner_width = s.width;
        res.inner_signed = s.is_signed;
        res.inner_lo = s.lo;
        res.inner_hi = s.hi;
        return res;
    }
    }
    return res;
}

i128 eval_node(const Node* n, const std::map<std::string, int64_t>& row,
               i128& last_intermediate, std::string& boundary_event) {
    switch (n->kind) {
    case Node::Num:
        return n->num;
    case Node::Var:
        return row.at(n->name);
    case Node::UnaryNeg:
        return -eval_node(n->left.get(), row, last_intermediate, boundary_event);
    case Node::BinOp: {
        const i128 l = eval_node(n->left.get(), row, last_intermediate, boundary_event);
        const i128 r = eval_node(n->right.get(), row, last_intermediate, boundary_event);
        if (n->op == '+') return l + r;
        if (n->op == '-') return l - r;
        return l * r;
    }
    case Node::Call: {
        const i128 v = eval_node(n->left.get(), row, last_intermediate, boundary_event);
        last_intermediate = v;
        if (n->name == "sat_signed") {
            const i128 lo = signed_min_for(n->call_width), hi = signed_max_for(n->call_width);
            if (v > hi) { boundary_event = "POS_SAT"; return hi; }
            if (v < lo) { boundary_event = "NEG_SAT"; return lo; }
            boundary_event = "IN_RANGE";
            return v;
        }
        if (n->name == "sat_unsigned") {
            const i128 hi = unsigned_max_for(n->call_width);
            if (v > hi) { boundary_event = "POS_SAT"; return hi; }
            if (v < 0) { boundary_event = "NEG_SAT"; return 0; }
            boundary_event = "IN_RANGE";
            return v;
        }
        const i128 mod = i128(1) << n->call_width;
        const i128 rem = v & (mod - 1);
        if (n->name == "wrap_signed") {
            const i128 sign_bit = i128(1) << (n->call_width - 1);
            const i128 wrapped = (rem >= sign_bit) ? (rem - mod) : rem;
            boundary_event = (wrapped == v) ? "IN_RANGE" : "WRAP";
            return wrapped;
        }
        boundary_event = (rem == v) ? "IN_RANGE" : "WRAP";
        return rem;
    }
    }
    return 0;
}

} // namespace

ExprEvalResult evaluate_expression(const std::string& expr,
                                   const std::vector<PortSpec>& inputs,
                                   const PortSpec& target_output,
                                   const std::vector<std::map<std::string, int64_t>>& input_rows,
                                   bool binding_confirmed) {
    ExprEvalResult out;
    if (!binding_confirmed) {
        out.diag = {false, "UNCONFIRMED_BINDING",
                    "端口绑定尚未确认，禁止直接执行规则检查。", "", 0};
        return out;
    }
    std::map<std::string, PortSpec> pmap;
    for (const auto& p : inputs) pmap[p.name] = p;
    const auto toks = tokenize(expr);
    Parser parser(toks, pmap);
    auto ast = parser.parse(out.diag);
    if (!ast) return out;

    const auto iv = infer(ast.get(), pmap);

    // Strict EV02-02 implicit truncation guard:
    const i128 tgt_lo = target_output.is_signed ? signed_min_for(target_output.width) : i128(0);
    const i128 tgt_hi = target_output.is_signed ? signed_max_for(target_output.width)
                                                : unsigned_max_for(target_output.width);

    if (iv.explicit_width_op) {
        if (iv.width != target_output.width || iv.is_signed != target_output.is_signed) {
            out.diag = {
                false,
                "IMPLICIT_TRUNCATION",
                "规则显式位宽/符号 (" + std::to_string(iv.width) + "b " +
                    (iv.is_signed ? "signed" : "unsigned") + ") 与目标输出 '" + target_output.name +
                    "' (" + std::to_string(target_output.width) + "b " +
                    (target_output.is_signed ? "signed" : "unsigned") + ") 不匹配，拒绝隐式截断",
                target_output.name,
                ast->column,
            };
            return out;
        }
    } else if (iv.lo < tgt_lo || iv.hi > tgt_hi || iv.width > target_output.width) {
        out.diag = {
            false,
            "IMPLICIT_TRUNCATION",
            "检测到隐式截断：表达式中间位宽为 " + std::to_string(iv.width) + "b (" +
                std::to_string(clamp_i64(iv.lo)) + ".." + std::to_string(clamp_i64(iv.hi)) +
                ")，超出目标输出 '" + target_output.name + "' (" +
                std::to_string(target_output.width) + "b)；请显式使用 sat_signed / wrap_signed 等函数",
            target_output.name,
            ast->column,
        };
        return out;
    }

    out.diag = {true, "OK", "规则校验通过", "", 0};
    out.intermediate_width = iv.inner_width;
    out.intermediate_signed = iv.inner_signed;
    out.intermediate_min = clamp_i64(iv.inner_lo);
    out.intermediate_max = clamp_i64(iv.inner_hi);
    out.output_width = target_output.width;
    out.output_signed = target_output.is_signed;
    out.output_min = clamp_i64(tgt_lo);
    out.output_max = clamp_i64(tgt_hi);
    out.mode = iv.mode;

    for (size_t idx = 0; idx < input_rows.size(); ++idx) {
        const auto& row = input_rows[idx];
        for (const auto& [name, spec] : pmap) {
            if (!row.contains(name)) {
                out.diag = {false, "UNKNOWN_FIELD",
                            "第 " + std::to_string(idx + 1) + " 行缺少输入字段 '" + name + "'",
                            name, 0};
                out.rows = nlohmann::json::array();
                return out;
            }
            const i128 v = row.at(name);
            const i128 plo = spec.is_signed ? signed_min_for(spec.width) : i128(0);
            const i128 phi = spec.is_signed ? signed_max_for(spec.width) : unsigned_max_for(spec.width);
            if (v < plo || v > phi) {
                out.diag = {false, "RANGE_ERROR",
                            "第 " + std::to_string(idx + 1) + " 行输入 '" + name + "' 越界: " +
                                std::to_string(row.at(name)),
                            name, 0};
                out.rows = nlohmann::json::array();
                return out;
            }
        }
        i128 inter = 0;
        std::string ev = "IN_RANGE";
        const i128 val = eval_node(ast.get(), row, inter, ev);
        if (!iv.explicit_width_op) inter = val;
        out.rows.push_back({
            {"row", static_cast<int>(idx + 1)},
            {"intermediate", clamp_i64(inter)},
            {"expected", clamp_i64(val)},
            {"boundary", ev},
        });
    }
    return out;
}

std::string migrate_expression_ports(const std::string& expr,
                                     const std::map<std::string, std::string>& renames) {
    std::string out;
    size_t i = 0;
    while (i < expr.size()) {
        if (std::isalpha(static_cast<unsigned char>(expr[i])) || expr[i] == '_') {
            size_t j = i + 1;
            while (j < expr.size() && (std::isalnum(static_cast<unsigned char>(expr[j])) || expr[j] == '_')) ++j;
            const auto tok = expr.substr(i, j - i);
            auto it = renames.find(tok);
            out += (it != renames.end() && !kWhitelistFunctions.contains(tok)) ? it->second : tok;
            i = j;
        } else {
            out.push_back(expr[i++]);
        }
    }
    return out;
}

FifoEvalResult evaluate_fifo(const FifoPolicy& policy,
                             const std::vector<FifoStep>& steps) {
    FifoEvalResult res;
    if (!policy.binding_confirmed) {
        res.diag = {false, "UNCONFIRMED_BINDING",
                    "FIFO 端口绑定尚未确认，禁止直接执行。", "", 0};
        return res;
    }
    if (policy.depth < 1 || policy.depth > 4096) {
        res.diag = {false, "SYNTAX_ERROR", "FIFO 深度必须在 1..4096 范围内", "depth", 0};
        return res;
    }
    if (policy.full_write != "ignore_drop" &&
        policy.full_write != "simultaneous_push_pop" &&
        policy.full_write != "reject_error") {
        res.diag = {false, "SYNTAX_ERROR", "未知的满写策略: " + policy.full_write, "full_write", 0};
        return res;
    }
    if (policy.empty_read != "ignore_noop" &&
        policy.empty_read != "hold_zero" &&
        policy.empty_read != "reject_error") {
        res.diag = {false, "SYNTAX_ERROR", "未知的空读策略: " + policy.empty_read, "empty_read", 0};
        return res;
    }

    const uint64_t mask = (policy.data_width >= 64)
                              ? std::numeric_limits<uint64_t>::max()
                              : ((uint64_t(1) << policy.data_width) - 1);
    std::vector<uint64_t> mem(static_cast<size_t>(policy.depth), 0);
    int wr_ptr = 0, rd_ptr = 0, count = 0;
    uint64_t last_dout = 0;

    for (size_t cyc = 0; cyc < steps.size(); ++cyc) {
        const auto& st = steps[cyc];
        const bool was_full = (count == policy.depth);
        const bool was_empty = (count == 0);
        bool acc_pop = false;
        bool acc_push = false;
        std::string event = "NORMAL";

        // Evaluate pop
        if (st.pop) {
            if (!was_empty) {
                acc_pop = true;
                last_dout = mem[static_cast<size_t>(rd_ptr)];
                const int next_rd = (rd_ptr + 1) % policy.depth;
                if (rd_ptr + 1 == policy.depth) {
                    ++res.wrap_events;
                    event = "PTR_WRAP";
                }
                rd_ptr = next_rd;
                --count;
                ++res.total_pops;
            } else {
                ++res.empty_read_events;
                if (policy.empty_read == "hold_zero") {
                    last_dout = 0;
                    event = "EMPTY_READ_HOLD_ZERO";
                } else if (policy.empty_read == "reject_error") {
                    event = "EMPTY_READ_ERROR";
                } else {
                    event = "EMPTY_READ_IGNORED";
                }
            }
        }

        // Evaluate push
        if (st.push) {
            const bool allow_on_full = (policy.full_write == "simultaneous_push_pop" && acc_pop);
            if (!was_full || allow_on_full) {
                acc_push = true;
                mem[static_cast<size_t>(wr_ptr)] = st.din & mask;
                const int next_wr = (wr_ptr + 1) % policy.depth;
                if (wr_ptr + 1 == policy.depth) {
                    ++res.wrap_events;
                    event = allow_on_full ? "FULL_SIMUL_PUSH_POP_WRAP" : "PTR_WRAP";
                } else if (allow_on_full) {
                    event = "FULL_SIMUL_PUSH_POP";
                }
                wr_ptr = next_wr;
                ++count;
                ++res.total_pushes;
            } else {
                ++res.full_write_events;
                event = (policy.full_write == "reject_error") ? "FULL_WRITE_ERROR"
                                                              : "FULL_WRITE_DROPPED";
            }
        }

        res.cycles.push_back({
            {"cycle", static_cast<int>(cyc + 1)},
            {"push", st.push},
            {"pop", st.pop},
            {"din", st.din & mask},
            {"accepted_push", acc_push},
            {"accepted_pop", acc_pop},
            {"dout", last_dout},
            {"count", count},
            {"full", count == policy.depth},
            {"empty", count == 0},
            {"wr_ptr", wr_ptr},
            {"rd_ptr", rd_ptr},
            {"event", event},
        });
    }

    res.diag = {true, "OK", "FIFO 策略模型计算完成", "", 0};
    return res;
}

} // namespace svut::rules
