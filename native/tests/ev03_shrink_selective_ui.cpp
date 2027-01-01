// EV03-01 & EV03-02 End-to-End GUI, Core & Real Icarus Acceptance Test.
// Covers:
//   - 50-beat failure shrunk to shorter same-signature sample (<50 beats)
//   - Save shrunk sample + seed + independent expectation as regression case
//     without duplicating registration or altering read-only parent failure
//   - Restart persistence: reload Ev03RegressionDialog, verify scenario_id + seed
//   - Replay saved shrunk case with real Icarus 12 against old faulty RTL (FAILS)
//     and fixed RTL (sat_add13.sv PASSES under LIMITED qualification)
//   - Impact-based selective test planning covering all known affected cases
//   - EV03-02 negatives: TIMEOUT rejected, SIGNATURE_DRIFT rejected,
//     DUPLICATE_CASE_NAME never overwrites, missing dependency map warns and
//     falls back to full, selective pass NEVER displays full pass.

#include "gui/ev03_regression_panel.hpp"
#include "sim/regression_preserve.hpp"
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

using namespace svut::desktop;
using namespace svut::ev03;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond))                                                           \
            qFatal("ev03_shrink_selective_ui line %d: %s", __LINE__, #cond);   \
    } while (false)

namespace {

void writeFile(const QString& path, const QByteArray& data) {
    CHECK(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
          f.write(data) == data.size());
}

QByteArray readFile(const QString& path) {
    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly));
    return f.readAll();
}

QString runCmd(const QString& exe, const QStringList& args, const QString& cwd) {
    QProcess p;
    p.setWorkingDirectory(cwd);
    p.start(exe, args);
    CHECK(p.waitForFinished(30000) && p.exitStatus() == QProcess::NormalExit &&
          p.exitCode() == 0);
    return QString::fromUtf8(p.readAllStandardOutput());
}

// Faulty version of sat_add13 (missing positive saturation -> wraps 5000 to -3192)
const QByteArray kFaultySatAdd13 = R"sv(
module sat_add13(
    input logic clk, rst_n, in_valid,
    input logic signed [12:0] a, b,
    output logic out_valid,
    output logic signed [12:0] result
);
    logic signed [13:0] sum;
    logic signed [12:0] raw;
    logic v0, v1;
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            v0 <= 0; v1 <= 0; out_valid <= 0; sum <= 0; raw <= 0; result <= 0;
        end else begin
            v0 <= in_valid; v1 <= v0; out_valid <= v1;
            sum <= $signed({a[12],a}) + $signed({b[12],b});
            raw <= sum[12:0]; // BUG: drops saturation!
            result <= raw;
        end
    end
endmodule
)sv";

} // namespace

int main(int argc, char** argv) {
    CHECK(argc >= 4);
    const QString iverilog = QString::fromLocal8Bit(argv[1]);
    const QString vvp = QString::fromLocal8Bit(argv[2]);
    const QString f2Dir = QString::fromLocal8Bit(argv[3]);

    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    for (auto name : {"HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME",
                      "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"}) {
        const auto p = tmp.filePath(name);
        CHECK(QDir().mkpath(p));
        QFile::setPermissions(p, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        qputenv(name, QFile::encodeName(p));
    }
    for (auto fmt : {QSettings::IniFormat, QSettings::NativeFormat}) {
        QSettings::setPath(fmt, QSettings::UserScope, tmp.filePath("prefs/user"));
        QSettings::setPath(fmt, QSettings::SystemScope, tmp.filePath("prefs/sys"));
    }

    QApplication app(argc, argv);

    const auto projRoot = tmp.filePath("ev03_proj");
    CHECK(QDir().mkpath(projRoot));
    const auto parentFailFile = projRoot + "/sim/log/parent_fail_50beats.log";
    const QByteArray parentFailBytes = "PARENT_50BEAT_FAILURE_READONLY_SENTINEL\nfield=result expected=4095 actual=-3192\n";
    writeFile(parentFailFile, parentFailBytes);
    const auto parentHashBefore = QCryptographicHash::hash(parentFailBytes, QCryptographicHash::Sha256).toHex();

    // Signature before (50-beat F4-style failure) and after shrink (2-beat minimal failure)
    FailureSignature sig;
    sig.source = "scoreboard";
    sig.kind = "DIFF";
    sig.result = "FAIL";
    sig.domain = "clk";
    sig.channel = "primary";
    sig.field = "result";
    sig.epoch = 1;
    sig.beat = 1;
    sig.width = 13;
    sig.expected = "4095";
    sig.actual = "-3192";
    sig.mask = "0x1fff";

    const std::string shrunkStim = "a=3000 b=2000\na=-3000 b=-2000\n";
    const std::string indepExp = R"({"schema":"svut.ev03.expect.v1","rows":[{"a":3000,"b":2000,"result":4095},{"a":-3000,"b":-2000,"result":-4096}]})";

    // =========================================================================
    // 1. EV03-01: Save shrunk same-signature failure via GUI, verify read-only
    //    parent failure & restart persistence
    // =========================================================================
    SaveRegressionRequest goodReq;
    goodReq.project_root = projRoot.toStdString();
    goodReq.case_name = "tc_sat_pos_overflow_shrunk";
    goodReq.scenario_id = "f4_50beat_sat_scene";
    goodReq.seed = "00042";
    goodReq.shrink_state = "DONE";
    goodReq.original_rows = 50;
    goodReq.shrunk_rows = 2;
    goodReq.before_signature = sig;
    goodReq.after_signature = sig;
    goodReq.shrunk_input_content = shrunkStim;
    goodReq.independent_expectation_content = indepExp;
    goodReq.parent_failure_run_id = "run-f4-50beats-00042";
    goodReq.parent_failure_file = parentFailFile.toStdString();
    goodReq.fix_record_id = "hot-retest-fix-001";

    {
        Ev03RegressionDialog dlg(projRoot);
        dlg.show();
        CHECK(QTest::qWaitForWindowExposed(&dlg, 3000));
        dlg.setShrinkCandidate(goodReq);
        auto* saveBtn = dlg.findChild<QPushButton*>("ev03SaveBtn");
        auto* matchLbl = dlg.findChild<QLabel*>("ev03SigMatchLabel");
        CHECK(saveBtn && saveBtn->isEnabled());
        CHECK(matchLbl && matchLbl->text().contains("签名一致"));
        QTest::mouseClick(saveBtn, Qt::LeftButton);
        CHECK(dlg.lastSaveCode() == "OK");

        // EV03-02: Duplicate case name must NOT overwrite or duplicate registration!
        const auto savedExpPath = projRoot + "/svut_regressions/tc_sat_pos_overflow_shrunk/independent_expectation.json";
        const auto savedBytesBefore = readFile(savedExpPath);
        QTest::mouseClick(saveBtn, Qt::LeftButton);
        CHECK(dlg.lastSaveCode() == "DUPLICATE_CASE_NAME");
        CHECK(readFile(savedExpPath) == savedBytesBefore);
    }

    // Parent failure file MUST remain byte-for-byte read-only!
    CHECK(QCryptographicHash::hash(readFile(parentFailFile), QCryptographicHash::Sha256).toHex() == parentHashBefore);

    // Simulate Studio restart: open brand new Ev03RegressionDialog and verify persistence
    {
        Ev03RegressionDialog restarted(projRoot);
        auto* tbl = restarted.findChild<QTableWidget*>("ev03SavedTable");
        CHECK(tbl && tbl->rowCount() == 1);
        CHECK(tbl->item(0, 0)->text() == "tc_sat_pos_overflow_shrunk");
        CHECK(tbl->item(0, 1)->text() == "f4_50beat_sat_scene");
        CHECK(tbl->item(0, 2)->text() == "00042");
        CHECK(tbl->item(0, 3)->text().contains("50 → 2"));
    }

    // Real Icarus 12 replay of saved shrunk case against old faulty RTL (FAIL) and fixed RTL (PASS)
    const auto faultyRtl = tmp.filePath("sat_add13_faulty.sv");
    writeFile(faultyRtl, kFaultySatAdd13);
    const auto replayTb = tmp.filePath("shrunk_replay_tb.sv");
    writeFile(replayTb, R"sv(
`timescale 1ns/1ps
module tb;
    logic clk=0, rst_n=0, in_valid=0, out_valid;
    logic signed [12:0] a=0, b=0, result;
    always #5 clk = ~clk;
    sat_add13 dut(.clk(clk), .rst_n(rst_n), .in_valid(in_valid), .a(a), .b(b), .out_valid(out_valid), .result(result));
    int as[0:1], bs[0:1], exp[0:1];
    int fails = 0, seen = 0;
    initial begin
        as[0]=3000;  bs[0]=2000;  exp[0]=4095;
        as[1]=-3000; bs[1]=-2000; exp[1]=-4096;
        #12 rst_n = 1;
        for (int cyc = 0; cyc < 8; cyc++) begin
            @(negedge clk);
            if (cyc < 2) begin in_valid = 1; a = as[cyc]; b = bs[cyc]; end
            else begin in_valid = 0; a = 0; b = 0; end
            @(posedge clk); #1;
            if (out_valid) begin
                if ($signed(result) !== exp[seen]) fails++;
                seen++;
            end
        end
        $display("REPLAY_FAILS=%0d SEEN=%0d", fails, seen);
        $finish;
    end
endmodule
)sv");
    const auto oldSim = tmp.filePath("old_faulty.vvp");
    runCmd(iverilog, {"-g2012", "-o", oldSim, faultyRtl, replayTb}, tmp.path());
    CHECK(runCmd(vvp, {oldSim}, tmp.path()).contains("REPLAY_FAILS=2 SEEN=2"));

    const auto fixedSim = tmp.filePath("fixed_sat.vvp");
    runCmd(iverilog, {"-g2012", "-o", fixedSim, f2Dir + "/rtl/sat_add13.sv", replayTb}, tmp.path());
    CHECK(runCmd(vvp, {fixedSim}, tmp.path()).contains("REPLAY_FAILS=0 SEEN=2"));

    // =========================================================================
    // 2. EV03-02: Timeout & Signature Drift rejected (never marked success)
    // =========================================================================
    {
        Ev03RegressionDialog dlg(projRoot);
        auto* saveBtn = dlg.findChild<QPushButton*>("ev03SaveBtn");

        auto timeoutReq = goodReq;
        timeoutReq.case_name = "tc_timeout_bad";
        timeoutReq.shrink_state = "TIMEOUT";
        dlg.setShrinkCandidate(timeoutReq);
        CHECK(!saveBtn->isEnabled());
        const auto rTo = save_shrunk_regression(timeoutReq);
        CHECK(!rTo.ok && rTo.code == "SHRINK_TIMEOUT");

        auto driftReq = goodReq;
        driftReq.case_name = "tc_drift_bad";
        driftReq.after_signature.field = "other_port";
        dlg.setShrinkCandidate(driftReq);
        CHECK(!saveBtn->isEnabled());
        const auto rDr = save_shrunk_regression(driftReq);
        CHECK(!rDr.ok && rDr.code == "SIGNATURE_DRIFT");
    }

    // =========================================================================
    // 3. EV03-01 & EV03-02: Impact-based selective testing + missing dep fallback
    //    + selective pass NEVER shows full pass
    // =========================================================================
    {
        Ev03RegressionDialog dlg(projRoot);
        dlg.show();
        CHECK(QTest::qWaitForWindowExposed(&dlg, 3000));
        auto* tabs = dlg.findChild<QTabWidget*>("ev03Tabs");
        auto* planBtn = dlg.findChild<QPushButton*>("ev03PlanBtn");
        auto* warnLbl = dlg.findChild<QLabel*>("ev03DepWarning");
        auto* verdictLbl = dlg.findChild<QLabel*>("ev03SelectiveVerdict");
        tabs->setCurrentIndex(1);
        QApplication::processEvents();

        // 3a. Valid dependency map -> selects ALL known affected cases, verdict != FULL_PASS
        SelectivePlanRequest selReq;
        selReq.changed_files = {"rtl/sat_add13.sv"};
        selReq.dependency_map = {
            {"rtl/sat_add13.sv", {"tc_sat_pos_overflow_shrunk", "tc_sat_bounds"}},
            {"rtl/unrelated.sv", {"tc_unrelated"}},
        };
        selReq.all_cases = {"tc_sanity", "tc_sat_bounds", "tc_sat_pos_overflow_shrunk", "tc_unrelated"};
        dlg.setSelectiveInputs(selReq, "LIMITED");
        QTest::mouseClick(planBtn, Qt::LeftButton);
        const auto p1 = dlg.lastSelectivePlan();
        CHECK(p1.scope == "selective" && !p1.fallback_to_full);
        CHECK(p1.selected_cases.size() == 2);
        CHECK(std::find(p1.selected_cases.begin(), p1.selected_cases.end(), "tc_sat_pos_overflow_shrunk") != p1.selected_cases.end());
        CHECK(std::find(p1.selected_cases.begin(), p1.selected_cases.end(), "tc_sat_bounds") != p1.selected_cases.end());
        const auto v1 = dlg.lastVerdict();
        CHECK(v1.verdict == "NOT_RUN" && !v1.full_pass);
        CHECK(verdictLbl->text().contains("未执行") && !verdictLbl->text().contains("通过"));

        // 3b. Missing dependency map -> warns explicitly and falls back to FULL!
        SelectivePlanRequest missingDep = selReq;
        missingDep.dependency_map.clear();
        dlg.setSelectiveInputs(missingDep, "LIMITED");
        QTest::mouseClick(planBtn, Qt::LeftButton);
        const auto p2 = dlg.lastSelectivePlan();
        CHECK(p2.scope == "full" && p2.fallback_to_full);
        CHECK(p2.selected_cases.size() == selReq.all_cases.size());
        CHECK(warnLbl->text().contains("回退全量"));
        CHECK(dlg.lastVerdict().verdict == "NOT_RUN");
        dlg.setSelectiveInputs({}, "LIMITED");
        QTest::mouseClick(planBtn, Qt::LeftButton);
        CHECK(dlg.lastSelectivePlan().selected_cases.empty());
        CHECK(dlg.lastVerdict().verdict == "NOT_RUN" && !verdictLbl->text().contains("通过"));
    }

    qInfo().noquote()
        << "ev03_shrink_selective_ui: PASS (50->2 same-signature save + restart persistence + "
           "read-only parent verified; Icarus old FAIL / fixed PASS; timeout/drift/dup rejected; "
           "selective subset + missing-dep full fallback + non-full-pass verdict verified)";
    return 0;
}
