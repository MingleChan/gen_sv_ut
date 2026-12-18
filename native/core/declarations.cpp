#include "core/declarations.hpp"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace svut::sv {
namespace {

bool direction(View token) {
    return token == "input" || token == "output" || token == "inout";
}

View last_identifier(View text) {
    auto start = text.size();
    while (start && id_char(text[start - 1])) --start;
    return identifier(text, start);
}

void parse_params(View text, std::vector<ParamInfo>& params) {
    std::string kind = "parameter", type;
    for (auto raw : split(text)) {
        const auto item = normalized(raw);
        const auto eq = item.find('=');
        if (eq == View::npos) continue;
        View lhs = trim(View(item).substr(0, eq));
        const auto first = identifier(lhs);
        const bool explicit_kind = first == "parameter" || first == "localparam";
        if (explicit_kind) {
            kind = first;
            lhs = trim(lhs.substr(first.size()));
        }
        const auto name = last_identifier(lhs);
        if (name.empty()) continue;
        const auto prefix = trim(lhs.substr(0, lhs.size() - name.size()));
        if (explicit_kind || !prefix.empty()) type = prefix;
        params.push_back({std::string(name), kind, type, std::string(trim(View(item).substr(eq + 1)))});
    }
}

std::string dimensions(View text) {
    std::string dims;
    auto cursor = skip_space(text, 0);
    while (cursor < text.size() && text[cursor] == '[') {
        dims += '[';
        dims += trim(balanced(text, cursor, '[', ']'));
        dims += ']';
        cursor = skip_space(text, cursor);
    }
    return dims;
}

void parse_type(View prefix, PortInfo& port) {
    port.data_type = "logic";
    port.is_signed = false;
    if (prefix.starts_with("var ")) prefix = trim(prefix.substr(4));
    auto type = identifier(prefix);
    if (type == "wire" || type == "tri" || type == "wand" || type == "wor" || type == "var") {
        const auto rest = trim(prefix.substr(type.size()));
        const auto second = identifier(rest);
        if (second == "logic" || second == "reg" || second == "bit" || second == "byte" ||
            second == "shortint" || second == "int" || second == "longint" || second == "integer") {
            prefix = rest;
            type = second;
        }
    }
    if (!type.empty() && type != "signed" && type != "unsigned") {
        if (prefix.substr(type.size()).starts_with("::")) {
            const auto scoped = identifier(prefix, type.size() + 2);
            if (!scoped.empty()) type = prefix.substr(0, type.size() + 2 + scoped.size());
        }
        port.data_type = type;
        prefix = trim(prefix.substr(type.size()));
    }
    const auto sign = identifier(prefix);
    if (sign == "signed" || sign == "unsigned") {
        port.is_signed = sign == "signed";
        prefix = trim(prefix.substr(sign.size()));
    }
    port.packed_dim = dimensions(prefix);
}

// Peel unpacked dimensions from the right. Brackets inside width expressions
// belong to the same dimension, and default initializers are not part of it.
void parse_port(View item, PortInfo& port) {
    const auto dir = identifier(item);
    const bool reset = direction(dir);
    if (reset) {
        port.direction = dir;
        item = trim(item.substr(dir.size()));
    }
    View lhs = item;
    if (item.find('=') != View::npos) {
        const auto parts = split(item, '=');
        if (!parts.empty()) lhs = parts.front();
    }
    auto head = lhs;
    while (head.ends_with(']')) {
        unsigned depth = 1;
        auto i = head.size() - 1;
        while (depth && i) {
            --i;
            if (head[i] == ']') ++depth;
            if (head[i] == '[') --depth;
        }
        if (depth) break;
        head = trim(head.substr(0, i));
    }
    const auto name = last_identifier(head);
    if (name.empty()) throw ParseError("Malformed port declaration: '" + std::string(item) + "'");
    const auto prefix = trim(head.substr(0, head.size() - name.size()));
    if (reset || !prefix.empty()) parse_type(prefix, port);
    port.name = name;
    port.unpacked_dim = dimensions(lhs.substr(head.size()));
}

std::vector<PortInfo> ansi_ports(const std::vector<View>& items) {
    std::vector<PortInfo> ports;
    ports.reserve(items.size());
    PortInfo current;
    current.direction = "input";
    current.data_type = "logic";
    for (auto item : items) {
        parse_port(normalized(item), current);
        ports.push_back(current);
    }
    return ports;
}

std::string clean_statement(View raw) {
    const auto text = normalized(raw);
    View rest = text;
    for (;;) {
        const auto token = identifier(rest);
        if (token != "end" && token != "endcase" && token != "endgenerate" &&
            token != "endfunction" && token != "endtask" && token != "begin" &&
            token != "generate") break;
        rest = trim(rest.substr(token.size()));
        if (rest.starts_with(':')) {
            rest = trim(rest.substr(1));
            rest = trim(rest.substr(identifier(rest).size()));
        }
    }
    return std::string(rest);
}

// Exclude task/function arguments and specify blocks from legacy port lookup.
std::string module_statements(View body) {
    std::string result;
    std::size_t pos = 0, start = 0;
    while (pos < body.size()) {
        const auto token = next_identifier(body, pos);
        if (token != "function" && token != "task" && token != "specify") continue;
        const auto begin = pos - token.size();
        const auto close = "end" + std::string(token);
        while (pos < body.size()) {
            if (next_identifier(body, pos) != close) continue;
            result += body.substr(start, begin - start);
            result += ' ';
            start = pos;
            break;
        }
    }
    result += body.substr(start);
    return result;
}

using PortMap = std::unordered_map<std::string, PortInfo>;

void refine_legacy_ports(View statement, PortMap& ports) {
    const auto type = identifier(statement);
    if (type != "reg" && type != "wire" && type != "logic") return;
    if (trim(statement.substr(type.size())).empty()) return;
    for (const auto& decl : ansi_ports(split(statement))) {
        auto it = ports.find(decl.name);
        if (it == ports.end()) continue;
        auto& port = it->second;
        port.data_type = type;
        port.is_signed |= decl.is_signed;
        if (port.packed_dim.empty()) port.packed_dim = decl.packed_dim;
        if (port.unpacked_dim.empty()) port.unpacked_dim = decl.unpacked_dim;
    }
}

std::vector<PortInfo> ordered_ports(const std::vector<View>& header, const PortMap& ports) {
    std::vector<PortInfo> ordered;
    std::vector<View> missing;
    bool invalid = false;
    for (auto name : header) {
        if (identifier(name) != name) { invalid = true; continue; }
        auto it = ports.find(std::string(name));
        if (it == ports.end()) missing.push_back(name);
        else ordered.push_back(it->second);
    }
    if (invalid || !missing.empty()) {
        std::string list;
        for (auto name : missing.empty() ? header : missing) {
            if (!list.empty()) list += ", ";
            list += "'" + std::string(name) + "'";
        }
        throw ParseError("Unresolved non-ANSI ports: [" + list + "]");
    }
    return ordered;
}

View interface_body(View text, View type) {
    std::size_t pos = 0;
    while (pos < text.size()) {
        if (next_identifier(text, pos) != "interface") continue;
        pos = skip_space(text, pos);
        if (identifier(text, pos) != type) continue;
        pos = skip_space(text, pos + type.size());
        if (text.substr(pos).starts_with('(')) {
            pos = skip_space(text, pos + 1);
            if (!text.substr(pos).starts_with(')')) continue;
            pos = skip_space(text, pos + 1);
        }
        if (!text.substr(pos).starts_with(';')) continue;
        const auto start = ++pos;
        while (pos < text.size()) {
            const auto token = next_identifier(text, pos);
            if (token == "endinterface") return text.substr(start, pos - token.size() - start);
        }
    }
    return {};
}

std::vector<View> modport_fields(View body, View mode) {
    std::size_t pos = 0;
    while (pos < body.size()) {
        if (next_identifier(body, pos) != "modport") continue;
        pos = skip_space(body, pos);
        if (identifier(body, pos) != mode) continue;
        pos = skip_space(body, pos + mode.size());
        if (!body.substr(pos).starts_with('(')) continue;
        const auto end = body.find_first_of("()", pos + 1);
        if (end != View::npos && body[end] == ')')
            return split(body.substr(pos + 1, end - pos - 1));
    }
    return {};
}

std::string flatten_interfaces(View source, View header, std::vector<InterfaceInfo>& interfaces) {
    std::string expanded;
    auto append = [&](View item) {
        if (!expanded.empty()) expanded += ',';
        expanded += item;
    };
    for (const auto item : split(header)) {
        const auto type = identifier(item);
        auto tail = trim(item.substr(type.size()));
        if (type.empty() || !tail.starts_with('.')) { append(item); continue; }
        tail = trim(tail.substr(1));
        const auto mode = identifier(tail);
        const auto pin = trim(tail.substr(mode.size()));
        if (mode.empty() || pin.empty() || identifier(pin) != pin) { append(item); continue; }

        const auto body = interface_body(source, type);
        if (!body.data())
            throw ParseError(std::string(item) + ": include the portless interface declaration before generation");
        const auto fields = modport_fields(body, mode);
        if (fields.empty()) throw ParseError(std::string(item) + ": missing or unsupported modport");
        PortMap signals;
        for (const auto stmt : split(body, ';')) {
            const auto token = identifier(stmt);
            if (token != "logic" && token != "wire" && token != "bit" && token != "reg") continue;
            for (const auto& member : ansi_ports(split(stmt))) signals[member.name] = member;
        }
        InterfaceInfo iface{std::string(pin), std::string(type), {}};
        std::string dir;
        for (const auto field : fields) {
            const auto first = identifier(field);
            auto name = field;
            if (first == "input" || first == "output") {
                dir = first;
                name = trim(field.substr(first.size()));
            }
            const auto it = signals.find(std::string(name));
            if (dir.empty() || it == signals.end())
                throw ParseError(std::string(item) + ": unsupported member " + std::string(field));
            const auto& member = it->second;
            const auto flat = iface.name + "__" + member.name;
            append(dir + " " + member.sv_var_type() + " " + flat + " " + member.unpacked_dim);
            iface.fields.push_back({flat, member.name});
        }
        interfaces.push_back(std::move(iface));
    }
    return expanded;
}

// Keep required body locals in declaration order, including dependencies of
// dependencies. All views used as keys refer to storage stable during traversal.
void collect_params(DutInfo& dut, const std::vector<ParamInfo>& body) {
    if (body.empty()) return;
    std::unordered_set<std::string> names;
    for (const auto& p : dut.params) names.insert(p.name);
    std::unordered_map<View, const ParamInfo*> locals;
    for (const auto& p : body) {
        if (names.contains(p.name)) continue;
        if (p.is_local()) locals[p.name] = &p;
        else {
            names.insert(p.name);
            dut.params.push_back(p);
        }
    }
    if (locals.empty()) return;
    std::unordered_set<View> needed;
    std::vector<const ParamInfo*> todo;
    auto visit = [&](View expression) {
        for (std::size_t i = 0; i < expression.size();) {
            if (!word(expression[i])) { ++i; continue; }
            const auto start = i++;
            while (i < expression.size() && id_char(expression[i])) ++i;
            const auto it = locals.find(expression.substr(start, i - start));
            if (it != locals.end() && needed.insert(it->first).second) todo.push_back(it->second);
        }
    };
    for (const auto& p : dut.ports) {
        visit(p.packed_dim);
        visit(p.unpacked_dim);
        visit(p.data_type);
    }
    for (const auto& p : dut.params) {
        visit(p.data_type);
        visit(p.default_val);
    }
    while (!todo.empty()) {
        const auto* p = todo.back();
        todo.pop_back();
        visit(p->data_type);
        visit(p->default_val);
    }
    for (const auto& p : body)
        if (needed.contains(p.name)) dut.params.push_back(p);
}

} // namespace

void parse_declarations(DutInfo& dut, View source, bool hash_params, View params,
                        View ports, View body) {
    parse_params(params, dut.params);
    std::string expanded;
    if (ports.find('.') != View::npos) {
        expanded = flatten_interfaces(source, ports, dut.interfaces);
        ports = expanded;
    }
    const auto header = split(ports);
    const bool legacy = !header.empty() && std::none_of(header.begin(), header.end(),
        [](View item) { return direction(identifier(item)); });

    PortMap declared;
    std::vector<ParamInfo> body_params;
    const auto filtered = module_statements(body);
    for (const auto raw : split(filtered, ';')) {
        const auto stmt = clean_statement(raw);
        const auto token = identifier(stmt);
        if (token == "parameter" || token == "localparam") {
            const auto start = body_params.size();
            parse_params(stmt, body_params);
            for (auto i = start; i < body_params.size(); ++i)
                body_params[i].param_kind = hash_params ? "localparam" : std::string(token);
        } else if (legacy) {
            if (direction(token)) {
                for (const auto& p : ansi_ports(split(stmt))) declared[p.name] = p;
            } else refine_legacy_ports(stmt, declared);
        }
    }
    dut.ports = legacy ? ordered_ports(header, declared) : ansi_ports(header);
    std::unordered_set<View> seen;
    for (const auto& p : dut.ports)
        if (!seen.insert(p.name).second)
            throw ParseError(utf8(dut.dut_file) + ": duplicate port declaration in " + dut.module_name);
    collect_params(dut, body_params);
}

} // namespace svut::sv
