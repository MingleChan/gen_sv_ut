// EV05-01 & EV05-02 End-to-End Wave, >16 MiB External Jump & Source Linkage Acceptance Test.
// Covers:
//   - Small F4 VCD mini-wave index-ready benchmark across 32 runs (P95 <= 200 ms)
//   - ±32-beat window synchronization into external viewer jump & source linkage
//   - >16 MiB VCD (>16,777,216 bytes) external viewer jump passing exact matching window
//   - Read-only RTL source linkage: verified SHA-256 version, mapping basis,
//     and explicit "推测候选" tagging for static driver candidates
//   - EV05-02 degradations: missing viewer, wrong source SHA-256, missing VCD,
//     unknown time unit -> explicit degradation without fabricating line/time/success,
//     and returning preserves original task, selected field, and active time window.

#include "gui/ev05_source_panel.hpp"
#include "gui/event_evidence.hpp"
#include "gui/mini_wave.hpp"
#include "gui/wave_jump.hpp"
#include "mini_wave_fixture.hpp"
#include "sim/mini_wave.hpp"
#include "sim/source_linkage.hpp"
#include "sim/wave_jump.hpp"
#include "third_party/json.hpp"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <vector>

using namespace svut::desktop;
using namespace svut::ev05;
using Json = nlohmann::json;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond))                                                           \
            qFatal("ev05_wave_source_ui line %d: %s", __LINE__, #cond);        \
    } while (false)

namespace {

void writeBytes(const QString& path, const QByteArray& bytes) {
    CHECK(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(bytes) == bytes.size());
}

const QByteArray kSampleRtl = R"sv(// EV05 read-only RTL fixture
module bus_top(
    input  logic clk, rst_n,
    output logic [3:0] bus
);
    logic [3:0] next_bus;
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n)
            bus <= 4'd0;
        else
            bus <= next_bus;
    end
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
        QFile::setPermissions(p, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        qputenv(name, QFile::encodeName(p));
    }
    for (auto fmt : {QSettings::IniFormat, QSettings::NativeFormat}) {
        QSettings::setPath(fmt, QSettings::UserScope, tmp.filePath("prefs/user"));
        QSettings::setPath(fmt, QSettings::SystemScope, tmp.filePath("prefs/sys"));
    }

    QApplication app(argc, argv);

    const auto projRoot = svut::sv::path_from_utf8(tmp.filePath("ev05_proj").toStdString());
    const std::string runDir = "run-12345678-1234-1234-1234-1234567890ab";
    const auto logPath = projRoot / "sim" / "log" / runDir / "sim_case_00042.log";
    const auto smallWavePath = projRoot / "sim" / "wave" / runDir / "wave_case_00042.vcd";
    std::filesystem::create_directories(logPath.parent_path());
    std::filesystem::create_directories(smallWavePath.parent_path());

    auto [eventText, firstSeq] = mini_wave_fixture::events(true);
    mini_wave_fixture::put(logPath, eventText);
    const std::string eventSha = svut::sha256(eventText);

    const std::string smallVcd = mini_wave_fixture::vcd(0);
    mini_wave_fixture::put(smallWavePath, smallVcd);
    const std::string smallWaveSha = svut::sha256_file(smallWavePath);

    const std::vector<svut::mini_wave::SignalHint> hints = {
        {"clk", "top.clk", "时钟", true},
        {"rst_n", "top.rst_n", "复位", true},
        {"bus", "top.bus", "选中字段", false},
    };

    // =========================================================================
    // 1. EV05-01: Small F4 VCD mini-wave index-ready P95 <= 200 ms (>=30 runs)
    // =========================================================================
    constexpr int kBenchRuns = 32;
    std::vector<double> buildMs;
    buildMs.reserve(kBenchRuns);

    const auto idx = std::make_shared<const svut::events::Index>(
        svut::events::index_file(svut::sv::utf8(logPath), 0));
    svut::mini_wave::Context smallCtx;
    smallCtx.wave = svut::mini_wave::WaveSource{
        svut::sv::utf8(smallWavePath), smallWaveSha, eventSha, "run-a", "case_00042"};
    smallCtx.hints = hints;

    for (int i = 0; i < kBenchRuns; ++i) {
        QElapsedTimer timer;
        timer.start();
        auto model = svut::mini_wave::build(idx, firstSeq, smallCtx);
        const double ms = static_cast<double>(timer.nsecsElapsed()) / 1e6;
        CHECK(model && model->level == svut::mini_wave::Level::waveform);
        CHECK(model->first_tick == 8 && model->last_tick == 72); // exact ±32 beats around tick 40!
        buildMs.push_back(ms);
    }
    auto sorted = buildMs;
    std::sort(sorted.begin(), sorted.end());
    const double p50 = sorted[sorted.size() / 2];
    const double p95 = sorted[static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(sorted.size()))) - 1];
    const double maxMs = sorted.back();
    CHECK(p95 <= 200.0);

    // GUI load + ±32-beat window + source linkage + return preservation
    const QString rtlPath = tmp.filePath("ev05_proj/rtl/bus_top.sv");
    writeBytes(rtlPath, kSampleRtl);
    const QString rtlSha = QString::fromStdString(svut::sha256_file(svut::sv::path_from_utf8(rtlPath.toStdString())));

    EventEvidencePanel panel;
    panel.resize(1200, 820);
    panel.show();
    CHECK(QTest::qWaitForWindowExposed(&panel, 3000));
    panel.load(QString::fromStdString(svut::sv::utf8(logPath)),
               "run-a", "case_00042",
               QByteArray::fromHex(QByteArray::fromStdString(eventSha)));
    panel.setWaveSource(smallCtx);
    panel.setSourceProof(rtlPath, rtlSha);
    CHECK(QTest::qWaitFor([&] { return panel.property("eventState").toString() == "ready"; }, 5000));

    auto* firstBtn = panel.findChild<QPushButton*>("eventTimelineFirst");
    auto* waveBtn = panel.findChild<QPushButton*>("eventMiniWaveToggle");
    auto* srcBtn = panel.findChild<QPushButton*>("eventSourceToggle");
    auto* wavePanel = panel.findChild<MiniWavePanel*>("miniWavePanel");
    auto* srcPanel = panel.findChild<Ev05SourcePanel*>("ev05SourcePanel");
    CHECK(firstBtn && waveBtn && srcBtn && wavePanel && srcPanel);

    QTest::mouseClick(firstBtn, Qt::LeftButton);
    QTest::mouseClick(waveBtn, Qt::LeftButton);
    CHECK(QTest::qWaitFor([&] {
        return wavePanel->property("miniWaveState").toString() == "ready" &&
               wavePanel->property("miniWaveLevel").toString() == "waveform";
    }, 5000));

    CHECK(wavePanel->property("miniWaveFirstTick").toULongLong() == 8);
    CHECK(wavePanel->property("miniWaveLastTick").toULongLong() == 72);
    CHECK(wavePanel->windowFromFs().has_value() && wavePanel->windowToFs().has_value());
    const std::uint64_t winFromFs = *wavePanel->windowFromFs();
    const std::uint64_t winToFs = *wavePanel->windowToFs();
    CHECK(winFromFs < winToFs);

    // =========================================================================
    // 2. EV05-01: Read-only RTL source linkage (version + mapping basis + 推测候选)
    // =========================================================================
    QTest::mouseClick(srcBtn, Qt::LeftButton);
    QApplication::processEvents();
    CHECK(srcPanel->isVisible());
    const auto srcRes = srcPanel->lastResult();
    CHECK(srcRes.ok && srcRes.state == "READY" && srcRes.verdict_immutable);
    CHECK(srcRes.source_version_label.find(rtlSha.left(12).toStdString()) != std::string::npos);
    CHECK(!srcRes.mapping_basis.empty());
    bool hasDecl = false, hasSpeculativeDriver = false;
    for (const auto& c : srcRes.candidates) {
        if (!c.speculative && c.confidence_label == "精确声明") hasDecl = true;
        if (c.speculative && c.confidence_label == "推测候选") hasSpeculativeDriver = true;
    }
    CHECK(hasDecl && hasSpeculativeDriver);
    // Read-only invariant: RTL file SHA unchanged
    CHECK(QString::fromStdString(svut::sha256_file(svut::sv::path_from_utf8(rtlPath.toStdString()))) == rtlSha);

    // Return from source view -> preserves task, selected field & time window!
    auto* retBtn = srcPanel->findChild<QPushButton*>("ev05ReturnBtn");
    CHECK(retBtn);
    QTest::mouseClick(retBtn, Qt::LeftButton);
    QApplication::processEvents();
    CHECK(!srcPanel->isVisible());
    CHECK(panel.property("eventSelectedTask").toString() == "case_00042");
    CHECK(panel.property("eventSelectedField").toString() == "bus");
    CHECK(panel.property("eventWindowFromFs").toULongLong() == winFromFs);
    CHECK(panel.property("eventWindowToFs").toULongLong() == winToFs);

    // =========================================================================
    // 3. EV05-01: >16 MiB VCD external viewer jump to exact same time window
    // =========================================================================
    const auto largeDir = "run-abcdef01-2345-6789-abcd-ef0123456789";
    const auto largeLogPath = projRoot / "sim" / "log" / largeDir / "sim_case_00042.log";
    const auto largeWavePath = projRoot / "sim" / "wave" / largeDir / "wave_case_00042.vcd";
    std::filesystem::create_directories(largeLogPath.parent_path());
    std::filesystem::create_directories(largeWavePath.parent_path());
    mini_wave_fixture::put(largeLogPath, eventText);

    // Build real >16 MiB VCD (>16,777,216 bytes) by adding comment blocks
    std::string largeVcd = mini_wave_fixture::vcd(0);
    const std::string padLine = "$comment ev05 large waveform padding block for external viewer >16MiB test $end\n";
    const std::size_t targetBytes = 17ull * 1024 * 1024;
    largeVcd.reserve(targetBytes + 4096);
    while (largeVcd.size() < targetBytes) largeVcd += padLine;
    mini_wave_fixture::put(largeWavePath, largeVcd);
    const std::uint64_t largeBytes = std::filesystem::file_size(largeWavePath);
    CHECK(largeBytes > 16ull * 1024 * 1024);

    const auto largeWaveArtifact = svut::wave_jump::capture_artifact(svut::sv::utf8(largeWavePath));
    svut::wave_jump::Context largeJumpCtx;
    largeJumpCtx.source = svut::wave_jump::Source{
        "run-a", "case_00042", largeDir, eventSha, largeWaveArtifact, {}, 1000000ull};
    largeJumpCtx.hints = hints;
    largeJumpCtx.window_from_fs = winFromFs;
    largeJumpCtx.window_to_fs = winToFs;

    const auto largeIdx = std::make_shared<const svut::events::Index>(
        svut::events::index_file(svut::sv::utf8(largeLogPath), 0));
    const auto loc = svut::wave_jump::inspect(largeIdx, firstSeq, svut::sv::utf8(largeLogPath), largeJumpCtx);
    CHECK(loc.original_verified && loc.wave_verified);
    CHECK(loc.window_from_fs == winFromFs && loc.window_to_fs == winToFs);
    CHECK(loc.actual_time_fs.has_value());

    // 3a. Verify GTKWave Tcl script encodes exact matching window (svut_from_fs / svut_to_fs / setToEntry)
    const QString mockViewer = tmp.filePath("mock_viewer.sh");
    const QString captureFile = tmp.filePath("viewer_args.txt");
    const QByteArray scriptBody =
        "#!/bin/sh\n"
        "printf '%s\\n' \"$@\" > \"" + captureFile.toUtf8() + "\"\n"
        "exit 0\n";
    writeBytes(mockViewer, scriptBody);
    CHECK(QFile::setPermissions(mockViewer, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    const auto viewerArt = svut::wave_jump::capture_artifact(mockViewer.toStdString());

    svut::wave_jump::Profile gtkProf;
    gtkProf.viewer = svut::wave_jump::Viewer::gtkwave;
    gtkProf.program = viewerArt.path;
    gtkProf.program_sha256 = viewerArt.sha256;
    gtkProf.version = "3.3.118";
    gtkProf.qualification = "ev05_test_gtkwave_tcl";
    gtkProf.protocol = "gtkwave_tcl";
    const auto gtkPlan = svut::wave_jump::plan(
        loc, gtkProf, tmp.filePath("jump.tcl").toStdString(),
        tmp.filePath("signals.txt").toStdString(), tmp.filePath("receipt.txt").toStdString());
    CHECK(gtkPlan.mode == svut::wave_jump::Mode::jump);
    CHECK(gtkPlan.script.find("set svut_from_fs " + std::to_string(winFromFs)) != std::string::npos);
    CHECK(gtkPlan.script.find("set svut_to_fs " + std::to_string(winToFs)) != std::string::npos);
    CHECK(gtkPlan.script.find("gtkwave::setToEntry") != std::string::npos);

    // 3b. Verify qualified_argv external viewer actually receives >16 MiB VCD + exact matching time window!
    svut::wave_jump::Profile argvProf;
    argvProf.viewer = svut::wave_jump::Viewer::gtkwave;
    argvProf.program = viewerArt.path;
    argvProf.program_sha256 = viewerArt.sha256;
    argvProf.version = "3.3.118-probe";
    argvProf.qualification = "ev05_test_qualified_argv";
    argvProf.protocol = "qualified_argv";
    argvProf.unit_fs = 1000000ull; // 1 ns
    argvProf.argv = {"@wave@", "--from", "@from_time@", "--to", "@to_time@", "--at", "@time@", "--signals", "@signals@"};
    const auto argvPlan = svut::wave_jump::plan(
        loc, argvProf, tmp.filePath("jump2.tcl").toStdString(),
        tmp.filePath("signals2.txt").toStdString(), tmp.filePath("receipt2.txt").toStdString());
    CHECK(argvPlan.mode == svut::wave_jump::Mode::jump);

    QStringList qArgs;
    for (const auto& a : argvPlan.argv) qArgs << QString::fromStdString(a);
    QProcess vp;
    vp.start(QString::fromStdString(argvPlan.program), qArgs);
    CHECK(vp.waitForFinished(5000) && vp.exitCode() == 0);
    QFile cap(captureFile);
    CHECK(cap.open(QIODevice::ReadOnly));
    const QString capText = QString::fromUtf8(cap.readAll());
    CHECK(capText.contains(QString::fromStdString(svut::sv::utf8(largeWavePath))));
    CHECK(capText.contains(QString::number(winFromFs / 1000000ull)));
    CHECK(capText.contains(QString::number(winToFs / 1000000ull)));

    // =========================================================================
    // 4. EV05-02: All 4 Degradations (no fabricated line, time, or success)
    // =========================================================================
    // 4a. Missing external viewer -> Mode::manual, zero fake success
    {
        svut::wave_jump::Profile missingViewer = argvProf;
        missingViewer.program = tmp.filePath("no_such_viewer_bin").toStdString();
        const auto p = svut::wave_jump::plan(
            loc, missingViewer, tmp.filePath("j.tcl").toStdString(),
            tmp.filePath("s.txt").toStdString(), tmp.filePath("r.txt").toStdString());
        CHECK(p.mode == svut::wave_jump::Mode::manual && p.program.empty());
    }

    // 4b. Wrong source SHA-256 -> VERSION_MISMATCH, 0 candidates (no fake line number!)
    {
        panel.setSourceProof(rtlPath, QString(64, '0'));
        QTest::mouseClick(srcBtn, Qt::LeftButton);
        QApplication::processEvents();
        const auto badSrc = srcPanel->lastResult();
        CHECK(!badSrc.ok && badSrc.state == "VERSION_MISMATCH");
        CHECK(badSrc.candidates.empty());
        auto* degLbl = srcPanel->findChild<QLabel*>("ev05DegradeLabel");
        CHECK(degLbl && degLbl->isVisible() && degLbl->text().contains("不伪造行号"));
        // Return preserves task, field & window!
        QTest::mouseClick(retBtn, Qt::LeftButton);
        QApplication::processEvents();
        CHECK(panel.property("eventSelectedTask").toString() == "case_00042");
        CHECK(panel.property("eventSelectedField").toString() == "bus");
        CHECK(panel.property("eventWindowFromFs").toULongLong() == winFromFs);
        CHECK(panel.property("eventWindowToFs").toULongLong() == winToFs);
    }

    // 4c. Missing VCD -> mini-wave degrades to samples/transactions; wave_jump degrades to manual
    {
        svut::mini_wave::Context noWaveCtx;
        noWaveCtx.hints = hints;
        noWaveCtx.reason = "未生成 VCD，已降级为事件采样";
        auto degradedModel = svut::mini_wave::build(idx, firstSeq, noWaveCtx);
        CHECK(degradedModel && degradedModel->level == svut::mini_wave::Level::samples);

        svut::wave_jump::Context noWaveJump;
        noWaveJump.original_event_sha256 = eventSha;
        noWaveJump.hints = hints;
        const auto noWaveLoc = svut::wave_jump::inspect(idx, firstSeq, svut::sv::utf8(logPath), noWaveJump);
        CHECK(noWaveLoc.original_verified && !noWaveLoc.wave_verified);
        const auto p = svut::wave_jump::plan(noWaveLoc, argvProf, tmp.filePath("j3.tcl").toStdString(),
                                             tmp.filePath("s3.txt").toStdString(), tmp.filePath("r3.txt").toStdString());
        CHECK(p.mode == svut::wave_jump::Mode::manual);
    }

    // 4d. Unknown time unit in VCD -> degrades cleanly without faking time or success
    {
        const auto badUnitDir = "run-99999999-1234-1234-1234-1234567890ab";
        const auto badLog = projRoot / "sim" / "log" / badUnitDir / "sim_case_00042.log";
        const auto badWave = projRoot / "sim" / "wave" / badUnitDir / "wave_case_00042.vcd";
        std::filesystem::create_directories(badLog.parent_path());
        std::filesystem::create_directories(badWave.parent_path());
        mini_wave_fixture::put(badLog, eventText);
        mini_wave_fixture::put(badWave, "$timescale 5 zz $end\n$scope module top $end\n$var wire 4 b bus [3:0] $end\n$upscope $end\n$enddefinitions $end\n#0\n");

        svut::wave_jump::Context badUnitCtx;
        badUnitCtx.source = svut::wave_jump::Source{
            "run-a", "case_00042", badUnitDir, eventSha,
            svut::wave_jump::capture_artifact(svut::sv::utf8(badWave)), {}, {}};
        badUnitCtx.hints = hints;
        const auto badIdx = std::make_shared<const svut::events::Index>(
            svut::events::index_file(svut::sv::utf8(badLog), 0));
        const auto badLoc = svut::wave_jump::inspect(badIdx, firstSeq, svut::sv::utf8(badLog), badUnitCtx);
        CHECK(badLoc.original_verified && !badLoc.wave_verified && !badLoc.precision_fs.has_value());
        const auto p = svut::wave_jump::plan(badLoc, argvProf, tmp.filePath("j4.tcl").toStdString(),
                                             tmp.filePath("s4.txt").toStdString(), tmp.filePath("r4.txt").toStdString());
        CHECK(p.mode == svut::wave_jump::Mode::manual);
    }

    // Write benchmark JSON if output path passed via argv[1]
    Json bench;
    bench["runs"] = kBenchRuns;
    bench["p50_ms"] = p50;
    bench["p95_ms"] = p95;
    bench["max_ms"] = maxMs;
    bench["target_p95_ms"] = 200.0;
    bench["large_vcd_bytes"] = largeBytes;
    bench["window_from_fs"] = winFromFs;
    bench["window_to_fs"] = winToFs;
    bench["timings_ms"] = buildMs;
    if (argc >= 2 && QString::fromLocal8Bit(argv[1]).size() > 0) {
        std::ofstream out(argv[1], std::ios::binary | std::ios::trunc);
        out << bench.dump(2) << "\n";
    }

    qInfo().noquote()
        << QString("ev05_wave_source_ui: PASS (runs=%1 p50=%2ms p95=%3ms max=%4ms <= 200ms; "
                   "large_vcd=%5 bytes external jump exact window [%6..%7] fs; "
                   "source version + mapping basis + speculative candidate tagged; "
                   "4/4 EV05-02 degradations + return state preservation verified)")
               .arg(kBenchRuns)
               .arg(p50, 0, 'f', 2)
               .arg(p95, 0, 'f', 2)
               .arg(maxMs, 0, 'f', 2)
               .arg(largeBytes)
               .arg(winFromFs)
               .arg(winToFs);
    return 0;
}
