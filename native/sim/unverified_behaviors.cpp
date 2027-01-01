#include "sim/unverified_behaviors.hpp"
#include "third_party/json.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace svut::ev04 {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

std::string fmt_pct(double pct) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1) << pct << "%";
    return oss.str();
}

} // namespace

std::string state_code(BehaviorState s) {
    switch (s) {
        case BehaviorState::Unconfigured: return "UNCONFIGURED";
        case BehaviorState::Unreached:    return "UNREACHED";
        case BehaviorState::MissedCheck:  return "MISSED_CHECK";
        case BehaviorState::Verified:     return "VERIFIED";
        case BehaviorState::Waived:       return "WAIVED";
    }
    return "UNCONFIGURED";
}

std::string state_label_zh(BehaviorState s) {
    switch (s) {
        case BehaviorState::Unconfigured: return "未配置";
        case BehaviorState::Unreached:    return "未触达";
        case BehaviorState::MissedCheck:  return "漏检";
        case BehaviorState::Verified:     return "已验证";
        case BehaviorState::Waived:       return "豁免";
    }
    return "未配置";
}

BehaviorState classify_behavior(const BehaviorItem& item) {
    if (!item.waiver_reason.empty()) {
        return BehaviorState::Waived;
    }
    if (!item.configured) {
        return BehaviorState::Unconfigured;
    }
    // EV04-02: Cancelled points or missing/invalid evidence NEVER close a gap!
    if (item.cancelled || !item.evidence_valid) {
        return item.stimulated_hits > 0 ? BehaviorState::MissedCheck : BehaviorState::Unreached;
    }
    if (item.stimulated_hits == 0) {
        return BehaviorState::Unreached;
    }
    // EV04-01 & EV04-02: Hit-only without completed independent check is strictly 漏检!
    if (item.verified_hits == 0) {
        return BehaviorState::MissedCheck;
    }
    return BehaviorState::Verified;
}

std::vector<BehaviorItem> default_fifo_behaviors(const ParameterGroup& params, int depth) {
    const std::string dStr = std::to_string(depth);
    std::vector<BehaviorItem> out;

    BehaviorItem emptyRead;
    emptyRead.id = "fifo.empty_read";
    emptyRead.name = "FIFO 空读边界 (empty_read)";
    emptyRead.category = "fifo";
    emptyRead.params = params;
    emptyRead.configured = true;
    emptyRead.state = BehaviorState::Unreached;
    emptyRead.basis = "FIFO 深度 " + dStr + " 复位后空态发起 pop=1，验证空读不产生幽灵数据且 empty 保持拉高";
    emptyRead.independent_check = "独立 FIFO 策略模型比对 empty==1 且 dout==0（hold_zero 策略）且 count==0";
    emptyRead.draft_stimulus = "push=0 pop=1 din=0\n";
    emptyRead.draft_expectation = R"({"behavior":"fifo.empty_read","expect_empty":1,"expect_dout":0})";
    out.push_back(std::move(emptyRead));

    BehaviorItem fullWrite;
    fullWrite.id = "fifo.full_write";
    fullWrite.name = "FIFO 满写边界 (full_write)";
    fullWrite.category = "fifo";
    fullWrite.params = params;
    fullWrite.configured = true;
    fullWrite.state = BehaviorState::Unreached;
    fullWrite.basis = "连续写入 " + dStr + " 笔填满后再发起 push=1 pop=0，验证满写不覆盖已存数据且 full 保持拉高";
    fullWrite.independent_check = "独立 FIFO 策略模型比对满态丢弃新写入，随后读出序列仍与原队列逐笔一致";
    fullWrite.draft_stimulus = "fill_to_depth(" + dStr + "); push=1 pop=0 din=255\n";
    fullWrite.draft_expectation = R"({"behavior":"fifo.full_write","expect_full":1,"drop_overflow":true})";
    out.push_back(std::move(fullWrite));

    BehaviorItem wrap;
    wrap.id = "fifo.wrap";
    wrap.name = "FIFO 指针回卷 (wrap)";
    wrap.category = "fifo";
    wrap.params = params;
    wrap.configured = true;
    wrap.state = BehaviorState::Unreached;
    wrap.basis = "交替读写超过深度 " + dStr + " 拍使写/读指针跨越末端回卷至 0，验证环形寻址无错位";
    wrap.independent_check = "独立 FIFO 策略模型按 circular_modulo 逐拍核对回卷后 dout、full、empty";
    wrap.draft_stimulus = "push_pop_cycles(" + std::to_string(depth * 2 + 2) + ")\n";
    wrap.draft_expectation = R"({"behavior":"fifo.wrap","wrap_mode":"circular_modulo","verify_all_beats":true})";
    out.push_back(std::move(wrap));

    return out;
}

std::vector<BehaviorItem> default_arithmetic_behaviors(const ParameterGroup& params, int bits) {
    const std::int64_t minVal = -(std::int64_t{1} << (bits - 1));
    const std::int64_t maxVal = (std::int64_t{1} << (bits - 1)) - 1;
    std::vector<BehaviorItem> out;

    BehaviorItem posSat;
    posSat.id = "arith.pos_saturation";
    posSat.name = "有符号正饱和边界 (pos_saturation)";
    posSat.category = "arithmetic";
    posSat.params = params;
    posSat.configured = true;
    posSat.state = BehaviorState::Unreached;
    posSat.basis = "输入之和大于 " + std::to_string(maxVal) + "，触发正饱和钳位";
    posSat.independent_check = "独立 sat_signed(a+b," + std::to_string(bits) + ") 比对输出 == " + std::to_string(maxVal);
    posSat.draft_stimulus = "a=3000 b=2000\n";
    posSat.draft_expectation = R"({"behavior":"arith.pos_saturation","a":3000,"b":2000,"result":)" + std::to_string(maxVal) + "}";
    out.push_back(std::move(posSat));

    BehaviorItem negSat;
    negSat.id = "arith.neg_saturation";
    negSat.name = "有符号负饱和边界 (neg_saturation)";
    negSat.category = "arithmetic";
    negSat.params = params;
    negSat.configured = true;
    negSat.state = BehaviorState::Unreached;
    negSat.basis = "输入之和小于 " + std::to_string(minVal) + "（如 a=-3000, b=-2000 -> -5000 < " + std::to_string(minVal) + "），触发负饱和钳位";
    negSat.independent_check = "独立 sat_signed(a+b," + std::to_string(bits) + ") 比对输出 == " + std::to_string(minVal) + "（禁止回卷为正数）";
    negSat.draft_stimulus = "a=-3000 b=-2000\n";
    negSat.draft_expectation = R"({"behavior":"arith.neg_saturation","a":-3000,"b":-2000,"result":)" + std::to_string(minVal) + "}";
    out.push_back(std::move(negSat));

    return out;
}

DraftPreview preview_gap_draft(const BehaviorItem& item) {
    DraftPreview p;
    p.behavior_id = item.id;
    if (item.state == BehaviorState::Waived) {
        p.ok = false;
        p.code = "WAIVED";
        return p;
    }
    if (item.state == BehaviorState::Verified) {
        p.ok = false;
        p.code = "ALREADY_VERIFIED";
        return p;
    }
    std::string safeId = item.id;
    std::replace(safeId.begin(), safeId.end(), '.', '_');
    p.ok = true;
    p.code = "OK";
    p.case_name = "tc_gap_" + safeId + "_" + item.params.parameter_set_id;
    p.basis = item.basis;
    p.independent_check = item.independent_check;
    p.stimulus_preview = item.draft_stimulus;
    p.expectation_preview = item.draft_expectation;
    return p;
}

DraftCommitResult commit_gap_draft(const std::string& project_root, const DraftPreview& preview) {
    DraftCommitResult out;
    if (!preview.ok || preview.case_name.empty() || preview.behavior_id.empty()) {
        out.code = "INVALID_DRAFT";
        out.message = "草稿预览无效，无法生成用例";
        return out;
    }
    const fs::path regPath = fs::path(project_root) / "svut.ev04.drafts.json";
    Json doc = Json::object();
    doc["schema"] = "svut.ev04.drafts.v1";
    doc["cases"] = Json::array();
    if (fs::exists(regPath)) {
        std::ifstream ifs(regPath);
        if (ifs) {
            try { doc = Json::parse(ifs); } catch (...) {}
        }
        if (!doc.contains("cases") || !doc["cases"].is_array()) doc["cases"] = Json::array();
    }

    // EV04-02: Deduplicate repeated generation for the same canonical case/behavior!
    for (const auto& entry : doc["cases"]) {
        if (entry.value("case_name", std::string{}) == preview.case_name) {
            out.ok = true;
            out.duplicate_deduped = true;
            out.code = "DUPLICATE_DEDUPED";
            out.case_name = preview.case_name;
            out.total_generated_cases = doc["cases"].size();
            out.message = "用例 " + preview.case_name + " 已存在，自动去重且不重复计数";
            return out;
        }
    }

    Json row = Json::object();
    row["case_name"] = preview.case_name;
    row["behavior_id"] = preview.behavior_id;
    row["basis"] = preview.basis;
    row["independent_check"] = preview.independent_check;
    row["stimulus"] = preview.stimulus_preview;
    row["expectation"] = preview.expectation_preview;
    doc["cases"].push_back(std::move(row));

    fs::create_directories(fs::path(project_root));
    std::ofstream ofs(regPath, std::ios::binary | std::ios::trunc);
    ofs << doc.dump(2) << "\n";
    ofs.close();

    out.ok = true;
    out.duplicate_deduped = false;
    out.code = "OK";
    out.case_name = preview.case_name;
    out.total_generated_cases = doc["cases"].size();
    out.message = "已生成定向补测草稿 " + preview.case_name + "（附独立检查，尚未执行，需实跑后核验）";
    return out;
}

MergeOutcome merge_behavior_observations(std::vector<BehaviorItem>& items,
                                         const std::vector<BehaviorObservation>& obs,
                                         bool functional_file_present) {
    MergeOutcome res;
    if (!functional_file_present) {
        res.ok = false;
        res.code = "NO_COVERAGE_FILE";
        res.message = "未采集功能覆盖证据文件，保持未配置/未采集状态（禁止显示 0% 达成）";
        for (auto& it : items) {
            if (it.waiver_reason.empty()) {
                it.configured = false;
                it.evidence_valid = false;
                it.state = BehaviorState::Unconfigured;
            }
        }
        return res;
    }

    bool anyMismatch = false;
    bool anyBlocked = false;

    // Deduplicate identical (run_id, behavior_id, parameter_sha256) observations
    std::map<std::string, bool> seenRunBehavior;

    for (const auto& o : obs) {
        const std::string dedupKey = o.run_id + "|" + o.behavior_id + "|" + o.params.parameter_sha256;
        if (!o.run_id.empty() && seenRunBehavior.contains(dedupKey)) {
            res.warnings.push_back("重复样本已去重，不多计：" + o.behavior_id + " (" + o.run_id + ")");
            continue;
        }
        if (!o.run_id.empty()) seenRunBehavior[dedupKey] = true;

        auto it = std::find_if(items.begin(), items.end(), [&](const BehaviorItem& b) {
            return b.id == o.behavior_id;
        });
        if (it == items.end()) continue;

        // EV04-02: Parameter group isolation — NEVER merge incompatible parameter sets!
        if (it->params.parameter_set_id != o.params.parameter_set_id ||
            it->params.parameter_sha256 != o.params.parameter_sha256) {
            anyMismatch = true;
            res.blocked_closures.push_back(o.behavior_id + ": PARAMETER_GROUP_MISMATCH (" +
                                           o.params.parameter_set_id + " != " + it->params.parameter_set_id + ")");
            res.warnings.push_back("参数组不匹配，拒绝串组合并：" + o.behavior_id);
            continue;
        }

        // EV04-02: Cancelled or invalid evidence blocks closure
        if (o.cancelled) {
            anyBlocked = true;
            it->cancelled = true;
            it->closure_note = "测点已取消，不得关闭缺口";
            res.blocked_closures.push_back(o.behavior_id + ": CANCELLED_POINT");
            it->state = classify_behavior(*it);
            continue;
        }
        if (!o.evidence_valid) {
            anyBlocked = true;
            it->evidence_valid = false;
            it->closure_note = "缺少有效原始证据，不得关闭缺口";
            res.blocked_closures.push_back(o.behavior_id + ": MISSING_EVIDENCE");
            it->state = classify_behavior(*it);
            continue;
        }

        it->configured = true;
        it->cancelled = false;
        it->evidence_valid = true;
        it->stimulated_hits += o.stimulated_hits;
        it->verified_hits += o.verified_hits;

        if (it->stimulated_hits > 0 && it->verified_hits == 0) {
            anyBlocked = true;
            it->closure_note = "仅有激励命中而无独立检查，归类为漏检（不得关闭）";
            res.blocked_closures.push_back(o.behavior_id + ": HIT_ONLY_NO_CHECK");
        } else if (it->stimulated_hits > 0 && it->verified_hits > 0) {
            it->closure_note = "已真实触达并完成独立功能检查";
        }
        it->state = classify_behavior(*it);
    }

    if (anyMismatch) {
        res.ok = false;
        res.code = "PARAMETER_GROUP_MISMATCH";
        res.message = "存在不同参数组的覆盖数据，已严格隔离拒绝串组";
    } else if (anyBlocked) {
        res.ok = false;
        res.code = "CLOSURE_BLOCKED";
        res.message = "存在取消、缺证据或仅命中无检查的测点，已阻断错误关闭";
    } else {
        res.ok = true;
        res.code = "OK";
        res.message = "覆盖证据已按同参数组核验合并";
    }
    return res;
}

SeparatedCoverageSummary summarize_separated_coverage(const std::vector<BehaviorItem>& items,
                                                      bool functional_file_present,
                                                      bool code_cov_file_present,
                                                      std::uint64_t code_hits,
                                                      std::uint64_t code_total) {
    SeparatedCoverageSummary out;

    // 1. Functional behavior checks (strictly separate from code coverage)
    if (!functional_file_present) {
        out.functional_checks.collected = false;
        out.functional_checks.percent = std::nullopt;
        out.functional_checks.display_text = "未采集";
    } else {
        std::uint64_t ver = 0, denom = 0;
        for (const auto& it : items) {
            if (it.state == BehaviorState::Waived) continue;
            ++denom;
            if (it.state == BehaviorState::Verified) ++ver;
        }
        out.functional_checks.collected = true;
        out.functional_checks.verified = ver;
        out.functional_checks.total = denom;
        if (denom > 0) {
            const double pct = 100.0 * static_cast<double>(ver) / static_cast<double>(denom);
            out.functional_checks.percent = pct;
            out.functional_checks.display_text =
                "功能检查已验证 " + std::to_string(ver) + "/" + std::to_string(denom) + " (" + fmt_pct(pct) + ")";
        } else {
            out.functional_checks.percent = std::nullopt;
            out.functional_checks.display_text = "未配置有效功能测点";
        }
    }

    // 2. Code coverage (strictly separate; missing file NEVER shows 0%!)
    if (!code_cov_file_present || code_total == 0) {
        out.code_coverage.collected = false;
        out.code_coverage.verified = 0;
        out.code_coverage.total = 0;
        out.code_coverage.percent = std::nullopt;
        out.code_coverage.display_text = "未采集";
    } else {
        out.code_coverage.collected = true;
        out.code_coverage.verified = std::min(code_hits, code_total);
        out.code_coverage.total = code_total;
        const double pct = 100.0 * static_cast<double>(out.code_coverage.verified) / static_cast<double>(code_total);
        out.code_coverage.percent = pct;
        out.code_coverage.display_text =
            "代码覆盖 " + std::to_string(out.code_coverage.verified) + "/" + std::to_string(code_total) + " (" + fmt_pct(pct) + ")";
    }

    return out;
}

} // namespace svut::ev04
