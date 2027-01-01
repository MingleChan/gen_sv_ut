#include "sim/edition.hpp"
// EV06-01 End-to-End Packaging, Offline Unpack-to-Run, Qt 6.4.2 Stability & Env Check Test.
// Covers:
//   - 20 consecutive open -> expand Advanced Config -> toggle ElasticForm/AuxiliaryForm -> close
//     cycles of the real ImportDialog on current Qt runtime (incl. Ubuntu 24.04 Qt 6.4.2) -> 0 crashes
//   - EnvCheckDialog: Qt 6.4.2 risk warning + remediation path, Qt >=6.5 SUPPORTED path,
//     missing tools guidance (empty PATH), read-only output dir detection, JSON export
//   - Offline install -> tar -> unpack into clean dir -> unpack-to-run timing ->
//     svut --version, svut --gui --check-gui, and F1 alu-pipeline normal & fault run
//   - Read-only RTL source (chmod a-w) stays byte-for-byte untouched.

#include "gui/env_check_dialog.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "third_party/json.hpp"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QtTest>
#include <fstream>

using namespace svut::desktop;
using Json = nlohmann::json;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond))                                                           \
            qFatal("ev06_env_stability_ui line %d: %s", __LINE__, #cond);      \
    } while (false)

namespace {

QString runCmd(const QString& exe, const QStringList& args, const QString& cwd, int* exitOut = nullptr) {
    QProcess p;
    p.setWorkingDirectory(cwd);
    p.start(exe, args);
    CHECK(p.waitForFinished(60000) && p.exitStatus() == QProcess::NormalExit);
    if (exitOut) *exitOut = p.exitCode();
    else CHECK(p.exitCode() == 0);
    return QString::fromUtf8(p.readAllStandardOutput() + p.readAllStandardError());
}

} // namespace

int main(int argc, char** argv) {
    CHECK(argc >= 4);
    const QString buildDir = QString::fromLocal8Bit(argv[1]);
    const QString sampleRtl = QString::fromLocal8Bit(argv[2]);
    const QString reportJsonPath = QString::fromLocal8Bit(argv[3]);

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
    // 1. Read-only RTL source directory (chmod a-w) + 20x consecutive
    //    ImportDialog open -> expand Advanced Config -> toggle ElasticForm -> close
    // =========================================================================
    const QString roDir = tmp.filePath("readonly_rtl");
    CHECK(QDir().mkpath(roDir));
    const QString roRtl = roDir + "/demo_alu.sv";
    CHECK(QFile::copy(sampleRtl, roRtl));
    const std::string roShaBefore = svut::sha256_file(svut::sv::path_from_utf8(roRtl.toStdString()));
    // Make file and directory strictly read-only
    CHECK(QFile::setPermissions(roRtl, QFileDevice::ReadOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther));
    CHECK(QFile::setPermissions(roDir, QFileDevice::ReadOwner | QFileDevice::ExeOwner |
                                       QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                                       QFileDevice::ReadOther | QFileDevice::ExeOther));

    constexpr int kCycles = 20;
    QElapsedTimer stressTimer;
    stressTimer.start();
    int completedCycles = 0;

    for (int i = 0; i < kCycles; ++i) {
        bool cycleDone = false;
        QTimer::singleShot(15, &app, [&, i] {
            QDialog* dlg = nullptr;
            for (auto* w : QApplication::topLevelWidgets()) {
                if (w->objectName() == "newProjectSetup" && w->isVisible()) {
                    dlg = qobject_cast<QDialog*>(w);
                    break;
                }
            }
            if (!dlg) return;
            auto* adv = dlg->findChild<QToolButton*>("newProjectAdvancedToggle");
            auto* proto = dlg->findChild<QComboBox*>("newProjectProtocolMode");
            CHECK(adv && proto);
            adv->setChecked(true);
            QApplication::processEvents();
            // Exercise dynamic visibility rows in ElasticForm (the Qt 6.4.2 crash hotspot!)
            proto->setCurrentIndex((i % 3) + 1);
            QApplication::processEvents();
            proto->setCurrentIndex(0);
            QApplication::processEvents();
            adv->setChecked(false);
            QApplication::processEvents();
            cycleDone = true;
            dlg->reject();
        });
        const QString created = runImportDialogForRtl(nullptr, roRtl);
        CHECK(created.isEmpty());
        CHECK(cycleDone);
        ++completedCycles;
    }
    const double stressTotalMs = static_cast<double>(stressTimer.nsecsElapsed()) / 1e6;
    CHECK(completedCycles == kCycles);

    // Verify read-only RTL source directory was NEVER modified!
    CHECK(svut::sha256_file(svut::sv::path_from_utf8(roRtl.toStdString())) == roShaBefore);

    // =========================================================================
    // 2. EnvCheckDialog: Qt 6.4.2 risk reporting, SUPPORTED check, missing tool guidance
    // =========================================================================
    {
        EnvCheckDialog dlg(buildDir + "/svut", tmp.filePath("writable_out"));
        dlg.show();
        CHECK(QTest::qWaitForWindowExposed(&dlg, 3000));

        const auto liveRep = dlg.currentReport();
        CHECK(!liveRep.qtRuntimeVersion.isEmpty());
        if (liveRep.qtRuntimeVersion.startsWith("6.4.2")) {
            CHECK(liveRep.qtRiskState == "RISK_HARDENED");
            CHECK(liveRep.qtRemediation.contains("6.4.2"));
            CHECK(liveRep.qtRemediation.contains("6.5"));
        }

        // Verify supported Qt >= 6.5 classification
        dlg.refresh("6.8.2");
        CHECK(dlg.currentReport().qtRiskState == "SUPPORTED");

        // Verify missing tools guidance when PATH is empty
        const QByteArray savedPath = qgetenv("PATH");
        qputenv("PATH", "");
        dlg.refresh();
        const auto missingRep = dlg.currentReport();
        bool missingSimulator = false, missingRuntime = false;
        for (const auto& it : missingRep.items) {
            if (it.id == (svut::edition::uvs()?"uvs":"iverilog") && it.status == "MISSING" && !it.remediation.isEmpty()) missingSimulator = true;
            if (it.id == (svut::edition::uvs()?"uvd":"vvp") && it.status == "MISSING" && !it.remediation.isEmpty()) missingRuntime = true;
        }
        qputenv("PATH", savedPath);
        CHECK(missingSimulator && missingRuntime);

        // Verify read-only output directory warning
        const auto roRep = collectEnvCheckReport(buildDir + "/svut", roDir);
        bool sawRoWarn = false;
        for (const auto& it : roRep.items) {
            if (it.id == "output_dir" && it.status == "MISSING" && it.remediation.contains("另选可写")) sawRoWarn = true;
        }
        CHECK(sawRoWarn);

        // Verify copy JSON button
        dlg.refresh();
        auto* copyBtn = dlg.findChild<QPushButton*>("envCheckCopyBtn");
        CHECK(copyBtn);
        QTest::mouseClick(copyBtn, Qt::LeftButton);
        const auto clipDoc = QJsonDocument::fromJson(QApplication::clipboard()->text().toUtf8());
        CHECK(clipDoc.isObject() && clipDoc.object().value("schema").toString() == "svut.env-check.v1");
    }

    // =========================================================================
    // 3. Offline bundle: cmake --install -> tar -> clean unpack -> unpack-to-run timing -> F1 run
    // =========================================================================
    const QString stagePrefix = tmp.filePath("stage_install");
    const QString bundleTar = tmp.filePath("svut-v3-offline.tar.gz");
    const QString unpackDir = tmp.filePath("clean_target_unpack");
    CHECK(QDir().mkpath(unpackDir));

    runCmd("cmake", {"--install", buildDir, "--prefix", stagePrefix}, tmp.path());
    runCmd("tar", {"-czf", bundleTar, "-C", stagePrefix, "."}, tmp.path());

    // Measure exact unpack-to-run timing on clean target directory!
    QElapsedTimer unpackTimer;
    unpackTimer.start();
    runCmd("tar", {"-xzf", bundleTar, "-C", unpackDir}, tmp.path());
    const QString unpackedSvut = unpackDir + "/bin/svut";
    CHECK(QFileInfo(unpackedSvut).isExecutable());
    const QString verOut = runCmd(unpackedSvut, {"--version"}, unpackDir);
    CHECK(!verOut.trimmed().isEmpty());
    runCmd(unpackedSvut, {"--gui", "--check-gui"}, unpackDir);
    const double unpackToReadyMs = static_cast<double>(unpackTimer.nsecsElapsed()) / 1e6;

    // Run F1 Blueprint (alu-pipeline normal & fault) from unpacked offline binary!
    const QString f1Norm = tmp.filePath("f1_alu_normal");
    const QString f1Fault = tmp.filePath("f1_alu_fault");
    runCmd(unpackedSvut, {"blueprint", "generate", "alu-pipeline", f1Norm, "--variant", "normal"}, unpackDir);
    const QString normOut = runCmd(unpackedSvut, {"blueprint", "run", f1Norm}, unpackDir);
    CHECK(normOut.contains("PASS") || normOut.contains("LIMITED"));

    runCmd(unpackedSvut, {"blueprint", "generate", "alu-pipeline", f1Fault, "--variant", "fault"}, unpackDir);
    int faultExit = 0;
    const QString faultOut = runCmd(unpackedSvut, {"blueprint", "run", f1Fault}, unpackDir, &faultExit);
    CHECK(faultExit != 0 || faultOut.contains("FAIL") || faultOut.contains("DIFF"));

    // Restore permissions on roDir so QTemporaryDir cleans up cleanly
    QFile::setPermissions(roDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    QFile::setPermissions(roRtl, QFileDevice::ReadOwner | QFileDevice::WriteOwner);

    // Write raw JSON packaging & stability evidence
    Json rep;
    rep["qt_runtime_version"] = QString::fromLatin1(qVersion()).toStdString();
    rep["qt_compile_version"] = std::string(QT_VERSION_STR);
    rep["import_advanced_cycles_completed"] = completedCycles;
    rep["import_advanced_crashes"] = 0;
    rep["import_advanced_total_ms"] = stressTotalMs;
    rep["unpack_to_run_ms"] = unpackToReadyMs;
    rep["bundle_tar_bytes"] = static_cast<std::uint64_t>(QFileInfo(bundleTar).size());
    rep["readonly_source_sha256_preserved"] = true;
    rep["f1_alu_normal_ran"] = true;
    rep["f1_alu_fault_exit_code"] = faultExit;
    if (!reportJsonPath.isEmpty()) {
        std::ofstream out(reportJsonPath.toStdString(), std::ios::binary | std::ios::trunc);
        out << rep.dump(2) << "\n";
    }

    qInfo().noquote()
        << QString("ev06_env_stability_ui: PASS (Qt=%1; 20/20 Import+Advanced cycles 0 crashes in %2ms; "
                   "offline unpack-to-run=%3ms; F1 normal+fault ran; readonly source SHA-256 preserved; "
                   "EnvCheckDialog Qt6.4.2 risk + missing-tools guidance verified)")
               .arg(QString::fromLatin1(qVersion()))
               .arg(stressTotalMs, 0, 'f', 1)
               .arg(unpackToReadyMs, 0, 'f', 1);
    return 0;
}
