#pragma once

#include <initializer_list>
#include <string>
#include <string_view>

namespace svut::embedded_templates {
struct Source {
    std::string_view name;
    std::string text;
};

// Separate bounded raw literals avoid both the MSVC single-token limit
// and concatenated-literal size limit. Assemble each text once, without
// separator or newline insertion; the renderer still sees contiguous bytes.
inline std::string assemble_template(std::initializer_list<std::string_view> chunks) {
    std::size_t size=0;
    for(auto part:chunks)size+=part.size();
    std::string result;
    result.reserve(size);
    for(auto part:chunks)result.append(part);
    return result;
}

// Lazy immutable storage preserves safe initialization and source order.
inline const auto& sources() {
    static const Source builtins[] = {
#include "templates.inc"
    };
    return builtins;
}
}
