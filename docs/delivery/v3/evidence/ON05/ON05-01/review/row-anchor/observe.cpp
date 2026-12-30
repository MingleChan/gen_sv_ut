#include "gui/run_history.hpp"
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "ux02_visible_routes.hpp"
#include "history_visible_rows.hpp"
#include <QCryptographicHash>
#include <QTest>
#include <QtTest/qtestwheel.h>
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
    if (!control || !control->isVisible() || !control->isEnabled()) return false;
    if (!QTest::qWaitFor([&]{
        for (auto* p=control->parentWidget();p;p=p->parentWidget()) {
            if (auto* sc=qobject_cast<QScrollArea*>(p)) {
                const auto center=control->mapTo(sc->widget(),control->rect().center());
                sc->ensureVisible(center.x(),center.y(),5,control->height()/2+3);
            }
        }
        return ux02_routes::hit(control,control->rect().center());
    },2500)){
        qWarning()<<"history action not reachable"<<control->objectName()<<control->visibleRegion()<<control->rect();
        return false;
    }
    QTest::mouseClick(control,Qt::LeftButton,Qt::NoModifier,control->rect().center());
    return true;
}
bool pick(QTreeWidget* tree,int row) {
    return tree&&history_ui::pick(tree,tree->topLevelItem(row));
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
    // This legacy suite deliberately checks a 1320x780 desktop and later
    // shrinks the real window to 800x560. A default Qt offscreen 800x800
    // display would place the initial physical controls outside its screen.
    // Use a real virtual screen matching the wide fixture, not unchecked
    // direct widget activation. Explicit external screen configs stay intact.
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
        const auto config=temp.filePath("history-screen.json");
        CHECK(write(config,R"json({"synchronousWindowSystemEvents":true,"windowFrameMargins":false,"screens":[{"name":"S9","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json"));
        qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(config));
    }
    QApplication app(argc,argv);
    auto args=app.arguments();
    CHECK(args.size()==3);
    const auto a=temp.filePath("project-a"), b=temp.filePath("project-b");
    for (const auto& root:{a,b}) CHECK(QProcess::execute(args[1],{"-f",args[2],"-o",root})==0);
#ifdef Q_OS_UNIX
    const auto fakeMake=temp.filePath("bin/make");
    CHECK(write(fakeMake,R"sh(#!/bin/sh
case " $* " in
  *" -n "*) printf '%s\n' "$*" >> preflight-by-history; exit 91;;
esac
printf '%s\n' "$*" >> spawned-by-history
exit 91
)sh"));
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
    CHECK(ux02_routes::nav(w,History));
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

    auto* pool=QThreadPool::globalInstance();
    auto* area=board->findChild<QScrollArea*>("historyContentScroll");
    auto* inner=board->findChild<QScrollArea*>("runHistoryTaskScroll");
    auto* panel=board->findChild<QWidget*>("eventEvidencePanel");
    auto* first=btn("on05HistoryFirst");
    CHECK(area && panel && first && inner);
    QElapsedTimer clock;
    clock.start();
    const auto dump=[&](const char* tag){
        auto* v=tasks->viewport(); auto r=tasks->visualItemRect(tasks->currentItem());
        auto center=r.center(); auto vis=v->visibleRegion();
        auto m=v->mapTo(area->viewport(),center);
        qInfo().noquote()<<"ROW"<<clock.elapsed()<<tag
             <<"focus"<<(QApplication::focusWidget()?QApplication::focusWidget()->objectName():QString())
             <<"row"<<(tasks->currentItem()?tasks->currentItem()->text(1):QString())<<r
             <<"vp"<<v->rect()<<"vis"<<vis<<"hit"<<vis.contains(center)
             <<"inner"<<inner->verticalScrollBar()->value()<<"of"<<inner->verticalScrollBar()->maximum()
             <<"outer"<<area->verticalScrollBar()->value()<<"of"<<area->verticalScrollBar()->maximum()
             <<"center_in_outer"<<m<<"outer_dims"<<area->viewport()->size()
             <<"first"<<first->isVisible()<<first->height()
             <<"state"<<panel->property("eventState").toString()
             <<"identity"<<label("runHistoryTaskIdentity")->text().right(19);
    };
    QObject tempConnections;
    QObject::connect(&app,&QApplication::focusChanged,&tempConnections,[&](QWidget*,QWidget* now){
        qInfo().noquote()<<"FOCUS"<<clock.elapsed()<<(now?now->objectName():QString());});
    QObject::connect(area->verticalScrollBar(),&QScrollBar::valueChanged,&tempConnections,[&](int v){
        qInfo()<<"SCROLL"<<clock.elapsed()<<"outer"<<v;});
    QObject::connect(area->verticalScrollBar(),&QScrollBar::rangeChanged,&tempConnections,[&](int,int v){
        qInfo()<<"RANGE"<<clock.elapsed()<<"outer"<<v;});
    const auto block=qEnvironmentVariableIntValue("HOLD");
    const auto pause=qEnvironmentVariableIntValue("GAP");
    auto sem=std::make_shared<QSemaphore>();
    if(block){
        pool->setMaxThreadCount(1);
        auto ready=std::make_shared<QSemaphore>();
        pool->start([ready,sem]{ready->release();sem->tryAcquire(1,3500);});
        CHECK(ready->tryAcquire(1,500));
    }
    dump("start");
    CHECK(click(btn("runHistoryNextFailure")) && tasks->topLevelItemCount()==2001 &&
          tasks->currentItem() && tasks->currentItem()->text(1)=="02101" &&
          evidence->toPlainText()==QString::fromUtf8(log) &&
          evidence->textCursor().blockNumber()==0 && !evidence->extraSelections().isEmpty() &&
          label("runHistoryEvidenceStatus")->text().contains("已定位未通过"));
    if(!qEnvironmentVariableIsSet("ONCE")){
    dump("click1"); if(pause)QTest::qWait(pause);
    CHECK(click(btn("runHistoryNextFailure")) && tasks->currentItem()->text(1)=="02101" &&
          evidence->textCursor().blockNumber()==1 && !evidence->extraSelections().isEmpty() &&
          label("runHistoryEvidenceStatus")->text().contains("错误点 2/3"));
    dump("click2"); if(pause)QTest::qWait(pause);
    CHECK(click(btn("runHistoryNextFailure")) && tasks->currentItem()->text(1)=="02101" &&
          evidence->textCursor().blockNumber()==2 && !evidence->extraSelections().isEmpty());

    }
    dump("click3");
    if(qEnvironmentVariableIsSet("MANUAL")){
        CHECK(block);
        auto* bar=area->verticalScrollBar();
        CHECK(QTest::qWaitFor([&]{
            return panel->property("eventState")=="loading" && bar->maximum()>200 &&
                bar->value()>180 && tasks->viewport()->visibleRegion().contains(tasks->visualItemRect(tasks->currentItem()).center());
        },900));
        dump("before-wheel");
        auto center=bar->rect().center();
        CHECK(bar->isVisible() && ux02_routes::hit(bar,center));
        QTest::wheelEvent(w.windowHandle(),bar->mapTo(&w,center),QPoint(0,600));
        QTest::qWait(50);
        const int keep=bar->value();
        dump("after-wheel");
        CHECK(keep<90&&panel->property("eventState")=="loading");
        sem->release();
        CHECK(QTest::qWaitFor([&]{return panel->property("eventState")=="legacy" && first->isVisible();},1000));
        QTest::qWait(260);
        dump("after-load");
        CHECK(bar->value()==keep && tasks->currentItem()->text(1)=="02101");
        CHECK(click(btn("runHistoryNextFailure")));
        CHECK(QTest::qWaitFor([&]{
            return tasks->viewport()->visibleRegion().contains(tasks->visualItemRect(tasks->currentItem()).center());
        },1200));
        QTest::qWait(100);
        dump("explicit-reveal");
        CHECK(tasks->currentItem()->text(1)=="02101" && tasks->viewport()->visibleRegion().contains(tasks->visualItemRect(tasks->currentItem()).center()));
        return 0;
    }
    if(block)QTimer::singleShot(block,&tempConnections,[&]{dump("pre-release");sem->release();});
    for(int t:{0,5,20,50,100,140,220,400,1100})
        QTimer::singleShot(t,&tempConnections,[&]{dump("timer");});
    if(qEnvironmentVariableIsSet("SETTLE"))QTest::qWait(420);
    const bool passed=QTest::qWaitFor([&]{
        return tasks->viewport()->visibleRegion().contains(tasks->visualItemRect(tasks->currentItem()).center());
    },1200);
    dump("final");
    if(qEnvironmentVariableIsSet("SHOT"))w.grab().save(qEnvironmentVariable("SHOT"));
    if(!passed){
        CHECK(click(btn("runHistoryNextFailure")));
        QTest::qWait(100);
        dump("one-more-click");
        return 1;
    }
    return 0;
}
