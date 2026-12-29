#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/run_history.hpp"
#include "gui/diagnostics.hpp"
#include "gui/event_values.hpp"
#include "event_timeline_fixture.hpp"
#include <QCryptographicHash>
#include <QTest>
#include <QtWidgets>
using namespace svut::desktop;
#define CHECK(c) do{if(!(c))qFatal("D04 actual paths line %d: %s",__LINE__,#c);}while(false)

namespace {
QString runId(int n){return QString("9dfe2519-909d-4ef8-9ad0-%1").arg(n,12,10,QLatin1Char('0'));}
void write(const QString& file,const QByteArray& bytes){
    CHECK(QDir().mkpath(QFileInfo(file).absolutePath()));
    QFile out(file);CHECK(out.open(QIODevice::WriteOnly));CHECK(out.write(bytes)==bytes.size());
}
QByteArray archiveLog(const QString& run,const QString& seed){
    auto rows=timeline_fixture::rows();
    for(auto& e:rows){e["run_id"]=run.toStdString();e["task_id"]=("tc_sanity_"+seed).toStdString();}
    // Controlled transport fixture, not a claim of EDA/signoff. Retain V1
    // legacy diagnostic so existing run/history failure views also populate.
    return QByteArray("[DIFF] out | EXP: 5 | ACT: 4\n")+QByteArray::fromStdString(timeline_fixture::stream(rows));
}
QString relative(const QString& run,const QString& seed){return "run-"+run+"/sim_tc_sanity_"+seed+".log";}
void history(const QString& root,int id,const QString& seed){
    auto run=runId(id);auto log=archiveLog(run,seed);auto rel=relative(run,seed);
    write(root+"/sim/log/"+rel,log);
    RunHistoryEntry e;e.at=QString("2026-12-28T01:00:0%1Z").arg(id);e.state="测试证据";e.exitCode=1;
    auto& req=e.summary.request;req.runId=run;req.target="sim";req.kind=RunKind::Single;
    req.testcase="tc_sanity";req.seed=seed;req.transactions="1";req.requestedJobs=req.effectiveJobs=1;
    req.pairs={{req.testcase,seed}};e.summary.tasks={{{req.testcase,seed},TaskState::Failed,true,4}};
    e.summary.counts.tasks=e.summary.counts.completed=e.summary.counts.unpassed=e.summary.counts.failed=1;
    e.summary.counts.collected=e.summary.counts.applicable=true;e.summary.process=ProcessDisposition::Nonzero;
    e.proof.directory="run-"+run;e.proof.logs.insert(rel,QCryptographicHash::hash(log,QCryptographicHash::Sha256));
    CHECK(persistRunHistory(root,e));
}
void visible(QWidget* w){
    CHECK(w);for(auto p=w->parentWidget();p;p=p->parentWidget())
        if(auto scroll=qobject_cast<QScrollArea*>(p))scroll->ensureWidgetVisible(w,16,16);
    QTest::qWait(30);CHECK(w->isVisible()&&w->isEnabled()&&w->width()>0&&w->height()>0);
}
void click(QWidget* w){visible(w);QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,w->rect().center());}
void pick(QTreeWidget* tree,int row){
    CHECK(tree&&tree->topLevelItem(row));auto item=tree->topLevelItem(row);visible(tree);
    tree->scrollToItem(item,QAbstractItemView::PositionAtCenter);QTest::qWait(20);
    const auto actual=tree->visualItemRect(item).intersected(tree->viewport()->rect());
    CHECK(!actual.isEmpty()&&tree->itemAt(actual.center())==item);
    QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::NoModifier,actual.center());CHECK(tree->currentItem()==item);
}
void firstAndCheck(QWidget* owner,const QString& run,const QString& seed){
    CHECK(owner);auto panel=owner->findChild<QWidget*>("eventEvidencePanel");CHECK(panel);
    CHECK(QTest::qWaitFor([&]{return panel->property("eventState").toString()=="ready"&&panel->property("eventRunId").toString()==run&&panel->property("eventTaskId").toString()=="tc_sanity_"+seed;},5000));
    CHECK(panel->property("eventOriginalVerified").toBool());
    auto* first=panel->findChild<QPushButton*>("eventTimelineFirst");click(first);
    auto* table=panel->findChild<QTableView*>("eventTimelineTable");
    auto* record=panel->findChild<QPlainTextEdit*>("eventTimelineRecord");CHECK(table&&record&&table->isVisible());
    auto ix=table->currentIndex();CHECK(ix.isValid()&&ix.data(Qt::UserRole).toULongLong()==4);
    auto actual=timeline_fixture::J::parse(record->toPlainText().toStdString());
    CHECK(actual.at("run_id").get<std::string>()==run.toStdString()&&actual.at("task_id").get<std::string>()==("tc_sanity_"+seed).toStdString());
    CHECK(actual.at("event_seq")==4u&&actual.at("sim_time_fs")=="9007199254740993"&&actual.at("result")=="DIFF");
    // The same actual selected source Event must feed the production D03
    // viewer in both History and Run. Never reconstruct bits from the table.
    auto* values=dynamic_cast<EventValuePanel*>(panel->findChild<QWidget*>("eventValuePanel"));
    auto* valueToggle=panel->findChild<QPushButton*>("eventValueToggle");CHECK(values&&valueToggle);
    CHECK(values->analysis().source.seq==4&&values->analysis().source.run==run.toStdString()&&
          values->analysis().source.task==("tc_sanity_"+seed).toStdString());
    CHECK(values->analysis().width==3u&&values->analysis().expected=="101"&&values->analysis().actual=="100"&&
          values->analysis().mask=="111"&&values->analysis().counts.known_difference==1);
    click(valueToggle);visible(values);
    auto* rawCopy=values->findChild<QPushButton*>("eventValueCopyRaw");click(rawCopy);
    CHECK(QApplication::clipboard()->text()=="[SVUT_EVENT_V2] "+record->toPlainText());
    if(auto shot=qEnvironmentVariable("SVUT_W21_VALUE_SHOT");!shot.isEmpty())CHECK(panel->grab().save(shot));
    click(valueToggle);CHECK(!values->isVisible());

    auto deep=panel->findChild<QPushButton*>("eventTimelineDeep");click(deep);
    CHECK(values->analysis().source.seq==0&&!valueToggle->isEnabled());
    CHECK(QTest::qWaitFor([&]{return panel->property("eventState").toString()=="ready"&&panel->property("eventTimelineScope").toString()=="deep";},5000));
    visible(table);CHECK(table->model()->rowCount()==14);
    bool found=false;
    for(int row=0;row<table->model()->rowCount();++row){
        auto cell=table->model()->index(row,0);if(cell.data(Qt::UserRole).toULongLong()!=11)continue;
        table->scrollTo(cell,QAbstractItemView::PositionAtCenter);QTest::qWait(20);
        auto hit=table->visualRect(cell).intersected(table->viewport()->rect());CHECK(!hit.isEmpty());
        QTest::mouseClick(table->viewport(),Qt::LeftButton,Qt::NoModifier,hit.center());
        auto e=timeline_fixture::J::parse(record->toPlainText().toStdString());
        CHECK(e.at("epoch")==2u&&e.at("event_seq")==11u&&e.at("result")=="MATCH");
        CHECK(values->analysis().source.seq==11&&values->analysis().source.epoch==2u&&values->analysis().source.run==run.toStdString()&&values->analysis().counts.known_difference==0);found=true;break;
    }
    CHECK(found);
    click(first);CHECK(timeline_fixture::J::parse(record->toPlainText().toStdString()).at("event_seq")==4u);
}
}
int main(int argc,char** argv){
    QTemporaryDir tmp;CHECK(tmp.isValid());
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("appdata")));qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    qputenv("APPDATA",QFile::encodeName(tmp.filePath("appdata")));qputenv("LOCALAPPDATA",QFile::encodeName(tmp.filePath("appdata")));
    QSettings::setDefaultFormat(QSettings::IniFormat);for(auto f:{QSettings::IniFormat,QSettings::NativeFormat}){
        QSettings::setPath(f,QSettings::UserScope,tmp.filePath("settings/user"));
        QSettings::setPath(f,QSettings::SystemScope,tmp.filePath("settings/system"));
    }
    QApplication app(argc,argv);auto args=app.arguments();CHECK(args.size()==3);
    auto root=tmp.filePath("工程 project");CHECK(QProcess::execute(args[1],{"-f",args[2],"-o",root})==0);
    root=QFileInfo(root).canonicalFilePath();history(root,1,"00042");history(root,2,"00043");
    Window window;window.resize(1320,800);window.show();window.openProject(root);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==root;},10000));
    window.selectPage(History);QTest::qWait(50);
    auto board=window.findChild<QWidget*>("runHistory");CHECK(board&&board->isVisible());
    auto records=board->findChild<QTreeWidget*>("runHistoryList"),tasks=board->findChild<QTreeWidget*>("runHistoryTasks");CHECK(records&&tasks&&records->topLevelItemCount()==2);
    pick(records,0);pick(tasks,0);firstAndCheck(board,runId(2),"00043");
    if(auto shot=qEnvironmentVariable("SVUT_TIMELINE_HISTORY_SHOT");!shot.isEmpty())CHECK(window.grab().save(shot));
    // Actual History mouse-driven run replacement must clear old original
    // record before publishing the next run. No accidental same seq join.
    pick(records,1);pick(tasks,0);firstAndCheck(board,runId(1),"00042");
    qInfo()<<"D04 History actual persisted task V2 load and two run identity paths PASS";
    // Actual production Diagnostics widget's run evidence function, not
    // standalone prefilled timeline. Uses the same immutable archived bytes.
    RunRecord rec;rec.runId=runId(1);rec.testcase="tc_sanity";rec.seed="00042";rec.evidenceDir="run-"+rec.runId;
    auto log=archiveLog(rec.runId,rec.seed);rec.logDigests.insert(relative(rec.runId,rec.seed),QCryptographicHash::hash(log,QCryptographicHash::Sha256));
    Diagnostics diagnostics(root,rec,true);diagnostics.resize(1320,800);diagnostics.show();diagnostics.begin();
    diagnostics.feed(QString::fromUtf8(log));diagnostics.finish();diagnostics.indexCompletedRun();
    firstAndCheck(&diagnostics,rec.runId,rec.seed);
    if(auto shot=qEnvironmentVariable("SVUT_TIMELINE_RUN_SHOT");!shot.isEmpty())CHECK(diagnostics.grab().save(shot));
    qInfo()<<"D04 actual Run Diagnostics evidence load/first error/deep selection PASS";
    // Passing/no-first-error run: original Diagnostics would hide the entire
    // issue card even though V2 has valid observed event evidence.
    RunRecord passed;passed.runId=runId(3);passed.testcase="tc_sanity";passed.seed="00044";passed.evidenceDir="run-"+passed.runId;
    auto a1=timeline_fixture::row(1,"ACCEPT","OK",1u,"clk",1u,"ADD",0u,nullptr);
    auto a2=timeline_fixture::row(2,"COMPLETE","OK",1u,"clk",4u,"ADD",0u,0u);
    std::vector<timeline_fixture::J> passRows{a1,a2};for(auto& event:passRows){event["run_id"]=passed.runId.toStdString();event["task_id"]="tc_sanity_00044";}
    const auto passLog=QByteArray::fromStdString(timeline_fixture::stream(passRows));
    auto rel=relative(passed.runId,passed.seed);write(root+"/sim/log/"+rel,passLog);
    passed.logDigests.insert(rel,QCryptographicHash::hash(passLog,QCryptographicHash::Sha256));
    Diagnostics noFirst(root,passed,true);noFirst.resize(1320,800);noFirst.show();noFirst.begin();noFirst.feed(QString::fromUtf8(passLog));noFirst.finish();noFirst.indexCompletedRun();
    auto passPanel=noFirst.findChild<QWidget*>("eventEvidencePanel");CHECK(passPanel);
    CHECK(QTest::qWaitFor([&]{return passPanel->property("eventState").toString()=="ready";},5000));
    auto passFirst=passPanel->findChild<QPushButton*>("eventTimelineFirst");CHECK(passFirst&&!passFirst->isEnabled());
    auto passDeep=passPanel->findChild<QPushButton*>("eventTimelineDeep");click(passDeep);
    CHECK(QTest::qWaitFor([&]{return passPanel->property("eventState").toString()=="ready"&&passPanel->property("eventTimelineScope").toString()=="deep";},5000));
    auto passTable=passPanel->findChild<QTableView*>("eventTimelineTable");visible(passTable);CHECK(passTable->model()->rowCount()==2);
    qInfo()<<"D04 no-first-error successful Run evidence remains available as explicit deep scope PASS";

}
