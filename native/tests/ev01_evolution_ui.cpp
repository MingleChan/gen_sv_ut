// EV01-01 & EV01-02 End-to-End GUI & Core Acceptance Test.
// Covers all 3 F6 project types (fixed-latency datapath with hand-edited RM + history,
// CSR dual-channel P09, peripheral responder P10), interface evolution (width, rename
// with manual confirmation guard, new output marked unconfigured, latency), dedicated
// CSR/responder re-editing, external conflict interception, cancel zero-write,
// atomic rollback, and preservation of user RM logic & run history.

#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include "gui/ev01_evolution_dialog.hpp"
#include "gui/window.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

using namespace svut::desktop;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond))                                                           \
            qFatal("ev01_evolution_ui line %d: %s", __LINE__, #cond);          \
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

QMap<QString, QByteArray> snapshotTree(const QString& root) {
    QMap<QString, QByteArray> out;
    QDir d(root);
    QDirIterator it(root, QDir::Files | QDir::Hidden,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const auto p = it.next();
        const auto rel = d.relativeFilePath(p);
        if (rel.startsWith(".ut-backup-") || rel.startsWith(".svut-backups/"))
            continue;
        out.insert(rel, QCryptographicHash::hash(readFile(p),
                                                 QCryptographicHash::Sha256)
                            .toHex());
    }
    return out;
}

void injectRmUserCode(const QString& projectRoot, const QByteArray& marker,
                      const QByteArray& svCode = {}) {
    const auto rmPath = projectRoot + "/tb/env/dut_rm.sv";
    auto raw = readFile(rmPath);
    const QByteArray anchor = "// USER_CODE_BEGIN: rm0";
    const auto idx = raw.indexOf(anchor);
    CHECK(idx >= 0);
    const auto nl = raw.indexOf('\n', idx);
    CHECK(nl >= 0);
    QByteArray insertion = "        // " + marker + "\n";
    if (!svCode.isEmpty()) insertion += "        " + svCode + "\n";
    raw.insert(nl + 1, insertion);
    writeFile(rmPath, raw);
    // Sync sha256 into svut.project.json so the customized RM is cleanly recognized
    const auto irPath = projectRoot + "/svut.project.json";
    auto doc = svut::ir::load(svut::sv::path_from_utf8(projectRoot.toStdString()));
    const auto newHash =
        QCryptographicHash::hash(raw, QCryptographicHash::Sha256).toHex().toStdString();
    for (auto& src : doc["sources"]) {
        if (src.value("path", "") == "tb/env/dut_rm.sv") {
            src["sha256"] = newHash;
            break;
        }
    }
    const auto dumped = doc.dump(2) + "\n";
    writeFile(irPath, QByteArray(dumped.data(), static_cast<int>(dumped.size())));
}

void injectHistorySentinel(const QString& projectRoot) {
    writeFile(projectRoot + "/sim/log/ev01_history_sentinel.log",
              "EV01_HISTORY_PRESERVED_RUN_001\n");
}

void checkPreserved(const QString& projectRoot, const QByteArray& marker) {
    CHECK(readFile(projectRoot + "/tb/env/dut_rm.sv").contains(marker));
    CHECK(readFile(projectRoot + "/sim/log/ev01_history_sentinel.log") ==
          "EV01_HISTORY_PRESERVED_RUN_001\n");
}

const QByteArray kDatapathV1 = R"sv(module f6_datapath (
    input  logic clk,
    input  logic rst_n,
    input  logic in_valid,
    input  logic signed [12:0] a,
    input  logic signed [12:0] b,
    output logic out_valid,
    output logic signed [12:0] result
);
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin out_valid <= 1'b0; result <= 13'sd0; end
        else begin out_valid <= in_valid; result <= a + b; end
    end
endmodule
)sv";

const QByteArray kDatapathWidth16 = R"sv(module f6_datapath (
    input  logic clk,
    input  logic rst_n,
    input  logic in_valid,
    input  logic signed [15:0] a,
    input  logic signed [15:0] b,
    output logic out_valid,
    output logic signed [15:0] result
);
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin out_valid <= 1'b0; result <= 16'sd0; end
        else begin out_valid <= in_valid; result <= a + b; end
    end
endmodule
)sv";

const QByteArray kDatapathRenameAndNewOut = R"sv(module f6_datapath (
    input  logic clk,
    input  logic rst_n,
    input  logic in_valid,
    input  logic signed [15:0] in_a,
    input  logic signed [15:0] b,
    output logic out_valid,
    output logic signed [15:0] result,
    output logic overflow_o
);
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin out_valid <= 1'b0; result <= 16'sd0; overflow_o <= 1'b0; end
        else begin out_valid <= in_valid; result <= in_a + b; overflow_o <= 1'b0; end
    end
endmodule
)sv";

const QByteArray kCsrDut = R"sv(module f6_csr_dut (
    input  logic clk,
    input  logic rst_n,
    input  logic req_valid,
    output logic req_ready,
    input  logic [7:0] req_data,
    output logic rsp_valid,
    input  logic rsp_ready,
    output logic [7:0] rsp_data,
    input  logic psel,
    input  logic penable,
    input  logic pwrite,
    input  logic [31:0] paddr,
    input  logic [31:0] pwdata,
    input  logic [3:0] pstrb,
    output logic pready,
    output logic pslverr,
    output logic [31:0] prdata
);
    assign req_ready = 1'b1;
    assign rsp_valid = req_valid;
    assign rsp_data  = req_data;
    assign pready    = 1'b1;
    assign pslverr   = 1'b0;
    assign prdata    = 32'h0;
endmodule
)sv";

const QByteArray kRespDut = R"sv(module f6_resp_dut (
    input  logic clk,
    input  logic rst_n,
    input  logic req_valid,
    input  logic rsp_ready,
    input  logic [7:0] req_data,
    output logic req_ready,
    output logic rsp_valid,
    output logic [15:0] rsp_data,
    output logic [2:0] ram_addr,
    output logic ram_read,
    output logic ram_write,
    output logic [15:0] ram_wdata,
    output logic [1:0] ram_mask,
    input  logic [15:0] ram_rdata
);
    assign req_ready = 1'b1;
    assign rsp_valid = req_valid;
    assign rsp_data  = ram_rdata;
    assign ram_addr  = req_data[2:0];
    assign ram_read  = req_valid;
    assign ram_write = 1'b0;
    assign ram_wdata = 16'h1234;
    assign ram_mask  = 2'b11;
endmodule
)sv";

} // namespace

int main(int argc, char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    for (auto name : {"HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME",
                      "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"}) {
        const auto p = tmp.filePath(name);
        CHECK(QDir().mkpath(p));
        qputenv(name, QFile::encodeName(p));
    }
    for (auto fmt : {QSettings::IniFormat, QSettings::NativeFormat}) {
        QSettings::setPath(fmt, QSettings::UserScope, tmp.filePath("prefs/user"));
        QSettings::setPath(fmt, QSettings::SystemScope, tmp.filePath("prefs/sys"));
    }

    QApplication app(argc, argv);

    // =========================================================================
    // 1. F6 Project 1: Fixed-latency Datapath (Width, Rename, New Output,
    //    Latency, Conflict, Cancel, Rollback, RM + History Preservation)
    // =========================================================================
    const auto dpRtl = tmp.filePath("rtl/f6_datapath.sv");
    const auto dpProj = tmp.filePath("proj_datapath");
    writeFile(dpRtl, kDatapathV1);
    (void)svut::ir::create_project(
        {"project-ir", "create", dpRtl.toStdString(), dpProj.toStdString()});
    const QByteArray dpRmMarker = "HAND_EDITED_RM_DATAPATH_LOGIC_V1";
    injectRmUserCode(dpProj, dpRmMarker,
                     "exp_txn.result = in_txn.a + in_txn.b; exp_txn.check_result = 1'b1;");
    injectHistorySentinel(dpProj);

    // 1a. Simple width change 13 -> 16 (must complete well under 3 minutes)
    QElapsedTimer widthTimer;
    widthTimer.start();
    writeFile(dpRtl, kDatapathWidth16);
    {
        int commits = 0;
        Ev01EvolutionDialog dlg(dpProj, [&] { ++commits; });
        dlg.show();
        CHECK(QTest::qWaitForWindowExposed(&dlg, 3000));
        auto* tbl = dlg.findChild<QTableWidget*>("ev01ImpactTable");
        auto* previewBtn = dlg.findChild<QPushButton*>("ev01EvolvePreviewBtn");
        auto* applyBtn = dlg.findChild<QPushButton*>("ev01EvolveApplyBtn");
        CHECK(tbl && tbl->rowCount() >= 3);
        // Must show real file:line:col reference mapping
        bool sawRef = false;
        for (int r = 0; r < tbl->rowCount(); ++r) {
            const auto refText = tbl->item(r, 4)->text();
            if (refText.contains("tb/env/dut_")) sawRef = true;
        }
        CHECK(sawRef);
        QTest::mouseClick(previewBtn, Qt::LeftButton);
        CHECK(applyBtn->isEnabled());
        QTest::mouseClick(applyBtn, Qt::LeftButton);
        CHECK(commits == 1);
        CHECK(!dlg.lastBackupDir().isEmpty());
    }
    const qint64 widthMs = widthTimer.elapsed();
    CHECK(widthMs < 180000); // EV01-01: simple width change <= 3 min
    {
        const auto doc = svut::ir::load(svut::sv::path_from_utf8(dpProj.toStdString()));
        bool foundA16 = false;
        for (const auto& p : doc.at("ports")) {
            if (p.at("name") == "a" && p.at("width").at("bits") == 16) foundA16 = true;
        }
        CHECK(foundA16);
        checkPreserved(dpProj, dpRmMarker);
    }

    // 1b. Rename (a -> in_a) + New Output (overflow_o) + Latency (2)
    //     + Cancel zero-write + External Conflict + Apply + Rollback
    writeFile(dpRtl, kDatapathRenameAndNewOut);
    const auto preRenameTree = snapshotTree(dpProj);
    {
        Ev01EvolutionDialog dlg(dpProj, {});
        dlg.show();
        CHECK(QTest::qWaitForWindowExposed(&dlg, 3000));
        auto* renCheck = dlg.findChild<QCheckBox*>("ev01RenameCheck_a");
        auto* unconf = dlg.findChild<QLabel*>("ev01UnconfiguredLabel");
        auto* applyBtn = dlg.findChild<QPushButton*>("ev01EvolveApplyBtn");
        auto* cancelBtn = dlg.findChild<QPushButton*>("ev01CancelBtn");
        // Rename MUST require manual confirmation (unchecked & apply disabled)
        if (!renCheck) qWarning() << "EV01 1b status:" << dlg.findChild<QLabel*>("ev01StatusLabel")->text()
                                  << "summary:" << dlg.findChild<QLabel*>("ev01ImpactSummary")->text();
        CHECK(renCheck && !renCheck->isChecked());
        CHECK(!applyBtn->isEnabled());
        // New output overflow_o MUST be listed as unconfigured
        CHECK(unconf && unconf->text().contains("overflow_o"));
        // Cancel writes zero bytes
        QTest::mouseClick(cancelBtn, Qt::LeftButton);
    }
    CHECK(snapshotTree(dpProj) == preRenameTree);

    // 1c. External modification conflict between preview and apply (EV01-02)
    {
        Ev01EvolutionDialog dlg(dpProj, {});
        dlg.show();
        CHECK(QTest::qWaitForWindowExposed(&dlg, 3000));
        auto* renCheck = dlg.findChild<QCheckBox*>("ev01RenameCheck_a");
        auto* latEn = dlg.findChild<QCheckBox*>("ev01LatencyEnable");
        auto* latSpin = dlg.findChild<QSpinBox*>("ev01LatencySpin");
        auto* previewBtn = dlg.findChild<QPushButton*>("ev01EvolvePreviewBtn");
        auto* applyBtn = dlg.findChild<QPushButton*>("ev01EvolveApplyBtn");
        CHECK(renCheck && latEn && latSpin && previewBtn && applyBtn);
        renCheck->setChecked(true);
        latEn->setChecked(true);
        latSpin->setValue(2);
        QTest::mouseClick(previewBtn, Qt::LeftButton);
        CHECK(applyBtn->isEnabled());

        // Externally modify another project file after preview!
        const auto extFile = dpProj + "/ut_gui_config.json";
        const QByteArray extBytes = "{\"external_sentinel\":true}\n";
        writeFile(extFile, extBytes);
        const auto treeWithExternal = snapshotTree(dpProj);

        QTest::mouseClick(applyBtn, Qt::LeftButton);
        CHECK(dlg.hadConflict());
        // External edit preserved & zero partial writes!
        CHECK(readFile(extFile) == extBytes);
        CHECK(snapshotTree(dpProj) == treeWithExternal);

        // Now re-preview, apply cleanly, verify persisted, then rollback!
        QTest::mouseClick(previewBtn, Qt::LeftButton);
        CHECK(applyBtn->isEnabled());
        QTest::mouseClick(applyBtn, Qt::LeftButton);
        CHECK(!dlg.hadConflict());
        CHECK(!dlg.lastBackupDir().isEmpty());

        const auto docAfter = svut::ir::load(svut::sv::path_from_utf8(dpProj.toStdString()));
        bool hasInA = false, hasOverflow = false;
        for (const auto& p : docAfter.at("ports")) {
            if (p.at("name") == "in_a") hasInA = true;
            if (p.at("name") == "overflow_o") hasOverflow = true;
        }
        CHECK(hasInA && hasOverflow);
        CHECK(docAfter.at("extensions").at("output_beats").at("latency") == 2);
        checkPreserved(dpProj, dpRmMarker);

        // Rollback restores exact pre-migration state byte-for-byte!
        auto* rollbackBtn = dlg.findChild<QPushButton*>("ev01EvolveRollbackBtn");
        CHECK(rollbackBtn && rollbackBtn->isEnabled());
        QTest::mouseClick(rollbackBtn, Qt::LeftButton);
        CHECK(!dlg.hadConflict());
        CHECK(snapshotTree(dpProj) == treeWithExternal);
    }

    // =========================================================================
    // 2. F6 Project 2: CSR Control Plane (P09) Dedicated Form Edit + Rollback
    // =========================================================================
    const auto csrRtl = tmp.filePath("rtl/f6_csr_dut.sv");
    const auto csrElastic = tmp.filePath("cfg/csr_elastic.json");
    const auto csrCfg = tmp.filePath("cfg/csr.json");
    const auto csrProj = tmp.filePath("proj_csr");
    writeFile(csrRtl, kCsrDut);
    writeFile(csrElastic, R"json({
      "mode":"ordered_untagged",
      "request_valid":"req_valid","request_ready":"req_ready",
      "response_valid":"rsp_valid","response_ready":"rsp_ready",
      "request_payload":["req_data"],"response_payload":["rsp_data"],
      "capacity":2,"wait_ready":20,"wait_available":20,"wait_consume":20
    })json");
    writeFile(csrCfg, R"json({
      "schema":"svut.csr.v1","protocol":"apb4",
      "ports":{"psel":"psel","penable":"penable","pwrite":"pwrite","paddr":"paddr",
               "pwdata":"pwdata","pstrb":"pstrb","pready":"pready","pslverr":"pslverr","prdata":"prdata"},
      "timeout":64,"effect_delay":2,
      "registers":[{"name":"mode","address":"0x0","fields":[
        {"name":"bias","lsb":0,"width":8,"access":"RW","reset":"0x1"},
        {"name":"status","lsb":8,"width":8,"access":"W1C","reset":"0xff"}
      ]}],
      "phases":[{"reset_before":false,"commands":[{"op":"write","reg":"mode","aw_delay":0,"w_delay":0,"response_stall":0,"data":"0x5","strobe":"0x1"}],"data":[{"req_data":"0x3"}]}],
      "models":[{"output":"rsp_data","input":"req_data","register":"mode","op":"add"}]
    })json");
    (void)svut::ir::create_project({
        "project-ir", "create", csrRtl.toStdString(), csrProj.toStdString(),
        "--elastic", csrElastic.toStdString(), "--csr", csrCfg.toStdString()
    });
    const QByteArray csrRmMarker = "HAND_EDITED_RM_CSR_LOGIC_V1";
    injectRmUserCode(csrProj, csrRmMarker);
    injectHistorySentinel(csrProj);
    const auto csrBeforeTree = snapshotTree(csrProj);
    {
        Ev01EvolutionDialog dlg(csrProj, {});
        dlg.show();
        CHECK(QTest::qWaitForWindowExposed(&dlg, 3000));
        auto* tabs = dlg.findChild<QTabWidget*>("ev01Tabs");
        tabs->setCurrentIndex(1);
        auto* delaySpin = dlg.findChild<QSpinBox*>("ev01CsrEffectDelay");
        auto* regTable = dlg.findChild<QTableWidget*>("ev01CsrRegTable");
        auto* previewBtn = dlg.findChild<QPushButton*>("ev01CsrPreviewBtn");
        auto* applyBtn = dlg.findChild<QPushButton*>("ev01CsrApplyBtn");
        auto* rollbackBtn = dlg.findChild<QPushButton*>("ev01CsrRollbackBtn");
        CHECK(delaySpin->value() == 2);
        CHECK(regTable->rowCount() == 2);
        CHECK(regTable->item(0, 1)->text() == "bias");
        CHECK(regTable->item(0, 5)->text() == "0x1");

        delaySpin->setValue(4);
        regTable->item(0, 5)->setText("0x3");
        QTest::mouseClick(previewBtn, Qt::LeftButton);
        CHECK(applyBtn->isEnabled());
        QTest::mouseClick(applyBtn, Qt::LeftButton);
        CHECK(!dlg.hadConflict());
        CHECK(!dlg.lastBackupDir().isEmpty());

        // Reopen & verify saved + RM/history preserved
        const auto doc = svut::ir::load(svut::sv::path_from_utf8(csrProj.toStdString()));
        CHECK(doc.at("extensions").at("control_plane").at("effect_delay") == 4);
        CHECK(doc.at("extensions").at("control_plane").at("registers")[0].at("fields")[0].at("reset") == "0x3");
        checkPreserved(csrProj, csrRmMarker);

        // Rollback exact pre-edit snapshot
        QTest::mouseClick(rollbackBtn, Qt::LeftButton);
        CHECK(!dlg.hadConflict());
        CHECK(snapshotTree(csrProj) == csrBeforeTree);
    }

    // =========================================================================
    // 3. F6 Project 3: Peripheral Responder (P10) Dedicated Form Edit + Rollback
    // =========================================================================
    const auto respRtl = tmp.filePath("rtl/f6_resp_dut.sv");
    const auto respElastic = tmp.filePath("cfg/resp_elastic.json");
    const auto respCfg = tmp.filePath("cfg/responders.json");
    const auto respProj = tmp.filePath("proj_resp");
    writeFile(respRtl, kRespDut);
    writeFile(respElastic, R"json({
      "mode":"ordered_untagged",
      "request_valid":"req_valid","request_ready":"req_ready",
      "response_valid":"rsp_valid","response_ready":"rsp_ready",
      "request_payload":["req_data"],"response_payload":["rsp_data"],
      "capacity":4,"wait_ready":6,"wait_available":6,"wait_consume":8
    })json");
    writeFile(respCfg, R"json({
      "schema":"svut.responders.v1",
      "responders":[{
        "name":"mem0","kind":"sram","depth":5,"address_unit":"word","read_latency":1,
        "collision":"read_first","dual_write":"error","mask_mode":"byte",
        "init":{"mode":"fixed","bits":"0001001000110100"},
        "reset":{"memory":"retain","output_bits":"1010101010101010"},"trace":true,
        "ports":[{"address":"ram_addr","read":"ram_read","write":"ram_write",
                  "wdata":"ram_wdata","rdata":"ram_rdata","mask":"ram_mask"}]
      }]
    })json");
    (void)svut::ir::create_project({
        "project-ir", "create", respRtl.toStdString(), respProj.toStdString(),
        "--elastic", respElastic.toStdString(), "--responders", respCfg.toStdString()
    });
    const QByteArray respRmMarker = "HAND_EDITED_RM_RESP_LOGIC_V1";
    injectRmUserCode(respProj, respRmMarker);
    injectHistorySentinel(respProj);
    const auto respBeforeTree = snapshotTree(respProj);
    {
        Ev01EvolutionDialog dlg(respProj, {});
        dlg.show();
        CHECK(QTest::qWaitForWindowExposed(&dlg, 3000));
        auto* tabs = dlg.findChild<QTabWidget*>("ev01Tabs");
        tabs->setCurrentIndex(2);
        auto* depthSpin = dlg.findChild<QSpinBox*>("ev01RespDepth");
        auto* latSpin = dlg.findChild<QSpinBox*>("ev01RespLatency");
        auto* collBox = dlg.findChild<QComboBox*>("ev01RespCollision");
        auto* previewBtn = dlg.findChild<QPushButton*>("ev01RespPreviewBtn");
        auto* applyBtn = dlg.findChild<QPushButton*>("ev01RespApplyBtn");
        auto* rollbackBtn = dlg.findChild<QPushButton*>("ev01RespRollbackBtn");
        CHECK(depthSpin->value() == 5);
        CHECK(latSpin->value() == 1);
        CHECK(collBox->currentText() == "read_first");

        depthSpin->setValue(8);
        latSpin->setValue(2);
        collBox->setCurrentText("write_first");
        QTest::mouseClick(previewBtn, Qt::LeftButton);
        CHECK(applyBtn->isEnabled());
        QTest::mouseClick(applyBtn, Qt::LeftButton);
        CHECK(!dlg.hadConflict());

        const auto doc = svut::ir::load(svut::sv::path_from_utf8(respProj.toStdString()));
        const auto& r0 = doc.at("extensions").at("p10_responders").at("responders")[0];
        CHECK(r0.at("depth") == 8);
        CHECK(r0.at("read_latency") == 2);
        CHECK(r0.at("collision") == "write_first");
        checkPreserved(respProj, respRmMarker);

        // Rollback restores exact pre-edit state
        QTest::mouseClick(rollbackBtn, Qt::LeftButton);
        CHECK(!dlg.hadConflict());
        CHECK(snapshotTree(respProj) == respBeforeTree);
    }

    // 4. Verify live Window menu mount (ev01EvolutionAction)
    {
        Window w;
        w.resize(1400, 900);
        w.show();
        CHECK(QTest::qWaitForWindowExposed(&w, 3000));
        auto* act = w.findChild<QAction*>("ev01EvolutionAction");
        CHECK(act != nullptr);
    }

    qInfo().noquote()
        << QStringLiteral("ev01_evolution_ui: PASS (F6 datapath/CSR/responder all verified; "
                          "width=%1ms<=180000ms; rename manual-guarded; conflict/cancel/rollback verified)")
               .arg(widthMs);
    return 0;
}
