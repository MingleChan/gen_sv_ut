#include "sim/source_linkage.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <cctype>
#include <filesystem>
#include <fstream>
#include <regex>

namespace svut::ev05 {
namespace {
namespace fs = std::filesystem;

bool is_ident_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

bool contains_whole_word(const std::string& line, const std::string& word) {
    if (word.empty()) return false;
    std::size_t pos = 0;
    while ((pos = line.find(word, pos)) != std::string::npos) {
        const bool leftOk = (pos == 0) || !is_ident_char(line[pos - 1]);
        const bool rightOk = (pos + word.size() >= line.size()) || !is_ident_char(line[pos + word.size()]);
        if (leftOk && rightOk) return true;
        pos += word.size();
    }
    return false;
}

std::string strip_line_comment(const std::string& s) {
    const auto p = s.find("//");
    return p == std::string::npos ? s : s.substr(0, p);
}

std::string trim(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool looks_like_port_decl(const std::string& code, const std::string& field) {
    return (contains_whole_word(code, "output") || contains_whole_word(code, "input") ||
            contains_whole_word(code, "inout")) &&
           contains_whole_word(code, field);
}

bool looks_like_driver(const std::string& code, const std::string& field) {
    const auto pos = code.find(field);
    if (pos == std::string::npos || !contains_whole_word(code, field)) return false;
    const auto after = code.substr(pos + field.size());
    const auto trimmedAfter = trim(after);
    if (trimmedAfter.starts_with("<=") || trimmedAfter.starts_with("=")) {
        if (!trimmedAfter.starts_with("==")) return true;
    }
    if (contains_whole_word(code, "assign") && after.find('=') != std::string::npos) return true;
    return false;
}

} // namespace

SourceLinkResult resolve_source_link(const SourceLinkRequest& req) {
    SourceLinkResult res;
    res.file_path = req.file_path;
    res.expected_sha256 = req.expected_sha256;
    res.verdict_immutable = true;

    if (req.file_path.empty()) {
        res.ok = false;
        res.state = "FILE_MISSING";
        res.degrade_reason = "未记录对应 RTL 源文件路径，已降级为事件/事务查看（不伪造行号）";
        return res;
    }

    const fs::path p = sv::path_from_utf8(req.file_path);
    std::error_code ec;
    if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) {
        res.ok = false;
        res.state = "FILE_MISSING";
        res.degrade_reason = "目标 RTL 源文件不存在或不可读，已降级为事件/事务查看（不伪造行号）";
        return res;
    }

    try {
        res.actual_sha256 = sha256_file(p);
    } catch (...) {
        res.ok = false;
        res.state = "FILE_MISSING";
        res.degrade_reason = "读取 RTL 源文件指纹失败，已降级（不伪造行号）";
        return res;
    }

    if (req.expected_sha256.size() != 64 || res.actual_sha256 != req.expected_sha256) {
        res.ok = false;
        res.state = "VERSION_MISMATCH";
        res.source_version_label = "版本不匹配 (磁盘 " + res.actual_sha256.substr(0, 12) +
                                   " != 运行快照 " +
                                   (req.expected_sha256.size() >= 12 ? req.expected_sha256.substr(0, 12) : std::string("缺失")) + ")";
        res.degrade_reason = "磁盘 RTL 源码版本与该次运行快照 SHA-256 不一致，已降级为事件/采样点查看（不伪造行号）";
        return res;
    }

    res.source_version_label = "已核对源码快照 sha256:" + res.actual_sha256.substr(0, 16);
    res.mapping_basis = "按运行快照 SHA-256 只读核验源文件，结合首错字段名 \"" + req.signal_field +
                        "\" 进行静态端口声明与驱动候选检索（不修改原判）";

    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) {
        res.ok = false;
        res.state = "FILE_MISSING";
        res.degrade_reason = "无法以只读方式打开 RTL 源文件";
        return res;
    }

    std::string line;
    unsigned lineNo = 0;
    while (std::getline(ifs, line)) {
        ++lineNo;
        const std::string code = strip_line_comment(line);
        if (!contains_whole_word(code, req.signal_field)) continue;

        if (looks_like_port_decl(code, req.signal_field)) {
            SourceCandidate c;
            c.line = lineNo;
            c.snippet = trim(line);
            c.mapping_basis = "端口声明精确同名匹配（快照 SHA-256 已核对）";
            c.speculative = false;
            c.confidence_label = "精确声明";
            res.candidates.push_back(std::move(c));
        } else if (looks_like_driver(code, req.signal_field)) {
            SourceCandidate c;
            c.line = lineNo;
            c.snippet = trim(line);
            c.mapping_basis = "静态赋值驱动检索（未执行动态数据流切片，仅供定位参考）";
            c.speculative = true;
            c.confidence_label = "推测候选";
            res.candidates.push_back(std::move(c));
        }
    }

    if (res.candidates.empty()) {
        res.ok = false;
        res.state = "NO_MATCH";
        res.degrade_reason = "在已核对版本的 RTL 源码中未找到字段 \"" + req.signal_field + "\" 的声明或驱动行（不伪造行号）";
        return res;
    }

    res.ok = true;
    res.state = "READY";
    return res;
}

} // namespace svut::ev05
