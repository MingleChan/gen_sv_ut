#include "gui/run_history.hpp"
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QCryptographicHash>
#include <QTest>
#include <QtWidgets>

using namespace svut::desktop;
#define CHECK(c) do {if (!(c)) {qCritical()<<__LINE__<<#c;return 1;}} while (false)

namespace {
bool write(const QString& path,const QByteArray& bytes) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size();
}
QString id(int n) {
    return QString("12345678-1234-1234-1234-%1").arg(n,12,10,QLatin1Char('0'));
}
RunHistoryEntry record(int n,const QString& at,bool large=false,bool failed=false) {
    RunHistoryEntry e;
    auto& req=e.summary.request;
    req.runId=id(n);
    req.target=large?"regress":"comp";
    req.kind=large?RunKind::Regression:RunKind::Tool;
    req.requestedJobs=large?2:0;
    req.effectiveJobs=req.requestedJobs;
    req.transactions=large?"7":QString();
    e.at=at;
    e.state=failed?"执行失败":"执行完成";
    e.summary.process=failed?ProcessDisposition::Nonzero:ProcessDisposition::Success;
    e.summary.elapsedMs=97;
    e.exitCode=failed?2:0;
    e.tail="console excerpt";
    auto& c=e.summary.counts;
    c.applicable=c.collected=large;
    if (large) {
        for (int i=0;i<=2000;++i) {
            RunPair pair{QString("tc_add_smoke"),QString("%1").arg(i+101,5,10,QLatin1Char('0'))};
            if (i==0 && !failed) pair.second="101"; // Exact raw seed identity, not normalized numeric equality.
            e.summary.tasks.append({pair,failed && i==2000?TaskState::Failed:TaskState::Passed,true,1});
            req.pairs.append(pair);
        }
        c.tasks=c.completed=c.passed=2001;
        if (failed) {--c.passed;++c.unpassed;}
    }
    return e;
}
bool click(QWidget* control) {
    if (!control || !control->isVisible() || !control->isEnabled() || control->width()<1) return false;
    QTest::mouseClick(control,Qt::LeftButton,Qt::NoModifier,control->rect().center());
    return true;
}
bool pick(QTreeWidget* tree,int row) {
    auto* item=tree?tree->topLevelItem(row):nullptr;
    if (!item || !tree->isVisible()) return false;
    tree->scrollToItem(item,QAbstractItemView::PositionAtCenter);
    QTest::qWait(25);
    const auto hit=tree->visualItemRect(item).intersected(tree->viewport()->rect());
    if (hit.isEmpty() || tree->itemAt(hit.center())!=item) return false;
    QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::NoModifier,hit.center());
    return tree->currentItem()==item;
}
QString value(QTreeWidget* tree,int row,const QString& column) {
    if (auto* item=tree->topLevelItem(row))
        for(int c=0;c<tree->columnCount();++c)
            if(tree->headerItem()->text(c)==column) return item->text(c);
    return {};
}
}

int main(int argc,char** argv) {
    QTemporaryDir temp;
    CHECK(temp.isValid());
    qputenv("XDG_DATA_HOME",QFile::encodeName(temp.filePath("appdata")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(temp.filePath("config")));
    qputenv("APPDATA",QFile::encodeName(temp.filePath("appdata")));
    qputenv("LOCALAPPDATA",QFile::encodeName(temp.filePath("appdata")));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    for (auto format:{QSettings::IniFormat,QSettings::NativeFormat}) {
        QSettings::setPath(format,QSettings::UserScope,temp.filePath("settings/user"));
        QSettings::setPath(format,QSettings::SystemScope,temp.filePath("settings/system"));
    }
    QApplication app(argc,argv);
    auto args=app.arguments();
    CHECK(args.size()==3);
    const auto a=temp.filePath("project-a"), b=temp.filePath("project-b");
    for (const auto& root:{a,b}) CHECK(QProcess::execute(args[1],{"-f",args[2],"-o",root})==0);
#ifdef Q_OS_UNIX
    const auto fakeMake=temp.filePath("bin/make");
    CHECK(write(fakeMake,"#!/bin/sh\nprintf launched > spawned-by-history\nexit 91\n"));
    CHECK(QFile::setPermissions(fakeMake,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
    qputenv("PATH",QFile::encodeName(QFileInfo(fakeMake).absolutePath())+':'+qgetenv("PATH"));
#endif
    const auto key=QCryptographicHash::hash(QFileInfo(a).canonicalFilePath().toUtf8(),QCryptographicHash::Sha256).toHex();
    const auto dataDir=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/runs/"+QString::fromLatin1(key);
    for (int n=1;n<=31;++n) {
        auto old=record(n,QString("2026-12-01T00:00:%1.000Z").arg(n,2,10,QLatin1Char('0')));
        CHECK(persistRunHistory(a,old));
    }
    const auto old=record(32,"2026-12-20T01:00:00Z",true);
    auto latest=record(33,"2026-12-20T02:00:00Z",true,true);
    latest.proof.directory="run-"+latest.summary.request.runId;
    const auto rel=latest.proof.directory+"/sim_tc_add_smoke_02101.log";
    const auto originalPath=a+"/sim/log/"+rel;
    const auto firstRel=latest.proof.directory+"/sim_tc_add_smoke_00101.log";
    const QByteArray log="[SCB MISMATCH][ch=ALU] RM txn_id=7 out_seq=4 (matched)\n"
        "[SVUT_FAIL_V1] tc=tc_add_smoke seed=02101 ch=ALU epoch=1 sample=37 out_seq=4\n"
        "[DIFF] dout | EXP: 42 | ACT: 41\n";
    CHECK(write(originalPath,log));
    latest.proof.logs.insert(rel,QCryptographicHash::hash(log,QCryptographicHash::Sha256));
    CHECK(write(a+"/sim/log/"+firstRel,"the exact first task log\n"));
    latest.proof.logs.insert(firstRel,QCryptographicHash::hash("the exact first task log\n",QCryptographicHash::Sha256));
    CHECK(write(a+"/sim/log/sim_tc_add_smoke_02101.log","wrong newer same-named log"));
    CHECK(persistRunHistory(a,old) && persistRunHistory(a,latest));
    CHECK(write(dataDir+"/bad.json","not a JSON document"));

    Window w;
    w.resize(1320,780);
    w.show();
    w.openProject(a);
    CHECK(QTest::qWaitFor([&]{return !w.loading() && w.project()==a;},10000));
    w.selectPage(History);
    QTest::qWait(65);
    auto* board=w.findChild<QWidget*>("runHistory");
    CHECK(board && board->isVisible());
    const auto btn=[&](const char* name){return board->findChild<QPushButton*>(name);};
    const auto label=[&](const char* name){return board->findChild<QLabel*>(name);};
    const auto tree=[&](const char* name){return board->findChild<QTreeWidget*>(name);};
    auto* records=tree("runHistoryList");
    auto* tasks=tree("runHistoryTasks");
    auto* evidence=board->findChild<QPlainTextEdit*>("runHistoryEvidence");
    CHECK(records && tasks && evidence && records->topLevelItemCount()==32);
    CHECK(label("runHistoryCount")->text().contains("32 / 33") && label("runHistoryScope")->text().contains("跳过 1 条"));
    CHECK(click(btn("runHistoryMore")) && records->topLevelItemCount()==33);
    CHECK(label("runHistoryCount")->text().contains("33 / 33") && pick(records,0));
    // The original legacy archive asserted 2000 PASS rows without site
    // authority. Preserve the claim, but the actual current table cannot
    // report them as verified successes. The sole declared failure remains
    // the first-error target rather than 2000 downgraded positives.
    const auto loaded=readRunHistory(a);
    CHECK(!loaded.entries.isEmpty()&&loaded.entries.front().summary.request.runId==latest.summary.request.runId);
    const auto& archived=loaded.entries.front().summary;
    CHECK(archived.recordedCounts&&archived.recordedCounts->passed==2000&&archived.recordedCounts->unpassed==1&&
          archived.counts.passed==0&&archived.counts.unpassed==2001&&archived.counts.unchecked==2000&&
          archived.tasks.front().recordedState==TaskState::Passed&&archived.tasks.front().state==TaskState::Unchecked);
    CHECK(value(records,0,"用例数")=="1" && value(records,0,"任务数")=="2001" &&
          value(records,0,"通过")=="0" && value(records,0,"未通过")=="2001" && value(records,0,"停止")=="0");
    // The current display explicitly distinguishes a historical formal-pass
    // declaration from the unverified effective state; do not accept an
    // ambiguous bare "通过" row or promote the old archive.
    CHECK(value(tasks,0,"任务状态")==QStringLiteral("原判 正式通过 · 当前 未校验"));
    CHECK(tasks->topLevelItemCount()==2000 && label("runHistoryTaskCount")->text().contains("2000 / 2001"));
    auto* comparison=tree("historyComparison");
    CHECK(comparison && comparison->topLevelItemCount()==0);
    CHECK(click(btn("runHistoryNextFailure")) && tasks->topLevelItemCount()==2001 &&
          tasks->currentItem() && tasks->currentItem()->text(1)=="02101" &&
          evidence->toPlainText()==QString::fromUtf8(log) &&
          evidence->textCursor().blockNumber()==0 && !evidence->extraSelections().isEmpty() &&
          label("runHistoryEvidenceStatus")->text().contains("已定位未通过"));
    CHECK(click(btn("runHistoryNextFailure")) && tasks->currentItem()->text(1)=="02101" &&
          evidence->textCursor().blockNumber()==1 && !evidence->extraSelections().isEmpty() &&
          label("runHistoryEvidenceStatus")->text().contains("错误点 2/3"));
    CHECK(click(btn("runHistoryNextFailure")) && tasks->currentItem()->text(1)=="02101" &&
          evidence->textCursor().blockNumber()==2 && !evidence->extraSelections().isEmpty());
    CHECK(QTest::qWaitFor([&]{
        return tasks->viewport()->visibleRegion().contains(tasks->visualItemRect(tasks->currentItem()).center());
    },1200));
    CHECK(pick(records,1) && pick(records,0) && tasks->topLevelItemCount()==2000);
    CHECK(click(btn("runHistoryMoreTasks")) && tasks->topLevelItemCount()==2001);
    CHECK(pick(tasks,2000) && tasks->currentItem()->text(1)=="02101" &&
          tasks->currentItem()->text(2)=="失败" && evidence->toPlainText()==QString::fromUtf8(log));
    CHECK(!btn("runHistorySample") && btn("runHistoryStageRetry")->isEnabled() &&
          !btn("runHistoryWave")->isEnabled());
    CHECK(!evidence->toPlainText().contains("wrong newer"));
    CHECK(!btn("runHistoryStageExact")->isEnabled() && btn("runHistoryStageExact")->toolTip().contains("指纹"));
    // The real History route opens a local, unapproved reviewer for exactly
    // the selected raw seed. A different selected task invalidates it.
    auto* bundle=board->findChild<QWidget*>("runHistoryEvidenceBundle");
    auto* bundleButton=btn("runHistoryExportEvidence");
    CHECK(bundle && !bundle->isVisible() && bundleButton && bundleButton->isEnabled());
    CHECK(click(bundleButton));
    CHECK(QTest::qWaitFor([&]{return bundle->isVisible();},1200));
    auto* bundleGrade=bundle->findChild<QComboBox*>("evidenceGrade");
    auto* bundleWrite=bundle->findChild<QPushButton*>("evidenceExport");
    CHECK(bundleGrade && bundleGrade->currentData()=="diagnostic" && bundleWrite && !bundleWrite->isEnabled());
    if(const auto shot=qEnvironmentVariable("SVUT_HISTORY_UI_SHOTS");!shot.isEmpty()) CHECK(w.grab().save(shot+"/run-history-evidence-bundle.png"));
    auto* evidenceTabs=board->findChild<QTabWidget*>("runHistoryTabs");
    CHECK(evidenceTabs && evidenceTabs->currentIndex()==4);
    QTest::mouseClick(evidenceTabs->tabBar(),Qt::LeftButton,Qt::NoModifier,evidenceTabs->tabBar()->tabRect(0).center());
    QTest::qWait(60);
    if(auto* sc=board->findChild<QScrollArea*>("runHistoryTaskScroll")) sc->ensureWidgetVisible(tasks,2,2);
    CHECK(pick(tasks,0) && !bundle->isVisible() && !bundleWrite->isEnabled());
    QTest::qWait(80); // the hidden reviewer releases the split layout asynchronously
    if(auto* sc=board->findChild<QScrollArea*>("runHistoryTaskScroll")) sc->ensureWidgetVisible(tasks,2,2);
    CHECK(pick(tasks,2000));

    const auto screenshots=qEnvironmentVariable("SVUT_HISTORY_UI_SHOTS");
    if (!screenshots.isEmpty()) CHECK(w.grab().save(screenshots+"/run-history-sample-37.png"));
    CHECK(pick(tasks,0) && evidence->toPlainText()=="the exact first task log\n");
    CHECK(!evidence->toPlainText().contains("sample=37"));
    // Make the first task's present file incompatible with its saved fingerprint.
    CHECK(write(a+"/sim/log/"+firstRel,"changed after producing run\n"));
    CHECK(pick(tasks,2000) && pick(tasks,0));
    CHECK(evidence->toPlainText().isEmpty() && !btn("runHistoryOpenLog")->isEnabled());
    CHECK(label("runHistoryEvidenceStatus")->text().contains("已变化"));
    CHECK(pick(tasks,2000) && click(btn("runHistoryStageRetry")));
    const auto* panel=w.findChild<QWidget*>("runPage");
    auto* seed=panel?panel->findChild<QLineEdit*>("seed"):nullptr;
    CHECK(w.currentPage()==Regression && seed && seed->text()=="02101" && !w.loading());
    QTest::qWait(60);
    CHECK(!QFileInfo::exists(a+"/sim/spawned-by-history") && !QFileInfo::exists(a+"/spawned-by-history"));

    w.selectPage(History);
    QTest::qWait(45);
    auto* tabs=board->findChild<QTabWidget*>("runHistoryTabs");
    CHECK(tabs);
    QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,Qt::NoModifier,tabs->tabBar()->tabRect(1).center());
    auto* compare=tree("historyComparison");
    const auto summary=label("runHistoryCompareSummary")->text();
    CHECK(compare && compare->isVisible() && compare->topLevelItemCount()==2000 &&
          summary.contains(id(32)) && summary.contains(id(33)) && summary.contains("变化 1") &&
          summary.contains("新增 1") && summary.contains("缺失 1"));
    CHECK(click(btn("runHistoryMoreCompare")) && compare->topLevelItemCount()==2002);
    CHECK(value(compare,0,"变化")=="新增" && value(compare,2000,"变化")=="状态变化" &&
          value(compare,2001,"原始种子")=="101" && value(compare,2001,"变化")=="缺失");
    if (!screenshots.isEmpty()) CHECK(w.grab().save(screenshots+"/run-history-full-compare.png"));

    // Verify a debug run with a real UVS *.ddb directory enables 波形路径 and copies it on click.
    {
        RunHistoryEntry debugRun;
        debugRun.at="2026-12-20T03:00:00.000Z";
        debugRun.state="执行失败";
        debugRun.exitCode=1;
        debugRun.tail="debug excerpt";
        auto& req=debugRun.summary.request;
        req.runId=id(34);
        req.kind=RunKind::Single;
        req.target="sim";
        req.testcase="tc_add_smoke";
        req.seed="777";
        req.transactions="100";
        req.requestedJobs=req.effectiveJobs=1;
        req.pairs={{"tc_add_smoke","777"}};
        debugRun.summary.tasks={{{"tc_add_smoke","777"},TaskState::Failed,true,4}};
        debugRun.summary.counts={1,1,0,1,0,0,0,0,0,true,true};
        debugRun.summary.process=ProcessDisposition::Nonzero;
        debugRun.proof.directory="run-"+req.runId;
        const auto dLogRel=debugRun.proof.directory+"/sim_tc_add_smoke_777.log";
        const auto dWavePath=a+"/sim/wave/"+debugRun.proof.directory+"/wave_tc_add_smoke_777.usdb";
        const QByteArray dLog="UVS header line 1\nUVS info line 2\n[SCB MISMATCH] exp=1 act=2\n[DIFF] dout | EXP: 1 | ACT: 2\n";
        CHECK(write(a+"/sim/log/"+dLogRel,dLog));
        CHECK(write(a+"/sim/uvs.ddb/design.bin","real uvs ddb payload"));
        CHECK(write(dWavePath,"real usdb waveform data"));
        debugRun.proof.logs.insert(dLogRel,QCryptographicHash::hash(dLog,QCryptographicHash::Sha256));
        debugRun.proof.database=computeSimDatabaseFingerprint(a+"/sim");
        CHECK(!debugRun.proof.database.isEmpty());
        debugRun.proof.waves.insert(debugRun.proof.directory+"/tc_add_smoke/777",computeWaveFingerprint(dWavePath));
        CHECK(persistRunHistory(a,debugRun));

        CHECK(click(btn("runHistoryRefresh")));
        QTest::qWait(40);
        CHECK(pick(records,0));
        tabs->setCurrentIndex(0);
        QTest::qWait(30);
        CHECK(click(btn("runHistoryNextFailure")) && tasks->currentItem() &&
              tasks->currentItem()->text(1)=="777" &&
              evidence->textCursor().blockNumber()==2 && !evidence->extraSelections().isEmpty());
        CHECK(btn("runHistoryWave")->isEnabled());
        CHECK(click(btn("runHistoryWave")));
        CHECK(QApplication::clipboard()->text()==QFileInfo(dWavePath).canonicalFilePath());
        CHECK(label("runHistoryEvidenceStatus")->text().contains("已复制波形路径"));
    }

#ifdef Q_OS_UNIX
    // R03: no executable is launched during inspection. A fixture make records
    // the eventual request and returns 91, so this is a UI contract, not UVS.
    const auto fakeUvs=temp.filePath("bin/uvs");
    CHECK(write(fakeUvs,"#!/bin/sh\nexit 92\n"));
    CHECK(QFile::setPermissions(fakeUvs,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
    for (const auto key:{"DEFINES","MAKEFLAGS","GNUMAKEFLAGS","MFLAGS","MAKEFILES","SKIP_COMP"}) qunsetenv(key);
    RunHistoryEntry failure;
    failure.at="2025-10-21T09:30:00.000Z";
    failure.state="执行失败";
    failure.command="touch MUST_NOT_EXECUTE";
    failure.exitCode=1;
    auto& request=failure.summary.request;
    request.kind=RunKind::Single;
    request.runId=id(35);
    request.target="all";
    request.testcase="tc_sanity";
    request.transactions="17";
    request.seed="007";
    request.pairs={{request.testcase,request.seed}};
    request.requestedJobs=request.effectiveJobs=1;
    failure.summary.process=ProcessDisposition::Nonzero;
    failure.summary.tasks={{request.pairs.first(),TaskState::Failed,true,4}};
    failure.summary.counts={1,1,0,1,0,0,0,0,0,true,true};
    failure.source=captureSource(a,runProfile("normal",false,false));
    if (!failure.source.usable()) qWarning()<<failure.source.problem;
    CHECK(failure.source.usable());
    const auto listPath=a+"/rtl/rtl.f";
    QFile list(listPath);
    CHECK(list.open(QIODevice::ReadOnly));
    const auto originalList=list.readAll();
    list.close();
    CHECK(write(listPath,originalList+"\n+define+W=7\n"));
    CHECK(!failure.source.difference(captureSource(a,failure.source.profile)).isEmpty());
    CHECK(write(listPath,originalList));
    CHECK(failure.source.difference(captureSource(a,failure.source.profile)).isEmpty());
    failure.at=QDateTime::currentDateTimeUtc().addDays(5000).toString(Qt::ISODateWithMs);
    CHECK(persistRunHistory(a,failure));
    tabs->setCurrentIndex(0);
    auto chooseFailure=[&] {
        return click(btn("runHistoryRefresh")) && pick(records,0) && pick(tasks,0)
            && tasks->currentItem()->text(1)=="007";
    };
    CHECK(chooseFailure());
    CHECK(btn("runHistoryStageExact")->isEnabled());
    qputenv("DEFINES","W=7");
    CHECK(chooseFailure());
    CHECK(!btn("runHistoryStageExact")->isEnabled() && btn("runHistoryStageExact")->toolTip().contains("宏"));
    qunsetenv("DEFINES");
    CHECK(chooseFailure() && click(btn("runHistoryStageExact")));
    auto* start=panel->findChild<QPushButton*>("start");
    const auto* runStatus=panel->findChild<QLabel*>("runStatus");
    const auto* intent=panel->findChild<QLabel*>("runHistoryIntent");
    CHECK(start && start->isEnabled() && seed->text()=="007" && intent && intent->text().contains("原样复现"));
    qputenv("DEFINES","ALTERED");
    start->click();
    CHECK(runStatus && runStatus->text().contains("阻止") && !QFileInfo::exists(a+"/sim/spawned-by-history"));
    qunsetenv("DEFINES");
    start->click();
    CHECK(QTest::qWaitFor([&]{return start->isEnabled() && QFileInfo::exists(a+"/sim/spawned-by-history");},8000));
    auto child=[&](QString kind) {
        const auto stored=readRunHistory(a);
        for (const auto& entry:stored.entries) {
            const auto& req=entry.summary.request;
            if (req.parentRun==id(35) && req.runId!=id(35) && entry.retryMode==kind &&
                req.testcase=="tc_sanity" && req.seed=="007" && req.transactions=="17")
                return entry.retryDifference;
        }
        return QString{};
    };
    CHECK(child("原样复现")=="输入已核对");
    qputenv("DEFINES","W=9");
    w.selectPage(History);
    CHECK(chooseFailure() && click(btn("runHistoryStageRetry")));
    CHECK(intent->text().contains("宏") && intent->text().contains("当前工程重跑"));
    start->click();
    CHECK(QTest::qWaitFor([&]{return start->isEnabled() && child("当前工程重跑").contains("宏");},8000));
    CHECK(!QFileInfo::exists(a+"/sim/MUST_NOT_EXECUTE") && !QFileInfo::exists(a+"/MUST_NOT_EXECUTE"));
    qunsetenv("DEFINES");
    w.selectPage(History);
    CHECK(chooseFailure() && tasks->currentItem()->text(2)=="失败");
    qInfo()<<"R03 original vs current, stale macro, changed filelist, launch guard, parent/child, preserved failure PASS";
#endif
    w.resize(800,560);
    QTest::qWait(60);
    CHECK(w.size()==QSize(800,560) && records->isVisible());
    if (!screenshots.isEmpty()) CHECK(w.grab().save(screenshots+"/run-history-compact.png"));
    w.openProject(b);
    CHECK(QTest::qWaitFor([&]{return !w.loading() && w.project()==b;},10000));
    w.selectPage(History);
    CHECK(w.findChild<QTreeWidget*>("runHistoryList")->topLevelItemCount()==0);
    qInfo()<<"S9 UI: 34 records, bad record, 2001 tasks, exact pair, failure-line jump/cycle, *.ddb wave path copy, staged no-launch retry, 2002 compare rows and project isolation";
}
