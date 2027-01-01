// EV04-01 & EV04-02 End-to-End GUI, Engine & Real Icarus Acceptance Test.
// Covers:
//   - F6 FIFO gaps (empty_read, full_write, wrap) & F2 arithmetic gap (neg_saturation)
//   - 5-state classification: 未配置 / 未触达 / 漏检 / 已验证 / 豁免
//   - Preview before draft showing basis + corresponding independent check
//   - Selection & draft context preserved when navigating to Results and returning
//   - Real Icarus 12 execution of FIFO boundaries & F2 sat_add13.sv negative saturation
//   - Strict separation between functional checks and code coverage
//   - EV04-02 negatives: duplicate generation dedup, hit-only -> 漏检 (never closes),
//     cancelled point blocked, incompatible parameter groups isolated, missing
//     coverage file displays "未采集" (never "0%").

#include "gui/ev04_behaviors_panel.hpp"
#include "sim/unverified_behaviors.hpp"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

using namespace svut::desktop;
using namespace svut::ev04;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond))                                                           \
            qFatal("ev04_behaviors_ui line %d: %s", __LINE__, #cond);          \
    } while (false)

namespace {

void writeFile(const QString& path, const QByteArray& data) {
    CHECK(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
          f.write(data) == data.size());
}

QString runCmd(const QString& exe, const QStringList& args, const QString& cwd) {
    QProcess p;
    p.setWorkingDirectory(cwd);
    p.start(exe, args);
    CHECK(p.waitForFinished(30000) && p.exitStatus() == QProcess::NormalExit &&
          p.exitCode() == 0);
    return QString::fromUtf8(p.readAllStandardOutput());
}

// Parameterized sync FIFO RTL for F6 empty_read / full_write / wrap verification
const QByteArray kFifoRtl = R"sv(
module ev04_fifo #(parameter int DEPTH = 4) (
    input  logic clk, rst_n, push, pop,
    input  logic [7:0] din,
    output logic [7:0] dout,
    output logic full, empty
);
    logic [7:0] mem [0:DEPTH-1];
    int wr_ptr, rd_ptr, cnt;
    assign full  = (cnt == DEPTH);
    assign empty = (cnt == 0);
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wr_ptr <= 0; rd_ptr <= 0; cnt <= 0; dout <= 8'd0;
        end else begin
            logic do_push, do_pop;
            do_push = push && (!full || pop);
            do_pop  = pop && !empty;
            if (do_pop) begin
                dout <= mem[rd_ptr];
                rd_ptr <= (rd_ptr + 1 == DEPTH) ? 0 : rd_ptr + 1;
            end else if (pop && empty) begin
                dout <= 8'd0; // hold_zero policy
            end
            if (do_push) begin
                mem[wr_ptr] <= din;
                wr_ptr <= (wr_ptr + 1 == DEPTH) ? 0 : wr_ptr + 1;
            end
            cnt <= cnt + (do_push ? 1 : 0) - (do_pop ? 1 : 0);
        end
    end
endmodule
)sv";

const QByteArray kFifoTb = R"sv(
`timescale 1ns/1ps
module tb_ev04_fifo;
    localparam int D = 4;
    logic clk = 0, rst_n = 0, push = 0, pop = 0;
    logic [7:0] din = 0, dout;
    logic full, empty;
    always #5 clk = ~clk;
    ev04_fifo #(.DEPTH(D)) dut(.clk(clk),.rst_n(rst_n),.push(push),.pop(pop),.din(din),.dout(dout),.full(full),.empty(empty));

    int errs = 0;
    int empty_read_ver = 0, full_write_ver = 0, wrap_ver = 0;
    int i;
    initial begin
        rst_n = 0; @(negedge clk); @(negedge clk); rst_n = 1;
        // 1. Empty read boundary
        @(negedge clk); push = 0; pop = 1; din = 0;
        @(posedge clk); #1;
        if (empty === 1'b1 && dout === 8'd0) empty_read_ver = 1; else errs++;
        // 2. Fill to depth D=4 then full_write overflow attempt
        for (i = 0; i < D; i++) begin
            @(negedge clk); push = 1; pop = 0; din = 8'd10 + i;
            @(posedge clk); #1;
        end
        if (full !== 1'b1) errs++;
        @(negedge clk); push = 1; pop = 0; din = 8'hFF; // must drop 0xFF
        @(posedge clk); #1;
        if (full === 1'b1) full_write_ver = 1; else errs++;
        // Drain & verify original 10,11,12,13 preserved (0xFF dropped)
        for (i = 0; i < D; i++) begin
            @(negedge clk); push = 0; pop = 1;
            @(posedge clk); #1;
            if (dout !== (8'd10 + i)) errs++;
        end
        // 3. Wrap pointers past DEPTH*2 cycles
        for (i = 0; i < D * 2 + 2; i++) begin
            @(negedge clk); push = 1; pop = 0; din = 8'd100 + i;
            @(posedge clk); #1;
            @(negedge clk); push = 0; pop = 1;
            @(posedge clk); #1;
            if (dout !== (8'd100 + i)) errs++;
        end
        if (errs == 0) wrap_ver = 1;
        $display("EV04_FIFO ERRS=%0d EMPTY_READ=%0d FULL_WRITE=%0d WRAP=%0d",
                 errs, empty_read_ver, full_write_ver, wrap_ver);
        $finish;
    end
endmodule
)sv";

const QByteArray kNegSatTb = R"sv(
`timescale 1ns/1ps
module tb_ev04_neg_sat;
    logic clk = 0, rst_n = 0, in_valid = 0, out_valid;
    logic signed [12:0] a = 0, b = 0, result;
    always #5 clk = ~clk;
    sat_add13 dut(.clk(clk),.rst_n(rst_n),.in_valid(in_valid),.a(a),.b(b),.out_valid(out_valid),.result(result));
    int seen = 0, neg_sat_ver = 0, errs = 0;
    initial begin
        rst_n = 0; @(negedge clk); @(negedge clk); rst_n = 1;
        @(negedge clk); in_valid = 1; a = -13'sd3000; b = -13'sd2000;
        @(posedge clk); #1;
        @(negedge clk); in_valid = 0;
        repeat(6) begin
            @(posedge clk); #1;
            if (out_valid) begin
                seen++;
                if (result === -13'sd4096) neg_sat_ver = 1;
                else errs++;
            end
        end
        $display("EV04_NEGSAT SEEN=%0d VER=%0d ERRS=%0d", seen, neg_sat_ver, errs);
        $finish;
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
    const QString projRoot = tmp.filePath("ev04_proj");
    CHECK(QDir().mkpath(projRoot));

    const ParameterGroup fifoD4{"p_fifo_d4", "aaa1110000000000000000000000000000000000000000000000000000000004", "DEPTH=4"};
    const ParameterGroup fifoD16{"p_fifo_d16", "bbb2220000000000000000000000000000000000000000000000000000000016", "DEPTH=16"};
    const ParameterGroup f2Params{"p_sat13", "ccc3330000000000000000000000000000000000000000000000000000000013", "W=13"};

    // =========================================================================
    // 1. EV04-01: F6 FIFO gaps (empty_read, full_write, wrap) + preview -> draft
    //    + return from Results retains selected behavior & preview
    // =========================================================================
    Ev04BehaviorsPanel panel;
    panel.setProject(projRoot);
    panel.show();
    CHECK(QTest::qWaitForWindowExposed(&panel, 3000));

    bool jumpedToResults = false;
    panel.setJumpResultsHandler([&] { jumpedToResults = true; });
    panel.setBehaviors(default_fifo_behaviors(fifoD4, 4), /*funcPresent=*/true, /*codePresent=*/false);

    auto* funcBadge = panel.findChild<QLabel*>("ev04FuncCoverageBadge");
    auto* codeBadge = panel.findChild<QLabel*>("ev04CodeCoverageBadge");
    auto* previewBtn = panel.findChild<QPushButton*>("ev04PreviewDraftBtn");
    auto* commitBtn = panel.findChild<QPushButton*>("ev04CommitDraftBtn");
    auto* resultsBtn = panel.findChild<QPushButton*>("ev04GoResultsBtn");
    auto* previewBox = panel.findChild<QPlainTextEdit*>("ev04DraftPreviewBox");
    CHECK(funcBadge && codeBadge && previewBtn && commitBtn && resultsBtn && previewBox);

    // Code coverage uncollected MUST say "未采集" and NEVER "0%"
    CHECK(codeBadge->text().contains("未采集") && !codeBadge->text().contains("0%"));

    CHECK(panel.selectBehaviorById("fifo.empty_read"));
    QTest::mouseClick(previewBtn, Qt::LeftButton);
    CHECK(panel.lastPreview().ok);
    CHECK(previewBox->toPlainText().contains("建议依据"));
    CHECK(previewBox->toPlainText().contains("对应独立检查"));

    // Commit draft once
    QTest::mouseClick(commitBtn, Qt::LeftButton);
    CHECK(panel.lastCommit().ok && !panel.lastCommit().duplicate_deduped);
    CHECK(panel.lastCommit().total_generated_cases == 1);

    // EV04-02: Repeated generation of same case MUST deduplicate and NOT double count!
    QTest::mouseClick(commitBtn, Qt::LeftButton);
    CHECK(panel.lastCommit().ok && panel.lastCommit().duplicate_deduped);
    CHECK(panel.lastCommit().code == "DUPLICATE_DEDUPED");
    CHECK(panel.lastCommit().total_generated_cases == 1);

    // Navigate to Results and return -> selection & preview context retained!
    const QString previewBeforeJump = previewBox->toPlainText();
    QTest::mouseClick(resultsBtn, Qt::LeftButton);
    CHECK(jumpedToResults);
    panel.hide();
    panel.show();
    QApplication::processEvents();
    CHECK(panel.selectedBehaviorId() == "fifo.empty_read");
    CHECK(previewBox->toPlainText() == previewBeforeJump);

    // =========================================================================
    // 2. EV04-02: Hit-only without independent check -> 漏检 (NEVER closes!)
    //    + Cancelled point blocked + Parameter group mismatch isolated
    // =========================================================================
    {
        std::vector<BehaviorObservation> badObs;
        // Hit-only on empty_read
        badObs.push_back({"fifo.empty_read", fifoD4, 2, 0, false, true, "run-hit-only"});
        // Cancelled on full_write
        badObs.push_back({"fifo.full_write", fifoD4, 1, 1, true, true, "run-cancelled"});
        // Wrong parameter group (DEPTH=16 into DEPTH=4) on wrap
        badObs.push_back({"fifo.wrap", fifoD16, 3, 3, false, true, "run-wrong-param"});

        const auto res = panel.applyObservations(badObs, true, false);
        CHECK(!res.ok && res.code == "PARAMETER_GROUP_MISMATCH");
        const auto items = panel.behaviors();
        CHECK(items[0].state == BehaviorState::MissedCheck); // 漏检!
        CHECK(items[1].state == BehaviorState::Unreached);   // cancelled blocked!
        CHECK(items[2].state == BehaviorState::Unreached);   // wrong param isolated!
        CHECK(panel.currentSummary().functional_checks.verified == 0);
    }

    // =========================================================================
    // 3. EV04-01: Real Icarus 12 run of FIFO empty_read, full_write, wrap -> 已验证
    //    + duplicate run_id observation does not double-count
    // =========================================================================
    {
        const QString simDir = tmp.filePath("sim_fifo");
        writeFile(simDir + "/ev04_fifo.sv", kFifoRtl);
        writeFile(simDir + "/tb_ev04_fifo.sv", kFifoTb);
        runCmd(iverilog, {"-g2012", "-o", simDir + "/fifo.vvp", simDir + "/ev04_fifo.sv", simDir + "/tb_ev04_fifo.sv"}, simDir);
        const QString out = runCmd(vvp, {simDir + "/fifo.vvp"}, simDir);
        CHECK(out.contains("EV04_FIFO ERRS=0 EMPTY_READ=1 FULL_WRITE=1 WRAP=1"));

        std::vector<BehaviorObservation> goodObs = {
            {"fifo.empty_read", fifoD4, 1, 1, false, true, "run-icarus-fifo-1"},
            {"fifo.empty_read", fifoD4, 1, 1, false, true, "run-icarus-fifo-1"}, // dup -> deduped!
            {"fifo.full_write", fifoD4, 1, 1, false, true, "run-icarus-fifo-1"},
            {"fifo.wrap",       fifoD4, 1, 1, false, true, "run-icarus-fifo-1"},
        };
        const auto res = panel.applyObservations(goodObs, /*funcPresent=*/true, /*codePresent=*/false);
        CHECK(res.ok && res.code == "OK");
        const auto items = panel.behaviors();
        CHECK(items[0].state == BehaviorState::Verified && items[0].verified_hits == 1); // NOT 2!
        CHECK(items[1].state == BehaviorState::Verified);
        CHECK(items[2].state == BehaviorState::Verified);
        CHECK(funcBadge->text().contains("3/3 (100.0%)"));
        // Code coverage STILL separated and uncollected (NEVER merged with functional or shown as 0%)
        CHECK(codeBadge->text().contains("未采集") && !codeBadge->text().contains("0%"));
    }

    // =========================================================================
    // 4. EV04-01: F2 sat_add13.sv missing neg_saturation -> draft -> real Icarus -> 已验证
    // =========================================================================
    {
        auto arith = default_arithmetic_behaviors(f2Params, 13);
        arith[0].stimulated_hits = 1;
        arith[0].verified_hits = 1;
        arith[0].evidence_valid = true;
        arith[0].state = BehaviorState::Verified;
        panel.setBehaviors(arith, true, true, /*codeHits=*/18, /*codeTotal=*/20);
        CHECK(panel.selectBehaviorById("arith.neg_saturation"));
        QTest::mouseClick(previewBtn, Qt::LeftButton);
        CHECK(panel.lastPreview().ok);
        QTest::mouseClick(commitBtn, Qt::LeftButton);
        CHECK(panel.lastCommit().ok);

        const QString simDir = tmp.filePath("sim_f2");
        writeFile(simDir + "/tb_ev04_neg_sat.sv", kNegSatTb);
        runCmd(iverilog, {"-g2012", "-o", simDir + "/negsat.vvp",
                          f2Dir + "/rtl/sat_add13.sv", simDir + "/tb_ev04_neg_sat.sv"}, simDir);
        const QString out = runCmd(vvp, {simDir + "/negsat.vvp"}, simDir);
        CHECK(out.contains("EV04_NEGSAT SEEN=1 VER=1 ERRS=0"));

        const auto res = panel.applyObservations(
            {{"arith.neg_saturation", f2Params, 1, 1, false, true, "run-icarus-f2-negsat"}},
            true, true, 18, 20);
        CHECK(res.ok);
        CHECK(panel.behaviors()[1].state == BehaviorState::Verified);
        // Functional 100.0% vs Code 90.0% strictly separated!
        CHECK(funcBadge->text().contains("2/2 (100.0%)"));
        CHECK(codeBadge->text().contains("18/20 (90.0%)"));
    }

    // =========================================================================
    // 5. EV04-02: Missing coverage file -> "未采集", NEVER "0%"!
    // =========================================================================
    {
        const auto res = panel.applyObservations({}, /*funcPresent=*/false, /*codePresent=*/false);
        CHECK(!res.ok && res.code == "NO_COVERAGE_FILE");
        const auto sum = panel.currentSummary();
        CHECK(!sum.functional_checks.collected && !sum.functional_checks.percent.has_value());
        CHECK(!sum.code_coverage.collected && !sum.code_coverage.percent.has_value());
        CHECK(funcBadge->text().contains("未采集") && !funcBadge->text().contains("0%"));
        CHECK(codeBadge->text().contains("未采集") && !codeBadge->text().contains("0%"));
        for (const auto& b : panel.behaviors()) {
            CHECK(b.state == BehaviorState::Unconfigured);
        }
    }

    qInfo().noquote()
        << "ev04_behaviors_ui: PASS (5-state classification + F6 FIFO empty_read/full_write/wrap & "
           "F2 neg_saturation real Icarus verified + Results return selection preserved + "
           "dedup/hit-only/cancelled/param-isolation/missing-file!=0% all verified)";
    return 0;
}
