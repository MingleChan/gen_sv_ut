#include "core/sv_text.hpp"

namespace svut::sv {

unsigned utf8_length(View bytes, std::size_t i) {
    const auto c = static_cast<unsigned char>(bytes[i]);
    if (c < 0x80) return 1;
    const unsigned n = c < 0xc2 || c > 0xf4 ? 0 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    bool valid = n && i + n <= bytes.size();
    for (unsigned j = 1; valid && j < n; ++j)
        valid = (bytes[i + j] & 0xc0) == 0x80;
    if (valid) {
        const auto b = static_cast<unsigned char>(bytes[i + 1]);
        valid = !(c == 0xe0 && b < 0xa0) && !(c == 0xed && b >= 0xa0)
             && !(c == 0xf0 && b < 0x90) && !(c == 0xf4 && b >= 0x90);
    }
    return valid ? n : 0;
}

void check_utf8(View bytes, const std::string& name) {
    for (std::size_t i = 0; i < bytes.size();) {
        if (static_cast<unsigned char>(bytes[i]) < 0x80) { ++i; continue; }
        const auto n = utf8_length(bytes, i);
        if (!n) throw std::runtime_error("Invalid UTF-8 in " + name + " at byte " + std::to_string(i));
        i += n;
    }
}

std::string normalized(View text) {
    std::string out;
    out.reserve(text.size());
    bool gap = false;
    for (char c : text) {
        if (spaces.find(c) != View::npos) {
            gap = !out.empty();
        } else {
            if (gap) out += ' ';
            gap = false;
            out += c;
        }
    }
    return out;
}

std::size_t skip_space(View text, std::size_t pos) {
    while (pos < text.size() && spaces.find(text[pos]) != View::npos) ++pos;
    return pos;
}

View identifier(View text, std::size_t pos) {
    if (pos >= text.size() || !alpha(text[pos])) return {};
    auto end = pos + 1;
    while (end < text.size() && id_char(text[end])) ++end;
    return text.substr(pos, end - pos);
}

std::size_t skip_literal(View text, std::size_t pos) {
    if (text[pos] == '\\') {
        auto end = text.find_first_of(spaces, pos + 1);
        return end == View::npos ? text.size() : end;
    }
    if (text[pos] == '"') {
        for (auto i = pos + 1; i < text.size(); ++i) {
            if (text[i] == '"') return i + 1;
            if (text[i] == '\\') ++i;
        }
    }
    return pos;
}

View next_identifier(View text, std::size_t& pos) {
    while (pos < text.size()) {
        if (alpha(text[pos])) {
            const auto id = identifier(text, pos);
            pos += id.size();
            return id;
        }
        const auto end = skip_literal(text, pos);
        pos = end == pos ? pos + 1 : end;
    }
    return {};
}

View balanced(View text, std::size_t& pos, char open, char close) {
    const auto start = pos;
    if (pos >= text.size() || text[pos] != open)
        throw ParseError("Expected '" + std::string(1, open) + "' at index " + std::to_string(pos));
    unsigned depth = 1;
    ++pos;
    while (pos < text.size()) {
        const auto end = skip_literal(text, pos);
        if (end != pos) {
            pos = end;
            continue;
        }
        const auto c = text[pos++];
        if (c == open) ++depth;
        if (c == close && --depth == 0) return text.substr(start + 1, pos - start - 2);
    }
    throw ParseError("Unbalanced " + std::string(1, open) + " at offset " + std::to_string(start));
}

std::vector<View> split(View text, char sep) {
    std::vector<View> result;
    std::size_t start = 0;
    unsigned depth = 0;
    auto emit = [&](std::size_t end) {
        const auto item = trim(text.substr(start, end - start));
        if (!item.empty()) result.push_back(item);
    };
    for (std::size_t i = 0; i < text.size();) {
        const auto end = skip_literal(text, i);
        if (i != end) {
            i = end;
            continue;
        }
        const char c = text[i];
        if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') {
            if (depth) --depth;
        } else if (c == sep && !depth) {
            emit(i);
            start = i + 1;
        }
        ++i;
    }
    emit(text.size());
    return result;
}

} // namespace svut::sv
