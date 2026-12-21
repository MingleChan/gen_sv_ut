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
    CHECK(value(records,0,"用例数")=="1" && value(records,0,"任务数")=="2001" &&
          value(records,0,"通过")=="2000" && value(records,0,"未通过")=="1" && value(records,0,"停止")=="0");
    CHECK(tasks->topLevelItemCount()==2000 && label("runHistoryTaskCount")->text().contains("2000 / 2001"));
    auto* comparison=tree("historyComparison");
    CHECK(comparison && comparison->topLevelItemCount()==0);
    CHECK(click(btn("runHistoryNextFailure")) && tasks->topLevelItemCount()==2001 &&
          tasks->currentItem() && tasks->currentItem()->text(1)=="02101" &&
          evidence->toPlainText()==QString::fromUtf8(log));
    CHECK(QTest::qWaitFor([&]{
        return tasks->viewport()->visibleRegion().contains(tasks->visualItemRect(tasks->currentItem()).center());
    },1200));
    CHECK(pick(records,1) && pick(records,0) && tasks->topLevelItemCount()==2000);
    CHECK(click(btn("runHistoryMoreTasks")) && tasks->topLevelItemCount()==2001);
    CHECK(pick(tasks,2000) && tasks->currentItem()->text(1)=="02101" &&
          tasks->currentItem()->text(2)=="失败" && evidence->toPlainText()==QString::fromUtf8(log));
    CHECK(btn("runHistorySample")->isEnabled() && btn("runHistoryStageRetry")->isEnabled() &&
          !btn("runHistoryWave")->isEnabled());
    CHECK(click(btn("runHistorySample")) && evidence->textCursor().blockNumber()==1 &&
          evidence->textCursor().selectedText().contains("sample=37"));
    CHECK(!evidence->toPlainText().contains("wrong newer"));

    const auto screenshots=qEnvironmentVariable("SVUT_HISTORY_UI_SHOTS");
    if (!screenshots.isEmpty()) CHECK(w.grab().save(screenshots+"/run-history-sample-37.png"));
    CHECK(pick(tasks,0) && evidence->toPlainText()=="the exact first task log\n");
    CHECK(!btn("runHistorySample")->isEnabled());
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
    w.resize(800,560);
    QTest::qWait(60);
    CHECK(w.size()==QSize(800,560) && records->isVisible() && compare->isVisible());
    if (!screenshots.isEmpty()) CHECK(w.grab().save(screenshots+"/run-history-compact.png"));
    w.openProject(b);
    CHECK(QTest::qWaitFor([&]{return !w.loading() && w.project()==b;},10000));
    w.selectPage(History);
    CHECK(w.findChild<QTreeWidget*>("runHistoryList")->topLevelItemCount()==0);
    qInfo()<<"S9 UI: 33 records, bad record, 2001 tasks, exact pair, verified sample/mutation, staged no-launch retry, 2002 compare rows and project isolation";
}
