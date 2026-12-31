#include "sim/regression_preserve.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>

namespace svut::ev03 {

namespace {
namespace fs = std::filesystem;

std::string read_bytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool valid_case_name(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    if (!std::isalpha(static_cast<unsigned char>(name[0])) && name[0] != '_') return false;
    for (char c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') return false;
    }
    return true;
}
} // namespace

bool FailureSignature::operator==(const FailureSignature& o) const {
    return source == o.source && kind == o.kind && result == o.result &&
           domain == o.domain && channel == o.channel && field == o.field &&
           epoch == o.epoch && beat == o.beat && width == o.width &&
           expected == o.expected && actual == o.actual && mask == o.mask;
}

nlohmann::json FailureSignature::to_json() const {
    return {
        {"source", source}, {"kind", kind}, {"result", result},
        {"domain", domain}, {"channel", channel}, {"field", field},
        {"epoch", epoch}, {"beat", beat}, {"width", width},
        {"expected", expected}, {"actual", actual}, {"mask", mask},
    };
}

FailureSignature FailureSignature::from_json(const nlohmann::json& j) {
    FailureSignature s;
    s.source = j.value("source", std::string());
    s.kind = j.value("kind", std::string());
    s.result = j.value("result", std::string());
    s.domain = j.value("domain", std::string());
    s.channel = j.value("channel", std::string());
    s.field = j.value("field", std::string());
    s.epoch = j.value("epoch", 0);
    s.beat = j.value("beat", 0);
    s.width = j.value("width", 0);
    s.expected = j.value("expected", std::string());
    s.actual = j.value("actual", std::string());
    s.mask = j.value("mask", std::string());
    return s;
}

SaveRegressionResult save_shrunk_regression(const SaveRegressionRequest& req) {
    SaveRegressionResult out;
    // 1. Strict EV03-02 state guards: timeout / drift / non-DONE never accepted!
    if (req.shrink_state == "TIMEOUT" || req.shrink_state == "BUDGET_EXHAUSTED") {
        out.code = "SHRINK_TIMEOUT";
        out.message = "缩减已超时或超出预算，不标记为成功，禁止保存为回归用例。";
        return out;
    }
    if (req.shrink_state == "OTHER_FAILURE") {
        out.code = "SIGNATURE_DRIFT";
        out.message = "缩减过程中失败签名发生漂移，禁止保存为回归用例。";
        return out;
    }
    if (req.shrink_state != "DONE") {
        out.code = "INVALID_STATE";
        out.message = "当前缩减状态为 '" + req.shrink_state + "'，仅确认完成且签名一致的缩减结果可保存。";
        return out;
    }
    if (!(req.before_signature == req.after_signature)) {
        out.code = "SIGNATURE_DRIFT";
        out.message = "缩减前后失败签名不一致（字段/期望/实测发生漂移），拒绝保存。";
        return out;
    }
    if (req.shrunk_rows <= 0 || (req.original_rows > 0 && req.shrunk_rows > req.original_rows)) {
        out.code = "INVALID_STATE";
        out.message = "缩减样本拍数无效。";
        return out;
    }
    if (!valid_case_name(req.case_name)) {
        out.code = "INVALID_STATE";
        out.message = "回归用例名不合法，需以字母或下划线开头且仅含字母/数字/_/-。";
        return out;
    }
    if (req.independent_expectation_content.empty()) {
        out.code = "EMPTY_EXPECTATION";
        out.message = "缺少独立期望声明，禁止保存无独立期望的回归用例。";
        return out;
    }

    // 2. Duplicate case name / no-overwrite guard (EV03-02)
    const auto reg_file = req.project_root / "svut.regressions.json";
    const auto target_dir = req.project_root / "svut_regressions" / req.case_name;
    const auto sv_case_file = req.project_root / "tb/tests" / (req.case_name + ".sv");
    const auto sv_tc_file = req.project_root / "tb/tests" / ("tc_" + req.case_name + ".sv");

    nlohmann::json registry = {
        {"schema", "svut.regressions.v1"},
        {"cases", nlohmann::json::array()},
    };
    if (fs::is_regular_file(reg_file)) {
        registry = nlohmann::json::parse(read_bytes(reg_file));
    }
    for (const auto& entry : registry.at("cases")) {
        if (entry.value("case_name", "") == req.case_name) {
            out.code = "DUPLICATE_CASE_NAME";
            out.message = "回归用例名 '" + req.case_name + "' 已注册，禁止覆盖或重复注册。";
            return out;
        }
    }
    if (fs::exists(target_dir) || fs::exists(sv_case_file) || fs::exists(sv_tc_file)) {
        out.code = "DUPLICATE_CASE_NAME";
        out.message = "目标目录或同名测试用例已存在 '" + req.case_name + "'，禁止覆盖。";
        return out;
    }

    // 3. Record read-only parent failure SHA-256 without modifying parent!
    std::string parent_sha;
    if (!req.parent_failure_file.empty() && fs::is_regular_file(req.parent_failure_file)) {
        parent_sha = sha256(read_bytes(req.parent_failure_file));
    }

    // 4. Create new regression artifact directory (never touches parent failure!)
    fs::create_directories(target_dir);
    auto write_new = [](const fs::path& p, const std::string& content) {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        if (!f) throw std::runtime_error("failed to write " + sv::utf8(p));
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
    };
    write_new(target_dir / "shrunk_input.stim", req.shrunk_input_content);
    write_new(target_dir / "independent_expectation.json", req.independent_expectation_content);

    nlohmann::json rec = {
        {"case_name", req.case_name},
        {"scenario_id", req.scenario_id},
        {"seed", req.seed},
        {"original_rows", req.original_rows},
        {"shrunk_rows", req.shrunk_rows},
        {"before_signature", req.before_signature.to_json()},
        {"after_signature", req.after_signature.to_json()},
        {"signatures_match", true},
        {"parent_failure_run_id", req.parent_failure_run_id},
        {"parent_failure_sha256", parent_sha},
        {"fix_record_id", req.fix_record_id},
        {"input_file", "svut_regressions/" + req.case_name + "/shrunk_input.stim"},
        {"expectation_file", "svut_regressions/" + req.case_name + "/independent_expectation.json"},
        {"input_sha256", sha256(req.shrunk_input_content)},
        {"expectation_sha256", sha256(req.independent_expectation_content)},
    };
    write_new(target_dir / "case_manifest.json", rec.dump(2) + "\n");

    registry["cases"].push_back(rec);
    write_new(reg_file, registry.dump(2) + "\n");

    out.ok = true;
    out.code = "OK";
    out.message = "已将同签名缩减失败保存为独立回归用例 '" + req.case_name + "'（原失败记录只读未改动）。";
    out.saved_dir = target_dir;
    out.parent_sha256 = parent_sha;
    out.record = std::move(rec);
    return out;
}

nlohmann::json list_saved_regressions(const fs::path& project_root) {
    const auto reg_file = project_root / "svut.regressions.json";
    if (!fs::is_regular_file(reg_file)) {
        return nlohmann::json{{"schema", "svut.regressions.v1"}, {"cases", nlohmann::json::array()}};
    }
    return nlohmann::json::parse(read_bytes(reg_file));
}

SelectivePlanResult plan_selective_tests(const SelectivePlanRequest& req) {
    SelectivePlanResult out;
    if (req.changed_files.empty() || req.dependency_map.empty()) {
        out.scope = "full";
        out.fallback_to_full = true;
        out.warning = "缺少变更依赖映射或无法确定影响范围，已明确提示并默认回退全量回归。";
        out.selected_cases = req.all_cases;
        return out;
    }
    std::set<std::string> affected;
    for (const auto& f : req.changed_files) {
        auto it = req.dependency_map.find(f);
        if (it == req.dependency_map.end() || it->second.empty()) {
            out.unmapped_changes.push_back(f);
        } else {
            for (const auto& c : it->second) affected.insert(c);
        }
    }
    if (!out.unmapped_changes.empty()) {
        out.scope = "full";
        out.fallback_to_full = true;
        out.warning = "存在未建立依赖映射的变更文件，为防漏测已默认回退全量回归。";
        out.selected_cases = req.all_cases;
        return out;
    }
    out.scope = "selective";
    out.fallback_to_full = false;
    for (const auto& c : req.all_cases) {
        if (affected.contains(c)) out.selected_cases.push_back(c);
    }
    // Include any mapped cases even if added dynamically
    for (const auto& c : affected) {
        if (std::find(out.selected_cases.begin(), out.selected_cases.end(), c) == out.selected_cases.end()) {
            out.selected_cases.push_back(c);
        }
    }
    return out;
}

VerdictPresentation format_regression_verdict(const std::string& scope,
                                              bool all_selected_passed,
                                              const std::string& qualification) {
    if (!all_selected_passed) {
        return {"FAIL", "回归失败", false};
    }
    if (scope == "selective") {
        // EV03-02: Selective test MUST NEVER display as full pass!
        return {"SELECTIVE_PASS",
                "局部选测通过（非全量通过 · 资格 " + qualification + "）",
                false};
    }
    if (qualification == "FULL") {
        return {"FULL_PASS", "全量回归通过（资格 FULL）", true};
    }
    return {"LIMITED_PASS", "全量回归通过（资格 " + qualification + " · 非正式签核）", false};
}

} // namespace svut::ev03
