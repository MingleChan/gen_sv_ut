#include "core/filelist.hpp"
#include <stdexcept>
namespace svut {
std::optional<std::vector<std::string>> split_filelist_tokens(std::string_view line) {
    std::vector<std::string> out;
    size_t i=0;
    while (i<line.size()) {
        while (i<line.size() && (line[i]==' ' || line[i]=='\t' || line[i]=='\r')) ++i;
        if (i>=line.size()) break;
        if (line[i]=='#') break;
        if (line[i]=='/' && i+1<line.size() && line[i+1]=='/') break;
        std::string tok;
        while (i<line.size() && line[i]!=' ' && line[i]!='\t' && line[i]!='\r') {
            if (line[i]=='"') {
                ++i;
                while (i<line.size() && line[i]!='"') tok+=line[i++];
                if (i>=line.size()) return std::nullopt;
                ++i;
            } else {
                tok+=line[i++];
            }
        }
        if (!tok.empty()) out.push_back(std::move(tok));
    }
    return out;
}

std::vector<std::string> filelist_line(std::string_view line) {
    auto tokens=split_filelist_tokens(line);
    if (!tokens) throw std::invalid_argument("unclosed filelist quote");
    return *tokens;
}
}
