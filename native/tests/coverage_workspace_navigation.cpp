#include "ux02_visible_routes.hpp"
// Actual class simulator from the C01 fixture, run through the real native
// regression worker with a controlled launcher. No synthetic expected log,
// no commercial simulator claim; genuine sidecars bind raw task/run/seed.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/run_history.hpp"
#include "gui/trust_hud.hpp"
#include "sim/judge.hpp"
#include "core/sv_text.hpp"
#include <QtTest>
#include <QtWidgets>
#include <QUuid>
#include <QCryptographicHash>
using namespace svut::desktop;
using J=nlohmann::json;
#define CHECK(x) do{if(!(x))qFatal("W42 mounted evidence line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray bytes(const QString& p){QFile f(p);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
J json(const QString& p){return J::parse(bytes(p).toStdString());}
QString str(const J& j,const char* k){return QString::fromStdString(j.at(k).get<std::string>());}
void put(const QString& p,const QByteArray& b){QFile f(p);CHECK(f.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&f.write(b)==b.size());}
void mouse(QWidget* w){
 CHECK(w);for(auto* p=w->parentWidget();p;p=p->parentWidget())if(auto* s=qobject_cast<QScrollArea*>(p))s->ensureWidgetVisible(w,4,4);
 QTest::qWait(30);CHECK(w->isVisible()&&w->isEnabled()&&!w->rect().isEmpty());QTest::mouseClick(w,Qt::LeftButton,{},w->rect().center());
}
void pick(QTreeWidget* t,int row){CHECK(t&&t->topLevelItem(row));auto* i=t->topLevelItem(row);t->scrollToItem(i);QTest::qWait(25);
 auto r=t->visualItemRect(i).intersected(t->viewport()->rect());CHECK(!r.isEmpty()&&t->itemAt(r.center())==i);QTest::mouseClick(t->viewport(),Qt::LeftButton,{},r.center());CHECK(t->currentItem()==i);}
}
int main(int argc,char** argv){
 CHECK(argc==3);QTemporaryDir temp;CHECK(temp.isValid());
 qputenv("XDG_DATA_HOME",QFile::encodeName(temp.filePath("data")));qputenv("XDG_CONFIG_HOME",QFile::encodeName(temp.filePath("config")));
 QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.filePath("settings"));
 QApplication app(argc,argv);
 const auto cli=QFileInfo(app.arguments()[1]).absoluteFilePath();
 const auto descriptor=json(app.arguments()[2]);const auto f=descriptor.contains("primary")?descriptor.at("primary"):descriptor;
 const auto project=str(f,"project"),simulator=str(f,"simulator"),seed=QString("00042"),tc=QString("tc_sanity"),task=tc+"_"+seed;
 CHECK(QFileInfo(simulator).isExecutable());
 const auto run=QUuid::createUuid().toString(QUuid::WithoutBraces),dir="run-"+run;
 const auto make=temp.filePath("actual-verilator-make"),uvs=temp.filePath("uvs");
 put(uvs,"#!/bin/sh\necho 'controlled actual Verilator backend adapter'\nexit 0\n");
 put(make,R"sh(#!/bin/sh
set -eu
for a do
 case "$a" in LOG_DIR=*) log=${a#*=};; TC=*) tc=${a#*=};; SEED=*) seed=${a#*=};; E03_RUN_ID=*) run=${a#*=};; esac
done
mkdir -p "$log"
"$SVUT_TEST_ACTUAL_BINARY" +CASE=funnel +MAX_ERR=1000 "+SVUT_EVENT_RUN=$run" "+SVUT_EVENT_TASK=${tc}_${seed}" > "$log/sim_${tc}_${seed}.log" 2>&1
)sh");
 for(auto p:{make,uvs})CHECK(QFile::setPermissions(p,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
 auto env=studioRunEnvironment();env.insert("PATH",temp.path()+":"+env.value("PATH"));
 env.insert("SVUT",cli);env.insert("SVUT_TEST_ACTUAL_BINARY",simulator);env.insert("SVUT_EVENT_RUN",run);env.insert("SVUT_RUN_EVENTS",run);
 env.insert("SVUT_QUALIFICATION","LIMITED");env.insert("SVUT_SMOKE","0");env.insert("SVUT_STALE_REASON","");env.insert("MODE","normal");
 QProcess worker;worker.setProcessEnvironment(env);worker.setWorkingDirectory(project+"/sim");
 worker.start(cli,{"uvs","regress",make,"log/"+dir,"elastic_pipe","1",tc,seed,"0","0","17","NEVER_MATCH"});
 CHECK(worker.waitForStarted(10000)&&worker.waitForFinished(60000)&&worker.exitStatus()==QProcess::NormalExit&&worker.exitCode()==1);
 const auto archive=project+"/sim/log/"+dir,log=archive+"/sim_"+task+".log";const auto raw=bytes(log);
 CHECK(raw.contains("[C01_PHYSICAL] OFFER=100 ACCEPT=70 COMPLETE=70 ABORT=30"));
 const auto digest=QCryptographicHash::hash(raw,QCryptographicHash::Sha256);
 std::string actualDigest;const auto original=svut::judge::read_task(svut::sv::path_from_utf8(archive.toStdString()),tc.toStdString(),seed.toStdString(),run.toStdString(),&actualDigest);
 CHECK(actualDigest==digest.toHex().toStdString()&&J::parse(original.json()).at("audit")=="FAIL");
 QProcess read;read.start(cli,{"coverage","analyze",project,log,"--run",run,"--task",task,"--log-sha256",QString::fromLatin1(digest.toHex()),"--proof-dir",archive,"--case",tc,"--seed",seed});
 CHECK(read.waitForStarted(10000)&&read.waitForFinished(60000)&&read.exitCode()==0);auto result=J::parse(read.readAllStandardOutput().toStdString());
 CHECK(result.at("evidence").at("qualification")=="original_task_digest_verified"&&result.at("formal_signoff")==false);
 J first;for(const auto& p:result.at("points"))if(p.at("id")=="target_cross")first=p.at("stimulated").at("first");
 CHECK(first.is_object()&&first.at("event_seq").is_number_unsigned());
 RunHistoryEntry e;e.at=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);e.state="实际受控 Verilator 回归";e.exitCode=1;
 auto& req=e.summary.request;req.runId=run;req.target="regress";req.kind=RunKind::Regression;req.transactions="17";req.pairs={{tc,seed}};req.requestedJobs=req.effectiveJobs=1;
 e.summary.tasks={{{tc,seed},TaskState::Failed,true,1,original}};e.summary.counts.tasks=e.summary.counts.completed=e.summary.counts.unpassed=1;e.summary.counts.collected=true;e.summary.process=ProcessDisposition::Nonzero;
 e.proof.directory=dir;e.proof.logs.insert(dir+"/sim_"+task+".log",digest);CHECK(persistRunHistory(project,e));
 Window w;w.resize(1100,700);w.show();w.openProject(project);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==project;},10000));
 auto* strip=w.findChild<QWidget*>("taskWorkspace");CHECK(strip);
 auto context=[&]{return strip->property("workspaceSelection").toMap();};
 auto stage=[&](int n){CHECK(ux02_routes::nav(w,n==4?History:Regression,n));CHECK(strip->property("workspaceStage").toInt()==n);};
 stage(4);auto* board=w.findChild<QWidget*>("runHistory");CHECK(board&&board->isVisible());
 auto* records=board->findChild<QTreeWidget*>("runHistoryList");auto* tasks=board->findChild<QTreeWidget*>("runHistoryTasks");
 pick(records,0);pick(tasks,0);CHECK(context().value("run").toString()==run&&context().value("seed").toString()==seed);
 stage(5);auto* tabs=w.findChild<QTabWidget*>("coverageWorkspaceTabs");CHECK(tabs&&tabs->isVisible());QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,{},tabs->tabBar()->tabRect(1).center());
 auto* analyze=tabs->findChild<QPushButton*>("coverageAnalyzePoints");auto* table=tabs->findChild<QTableWidget*>("coveragePoints");auto* jump=tabs->findChild<QPushButton*>("coverageJumpStimulated");
 CHECK(analyze&&table&&jump);mouse(analyze);CHECK(QTest::qWaitFor([&]{return analyze->isEnabled()&&table->rowCount()>0;},30000));
 int row=-1;for(int i=0;i<table->rowCount();++i)if(table->item(i,0)&&table->item(i,0)->data(Qt::UserRole)=="target_cross")row=i;
 CHECK(row>=0);auto* item=table->item(row,0);table->scrollToItem(item,QAbstractItemView::PositionAtCenter);QTest::qWait(30);auto hit=table->visualItemRect(item).center();
 CHECK(table->viewport()->rect().contains(hit)&&table->itemAt(hit)==item);QTest::mouseClick(table->viewport(),Qt::LeftButton,{},hit);CHECK(jump->isEnabled());
 mouse(jump);
 const auto expected=QString::number(first.at("event_seq").get<qulonglong>());
 CHECK(QTest::qWaitFor([&]{return w.currentPage()==History&&context().value("run").toString()==run&&context().value("eventSeq").toString()==expected;},12000));
 CHECK(context().value("seed").toString()==seed&&context().value("task").toString()==task);
 auto* timeline=board->findChild<QTableView*>("eventTimelineTable");CHECK(timeline);
 CHECK(QTest::qWaitFor([&]{return timeline->isVisible()&&timeline->currentIndex().isValid()&&timeline->viewport()->visibleRegion().contains(timeline->visualRect(timeline->currentIndex()).center());},2000));

 if(auto p=qEnvironmentVariable("SVUT_COV_HISTORY_SHOT");!p.isEmpty())CHECK(w.grab().save(p));
 // Re-open exact same coverage selection, then replace raw bytes AFTER
 // analysis on disk. A stale first-hit action may not navigate to another
 // event or silently trust the cached result. Restore test bytes afterward.
 stage(5);QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,{},tabs->tabBar()->tabRect(1).center());
 mouse(analyze);CHECK(QTest::qWaitFor([&]{return analyze->isEnabled()&&table->rowCount()>0;},30000));
 row=-1;for(int i=0;i<table->rowCount();++i)if(table->item(i,0)&&table->item(i,0)->data(Qt::UserRole)=="target_cross")row=i;
 CHECK(row>=0);item=table->item(row,0);table->scrollToItem(item,QAbstractItemView::PositionAtCenter);QTest::qWait(30);
 hit=table->visualItemRect(item).center();QTest::mouseClick(table->viewport(),Qt::LeftButton,{},hit);CHECK(jump->isEnabled());
 const auto mtime=QFileInfo(log).lastModified();auto altered=raw;altered.replace("OFFER=100","OFFER=101");CHECK(altered!=raw&&altered.size()==raw.size());
 auto replaceRaw=[&](const QByteArray& b){QFile file(log);CHECK(file.open(QIODevice::WriteOnly|QIODevice::Truncate)&&file.write(b)==b.size());file.flush();CHECK(file.setFileTime(mtime,QFileDevice::FileModificationTime));};
 replaceRaw(altered);mouse(jump);
 const bool rejected=QTest::qWaitFor([&]{for(auto* label:w.findChildren<QLabel*>())if(label->text().contains("原始证据已变化或不可核验"))return true;return false;},5000);
 const bool stayed=w.currentPage()==Regression&&tabs->isVisible();replaceRaw(raw);
 CHECK(rejected&&stayed&&bytes(log)==raw);
 qInfo()<<"W42 actual native worker raw proof, exact mounted coverage first-hit->History event plus same-mtime stale rejection PASS";
}
