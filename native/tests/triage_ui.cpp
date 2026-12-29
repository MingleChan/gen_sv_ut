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
#include <algorithm>
#include <filesystem>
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
bool pick(QTreeWidget* tree,int row){
    auto* item=tree?tree->topLevelItem(row):nullptr;
    if(!item||!tree->isVisible())return false;
    for(auto* p=tree->parentWidget();p;p=p->parentWidget())
        if(auto* scroll=qobject_cast<QScrollArea*>(p))scroll->ensureWidgetVisible(tree,4,4);
    tree->scrollToItem(item,QAbstractItemView::PositionAtCenter);QTest::qWait(35);
    const auto r=tree->visualItemRect(item).intersected(tree->viewport()->visibleRegion().boundingRect());
    if(!r.isValid()||tree->itemAt(r.center())!=item||!ux02_routes::hit(tree->viewport(),r.center()))return false;
    QTest::mouseClick(tree->viewport(),Qt::LeftButton,{},r.center());
    return tree->currentItem()==item&&item->isSelected();
}
// Change a terminal newline into JSON/log whitespace with exact size and
// restored mtime. Semantically equivalent parser output is insufficient:
// a staged group's original evidence bytes must remain exactly frozen.
bool alterExactBytes(const QString& path,const QByteArray& original){
    if(original.isEmpty()||!original.endsWith('\n'))return false;
    const auto native=svut::sv::path_from_utf8(path.toStdString());
    std::error_code ec;const auto originalTime=std::filesystem::last_write_time(native,ec);
    if(ec)return false;
    auto changed=original;changed[changed.size()-1]=' ';
    if(!write(path,changed))return false;
    std::filesystem::last_write_time(native,originalTime,ec);
    if(ec)return false;
    const auto now=std::filesystem::last_write_time(native,ec);
    return !ec&&now==originalTime&&read(path)==changed&&changed.size()==original.size()&&changed!=original;
}
void observation(const QString& id,QString reason,const QString& file,int newChildren,int newCalls){
    qInfo().noquote()<<QJsonDocument(QJsonObject{{"phase","D08-exact-group-evidence"},{"id",id},
        {"reason",reason},{"evidence-file",QFileInfo(file).fileName()},{"actual-new-children",newChildren},
        {"actual-new-processes",newCalls}}).toJson(QJsonDocument::Compact);
}
}
int main(int argc,char** argv) {
    QTemporaryDir temp;CHECK(temp.isValid() && argc==4);
    qputenv("XDG_DATA_HOME",QFile::encodeName(temp.filePath("data")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(temp.filePath("config")));
    qputenv("SVUT_QUALIFICATION","FULL");qputenv("SVUT_SMOKE","0");qputenv("SVUT_STALE_REASON","");
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
        const auto screen=temp.filePath("screen.json");
        CHECK(write(screen,R"json({"synchronousWindowSystemEvents":true,"windowFrameMargins":false,"screens":[{"name":"D08","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json"));
        qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(screen));
    }
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    const auto cli=QFileInfo(app.arguments().at(1)).absoluteFilePath();
    const auto rtl=temp.filePath("input/increment.sv");
    CHECK(write(rtl,read(QFileInfo(app.arguments().at(2)).absoluteFilePath())));
    const auto scenario=app.arguments().at(3);
    const bool large=scenario=="large",tamper=scenario=="tamper";
    CHECK(large||tamper||scenario=="sparse");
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
    const auto hold=temp.filePath("hold-first"),held=temp.filePath("first-held");
    qputenv("D08_HOLD",QFile::encodeName(hold));qputenv("D08_HELD",QFile::encodeName(held));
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
 # For the separate tamper case hold a real running make child so the
 # original parent evidence can be changed before the next actual launch.
 if [ -f "$D08_HOLD" ];then
   : > "$D08_HELD"
   i=0
   while [ -f "$D08_HOLD" ] && [ "$i" -lt 200 ];do sleep .1;i=$((i+1));done
   [ ! -f "$D08_HOLD" ] || exit 93
 fi
else
 [ "$target" = sim ] || exit 9
 if [ "$D08_SCENE" = large ] || [ "$tc/$seed" = tc_sanity/0007 ] || [ "$tc/$seed" = tc_other/9 ];then
   # This controlled producer describes a real compared-field obligation
   # for the failure fixture, not a terminal string or zero-check claim.
   printf '%s\n' '[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=1 CYCLE=42 FIELD=dout EXP=1 ACT=0' '[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=1' '[SVUT_FIELDS_END_V1] COUNT=1' '[TB_TOP] SIMULATION FAIL' >"$path"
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
    const int total=large?2005:4;
    CHECK(parent.summary.request.kind==RunKind::Regression && parent.summary.counts.tasks==total &&
          parent.summary.counts.passed==0 && parent.summary.counts.unpassed==total &&
          parent.summary.counts.failed==n && parent.summary.counts.unchecked==total-n &&
          parent.summary.counts.smokePassed==0 && parent.source.usable());
    // Only the original actual FAIL rows may form the diagnostic group.
    // The extra sparse normal logs are COMPLETE but unqualified, never
    // a formal pass or a proven failure to be retried.
    for(const auto& task:parent.summary.tasks){
        const bool failed=large||task.pair==RunPair{"tc_sanity","0007"}||task.pair==RunPair{"tc_other","9"};
        CHECK(task.judgment&&task.judgment->context.qualification=="LIMITED"&&
              task.judgment->audit==(failed?"FAIL":"COMPLETE")&&!task.judgment->formal_pass()&&!task.judgment->smoke_pass()&&
              task.state==(failed?TaskState::Failed:TaskState::Unchecked));
    }
    const auto manifest=triageHistoryManifest(parent);
    const auto data=svut::triage::summarize(svut::triage::inspect_history(svut::sv::path_from_utf8(project.toStdString()),manifest)).json;
    // Nonformal COMPLETE rows are now visible unverified singletons.
    // Select only the measured failure group, not any one of those rows.
    const auto& allGroups=data.at("groups");
    int eligibleGroup=-1,unverifiedMembers=0;
    for(int i=0;i<int(allGroups.size());++i){
        const auto& g=allGroups.at(i);
        const auto& m=g.at("members");
        const bool eligible=!m.empty()&&std::all_of(m.cbegin(),m.cend(),[](const auto& row){return row.value("retryable",false);});
        if(eligible){
            CHECK(eligibleGroup<0&&m.size()==static_cast<size_t>(n));eligibleGroup=i;
            for(const auto& member:m)CHECK(member.at("qualification")=="LIMITED"&&member.at("evidence")=="FAIL"&&
                member.at("raw_sha256").get<std::string>().size()==64&&member.at("sidecar_sha256").get<std::string>().size()==64&&
                member.at("run_manifest_sha256").get<std::string>().size()==64);
        }else{
            CHECK(m.size()==1&&m.at(0).at("retryable")==false&&m.at(0).at("evidence")=="UNVERIFIED");
            ++unverifiedMembers;
        }
    }
    CHECK(eligibleGroup>=0&&unverifiedMembers==total-n&&allGroups.size()==static_cast<size_t>(total-n+1));
    const auto& selectedMembers=allGroups.at(eligibleGroup).at("members");
    auto memberPath=[&](int i,const char* kind){return project+"/"+QString::fromStdString(selectedMembers.at(i).at(kind).get<std::string>());};
    const auto manifestPath=project+"/sim/log/"+parent.proof.directory+"/triage_run.json";
    CHECK(QFileInfo::exists(manifestPath));
    const auto hash=[](const QByteArray& bytes){return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex().toStdString();};
    const auto manifestSha=hash(read(manifestPath));
    for(int i=0;i<n;++i){
        CHECK(hash(read(memberPath(i,"log")))==selectedMembers.at(i).at("raw_sha256").get<std::string>()&&
              hash(read(memberPath(i,"sidecar")))==selectedMembers.at(i).at("sidecar_sha256").get<std::string>()&&
              manifestSha==selectedMembers.at(i).at("run_manifest_sha256").get<std::string>());
    }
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
    const auto selectVerified=[&]{
        if(!wait([&]{return groups->topLevelItemCount()==int(allGroups.size());},large?120000:15000))return false;
        return pick(groups,eligibleGroup)&&groupButton->isEnabled()&&members->topLevelItemCount()==(large?2000:2);
    };
    CHECK(wait([&]{return groups->topLevelItemCount()==int(allGroups.size());},large?120000:15000));
    for(int i=0;i<groups->topLevelItemCount();++i)if(i!=eligibleGroup){
        CHECK(pick(groups,i)&&!groupButton->isEnabled()&&members->topLevelItemCount()==1);
    }
    CHECK(selectVerified());
    if(large) {
        CHECK(click(board->findChild<QPushButton*>("runHistoryMoreGroupMembers")) && members->topLevelItemCount()==2005);
        // Dispatch from the first page. The 2005th member must not depend on rendering.
        QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,Qt::NoModifier,tabs->tabBar()->tabRect(0).center());
        CHECK(click(board->findChild<QPushButton*>("runHistoryRefresh")));
        QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,Qt::NoModifier,tabs->tabBar()->tabRect(3).center());
        CHECK(selectVerified()&&members->topLevelItemCount()==2000);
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
    if(tamper){
        // A standalone, sparse-only negative suite. The original sparse
        // and large tests below retain their full successful replay and
        // earlier raw/RTL race assertions.
        CHECK(n==2);
        auto* records=board->findChild<QTreeWidget*>("runHistoryList");CHECK(records);
        const auto restage=[&]{
            if(window.currentPage()!=History&&!ux02_routes::nav(window,History,4))return false;
            if(tabs->currentIndex()!=0){
                const auto at=tabs->tabBar()->tabRect(0).center();
                if(!ux02_routes::hit(tabs->tabBar(),at))return false;
                QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,{},at);
            }
            if(!ux02_routes::mouse(board->findChild<QPushButton*>("runHistoryRefresh")))return false;
            int selected=-1;
            for(int i=0;i<records->topLevelItemCount();++i)
                if(records->topLevelItem(i)->toolTip(0).startsWith(parentId+"  ·")){selected=i;break;}
            if(selected<0||!pick(records,selected))return false;
            const auto at=tabs->tabBar()->tabRect(3).center();
            if(!ux02_routes::hit(tabs->tabBar(),at))return false;
            QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,{},at);
            return tabs->currentIndex()==3&&selectVerified()&&ux02_routes::mouse(groupButton)&&
                window.currentPage()==Regression&&wait(available,5000)&&banner->text().contains("2 项")&&read(archived)==parentBytes;
        };
        const auto calls=[&]{return QString::fromUtf8(read(trace)).split('\n',Qt::SkipEmptyParts);};
        const auto ids=[&]{
            QSet<QString> out;for(const auto& entry:readRunHistory(project,32).entries)out.insert(entry.summary.request.runId);
            return out;
        };
        const auto shot=[&](const QString& name){
            const auto dir=qEnvironmentVariable("SVUT_D08_TAMPER_SHOTS");
            return dir.isEmpty()||(QDir().mkpath(dir)&&window.grab().save(QDir(dir).filePath(name+".png")));
        };
        const auto unchangedParent=[&]{return read(archived)==parentBytes;};
        const auto reasonBlocked=[&]{return status->text().contains("证据")||status->text().contains("清单");};
        const auto frozenPaths=QList<QPair<QString,QString>>{{"manifest",manifestPath},{"raw",memberPath(1,"log")},{"sidecar",memberPath(1,"sidecar")}};
        // We arrive staged from the actual group above. Reopen the exact
        // parent between changes; a refused request does not auto-restage.
        bool firstStaged=true;
        for(const auto& [name,file]:frozenPaths){
            if(!firstStaged)CHECK(restage());
            firstStaged=false;
            const auto saved=read(file);const auto prior=calls();const auto before=ids();
            CHECK(alterExactBytes(file,saved));
            CHECK(ux02_routes::mouse(start));
            CHECK(wait([&]{return !window.loading()&&reasonBlocked();},15000));
            CHECK(calls()==prior&&ids()==before&&unchangedParent()&&shot("before-launch-"+name));
            observation("before-launch-"+name,status->text(),file,0,0);
            CHECK(write(file,saved)&&read(file)==saved);
        }
        // Full selected-group validation at Start has succeeded. Change
        // the exact first sidecar before the real async input worker can
        // publish a child. The new per-launch check must still revoke it.
        CHECK(restage());
        {
            const auto first=memberPath(0,"sidecar");
            const auto saved=read(first);
            const auto prior=calls();const auto before=ids();
            CHECK(!saved.isEmpty()&&ux02_routes::mouse(start)&&window.loading()&&status->text().contains("输入身份"));
            CHECK(alterExactBytes(first,saved));
            CHECK(wait([&]{return !window.loading()&&reasonBlocked();},15000));
            CHECK(status->text().contains("启动前")&&calls()==prior&&ids()==before&&unchangedParent()&&shot("async-first-child-sidecar"));
            observation("async-first-child-sidecar",status->text(),first,0,0);
            CHECK(write(first,saved)&&read(first)==saved);
        }
        // While the real first child is already running, alter each piece
        // of the frozen parent/next-child evidence, preserving raw seed
        // and all current source files. The second process must never run
        // and there must be no fabricated second child archive.
        for(const auto& [name,file]:frozenPaths){
            CHECK(restage());
            const auto saved=read(file);const auto prior=calls();const auto before=ids();
            CHECK(!saved.isEmpty()&&write(hold,"held\n"));QFile::remove(held);
            CHECK(ux02_routes::mouse(start));
            CHECK(wait([&]{return window.loading()&&QFileInfo::exists(held)&&calls().size()==prior.size()+1;},15000));
            const auto launched=calls().last().split('|');
            CHECK(launched.size()==7&&launched.at(0).toStdString()==selectedMembers.at(0).at("case").get<std::string>()&&
                  launched.at(1).toStdString()==selectedMembers.at(0).at("seed").get<std::string>());
            CHECK(alterExactBytes(file,saved)&&QFile::remove(hold));
            CHECK(wait([&]{return !window.loading()&&reasonBlocked()&&status->text().contains("剩余 1 项未运行");},30000));
            CHECK(calls().size()==prior.size()+1&&unchangedParent());
            const auto afterIds=ids()-before;CHECK(afterIds.size()==1&&afterIds.contains(launched.at(6)));
            bool realChild=false;
            for(const auto& child:readRunHistory(project,32).entries)if(afterIds.contains(child.summary.request.runId)){
                CHECK(child.summary.request.kind==RunKind::Replay&&child.summary.request.parentRun==parentId&&
                      child.summary.request.testcase==launched.at(0)&&child.summary.request.seed==launched.at(1)&&
                      child.summary.tasks.size()==1&&child.summary.tasks.first().judgment&&
                      child.summary.tasks.first().judgment->audit=="COMPLETE"&&
                      child.summary.tasks.first().judgment->context.qualification=="LIMITED"&&
                      !child.summary.tasks.first().judgment->formal_pass());
                realChild=true;
            }
            CHECK(realChild&&shot("mid-group-"+name));
            observation("mid-group-"+name,status->text(),file,1,1);
            CHECK(write(file,saved)&&read(file)==saved);
        }
        // Restoration is not automatic authorization. An explicit new
        // group selection and launch really runs both original pairs.
        CHECK(restage());
        const auto prior=calls();const auto before=ids();
        CHECK(ux02_routes::mouse(start));
        CHECK(wait([&]{return !window.loading()&&status->text().contains("分组重跑 2 项");},30000));
        const auto newCalls=calls().mid(prior.size());const auto newIds=ids()-before;
        CHECK(newCalls.size()==2&&newIds.size()==2&&unchangedParent());
        QSet<QString> seen,expected;
        for(const auto& member:selectedMembers)
            expected.insert(QString::fromStdString(member.at("case").get<std::string>())+"/"+QString::fromStdString(member.at("seed").get<std::string>()));
        for(const auto& row:newCalls){
            const auto f=row.split('|');CHECK(f.size()==7&&f.at(2)=="coverage"&&f.at(3)=="17"&&f.at(4)=="0"&&f.at(5)=="1"&&newIds.contains(f.at(6)));
            seen.insert(f.at(0)+"/"+f.at(1));
        }
        CHECK(seen==expected&&shot("recovered-full-group"));
        int measuredChildren=0;
        for(const auto& child:readRunHistory(project,32).entries)if(newIds.contains(child.summary.request.runId)){
            CHECK(child.summary.request.parentRun==parentId&&child.summary.request.kind==RunKind::Replay&&
                  child.summary.tasks.size()==1&&child.summary.tasks.first().judgment&&
                  child.summary.tasks.first().judgment->audit=="COMPLETE"&&
                  child.summary.tasks.first().judgment->context.qualification=="LIMITED"&&
                  !child.summary.tasks.first().judgment->formal_pass()&&!child.summary.tasks.first().judgment->smoke_pass());
            ++measuredChildren;
        }
        CHECK(measuredChildren==2&&hash(read(manifestPath))==manifestSha);
        for(int i=0;i<n;++i)CHECK(hash(read(memberPath(i,"log")))==selectedMembers.at(i).at("raw_sha256").get<std::string>()&&
            hash(read(memberPath(i,"sidecar")))==selectedMembers.at(i).at("sidecar_sha256").get<std::string>());
        observation("restore-and-explicit-full-group",status->text(),manifestPath,2,2);
        return 0;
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
        CHECK(selectVerified());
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
              child.summary.tasks.size()==1 && child.summary.counts.passed==0 && child.summary.counts.unchecked==1 &&
              child.summary.tasks.first().judgment&&child.summary.tasks.first().judgment->audit=="COMPLETE"&&
              child.summary.tasks.first().judgment->context.qualification=="LIMITED"&&
              !child.summary.tasks.first().judgment->formal_pass()&&!child.summary.tasks.first().judgment->smoke_pass()&&
              child.summary.tasks.first().state==TaskState::Unchecked&&
              child.source.profile==sourceProfile && runIds.contains(child.summary.request.runId));
        ++children;
    }
    CHECK(children==n);
    qInfo()<<"D08 actual Qt mouse and individual QProcess schedule"<<n<<"tasks; exact pairs/mode/txn/parent, no skipped or extra child, parent immutable";
    return 0;
}
