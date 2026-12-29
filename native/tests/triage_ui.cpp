#include "ux03_visible_paths.hpp"
// D08 actual Window mouse workflow + native regression process and exact
// individual QProcess reruns. Only the EDA/make producer is a fixture.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/run_history.hpp"
#include "sim/triage.hpp"
#include "core/sv_text.hpp"
#include <QtWidgets>
#include <QtTest>
using namespace svut::desktop;
#define CHECK(x) do {if(!(x)){qCritical()<<__LINE__<<#x;return 1;}}while(false)
namespace {
bool write(const QString& path,const QByteArray& bytes) {
    if(!QDir().mkpath(QFileInfo(path).absolutePath()))return false;
    QFile f(path);return f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size();
}
QByteArray read(const QString& path) {QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};}
bool executable(const QString& path,const QByteArray& body) {
    return write(path,body)&&QFile::setPermissions(path,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner);
}
bool click(QWidget* b) {
    if(!b || !b->isVisible() || !b->isEnabled())return false;
    QTest::mouseClick(b,Qt::LeftButton,Qt::NoModifier,b->rect().center());return true;
}
bool wait(const std::function<bool()>& f,int ms) {return QTest::qWaitFor(f,ms);}
}
int main(int argc,char** argv) {
    QTemporaryDir temp;CHECK(temp.isValid() && argc==4);
    qputenv("XDG_DATA_HOME",QFile::encodeName(temp.filePath("data")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(temp.filePath("config")));
    qputenv("SVUT_QUALIFICATION","FULL");qputenv("SVUT_SMOKE","0");qputenv("SVUT_STALE_REASON","");
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    const auto cli=QFileInfo(app.arguments().at(1)).absoluteFilePath();
    const auto rtl=temp.filePath("input/increment.sv");
    CHECK(write(rtl,read(QFileInfo(app.arguments().at(2)).absoluteFilePath())));
    const bool large=app.arguments().at(3)=="large";
    const auto project=temp.filePath("ut");
    CHECK(QProcess::execute(cli,{"-f",rtl,"-o",project})==0);
    const auto pkg=project+"/tb/env/dut_pkg.sv", testcase=project+"/tb/tests/tc_sanity.sv";
    // A real Studio parent request permits at most 1000 original seed
    // tokens. Use five registered cases and 401 seeds for one 2005-member
    // group, instead of evading that existing production guard.
    QStringList caseNames{"tc_sanity","tc_other"};
    if(large)caseNames+=QStringList{"tc_extra1","tc_extra2","tc_extra3"};
    const auto body=read(testcase);
    auto includes=read(pkg);
    const QByteArray directive=QByteArray(1,char(96))+"include ";
    const auto anchor=directive+"\"tc_sanity.sv\"";
    CHECK(!body.isEmpty() && includes.contains(anchor));
    for(const auto& name:caseNames.mid(1)) {
        auto clone=body;
        clone.replace("tc_sanity",name.toUtf8());
        const auto filename=name+".sv";
        includes.replace(anchor,anchor+"\n    "+directive+"\""+filename.toUtf8()+"\"");
        CHECK(write(project+"/tb/tests/"+filename,clone));
    }
    CHECK(write(pkg,includes));
    const auto fake=temp.filePath("bin/make"),uvs=temp.filePath("bin/uvs"),trace=temp.filePath("reruns.txt");
    qputenv("D08_CLI",QFile::encodeName(cli));qputenv("D08_TRACE",QFile::encodeName(trace));
    qputenv("D08_SCENE",large?"large":"sparse");
    CHECK(executable(uvs,"#!/bin/sh\nexit 0\n"));
    CHECK(executable(fake,R"sh(#!/bin/sh
set -eu
target=; log=log; tc=tc_sanity; seed=1; mode=normal; tx=100; wave=0; cov=0; cases=; seeds=; jobs=1
for a do
 case "$a" in
 -n) exit 9;; all|sim|regress)target=$a;;
 LOG_DIR=*)log=${a#*=};; TC=*)tc=${a#*=};; SEED=*)seed=${a#*=};;
 MODE=*)mode=${a#*=};; TXN_NUM=*)tx=${a#*=};; WAVE=*)wave=${a#*=};; COV=*)cov=${a#*=};;
 REGRESS_TCS=*)cases=${a#*=};; REGRESS_SEEDS=*)seeds=${a#*=};; REGRESS_JOBS=*)jobs=${a#*=};;
 REGRESS_WAVE=*)wave=${a#*=};; REGRESS_COV=*)cov=${a#*=};; esac
done
if [ "$target" = regress ]; then
 exec "$D08_CLI" uvs regress "$0" "$log" increment "$jobs" "$cases" "$seeds" "$wave" "$cov" "$tx" NEVER_MATCH
fi
mkdir -p "$log"
path="$log/sim_${tc}_${seed}.log"
if [ "$target" = all ]; then
 printf '%s|%s|%s|%s|%s|%s|%s\n' "$tc" "$seed" "$mode" "$tx" "$wave" "$cov" "$SVUT_EVENT_RUN" >>"$D08_TRACE"
else
 [ "$target" = sim ] || exit 9
 if [ "$D08_SCENE" = large ] || [ "$tc/$seed" = tc_sanity/0007 ] || [ "$tc/$seed" = tc_other/9 ];then
   printf '%s\n' '[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=1 CYCLE=42 FIELD=dout EXP=1 ACT=0' '[TB_TOP] SIMULATION FAIL' >"$path"
   exit 0
 fi
fi
printf '%s\n' '[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0' '[SVUT_FIELDS_END_V1] COUNT=1' '[TB_TOP] SIMULATION PASS' >"$path"
cat "$path"
)sh"));
    qputenv("PATH",QFile::encodeName(QFileInfo(fake).absolutePath())+":"+qgetenv("PATH"));

    Window window;window.resize(1450,880);window.show();window.openProject(project);
    CHECK(wait([&]{return !window.loading() && window.project()==project;},15000));
    window.selectPage(Regression);
    auto* page=window.findChild<QWidget*>("runPage");CHECK(page);
    auto *target=page->findChild<QComboBox*>("target"),*mode=page->findChild<QComboBox*>("mode");
    auto *cases=page->findChild<QLineEdit*>("cases"),*seeds=page->findChild<QLineEdit*>("seeds"),
         *count=page->findChild<QLineEdit*>("count"),*jobs=page->findChild<QLineEdit*>("jobs");
    auto *start=page->findChild<QPushButton*>("start");auto *status=page->findChild<QLabel*>("runStatus");
    CHECK(target&&mode&&cases&&seeds&&count&&jobs&&start&&status);
    CHECK(ux03_routes::runMode(page,"regress"));mode->setCurrentText("coverage");count->setText("17");jobs->setText(large?"16":"2");
    QStringList tokens;
    if(large)for(int i=1;i<=401;++i)tokens<<QString("%1").arg(i,5,10,QLatin1Char('0'));
    else tokens={"0007","9"};
    cases->setText(caseNames.join(' '));seeds->setText(tokens.join(' '));
    for(auto* box:page->findChildren<QCheckBox*>()) {
        if(box->text()=="波形")box->setChecked(false);
        if(box->text()=="覆盖率")box->setChecked(true);
    }
    QApplication::processEvents();
    CHECK(click(start));
    CHECK(wait([&]{return !window.loading() && start->isEnabled();},large?180000:30000));
    const auto hist=readRunHistory(project);
    CHECK(!hist.entries.isEmpty());
    const auto parent=hist.entries.first();
    const int n=large?2005:2;
    CHECK(parent.summary.request.kind==RunKind::Regression && parent.summary.counts.unpassed==n &&
          parent.summary.counts.tasks==(large?2005:4) && parent.source.usable());
    const auto manifest=triageHistoryManifest(parent);
    const auto data=svut::triage::summarize(svut::triage::inspect_history(svut::sv::path_from_utf8(project.toStdString()),manifest)).json;
    CHECK(data.at("groups").size()==1 && data.at("groups").at(0).at("members").size()==static_cast<size_t>(n));
    const auto parentId=parent.summary.request.runId,sourceProfile=parent.source.profile;
    const auto historyRoot=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/runs/"+parent.projectKey;
    auto parentFiles=QDir(historyRoot).entryList({"*-"+parentId+".json"},QDir::Files);
    CHECK(parentFiles.size()==1);
    const auto archived=historyRoot+"/"+parentFiles.first();
    const auto parentBytes=read(archived);CHECK(!parentBytes.isEmpty());

    window.selectPage(History);
    auto* board=window.findChild<QWidget*>("runHistory");CHECK(board);
    auto* tabs=board->findChild<QTabWidget*>("runHistoryTabs");CHECK(tabs&&tabs->count()>=4);
    QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,Qt::NoModifier,tabs->tabBar()->tabRect(3).center());
    auto *groups=board->findChild<QTreeWidget*>("runHistoryGroups"),*members=board->findChild<QTreeWidget*>("runHistoryGroupMembers");
    auto* groupButton=board->findChild<QPushButton*>("runHistoryStageGroup");
    CHECK(groups&&members&&groupButton);
    CHECK(wait([&]{return groups->topLevelItemCount()==1 && groupButton->isEnabled();},large?120000:15000));
    CHECK(members->topLevelItemCount()==(large?2000:2));
    if(large) {
        CHECK(click(board->findChild<QPushButton*>("runHistoryMoreGroupMembers")) && members->topLevelItemCount()==2005);
        // Dispatch from the first page. The 2005th member must not depend on rendering.
        QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,Qt::NoModifier,tabs->tabBar()->tabRect(0).center());
        CHECK(click(board->findChild<QPushButton*>("runHistoryRefresh")));
        QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,Qt::NoModifier,tabs->tabBar()->tabRect(3).center());
        CHECK(wait([&]{return groupButton->isEnabled();},120000) && members->topLevelItemCount()==2000);
    }
    CHECK(click(groupButton) && window.currentPage()==Regression);
    // Cross-page actions move the canonical Start button between layouts.
    // Let actual parent/show/layout events settle, then interact with the
    // visible real button rather than calling its slot or hidden control.
    page=window.findChild<QWidget*>("runPage");
    CHECK(page);
    start=page->findChild<QPushButton*>("start");
    status=page->findChild<QLabel*>("runStatus");
    auto* banner=page->findChild<QLabel*>("runHistoryIntent");
    CHECK(start&&status&&banner && banner->text().contains(QString::number(n)) && read(trace).isEmpty());
    const auto available=[&]{return start->isVisible() && start->isEnabled();};
    if(!wait(available,5000)) {
        auto* ack=page->findChild<QCheckBox*>("ackDisk");
        auto* recipe=page->findChild<QLabel*>("runRecipeSummary");
        qCritical()<<"staged group start unavailable"
            <<"page"<<window.currentPage()<<"panel"<<page->isVisible()
            <<"visible"<<start->isVisible()<<"enabled"<<start->isEnabled()
            <<"parent"<<start->parentWidget()<< "status"<<status->text()
            <<"intent"<<banner->text()<<"tip"<<start->toolTip()
            <<"ack"<<(ack?ack->isChecked():false)<<"recipe"<<(recipe?recipe->text():QString());
        return 1;
    }
    if(!large) {
        const auto log=project+"/sim/log/"+parent.proof.directory+"/sim_tc_sanity_0007.log";
        const auto original=read(log);
        CHECK(write(log,original+"\n"));
        QApplication::processEvents();
        CHECK(click(start));
        CHECK(!window.loading() && read(trace).isEmpty() && status->text().contains("证据"));
        CHECK(write(log,original));
        CHECK(wait(available,3000));
        // Click runs the synchronous D08 gate, then schedules U04's worker.
        // Change the actual referenced RTL before returning to the event
        // loop that can deliver the worker callback. No make child may start.
        const auto originalRtl=read(rtl);
        CHECK(click(start) && window.loading() && status->text().contains("输入身份"));
        CHECK(write(rtl,originalRtl+"\n// U04 prelaunch race fixture\n"));
        CHECK(wait([&]{return !window.loading()&&start->isEnabled();},15000));
        CHECK(status->text().contains("启动前")&&read(trace).isEmpty()&&read(archived)==parentBytes);
        CHECK(write(rtl,originalRtl));
        // A refused exact replay is not silently restaged. Use normal
        // History interaction again, after restoring the exact source.
        window.selectPage(History);
        CHECK(wait([&]{return groups->topLevelItemCount()==1&&groupButton->isEnabled();},15000));
        CHECK(click(groupButton) && window.currentPage()==Regression && wait(available,5000));
        CHECK(read(trace).isEmpty());
    }
    CHECK(click(start));
    CHECK(wait([&]{return !window.loading() && start->isEnabled();},large?720000:30000));
    const auto calls=QString::fromUtf8(read(trace)).split('\n',Qt::SkipEmptyParts);
    CHECK(calls.size()==n && status->text().contains(QString("分组重跑 %1 项").arg(n)));
    QSet<QString> got,runIds;
    for(auto& row:calls) {
        const auto f=row.split('|');
        CHECK(f.size()==7 && f[2]=="coverage" && f[3]=="17" && f[4]=="0" && f[5]=="1");
        const auto key=f[0]+"/"+f[1];
        CHECK(!got.contains(key) && !runIds.contains(f[6]));
        got.insert(key);runIds.insert(f[6]);
    }
    QSet<QString> expected;
    if(large)for(const auto& name:caseNames)for(const auto& seed:tokens)expected.insert(name+"/"+seed);
    else expected={"tc_sanity/0007","tc_other/9"};
    CHECK(got==expected && read(archived)==parentBytes);
    const auto all=readRunHistory(project,n+2);int children=0;
    for(const auto& child:all.entries) if(child.summary.request.parentRun==parentId) {
        CHECK(child.summary.request.kind==RunKind::Replay && child.summary.request.transactions=="17" &&
              child.summary.tasks.size()==1 && child.summary.counts.passed==1 &&
              child.source.profile==sourceProfile && runIds.contains(child.summary.request.runId));
        ++children;
    }
    CHECK(children==n);
    qInfo()<<"D08 actual Qt mouse and individual QProcess schedule"<<n<<"tasks; exact pairs/mode/txn/parent, no skipped or extra child, parent immutable";
    return 0;
}
