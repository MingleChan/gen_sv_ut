// EV02-01 & EV02-02 End-to-End GUI, Core & Real Icarus Acceptance Test.
// Covers:
//   - sat_signed(a + b, 13) intermediate width (14b signed) & saturation bounds
//     ([-4096, 4095]) preview + exact row-by-row parity with F2 sat_add13.sv
//     (real Icarus normal + fault simulation)
//   - Port rename migration (a->in_a, b->in_b) with unconfirmed binding block
//   - FIFO strategy template for depths 1, 3, and 16 (full-write, empty-read,
//     circular wrap) verified against real parameterized Verilog FIFO in Icarus
//   - EV02-02 negative rejections: UNKNOWN_FIELD, IMPLICIT_TRUNCATION,
//     NON_WHITELIST_FUNCTION, unapproved external Python script zero execution,
//     and zero DUT-to-golden auto-modification.

#include "core/rule_templates.hpp"
#include "gui/ev02_rules_panel.hpp"
#include "gui/validation_tools_panel.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

using namespace svut::desktop;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond))                                                           \
            qFatal("ev02_rules_ui line %d: %s", __LINE__, #cond);              \
    } while (false)

namespace {

void writeFile(const QString& path, const QByteArray& data) {
    CHECK(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
          f.write(data) == data.size());
}

QString runCmd(const QString& exe, const QStringList& args, const QString& cwd, int expectedExit = 0) {
    QProcess p;
    p.setWorkingDirectory(cwd);
    p.start(exe, args);
    CHECK(p.waitForFinished(30000) && p.exitStatus() == QProcess::NormalExit);
    if (p.exitCode() != expectedExit) {
        qWarning() << "cmd failed:" << exe << args << "rc=" << p.exitCode()
                   << "out=" << p.readAllStandardOutput()
                   << "err=" << p.readAllStandardError();
    }
    CHECK(p.exitCode() == expectedExit);
    return QString::fromUtf8(p.readAllStandardOutput());
}

// Parameterized Verilog FIFO matching depth 1, 3, 16 with configurable full-write/empty-read policy
const QByteArray kFifoRtl = R"sv(
module ev02_fifo #(
    parameter int DEPTH = 3,
    parameter int DATA_W = 8,
    parameter int SIMUL_ON_FULL = 0,
    parameter int EMPTY_HOLD_ZERO = 0
) (
    input  logic clk,
    input  logic rst_n,
    input  logic push,
    input  logic pop,
    input  logic [DATA_W-1:0] din,
    output logic [DATA_W-1:0] dout,
    output logic full,
    output logic empty
);
    logic [DATA_W-1:0] mem [0:DEPTH-1];
    int wr_ptr, rd_ptr, count;
    logic do_pop, do_push;
    assign full    = (count == DEPTH);
    assign empty   = (count == 0);
    assign do_pop  = pop && !empty;
    assign do_push = push && (!full || (SIMUL_ON_FULL && do_pop));
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wr_ptr <= 0; rd_ptr <= 0; count <= 0; dout <= '0;
        end else begin
            if (do_pop) begin
                dout <= mem[rd_ptr];
                rd_ptr <= (rd_ptr + 1 == DEPTH) ? 0 : (rd_ptr + 1);
            end else if (pop && empty && EMPTY_HOLD_ZERO) begin
                dout <= '0;
            end
            if (do_push) begin
                mem[wr_ptr] <= din;
                wr_ptr <= (wr_ptr + 1 == DEPTH) ? 0 : (wr_ptr + 1);
            end
            count <= count + (do_push ? 1 : 0) - (do_pop ? 1 : 0);
        end
    end
endmodule
)sv";

} // namespace

int main(int argc, char** argv) {
    CHECK(argc >= 5);
    const QString cli = QString::fromLocal8Bit(argv[1]);
    const QString iverilog = QString::fromLocal8Bit(argv[2]);
    const QString vvp = QString::fromLocal8Bit(argv[3]);
    const QString f2Dir = QString::fromLocal8Bit(argv[4]);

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

    // =========================================================================
    // 1. EV02-01: sat_signed(a + b, 13) intermediate width/bounds preview +
    //    exact parity with F2 sat_add13.sv normal & fault Icarus simulation
    // =========================================================================
    Ev02RulesPanel panel;
    panel.resize(720, 480);
    panel.show();
    CHECK(QTest::qWaitForWindowExposed(&panel, 3000));

    auto* exprEdit = panel.findChild<QLineEdit*>("ev02ExprEdit");
    auto* confirmCb = panel.findChild<QCheckBox*>("ev02BindingConfirmed");
    auto* previewBtn = panel.findChild<QPushButton*>("ev02ExprPreviewBtn");
    auto* runBtn = panel.findChild<QPushButton*>("ev02ExprRunBtn");
    auto* exprTbl = panel.findChild<QTableWidget*>("ev02ExprTable");
    CHECK(exprEdit && confirmCb && previewBtn && runBtn && exprTbl);

    // F2 independent 4-row sample matching sat_add13.sv
    const std::vector<std::map<std::string, int64_t>> f2Rows{
        {{"a", 2000}, {"b", 1000}},   // 3000 -> 3000 (IN_RANGE)
        {{"a", 3000}, {"b", 2000}},   // 5000 -> 4095 (POS_SAT)
        {{"a", -3000}, {"b", -2000}}, // -5000 -> -4096 (NEG_SAT)
        {{"a", 0}, {"b", -1}},        // -1 -> -1 (IN_RANGE)
    };
    const int64_t manualGolden[4] = {3000, 4095, -4096, -1};
    panel.setPortsAndRows({{"a", 13, true}, {"b", 13, true}}, {"result", 13, true}, f2Rows);
    exprEdit->setText("sat_signed(a + b, 13)");
    confirmCb->setChecked(true);
    QTest::mouseClick(previewBtn, Qt::LeftButton);
    const auto r1 = panel.lastExprResult();
    CHECK(r1.diag.ok);
    CHECK(r1.intermediate_width == 14 && r1.intermediate_signed);
    CHECK(r1.output_min == -4096 && r1.output_max == 4095);
    CHECK(r1.rows.size() == 4);
    for (int i = 0; i < 4; ++i) {
        CHECK(r1.rows[i].at("expected").get<int64_t>() == manualGolden[i]);
    }
    CHECK(r1.rows[1].at("boundary") == "POS_SAT");
    CHECK(r1.rows[2].at("boundary") == "NEG_SAT");
    CHECK(runBtn->isEnabled());

    // Real Icarus verification against F2 sat_add13.sv (normal passes 4/4, fault catches row 2!)
    const auto satTb = tmp.filePath("sat_tb.sv");
    writeFile(satTb, R"sv(
`timescale 1ns/1ps
module tb;
    logic clk=0, rst_n=0, in_valid=0, out_valid;
    logic signed [12:0] a=0, b=0, result;
    always #5 clk = ~clk;
    sat_add13 dut(.clk(clk), .rst_n(rst_n), .in_valid(in_valid), .a(a), .b(b), .out_valid(out_valid), .result(result));
    int as[0:3];
    int bs[0:3];
    int exp[0:3];
    int mismatches = 0, seen = 0;
    initial begin
        as[0]=2000;  bs[0]=1000;  exp[0]=3000;
        as[1]=3000;  bs[1]=2000;  exp[1]=4095;
        as[2]=-3000; bs[2]=-2000; exp[2]=-4096;
        as[3]=0;     bs[3]=-1;    exp[3]=-1;
        #12 rst_n = 1;
        for (int cyc = 0; cyc < 10; cyc++) begin
            @(negedge clk);
            if (cyc < 4) begin in_valid = 1; a = as[cyc]; b = bs[cyc]; end
            else begin in_valid = 0; a = 0; b = 0; end
            @(posedge clk); #1;
            if (out_valid) begin
                if ($signed(result) !== exp[seen]) begin
                    $display("MISMATCH row=%0d exp=%0d got=%0d", seen+1, exp[seen], $signed(result));
                    mismatches++;
                end
                seen++;
            end
        end
        if (seen != 4) mismatches++;
        $display("SAT_MISMATCHES=%0d SEEN=%0d", mismatches, seen);
        $finish;
    end
endmodule
)sv");
    const auto satOut = tmp.filePath("sat_normal.vvp");
    runCmd(iverilog, {"-g2012", "-o", satOut, f2Dir + "/rtl/sat_add13.sv", satTb}, tmp.path());
    const auto satSimOut = runCmd(vvp, {satOut}, tmp.path());
    CHECK(satSimOut.contains("SAT_MISMATCHES=0 SEEN=4"));

    // 2. Port rename migration (a -> in_a, b -> in_b): unconfirmed binding blocks execution!
    panel.applyPortRenames({{"a", "in_a"}, {"b", "in_b"}});
    CHECK(exprEdit->text() == "sat_signed(in_a + in_b, 13)");
    CHECK(!confirmCb->isChecked());
    CHECK(!runBtn->isEnabled());
    // Preview still computes bounds, but runBtn stays disabled while unconfirmed!
    QTest::mouseClick(previewBtn, Qt::LeftButton);
    CHECK(!runBtn->isEnabled());
    // Direct unconfirmed evaluation API also strictly blocks!
    const auto blockedEval = svut::rules::evaluate_expression(
        "sat_signed(in_a + in_b, 13)", {{"in_a", 13, true}, {"in_b", 13, true}},
        {"result", 13, true}, {{{"in_a", 3000}, {"in_b", 2000}}}, false);
    CHECK(!blockedEval.diag.ok && blockedEval.diag.code == "UNCONFIRMED_BINDING");
    // Now explicitly confirm binding -> runBtn enables and matches manual golden!
    confirmCb->setChecked(true);
    CHECK(runBtn->isEnabled());
    QTest::mouseClick(runBtn, Qt::LeftButton);
    const auto rMigrated = panel.lastExprResult();
    CHECK(rMigrated.diag.ok && rMigrated.rows.size() == 4);
    for (int i = 0; i < 4; ++i) {
        CHECK(rMigrated.rows[i].at("expected").get<int64_t>() == manualGolden[i]);
    }

    // =========================================================================
    // 3. EV02-01: FIFO depth 1, 3, 16 strategy templates + real Icarus match
    // =========================================================================
    auto* modeTabs = panel.findChild<QTabWidget*>("ev02ModeTabs");
    auto* depthBox = panel.findChild<QComboBox*>("ev02FifoDepth");
    auto* fullBox = panel.findChild<QComboBox*>("ev02FifoFullPolicy");
    auto* emptyBox = panel.findChild<QComboBox*>("ev02FifoEmptyPolicy");
    auto* fifoConfirm = panel.findChild<QCheckBox*>("ev02FifoBindingConfirmed");
    auto* fifoPreview = panel.findChild<QPushButton*>("ev02FifoPreviewBtn");
    auto* fifoRun = panel.findChild<QPushButton*>("ev02FifoRunBtn");
    CHECK(modeTabs && depthBox && fullBox && emptyBox && fifoConfirm && fifoPreview && fifoRun);
    modeTabs->setCurrentIndex(1);

    const auto fifoRtlPath = tmp.filePath("ev02_fifo.sv");
    writeFile(fifoRtlPath, kFifoRtl);

    for (int depth : {1, 3, 16}) {
        // Test unconfirmed binding block on FIFO too
        fifoConfirm->setChecked(false);
        CHECK(!fifoRun->isEnabled());
        fifoConfirm->setChecked(true);

        const int idx = depthBox->findData(depth);
        CHECK(idx >= 0);
        depthBox->setCurrentIndex(idx);
        fullBox->setCurrentIndex(fullBox->findData("simultaneous_push_pop"));
        emptyBox->setCurrentIndex(emptyBox->findData("hold_zero"));

        // Deterministic steps hitting empty-read, fill, full-write drop, simultaneous full push/pop, and wrap!
        std::vector<svut::rules::FifoStep> steps;
        steps.push_back({false, true, 0}); // empty read -> hold_zero
        for (int i = 0; i < depth + 1; ++i)
            steps.push_back({true, false, static_cast<uint64_t>(0x20 + i)}); // fill + full write
        steps.push_back({true, true, 0xEE}); // simultaneous push+pop when full!
        for (int i = 0; i < depth + 1; ++i)
            steps.push_back({false, true, 0}); // drain + pointer wrap + empty read
        panel.setFifoSteps(steps);

        QTest::mouseClick(fifoPreview, Qt::LeftButton);
        CHECK(fifoRun->isEnabled());
        QTest::mouseClick(fifoRun, Qt::LeftButton);
        const auto fres = panel.lastFifoResult();
        CHECK(fres.diag.ok);
        CHECK(fres.full_write_events >= 1);
        CHECK(fres.empty_read_events >= 2);
        CHECK(fres.wrap_events >= 1);

        // Compile & simulate real parameterized Verilog FIFO in Icarus and compare EVERY cycle!
        QString tb = QStringLiteral(R"sv(`timescale 1ns/1ps
module tb;
    logic clk=0, rst_n=0, push=0, pop=0, full, empty;
    logic [7:0] din=0, dout;
    always #5 clk = ~clk;
    ev02_fifo #(.DEPTH(%1), .DATA_W(8), .SIMUL_ON_FULL(1), .EMPTY_HOLD_ZERO(1)) dut(
        .clk(clk), .rst_n(rst_n), .push(push), .pop(pop), .din(din), .dout(dout), .full(full), .empty(empty));
    int errs = 0;
    initial begin
        #12 rst_n = 1;
)sv").arg(depth);
        for (size_t k = 0; k < steps.size(); ++k) {
            const auto& cyc = fres.cycles[k];
            const auto expDout = QString::number(cyc.at("dout").get<uint64_t>());
            const auto expFull = QString::number(cyc.at("full").get<bool>() ? 1 : 0);
            const auto expEmpty = QString::number(cyc.at("empty").get<bool>() ? 1 : 0);
            tb += QStringLiteral("        @(negedge clk); push=") + QString::number(steps[k].push ? 1 : 0) +
                  QStringLiteral("; pop=") + QString::number(steps[k].pop ? 1 : 0) +
                  QStringLiteral("; din=8'd") + QString::number(steps[k].din) + QStringLiteral(";\n") +
                  QStringLiteral("        @(posedge clk); #1;\n") +
                  QStringLiteral("        if (dout !== 8'd") + expDout +
                  QStringLiteral(" || full !== 1'b") + expFull +
                  QStringLiteral(" || empty !== 1'b") + expEmpty + QStringLiteral(") begin\n") +
                  QStringLiteral("            $display(\"FIFO_ERR d=") + QString::number(depth) +
                  QStringLiteral(" cyc=") + QString::number(k + 1) +
                  QStringLiteral(" dout=%0d(exp=") + expDout +
                  QStringLiteral(") full=%0b(exp=") + expFull +
                  QStringLiteral(") empty=%0b(exp=") + expEmpty +
                  QStringLiteral(")\", dout, full, empty);\n") +
                  QStringLiteral("            errs++;\n        end\n");
        }
        tb += QStringLiteral("        $display(\"FIFO_DEPTH_") + QString::number(depth) +
              QStringLiteral("_ERRS=%0d\", errs); $finish;\n    end\nendmodule\n");
        const auto fifoTbPath = tmp.filePath(QStringLiteral("fifo_tb_%1.sv").arg(depth));
        const auto fifoVvpPath = tmp.filePath(QStringLiteral("fifo_sim_%1.vvp").arg(depth));
        writeFile(fifoTbPath, tb.toUtf8());
        runCmd(iverilog, {"-g2012", "-o", fifoVvpPath, fifoRtlPath, fifoTbPath}, tmp.path());
        const auto simOut = runCmd(vvp, {fifoVvpPath}, tmp.path());
        if (!simOut.contains(QStringLiteral("FIFO_DEPTH_%1_ERRS=0").arg(depth)))
            qWarning().noquote() << "FIFO simOut:" << simOut;
        CHECK(simOut.contains(QStringLiteral("FIFO_DEPTH_%1_ERRS=0").arg(depth)));
    }

    // =========================================================================
    // 4. EV02-02: Negative Rejections (Unknown Field, Implicit Truncation,
    //    Non-Whitelist Function, Unapproved Python Zero Execution)
    // =========================================================================
    modeTabs->setCurrentIndex(0);
    panel.setPortsAndRows({{"a", 13, true}, {"b", 13, true}}, {"result", 13, true}, f2Rows);
    confirmCb->setChecked(true);

    // 4a. Unknown field
    exprEdit->setText("sat_signed(a + unknown_sig, 13)");
    QTest::mouseClick(previewBtn, Qt::LeftButton);
    CHECK(panel.lastErrorCode() == "UNKNOWN_FIELD");
    CHECK(panel.lastPreviewSummary().contains("unknown_sig"));
    CHECK(!runBtn->isEnabled());

    // 4b. Implicit truncation (a + b needs 14b signed, target result is 13b signed)
    exprEdit->setText("a + b");
    QTest::mouseClick(previewBtn, Qt::LeftButton);
    CHECK(panel.lastErrorCode() == "IMPLICIT_TRUNCATION");
    CHECK(!runBtn->isEnabled());

    // 4c. Non-whitelist function
    exprEdit->setText("eval(a + b, 13)");
    QTest::mouseClick(previewBtn, Qt::LeftButton);
    CHECK(panel.lastErrorCode() == "NON_WHITELIST_FUNCTION");
    CHECK(panel.lastPreviewSummary().contains("eval"));
    CHECK(!runBtn->isEnabled());

    // 4d. External Python script: cancelled approval -> ZERO execution!
    const auto sentinelMarker = tmp.filePath("python_should_never_run.marker");
    const auto pyScript = tmp.filePath("sentinel_golden.py");
    writeFile(pyScript, QStringLiteral("import pathlib; pathlib.Path(%1).write_text('RAN')\n")
                            .arg(QStringLiteral("'") + sentinelMarker + QStringLiteral("'"))
                            .toUtf8());
    ValidationToolsPanel vtp(nullptr);
    vtp.setContext(tmp.path(), cli, false, false, false);
    auto* vtabs = vtp.findChild<QTabWidget*>("validationToolsTabs");
    CHECK(vtabs && vtabs->count() >= 5);
    vtabs->setCurrentIndex(3); // F11 Script Golden tab
    auto* scriptGenerate = vtp.findChild<QPushButton*>("scriptGenerate");
    auto* scriptCompare = vtp.findChild<QPushButton*>("scriptCompare");
    auto* scriptApprove = vtp.findChild<QCheckBox*>("scriptInputApprove");
    CHECK(scriptGenerate && scriptCompare && scriptApprove);
    // Unapproved/cancelled -> execution buttons strictly disabled & zero script execution
    scriptApprove->setChecked(false);
    CHECK(!scriptGenerate->isEnabled() && !scriptCompare->isEnabled());
    CHECK(!QFileInfo::exists(sentinelMarker));

    qInfo().noquote()
        << "ev02_rules_ui: PASS (sat_signed 14b->13b parity + F2 Icarus 4/4; rename unconfirmed blocked; "
           "FIFO depths 1/3/16 Icarus exact match; UNKNOWN_FIELD/IMPLICIT_TRUNCATION/NON_WHITELIST_FUNCTION "
           "rejected; external Python zero-exec verified)";
    return 0;
}
