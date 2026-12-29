#include "ux03_visible_paths.hpp"
#include "ux02_visible_routes.hpp"
#include "gui/run_history.hpp"
#include "gui/simulation.hpp"
#include "gui/diagnostics.hpp"
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/studio.hpp"
#include <QtWidgets>
#include <QTest>

namespace {
#ifdef Q_OS_UNIX
bool exerciseFrozenQueue(svut::desktop::Window& window,const QString& root) {
    const auto captures=qEnvironmentVariable("SVUT_RUN_PIXEL_CAPTURES");
    auto shot=[&](const QString& name){
        if (captures.isEmpty()) return;
        QTest::qWait(45);
        if (!window.grab().save(captures+"/"+name+".png"))
            qWarning()<<"Could not save actual Qt capture"<<name;
    };
    window.resize(1320,780);
    // Preserve the exact standard Makefile on disk. Simulate make itself
    // for this UI integration fixture: no commercial tool is invoked.
    QTemporaryDir fixture;
    QFile fake(fixture.filePath("make"));
    if (!fake.open(QIODevice::WriteOnly)) { qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    fake.write(R"sh(#!/bin/sh
if [ "$1" = all ]; then
    [ -n "$SVUT_EVENT_RUN" ] && [ -z "$SVUT_RUN_EVENTS" ] || exit 17
    [ "$SVUT_EVENT_RUN" != "$(cat e03-regress-run)" ] || exit 18
    case " $* " in
      *' MODE=debug TC=tc_sanity SEED=101 WAVE=1 COV=0 LOG_DIR=log/replay-'*) ;;
      *) exit 5;;
    esac
    for arg in "$@"; do
        case "$arg" in WAVE_DIR=*) wave=${arg#WAVE_DIR=};; LOG_DIR=*) log=${arg#LOG_DIR=};; esac
    done
    mkdir -p "$wave" "$log"
    printf wave-identity >"$wave/wave_tc_sanity_101.usdb"
    printf '%s\n' '$timescale 1 ns $end' '$scope module tb_top $end' '$var wire 1 ! clk $end' '$upscope $end' '$enddefinitions $end' '#0' '0!' '#1' '1!' >"$wave/wave_tc_sanity_101.vcd"
    printf '%s\n' '[SVUT_FIELD_V1] CH=default FIELD=y REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0' '[SVUT_FIELDS_END_V1] COUNT=1' '[TB_TOP] SIMULATION PASS' >"$log/sim_tc_sanity_101.log"
    printf synthetic-db >design.db
    touch replay_launched
    printf '%s\n' '[SVUT_FIELD_V1] CH=default FIELD=y REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0' '[SVUT_FIELDS_END_V1] COUNT=1' '[TB_TOP] SIMULATION PASS  |  DUT: increment  |  TIME: 99'
    exit 0
fi
if [ "$1" = gui ]; then
    case " $* " in *' WAVE_DIR=wave/replay-'*) touch uvd_launched; exit 0;; *) exit 6;; esac
fi
[ "$1" = regress ] || exit 3
for arg in "$@"; do
    case "$arg" in
        REGRESS_TCS=*) cases=${arg#REGRESS_TCS=};;
        REGRESS_SEEDS=*) seeds=${arg#REGRESS_SEEDS=};;
        REGRESS_JOBS=*) jobs=${arg#REGRESS_JOBS=};;
        LOG_DIR=*) log=${arg#LOG_DIR=};;
    esac
done
[ "$cases" = tc_sanity ] && [ "$seeds" = '101 00102' ] && [ "$jobs" = 2 ] || exit 4
printf '%s\n' '  DUT: increment | UVS 回归开始 (TASKS=2)'
[ -n "$SVUT_EVENT_RUN" ] && [ "$SVUT_EVENT_RUN" = "$SVUT_RUN_EVENTS" ] || exit 19
printf '%s\n' "$SVUT_EVENT_RUN" > e03-regress-run
printf '[SVUT_RUN_V1] %s START tc_sanity 101\n' "$SVUT_RUN_EVENTS"
printf '[SVUT_RUN_V1] %s START tc_sanity 00102\n' "$SVUT_RUN_EVENTS"
mkdir -p "$log"
printf '%s\n' '[SCB MISMATCH][ch=ADD] RM txn_id=7 (@ 100) vs DUT out_seq=28 (@ 101)' \
'[SVUT_FAIL_V1] tc=tc_sanity seed=101 ch=ADD epoch=1 sample=37 out_seq=28' \
'[DIFF] dout | EXP: 42 | ACT: 41' > "$log/sim_tc_sanity_101.log"
printf '[SVUT_RUN_V1] %s END tc_sanity 101 FAIL\n' "$SVUT_RUN_EVENTS"
printf '%s\n' 'tc_sanity SEED=999 : PASS' 'tc_sanity SEED=101 : FAIL' 'tc_sanity SEED=101 : FAIL'
sleep 15
touch cancellation_failed
)sh");
    fake.close();
    if (!fake.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner)) { qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    const auto original=qgetenv("PATH");
    qputenv("PATH",fixture.path().toUtf8()+":"+original);
    window.selectPage(svut::desktop::Regression);
    const auto p=window.findChild<QWidget*>("runPage");
    if (!p) { qputenv("PATH",original); qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    // Dispatch reads the environment for each request, not from a stale PATH.
    auto target=p->findChild<QComboBox*>("target");
    if(!target){qputenv("PATH",original);return false;}
    auto cases=p->findChild<QLineEdit*>("cases");
    auto seeds=p->findChild<QLineEdit*>("seeds");
    auto jobs=p->findChild<QLineEdit*>("jobs");
    auto start=p->findChild<QPushButton*>("start");
    auto stop=p->findChild<QPushButton*>("cancel");
    auto status=p->findChild<QLabel*>("runStatus");
    auto queue=p->findChild<QTreeWidget*>("runQueue");
    auto results=p->findChild<QTreeWidget*>("results");
    p->findChild<QComboBox*>("testcase")->setCurrentText("tc_sanity");
    p->findChild<QLineEdit*>("seed")->setText("102");
    cases->setText("tc_sanity");
    seeds->setText("101 00102");
    shot("25-start");
    auto* singleCard=p->findChild<QWidget*>("runSingleCard");
    auto* regCard=p->findChild<QWidget*>("runRegressionCard");
    auto* consoleCard=p->findChild<QWidget*>("runConsoleCard");
    auto* resultsCanvas=p->findChild<QWidget*>("runResultsCanvas");
    auto* outputCanvas=p->findChild<QWidget*>("runOutputCanvas");
    if (!singleCard || !regCard || !consoleCard || !resultsCanvas || !outputCanvas) {
        qputenv("PATH",original); qWarning()<<"Run Swiss grid cards missing"; return false;
    }
    const auto mapRect=[&](QWidget* w){ return QRect(w->mapTo(&window,QPoint()),w->size()); };
    const auto rSingle=mapRect(singleCard), rReg=mapRect(regCard), rConsole=mapRect(consoleCard),
               rRes=mapRect(resultsCanvas), rOut=mapRect(outputCanvas);
    if (qAbs(rSingle.height()-rReg.height())>2 ||
        qAbs(rReg.bottom()-rRes.bottom())>2 ||
        qAbs(rConsole.left()-rSingle.left())>2 ||
        qAbs(rConsole.left()-rReg.left())>2 ||
        qAbs(rConsole.right()-rOut.right())>2) {
        qputenv("PATH",original);
        qWarning()<<"Run Swiss grid alignment mismatch"
                  <<"single"<<rSingle<<"reg"<<rReg<<"results"<<rRes<<"out"<<rOut<<"console"<<rConsole;
        return false;
    }
    if(!ux03_routes::runMode(p,"regress")||window.loading()){qputenv("PATH",original);return false;}
    cases->setText("tc_sanity tc_sanity");
    p->findChild<QPushButton*>("seedRangeTools")->click();
    p->findChild<QLineEdit*>("firstRegressionSeed")->setText("101");
    p->findChild<QLineEdit*>("regressionSeedCount")->setText("2");
    p->findChild<QPushButton*>("fillRegressionSeeds")->click();
    if (seeds->text()!="101 102" || window.loading()) { qputenv("PATH",original); qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    seeds->setText("101 00102 101");
    for (const auto value:{"0","01","65","2.5",""}) {
        jobs->setText(value);
        start->click();
        if (window.loading() || !status->text().contains("并发数")) { qputenv("PATH",original); qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    }
    jobs->setText("2");
    start->click();
    qputenv("PATH",original);
    if (!QTest::qWaitFor([&]{return results->topLevelItemCount()==1 && stop->isEnabled();},4000)) { qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    auto dragSplitter=[&](const QString& id) {
        if (qEnvironmentVariable("SVUT_V21_STAGE")!="S1") return true;
        const auto split=p->findChild<QSplitter*>(id);
        if (!split || !split->isVisible() || split->handleWidth()<6) return false;
        QList<int> shown;
        for (int i=0;i<split->count();++i) if (split->widget(i)->isVisible()) shown<<i;
        if (shown.size()!=2) return false;
        const auto handle=split->handle(shown.last());
        QApplication::processEvents();
        const auto point=handle->rect().center();
        const auto hit=QApplication::widgetAt(handle->mapToGlobal(point));
        if (!handle->visibleRegion().contains(point) || !hit || (hit!=handle && !handle->isAncestorOf(hit)))
            return false;
        const auto before=split->sizes();
        QTest::mousePress(handle,Qt::LeftButton,Qt::NoModifier,point);
        QTest::mouseMove(handle,point+QPoint(-60,0));
        QTest::mouseRelease(handle,Qt::LeftButton,Qt::NoModifier,point);
        const auto after=split->sizes();
        qInfo()<<id<<before<<after;
        return qAbs(before[shown.first()]-after[shown.first()]-60)<=2
            && qAbs(before[shown.last()]-after[shown.last()]+60)<=2;
    };
    if (!dragSplitter("runQueueContentSplit")) return false;
    shot("15-queue");
    stop->click();
    if (!QTest::qWaitFor([&]{return !window.loading();},5000)) { qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    const bool intact=queue->topLevelItemCount()==2 &&
        queue->topLevelItem(0)->text(2)=="FAIL" && queue->topLevelItem(1)->text(2)=="已停止" &&
        results->topLevelItemCount()==1 && status->text().contains("已停止") &&
        !QFileInfo::exists(root+"/sim/cancellation_failed");
    if (!intact) { qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    shot("16-cancelled");
    for (auto button:p->findChildren<QPushButton*>()) if (button->text()=="查看回归结果") {button->click();break;}
    if (!dragSplitter("runPresentationCanvas")) return false;
    const auto failed=results->topLevelItem(0);
    const auto evidence=p->findChild<QPlainTextEdit*>("evidence");
    if (p->findChild<QPushButton*>("sampledTrace") || p->findChild<QPushButton*>("source") ||
        p->findChild<QPushButton*>("report") || p->findChild<QPushButton*>("copyRunSeed") ||
        results->columnCount()!=5 || results->headerItem()->text(4)!="日志") {
        qWarning()<<"Removed run controls still present"; return false;
    }
    results->setCurrentItem(failed);
    if (!captures.isEmpty()) {
        shot("18-trace");
        auto theme=window.findChild<QPushButton*>("theme");
        for (int i=0;i<3 && !theme->toolTip().contains("深色");++i) theme->click();
        if (!theme->toolTip().contains("深色")) return false;
        shot("17-failure-dark");
        for (int i=0;i<3 && !theme->toolTip().contains("浅色");++i) theme->click();
    }
    if (!evidence->toPlainText().contains("sample=37")) { qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    const auto logBase=QDir(root+"/sim/log");
    const auto runs=logBase.entryList({"run-*"},QDir::Dirs|QDir::NoDotAndDotDot);
    if (runs.size()!=1) { qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    QFile originalLog(logBase.filePath(runs.first()+"/sim_tc_sanity_101.log"));
    if (!originalLog.open(QIODevice::ReadWrite)) { qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    auto modified=originalLog.readAll();
    modified.replace("sample=37","sample=99");
    if (!originalLog.seek(0) || originalLog.write(modified)!=modified.size()) { qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    originalLog.close();
    results->setCurrentItem(nullptr);
    results->setCurrentItem(failed);
    if (!evidence->toPlainText().contains("sample=99") || !evidence->toPlainText().contains("指纹冲突")) { qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    bool openedLogDialog=false;
    QTimer::singleShot(0,[&]{
        auto* dlg=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dlg || dlg->objectName()!="logFileDialog") return;
        auto* view=dlg->findChild<QPlainTextEdit*>("logFileView");
        openedLogDialog=view && view->toPlainText().contains("sample=99");
        dlg->accept();
    });
    if (auto* logBtn=window.findChild<QPushButton*>("folder")) logBtn->click();
    if (!openedLogDialog) { qWarning()<<"Run UI check failed at"<<__LINE__; return false; }
    window.selectPage(svut::desktop::History);
    shot("19-history");
    const auto taskHistory=window.findChild<QTreeWidget*>("runHistoryTasks");
    bool stoppedRaw=false;
    for (int i=0;taskHistory && i<taskHistory->topLevelItemCount();++i) {
        const auto* row=taskHistory->topLevelItem(i);
        stoppedRaw |= row->text(0)=="tc_sanity" && row->text(1)=="00102" && row->text(2).contains("停止");
    }
    if (!stoppedRaw) {qWarning()<<"Missing frozen pair in history task grid"; return false;}
    const auto parentPage=svut::desktop::readRunHistory(root);
    if (parentPage.entries.isEmpty()) return false;
    const auto parent=parentPage.entries.first();
    if (parent.summary.request.kind!=svut::desktop::RunKind::Regression ||
        parent.summary.counts.tasks!=2 || parent.summary.counts.unpassed!=1 || parent.summary.counts.stopped!=1)
        return false;
    const auto projectKey=QCryptographicHash::hash(QFileInfo(root).canonicalFilePath().toUtf8(),QCryptographicHash::Sha256).toHex();
    const QDir recordDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/runs/"+QString::fromLatin1(projectKey));
    const auto recorded=recordDir.entryList({"*-"+parent.summary.request.runId+".json"},QDir::Files);
    if (recorded.size()!=1) return false;
    const auto parentBytes=[&]{
        QFile file(recordDir.filePath(recorded.first()));
        return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray{};
    };
    const auto frozenParent=parentBytes();
    if (frozenParent.isEmpty()) return false;
    window.selectPage(svut::desktop::Regression);
    results->setCurrentItem(results->topLevelItem(0));
    const auto debug=p->findChild<QPushButton*>("debugSelected");
    if (!debug->isEnabled()) { qWarning()<<"Expected replay of unchanged sources to be available"; return false; }
    qputenv("PATH",fixture.path().toUtf8()+":"+original);
    debug->click();
    qputenv("PATH",original);
    const QString launchMarker=root+"/sim/replay_launched";
    if (!QTest::qWaitFor([&]{return !window.loading();},5000) ||
        !QFile::exists(launchMarker) || !QFile::remove(launchMarker)) {
        qWarning()<<"Unchanged-source replay failed"<<status->text();
        return false;
    }
    const auto childPage=svut::desktop::readRunHistory(root);
    if (childPage.entries.size()<2) return false;
    const auto child=childPage.entries.first().summary;
    if (child.request.kind!=svut::desktop::RunKind::Replay ||
        child.request.parentRun!=parent.summary.request.runId ||
        child.tasks.size()!=1 || child.tasks.first().pair!=svut::desktop::RunPair{"tc_sanity","101"} ||
        child.counts.passed!=0 || child.counts.unchecked!=1 || child.counts.tasks!=1 ||
        !child.judgment || child.judgment->audit!="COMPLETE" ||
        child.judgment->context.execution!=svut::judge::Execution::Success ||
        child.judgment->context.qualification!="LIMITED" || child.judgment->formal_pass() || child.judgment->smoke_pass() ||
        child.tasks.first().state!=svut::desktop::TaskState::Unchecked ||
        !child.tasks.first().judgment || child.tasks.first().judgment->formal_pass() ||
        parentBytes()!=frozenParent) {
        // This controlled make producer supplied valid raw checks, not a
        // protected site authority. Preserve audit success and provenance,
        // but the resulting replay must not acquire formal PASS.
        qWarning()<<"Replay snapshot must be a completed diagnostic independent child"<<child.counts.passed<<child.counts.unchecked<<child.counts.tasks;
        return false;
    }
    // D10 full-file VCD must be captured on the actual finished child process,
    // not inferred from the legacy USDB fingerprint or accepted across runs.
    const svut::desktop::RunPair childPair{"tc_sanity","101"};
    const auto &archive=childPage.entries.first();
    const auto vrel=svut::desktop::scopedVcdRelative(archive.proof.directory,childPair);
    const auto vpath=svut::desktop::historyVcdPath(root,archive,childPair);
    if(vpath.isEmpty() || archive.proof.fullVcds.value(vrel).size()!=32 ||
       archive.proof.fullVcds.value(vrel)!=svut::desktop::captureFullVcdDigest(root,archive.proof.directory,childPair,1024) ||
       !parent.proof.fullVcds.isEmpty() || !svut::desktop::historyVcdPath(root,parent,childPair).isEmpty()) {
        qWarning()<<"D10 actual child full VCD provenance missing or leaked to parent"<<vpath<<vrel;
        return false;
    }
    // D05: actual producer must persist full original USDB + unique database
    // proof, scoped to the replay child. Read the persisted history JSON,
    // not a digest freshly synthesized at selection time.
    bool hasOriginalJumpProof=false;
    // Locate the authoritative persisted replay record by run ID.
    QDirIterator receipts(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/runs",QStringList{"*.json"},QDir::Files,QDirIterator::Subdirectories);
    while(receipts.hasNext()) {
        QFile receipt(receipts.next());
        if(!receipt.open(QIODevice::ReadOnly)||receipt.size()>8*1024*1024) continue;
        auto j=QJsonDocument::fromJson(receipt.readAll()).object();
        if(j.value("runId").toString()!=child.request.runId)continue;
        const auto proof=j.value("waveJumpSources").toObject().value(archive.proof.directory+"/sim_tc_sanity_101.log").toObject();
        if(!proof.isEmpty())hasOriginalJumpProof=true;
    }
    if(!hasOriginalJumpProof){qWarning()<<"D05 completed replay has no original full wave/database receipt";return false;}
    // A matched synthetic .usdb can open. A regular file with exactly the
    // same size but different bytes cannot reuse that verification.
    const auto fireUvd=[&]{
        qputenv("PATH",fixture.path().toUtf8()+":"+original);
        p->findChild<QPushButton*>("waveform")->click();
        qputenv("PATH",original);
    };
    const auto waveBase=QDir(root+"/sim/wave");
    const auto dirs=waveBase.entryList({"replay-*"},QDir::Dirs|QDir::NoDotAndDotDot);
    if (dirs.size()!=1) return false;
    const QString uvdMarker=root+"/sim/uvd_launched";
    fireUvd();
    if (!QTest::qWaitFor([&]{return !window.loading();},5000) ||
        !QFile::exists(uvdMarker) || !QFile::remove(uvdMarker)) {
        qWarning()<<"Matched-wave fixture failed"<<status->text();
        return false;
    }
    const auto toolPage=svut::desktop::readRunHistory(root);
    if (toolPage.entries.isEmpty() || toolPage.entries.first().summary.request.kind!=svut::desktop::RunKind::Tool ||
        toolPage.entries.first().summary.counts.applicable || parentBytes()!=frozenParent) {
        qWarning()<<"Auxiliary tool must be non-applicable and leave parent archive intact";
        return false;
    }
    QFile waveform(waveBase.filePath(dirs.first()+"/wave_tc_sanity_101.usdb"));
    if (!waveform.open(QIODevice::WriteOnly|QIODevice::Truncate) || waveform.write("wave-replaced")!=13) return false;
    waveform.close();
    fireUvd();
    if (!QTest::qWaitFor([&]{return !window.loading();},5000) ||
        !QFile::exists(uvdMarker) || !QFile::remove(uvdMarker)) {
        qWarning()<<"Direct waveform launch failed"<<status->text();
        return false;
    }
    // Missing waveform database must warn user to run in debug mode and offer one-click switch.
    QFile::remove(waveBase.filePath(dirs.first()+"/wave_tc_sanity_101.usdb"));
    p->findChild<QComboBox*>("mode")->setCurrentText("normal");
    bool sawMissingWaveDialog=false;
    QTimer::singleShot(100,[&]{
        if (auto* box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            sawMissingWaveDialog=box->objectName()=="missingWaveformDialog" &&
                                 box->informativeText().contains("debug");
            for (auto* b:box->buttons())
                if (b->text().contains("切换到 debug 模式")) { b->click(); return; }
            box->reject();
        }
    });
    fireUvd();
    if (!sawMissingWaveDialog || p->findChild<QComboBox*>("mode")->currentText()!="debug" ||
        QFile::exists(uvdMarker)) {
        qWarning()<<"Missing waveform debug reminder failed"<<sawMissingWaveDialog<<status->text();
        return false;
    }
    // Same on-disk registration after source edit: v4 allows direct replay without fingerprint block.
    QFile source(root+"/tb/tests/tc_sanity.sv");
    if (!source.open(QIODevice::Append) || source.write("\n// external change after original run\n")<=0) return false;
    source.close();
    window.openProject(root);
    if (!QTest::qWaitFor([&]{return !window.loading();},5000)) return false;
    window.selectPage(svut::desktop::Regression);
    const auto refreshed=window.findChild<QWidget*>("runPage");
    const auto rows=refreshed->findChild<QTreeWidget*>("results");
    rows->setCurrentItem(rows->topLevelItem(0));
    qputenv("PATH",fixture.path().toUtf8()+":"+original);
    const auto guarded=refreshed->findChild<QPushButton*>("debugSelected");
    if (guarded) guarded->click();
    qputenv("PATH",original);
    if (!QTest::qWaitFor([&]{return !window.loading();},5000) || !QFile::exists(launchMarker)) {
        qWarning()<<"Direct replay after edit failed"<<refreshed->findChild<QLabel*>("runStatus")->text();
        return false;
    }
    QFile::remove(launchMarker);
    return true;
}
#endif

bool checkNotice(const QString& root,bool draft,bool dirty,bool stale) {
    const QJsonObject gui{{"draft",draft},{"in_cond","in_valid"},{"instrs",QJsonArray{}},
                          {"cases",QJsonArray{}},{"stim",QJsonArray{}}};
    const QJsonObject meta{{"proto_snapshot",QJsonObject{{"in_cond",draft?"":"in_valid"},{"instrs",QJsonArray{}}}},
                           {"stim_snapshot",QJsonArray{}},{"cases_snapshot",QJsonArray{}}};
    bool ok=false;
    QTimer::singleShot(0,[&]{
        auto panel=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!panel) return;
        auto ack=panel->findChild<QCheckBox*>("ackDisk");
        auto start=panel->findChild<QPushButton*>("start");
        auto target=panel->findChild<QComboBox*>("target");
        auto mode=panel->findChild<QComboBox*>("mode");
        if(!target||!mode){panel->reject();return;}
        const bool pending=draft || dirty || stale;
        auto verify=[&](QString rule){
            QString text;
            for (auto label:panel->findChildren<QLabel*>())
                if (label->isVisible()) text+=label->text();
            return text.contains("磁盘 SV") && text.contains("运行时判定") &&
                   text.contains(rule) && !text.contains("已复用") &&
                   text.contains("有修改尚未回写")==(draft || dirty) &&
                   text.contains("采样")==draft &&
                   text.contains("外部变化")==stale &&
                   text.contains("已同步")==!pending && ack->isVisible()==pending &&
                   !ack->isChecked() && start->isEnabled()==!pending;
        };
        ok=verify("原生编译规则");
        if(!ux03_routes::runMode(panel,"sim")){ok=false;panel->reject();return;}
        ok=ok && verify("原生编译规则") && mode->findText("fast")<0;
        mode->setCurrentText("debug");
        ok=ok && verify("重新编译");
        mode->setCurrentText("coverage");
        ok=ok && verify("重新编译");
        if(!ux03_routes::runMode(panel,"regress")){ok=false;panel->reject();return;}
        ok=ok && verify("make regress");
        if (pending) {
            ack->click();
            ok=ok && start->isEnabled();
            ack->click();
            ok=ok && !start->isEnabled();
        }
        panel->reject();
    });
    svut::desktop::simulate(nullptr,root,{{"gui",gui},{"sync_meta",meta}},dirty,{},stale);
    if (!ok) qWarning()<<"run notice failed"<<draft<<dirty<<stale;
    return ok;
}

bool exercise(QDialog* panel,const QString& root) {
    const auto start=panel->findChild<QPushButton*>("start");
    const auto cancel=panel->findChild<QPushButton*>("cancel");
    const auto state=panel->findChild<QLabel*>("runStatus");
    const auto output=panel->findChild<QPlainTextEdit*>("console");
    const auto target=panel->findChild<QComboBox*>("target");
    if(!target)return false;
    const auto tc=panel->findChild<QComboBox*>("testcase");
    const auto wait=[&]{return QTest::qWaitFor([&]{return start->isEnabled();},6000);};
    auto ack=panel->findChild<QCheckBox*>("ackDisk");
    if (!ack->isVisible() || start->isEnabled()) return false;
    ack->click();
    tc->setCurrentText("bad;touch bad");
    start->click();
    if (!state->text().contains("TC") || !start->isEnabled()) return false;
    tc->setCurrentText("tc_unit");
    start->click();
    if (!wait() || !output->toPlainText().contains("tc_unit / 314 / 100 / 中文") ||
        !state->text().contains("完成")) return false;
    if(!ux03_routes::runMode(panel,"comp"))return false;
    start->click();
    if (!wait() || !state->text().contains("失败")) return false;
    if(!ux03_routes::runMode(panel,"regress"))return false;
    panel->findChild<QSpinBox*>("jobs")->setValue(3);
    panel->findChild<QLineEdit*>("cases")->setText("tc_a tc_b");
    panel->findChild<QLineEdit*>("seeds")->setText("11 22");
    start->click();
    if (!wait() || !output->toPlainText().contains("3 / tc_a tc_b / 11 22")) return false;
    panel->findChild<QPushButton*>("copyCommand")->click();
    if (!QApplication::clipboard()->text().contains("REGRESS_TCS=\"tc_a tc_b\"")) return false;
    auto results=panel->findChild<QTreeWidget*>("results");
    auto diag=panel->findChild<QTreeWidget*>("diagnostics");
    auto log=panel->findChild<QPlainTextEdit*>("evidence");
    if (results->topLevelItemCount()!=4 || results->topLevelItem(1)->text(2)!="FAIL") return false;
    results->setCurrentItem(results->topLevelItem(1));
    if (diag->topLevelItemCount()!=2 || diag->currentItem()!=diag->topLevelItem(0) ||
        diag->currentItem()->text(0)!="ALU  #7" || diag->currentItem()->text(1)!="dout" ||
        diag->currentItem()->text(2)!="42" || diag->currentItem()->text(3)!="41" ||
        !diag->currentItem()->text(4).contains("din=41") || !log->isVisible() ||
        log->textCursor().blockNumber()!=2) return false;
    const auto shots=qEnvironmentVariable("SVUT_G3_SHOTS");
    if (!shots.isEmpty()) {
        QTest::qWait(60);
        panel->grab().save(shots+"/regression.png");
        QListWidget nav;
        svut::desktop::styleStudio(panel,&nav,true,14);
        QTest::qWait(60);
        panel->grab().save(shots+"/dark.png");
        panel->resize(800,560);
        QTest::qWait(60);
        panel->grab().save(shots+"/small.png");
    }
    if (panel->findChild<QPushButton*>("source") || panel->findChild<QPushButton*>("report") ||
        panel->findChild<QPushButton*>("copyRunSeed")) return false;
    diag->setCurrentItem(diag->topLevelItem(1));
    auto filter=panel->findChild<QCheckBox*>("onlyDiff");
    filter->click();
    if (!diag->topLevelItem(1)->isHidden()) return false;
    results->setCurrentItem(results->topLevelItem(2));
    if (!log->toPlainText().contains("未找到") || diag->topLevelItemCount()) return false;
    panel->findChild<QPushButton*>("live")->click();
    if (!output->isVisible()) return false;
    if(!ux03_routes::runMode(panel,"report"))return false;
    QElapsedTimer elapsed;
    elapsed.start();
    start->click();
    if (!wait() || output->blockCount()>5000 || !output->toPlainText().contains("end-of-log") ||
        diag->topLevelItemCount()!=1 || results->topLevelItemCount()!=0) return false;
    qInfo()<<"30000 lines, elapsed ms"<<elapsed.elapsed()<<"blocks"<<output->blockCount();
    if(!ux03_routes::runMode(panel,"gui"))return false;
    start->click();
    if (!QTest::qWaitFor([&]{return output->toPlainText().contains("running-child");},5000))
        return false;
    panel->reject();
    if (!panel->isVisible() || !cancel->isEnabled()) return false;
    cancel->click();
    panel->reject();
    if (!panel->isVisible() || start->isEnabled()) return false;
    if (!wait() || !state->text().contains("已停止")) return false;
    QTest::qWait(1100);
    return !QFileInfo::exists(root+"/sim/survived") && !QFileInfo::exists(root+"/sim/bad");
}
}

int main(int argc,char** argv) {
    QTemporaryDir data;
    if (!data.isValid()) return 1;
#ifdef Q_OS_UNIX
    qputenv("XDG_DATA_HOME",QFile::encodeName(data.path()));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(data.path()));
    // Explicitly attempt the old local FULL request. A request is not
    // site authority, and must never promote the synthetic fixture.
    qputenv("SVUT_QUALIFICATION","FULL");qputenv("SVUT_SMOKE","0");qputenv("SVUT_STALE_REASON","");
#endif
    QApplication app(argc,argv);
    QTemporaryDir tmp;
    if (!tmp.isValid() || !QDir(tmp.path()).mkdir("sim")) return 1;
    for (bool draft:{false,true})
        for (bool dirty:{false,true})
            for (bool stale:{false,true})
                if (!checkNotice(tmp.path(),draft,dirty,stale)) return 1;
    if (!QDir(tmp.path()).mkpath("tb/env")) return 1;
    QFile source(tmp.filePath("tb/env/dut_rm.sv"));
    if (!source.open(QIODevice::WriteOnly)) return 1;
    source.write("class dut_rm;\n    logic expected;\nendclass\n");
    source.close();
    QFile file(tmp.filePath("sim/Makefile"));
    if (!file.open(QIODevice::WriteOnly)) return 1;
    file.write(R"make(all:
	@test -x "$(SVUT)"
	@echo "$(TC) / $(SEED) / $(TXN_NUM) / 中文"
comp:
	@exit 2
regress:
	@echo "$(REGRESS_JOBS) / $(REGRESS_TCS) / $(REGRESS_SEEDS)"
	@mkdir -p log
	@printf '%s\n' '  [SCB MISMATCH][ch=ALU] RM txn_id=7 (@ 42)' \
	'  Trigger Input Snapshot : { din=41 }' \
	'  [DIFF] dout | EXP: 42 | ACT: 41' \
	'Warning: ../tb/env/dut_rm.sv:2 check signal' >log/sim_tc_a_22.log
	@echo '  DUT: increment | UVS 回归开始 (WAVE=0, COV=1, JOBS=3, TASKS=4)'
	@echo '  tc_a         SEED=11      : PASS'
	@printf '  tc_a         SE'; sleep 0.06; echo 'ED=22      : FAIL'
	@echo '  tc_b         SEED=11      : ERROR'
	@echo '  tc_b         SEED=22      : UNCHECKED'
	@exit 1
report:
	@awk 'BEGIN {for(i=0;i<30000;i++) print "output",i}'
	@printf 'Warning: truncated log test\nend-of-log'
gui:
	@trap '' TERM; echo running-child; sleep 2; echo alive >survived
)make");
    file.close();
    bool ok=false;
    QTimer::singleShot(0,[&]{
        auto dialog=qobject_cast<QDialog*>(app.activeModalWidget());
        if (!dialog) { app.exit(1); return; }
        ok=exercise(dialog,tmp.path());
        if (!ok) qWarning()<<dialog->findChild<QPlainTextEdit*>("console")->toPlainText().right(500)
                           <<dialog->findChild<QLabel*>("runStatus")->text();
        dialog->done(0);
    });
    QJsonObject run{{"seed","314"},{"txn_num","100"}};
    svut::desktop::simulate(nullptr,tmp.path(),{{"gui",QJsonObject{{"run",run}}}},true);
    if (!ok || argc<2) return ok?0:1;
    const auto a=tmp.filePath("first"), b=tmp.filePath("second");
    for (const auto& root:{a,b}) {
        if (QProcess::execute(app.applicationDirPath()+"/svut",{"-f",app.arguments()[1],"-o",root})) { qWarning()<<"Run UI check failed at"<<__LINE__; return 1; }
    }
    QFile script(a+"/sim/Makefile");
    if (!script.open(QIODevice::WriteOnly)) { qWarning()<<"Run UI check failed at"<<__LINE__; return 1; }
    script.write("all:\n\t@printf '%s\\n' \"$$PWD\" '$(MAKEFILE_LIST)' '$(TC)' '$(MODE)' >> launch-count\n"
                 "\t@echo 'active-run'; sleep 0.2\n\t@echo '  [TB_TOP] SIMULATION FAIL  |  DUT: increment  |  TIME: 11'\n");
    script.close();
    svut::desktop::Window window;
    window.show();
    auto open=[&](QString root){
        window.openProject(root);
        return QTest::qWaitFor([&]{return !window.loading();},5000) && window.project()==root;
    };
    if (!open(a)) { qWarning()<<"Run UI check failed at"<<__LINE__; return 1; }
    if(!ux02_routes::nav(window,svut::desktop::Regression,3)) return 1;
    auto panel=window.findChild<QWidget*>("runPage");
    if (!panel || !panel->isVisible() || app.activeModalWidget()) { qWarning()<<"Run UI check failed at"<<__LINE__; return 1; }
    auto start=panel->findChild<QPushButton*>("start");
    auto tcCombo=panel->findChild<QComboBox*>("testcase");
    tcCombo->setCurrentText("tc_sanity");
    auto recipe=panel->findChild<QWidget*>("runRecipe");
    auto waveform=panel->findChild<QPushButton*>("waveform");
    auto folder=panel->findChild<QPushButton*>("folder");
    auto onlyDiff=panel->findChild<QCheckBox*>("onlyDiff");
    auto quickComp=panel->findChild<QPushButton*>("quickCompile");
    for (auto* b:panel->findChildren<QPushButton*>()) {
        if (b->text().contains("高级设置")) {
            qWarning()<<"高级设置 button must be removed from Run page"; return 1;
        }
    }
    if (!start->text().contains("启动仿真") || (recipe && recipe->isVisible()) ||
        !waveform || waveform->text()!="查看波形" || !folder || folder->text()!="打开日志" ||
        !onlyDiff || !onlyDiff->isVisible() || !quickComp ||
        panel->findChild<QCheckBox*>("confirmMakefile") ||
        panel->findChild<QPushButton*>("changeSettings")) {
        qWarning()<<"v4 Run UI controls mismatch"; return 1;
    }
    if (auto* targetCombo=panel->findChild<QComboBox*>("target")) {
        // The old two-card controls duplicated the start action. In UX03
        // these are choices only; switching either mode must not spawn make,
        // and the same actual start changes label to the selected action.
        const auto launches=[&]{
            int n=0;
            for(auto* b:panel->findChildren<QPushButton*>()){
                if(b->isVisible()&&(b==start||b->text().contains("启动仿真")||b->text().contains("启动回归")||b->text()=="按磁盘版本运行"))++n;
            }
            return n;
        };
        // The compact rail closes synchronously on mouse selection, but
        // its splitter applies the resulting geometry in queued Qt layout
        // events. Require a real visible Run viewport before clicking mode
        // (instead of scrolling its briefly zero-width parent).
        const auto visibleControl=[&](QPushButton* control){
            return QTest::qWaitFor([&]{
                if(panel->visibleRegion().isEmpty()||!control||!control->isVisible())return false;
                for(auto* up=control->parentWidget();up;up=up->parentWidget())
                    if(auto* scroll=qobject_cast<QScrollArea*>(up))scroll->ensureWidgetVisible(control,6,6);
                return ux02_routes::hit(control,control->rect().center());
            },2500);
        };
        if(targetCombo->isVisible()||!visibleControl(quickComp)||!ux03_routes::runMode(panel,"comp")||targetCombo->currentText()!="comp"||
           launches()!=1||!start->isVisible()||!start->text().contains("编译")||window.loading()||QFileInfo::exists(a+"/sim/launch-count")){
            qWarning()<<"only selected compile mode must offer one actual start, zero launches";return 1;
        }
        if(!visibleControl(panel->findChild<QPushButton*>("launchSingle"))||!ux03_routes::runMode(panel,"all")||targetCombo->currentText()!="all"||launches()!=1
            ||!start->text().contains("启动仿真")||!quickComp->isVisible()||window.loading()||QFileInfo::exists(a+"/sim/launch-count")){
            qWarning()<<"switch back to single mode, one launch action, zero processes";return 1;
        }
    }
    QTest::mouseClick(start,Qt::LeftButton);
    window.openProject(b);
    const bool guarded=!window.close() && window.project()==a && !start->isEnabled();
    if (!QTest::qWaitFor([&]{return start->isEnabled();},5000)) { qWarning()<<"Run UI check failed at"<<__LINE__; return 1; }
    auto results=panel->findChild<QTreeWidget*>("results");
    QFile invocation(a+"/sim/launch-count");
    if (!invocation.open(QIODevice::ReadOnly)) return 1;
    const auto performed=invocation.readAll().split('\n');
    ok=guarded && performed.size()==5 && performed.at(0)==QFile::encodeName(a+"/sim") &&
       (performed.at(1)=="Makefile" || performed.at(1)==QFile::encodeName(a+"/sim/Makefile")) &&
       performed.at(2)=="tc_sanity" &&
       performed.at(3)=="normal" && results->topLevelItemCount()==1 &&
       panel->findChild<QLabel*>("runStatus")->text().contains("未通过");
    if (ok) {
        results->setCurrentItem(results->topLevelItem(0));
        panel->findChild<QPushButton*>("runCase")->click();
    }
    if (!ok || window.currentPage()!=svut::desktop::Cases ||
        window.findChild<QTableView*>()->currentIndex().data().toString()!="tc_sanity") { qWarning()<<"Run UI check failed at"<<__LINE__; return 1; }
    for (int expected:{1,0}) {
        if (!expected && !open(b)) { qWarning()<<"Run UI check failed at"<<__LINE__; return 1; }
        if(!ux02_routes::nav(window,svut::desktop::Regression,3))return 1;
        auto next=window.findChild<QWidget*>("runPage");
        if (!next || !next->isVisible() || app.activeModalWidget()) { qWarning()<<"Run UI check failed at"<<__LINE__; return 1; }
        ok=next->findChild<QTreeWidget*>("results")->topLevelItemCount()==expected &&
           next->findChild<QPlainTextEdit*>("console")->toPlainText().contains("active-run")==bool(expected);
        if (!ok) { qWarning()<<"Run UI check failed at"<<__LINE__; return 1; }
    }
#ifdef Q_OS_UNIX
    if (!exerciseFrozenQueue(window,b)) { qWarning()<<"Run UI check failed at"<<__LINE__; return 1; }
#endif
    return 0;
}
