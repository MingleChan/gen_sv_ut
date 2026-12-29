#include "ux02_visible_routes.hpp"
// Independent UX01 test. Uses actual Window and real visible UI events; direct
// invocation is tested only for forbidden actions. A controlled local fixture
// establishes historical/active states, never production qualification.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/action_routes.hpp"
#include "gui/run_history.hpp"
#include "mini_wave_fixture.hpp"
#include <QtTest>
#include <QtWidgets>
#include <QCryptographicHash>
#include <atomic>

using namespace svut::desktop;
#define CHECK(x) do { if(!(x)) qFatal("UX01 independent line %d: %s",__LINE__,#x); } while(false)

namespace { std::atomic<unsigned long long> launches{0}; }

// Observe actual product call sites, do not stub or prevent their system calls.
// Linux integration uses --wrap with the exact symbols referenced by svut's
// static product libraries. A successful real CLI fixture and a real busy
// process must increase the counter before zero-launch guards are tested.
#ifdef SVUT_UX01_PROCESS_WRAP
#include <sys/types.h>
#include <spawn.h>
#include <unistd.h>
using Mode=QIODeviceBase::OpenMode;
extern "C" {
void __real__ZN8QProcess5startE6QFlagsIN13QIODeviceBase12OpenModeFlagEE(QProcess*,Mode);
void __wrap__ZN8QProcess5startE6QFlagsIN13QIODeviceBase12OpenModeFlagEE(QProcess* p,Mode m) {
    ++launches;__real__ZN8QProcess5startE6QFlagsIN13QIODeviceBase12OpenModeFlagEE(p,m);
}
void __real__ZN8QProcess5startERK7QStringRK5QListIS0_E6QFlagsIN13QIODeviceBase12OpenModeFlagEE(QProcess*,const QString&,const QStringList&,Mode);
void __wrap__ZN8QProcess5startERK7QStringRK5QListIS0_E6QFlagsIN13QIODeviceBase12OpenModeFlagEE(QProcess* p,const QString& e,const QStringList& a,Mode m) {
    ++launches;__real__ZN8QProcess5startERK7QStringRK5QListIS0_E6QFlagsIN13QIODeviceBase12OpenModeFlagEE(p,e,a,m);
}
bool __real__ZN8QProcess13startDetachedEPx(QProcess*,qint64*);
bool __wrap__ZN8QProcess13startDetachedEPx(QProcess* p,qint64* id) {
    ++launches;return __real__ZN8QProcess13startDetachedEPx(p,id);
}
bool __real__ZN8QProcess13startDetachedERK7QStringRK5QListIS0_ES2_Px(const QString&,const QStringList&,const QString&,qint64*);
bool __wrap__ZN8QProcess13startDetachedERK7QStringRK5QListIS0_ES2_Px(const QString& p,const QStringList& a,const QString& d,qint64* id) {
    ++launches;return __real__ZN8QProcess13startDetachedERK7QStringRK5QListIS0_ES2_Px(p,a,d,id);
}
pid_t __real_fork();
pid_t __wrap_fork(){++launches;return __real_fork();}
int __real_execv(const char*,char* const[]);
int __wrap_execv(const char* f,char* const a[]){++launches;return __real_execv(f,a);}
int __real_execve(const char*,char* const[],char* const[]);
int __wrap_execve(const char* f,char* const a[],char* const e[]){++launches;return __real_execve(f,a,e);}
int __real_posix_spawn(pid_t*,const char*,const posix_spawn_file_actions_t*,const posix_spawnattr_t*,char* const[],char* const[]);
int __wrap_posix_spawn(pid_t* p,const char* f,const posix_spawn_file_actions_t* a,const posix_spawnattr_t* t,char* const v[],char* const e[]){
    ++launches;return __real_posix_spawn(p,f,a,t,v,e);
}
int __real_posix_spawnp(pid_t*,const char*,const posix_spawn_file_actions_t*,const posix_spawnattr_t*,char* const[],char* const[]);
int __wrap_posix_spawnp(pid_t* p,const char* f,const posix_spawn_file_actions_t* a,const posix_spawnattr_t* t,char* const v[],char* const e[]){
    ++launches;return __real_posix_spawnp(p,f,a,t,v,e);
}
}
#endif

namespace {
struct Route { QString label,id,path; };
QList<Route> readRoutes(const QString& file) {
    QFile f(file);CHECK(f.open(QIODevice::ReadOnly));auto lines=QString::fromUtf8(f.readAll()).split('\n',Qt::SkipEmptyParts);
    CHECK(lines.size()==29);QList<Route> out;
    for(int i=1;i<=14;++i){auto fields=lines[i].split('|');CHECK(fields.size()==7);out.append({fields[0],fields[1],fields[2]});}
    return out;
}
void info(QString phase,QString id,QString detail){
    qInfo().noquote()<<QString::fromUtf8(QJsonDocument(QJsonObject{{"phase",phase},{"id",id},{"detail",detail}}).toJson(QJsonDocument::Compact));
}
void write(const QString& path,const QByteArray& data) {
    CHECK(QDir().mkpath(QFileInfo(path).absolutePath()));QFile f(path);CHECK(f.open(QIODevice::WriteOnly)&&f.write(data)==data.size());
}
QByteArray read(const QString& path) {QFile f(path);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
QMap<QString,QByteArray> tree(const QString& root) {
    QMap<QString,QByteArray> files;
    if(root.isEmpty())return files;
    QDir d(root);
    QDirIterator it(root,QDir::AllEntries|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot,QDirIterator::Subdirectories);
    while(it.hasNext()){
        const auto p=it.next();const auto f=it.fileInfo();QByteArray meta;
        if(f.isSymLink()) meta="link:"+f.symLinkTarget().toUtf8();
        else if(f.isFile())meta=QCryptographicHash::hash(read(p),QCryptographicHash::Sha256).toHex()+":"+QByteArray::number(f.lastModified().toMSecsSinceEpoch());
        else if(f.isDir())meta="dir";
        else meta="other";
        files.insert(d.relativeFilePath(p),meta);
    }
    return files;
}
void activate(Window& w) {w.activateWindow();CHECK(QTest::qWaitForWindowActive(&w,2500));}
void mouse(QWidget* w){
    CHECK(w&&w->isVisible()&&w->isEnabled());
    for(auto p=w->parentWidget();p;p=p->parentWidget())if(auto s=qobject_cast<QScrollArea*>(p))s->ensureWidgetVisible(w,8,8);
    QTest::qWait(15);
    auto at=w->rect().center();auto hit=QApplication::widgetAt(w->mapToGlobal(at));
    if(!(w->visibleRegion().contains(at)&&hit&&(hit==w||w->isAncestorOf(hit))))
        qWarning()<<"unhittable"<<w->objectName()<<w->mapToGlobal(at)<<w->geometry()<<"hit"<<hit<<"screen"<<QGuiApplication::primaryScreen()->geometry();
    CHECK(w->visibleRegion().contains(at)&&hit&&(hit==w||w->isAncestorOf(hit)));
    QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,at);
}
void keyboard(Window& w,int k,Qt::KeyboardModifiers m){
    activate(w);
    auto focus=QApplication::focusWidget();
    if(!focus||focus->window()!=&w||!focus->isVisible())focus=&w;
    QTest::keyClick(focus,Qt::Key(k),m);
    QTest::qWait(35);
}
void nav(Window& w,int p){CHECK(ux02_routes::nav(w,p));}
void selectPort(Window& w,const QString& port){
    nav(w,Ports);auto* t=w.findChild<QTableView*>("workingTable");CHECK(t&&t->isVisible());
    for(int r=0;r<t->model()->rowCount();++r){auto ix=t->model()->index(r,0);if(ix.data().toString()!=port)continue;
        t->scrollTo(ix);QTest::qWait(20);
        const auto rect=t->visualRect(ix).intersected(t->viewport()->rect());CHECK(rect.isValid());
        QTest::mouseClick(t->viewport(),Qt::LeftButton,Qt::NoModifier,rect.center());CHECK(t->currentIndex().siblingAtColumn(0).data().toString()==port);return;
    }
    CHECK(false);
}
struct Primary{int page;const char* action;const char* button;};
Primary primary(const QString& id){
    if(id=="run.open")return {Regression,nullptr,nullptr};
    if(id=="case.scene")return {Stimulus,"scenarioEditor",nullptr};
    if(id=="check.models")return {Cases,"validationToolsAction",nullptr};
    if(id=="check.dpi")return {Cases,"dpiModelAction",nullptr};
    if(id=="result.assist")return {History,"aiAssistAction",nullptr};
    if(id=="run.sweep")return {Regression,"parameterSweepAction",nullptr};
    if(id=="result.rtlcov")return {History,"codeCoverageAction",nullptr};
    if(id=="result.scenes")return {History,"scenarioCoverageAction",nullptr};
    if(id=="result.gap")return {History,"coverageGapAction",nullptr};
    if(id=="result.merge")return {History,"coverageMergeAction",nullptr};
    if(id=="result.clocks")return {History,"multiclockAction",nullptr};
    if(id=="result.shrink")return {History,"sequenceShrinkAction",nullptr};
    if(id=="input.sample")return {Ports,nullptr,"portSample"};
    if(id=="input.drive")return {Ports,nullptr,"portStimulus"};
    CHECK(false);return {Overview,nullptr,nullptr};
}
void pick(QTreeWidget* t,int i){
    CHECK(t&&t->isVisible()&&t->topLevelItem(i));auto* item=t->topLevelItem(i);t->scrollToItem(item);QTest::qWait(20);
    auto r=t->visualItemRect(item).intersected(t->viewport()->rect());CHECK(!r.isEmpty()&&t->itemAt(r.center())==item);
    QTest::mouseClick(t->viewport(),Qt::LeftButton,Qt::NoModifier,r.center());CHECK(t->currentItem()==item);
}
void setHistory(const QString& root) {
    // Controlled negative UI fixture from an existing frozen C++ event test:
    // establishes HISTORICAL failure only, not a fresh simulator result.
    const QString run="d4112519-114d-4ef8-9ad0-000000000001",seed="00042";
    const auto [raw,seq]=mini_wave_fixture::events();(void)seq;
    auto bytes=QByteArray::fromStdString(raw).replace("\"run-a\"",("\""+run+"\"").toUtf8()).replace("\"case_00042\"","\"tc_sanity_00042\"");
    const QString rel="run-"+run+"/sim_tc_sanity_"+seed+".log";write(root+"/sim/log/"+rel,bytes);
    RunHistoryEntry e;e.at="2026-12-28T05:00:01Z";e.state="controlled E03 UI context only";e.exitCode=1;
    auto& r=e.summary.request;r.runId=run;r.target="sim";r.kind=RunKind::Single;r.testcase="tc_sanity";r.seed=seed;r.transactions="1";r.requestedJobs=r.effectiveJobs=1;
    r.pairs={{r.testcase,seed}};e.summary.tasks={{{r.testcase,seed},TaskState::Failed,true,4,{}}};
    e.summary.counts.tasks=e.summary.counts.completed=e.summary.counts.unpassed=e.summary.counts.failed=1;
    e.summary.counts.collected=e.summary.counts.applicable=true;e.summary.process=ProcessDisposition::Nonzero;
    e.proof.directory="run-"+run;e.proof.logs.insert(rel,QCryptographicHash::hash(bytes,QCryptographicHash::Sha256));CHECK(persistRunHistory(root,e));
}
QJsonObject descriptor(const QJsonArray& inv,const QString& id){
    int n=0;QJsonObject found;
    for(auto v:inv){auto x=v.toObject();if(x.value("task_id").toString()==id){++n;found=x;}}
    CHECK(n==1);return found;
}
void mutations(Window& w,const QList<Route>& routes) {
    auto inv=w.actionInventory();auto targets=w.actionTargets();
    for(const auto& route:routes){auto d=descriptor(inv,route.id);CHECK(d.value("delivered").toBool()&&d.value("requires_gui").toBool()&&d.value("primary_path").toString()==route.path);}
    const auto clean=validateActionInventory(inv,targets);if(!clean.isEmpty())qWarning()<<clean;CHECK(clean.isEmpty());
    struct Mut{QString field,id,value,reason;};
    const QList<Mut> cases{{"primary_path","check.dpi","","primary"},{"duplicate","run.open","","duplicate"},
                           {"target","run.sweep","__qa_unbound__","target"},{"surface","case.scene","cli-only","GUI"}};
    for(auto c:cases){
        auto bad=inv;
        for(int i=0;i<bad.size();++i){auto row=bad[i].toObject();if(row.value("task_id").toString()!=c.id)continue;
            if(c.field=="duplicate")bad.append(row);else{row[c.field]=c.value;bad.replace(i,row);}break;
        }
        auto errors=validateActionInventory(bad,targets);bool match=false;
        for(auto e:errors)if(e.startsWith(c.id+":")&&e.contains(c.reason,Qt::CaseInsensitive))match=true;
        CHECK(match);info("rejected-mutant",c.id,c.field+" / "+errors.join(" | "));
    }
    CHECK(validateActionInventory(w.actionInventory(),w.actionTargets()).isEmpty());
}
bool scenarioClosed=false;
bool directClosed=false;
void closeObservedModal(Window& w,QString route,QTimer& watch) {
    watch.setInterval(25);
    QObject::connect(&watch,&QTimer::timeout,&w,[&,route]{
        if(route=="case.scene") {
            auto d=w.findChild<QDialog*>("scenarioEditorDialog");
            if(!d||!d->isVisible())return;
            auto b=d->findChild<QPushButton*>("scenarioClose");CHECK(b&&b->isVisible()&&b->isEnabled());
            scenarioClosed=true;watch.stop();QTest::mouseClick(b,Qt::LeftButton);
        } else if(route=="project.filelist"||route=="project.makefile") {
            auto d=QApplication::activeModalWidget();
            if(!d||d->objectName()=="commandPalette")return;
            auto edit=d->findChild<QPlainTextEdit*>();CHECK(edit&&edit->isVisible());
            // Cancel the same real editor a user sees. Do not save or click any
            // write action, and later compare the complete project snapshot.
            directClosed=true;watch.stop();QTest::keyClick(d,Qt::Key_Escape);
        }
    });
    watch.start();
}
struct Hit{bool enabled=false,completed=false;QString reason,next;};
Hit search(Window& w,const QString& text,const QString& expected,bool run=false,bool shortcut=false,QWidget* shortcutFocus=nullptr){
    Hit hit;bool done=false;scenarioClosed=false;directClosed=false;
    activate(w);
    auto* trigger=w.findChild<QPushButton*>("cmdTrigger");CHECK(trigger&&trigger->isVisible()&&trigger->isEnabled());
    QTimer watch;
    if(run)closeObservedModal(w,expected,watch);
    QTimer inspector;inspector.setInterval(20);
    QObject::connect(&inspector,&QTimer::timeout,&w,[&]{
        auto dlg=w.findChild<QDialog*>("commandPalette");if(!dlg||!dlg->isVisible())return;
        inspector.stop();
        auto in=dlg->findChild<QLineEdit*>("commandPaletteInput");auto list=dlg->findChild<QListWidget*>("commandPaletteList");CHECK(in&&list&&in->isVisible()&&list->isVisible());
        QTest::keyClick(in,Qt::Key_A,Qt::ControlModifier);QApplication::clipboard()->setText(text);QTest::keyClick(in,Qt::Key_V,Qt::ControlModifier);QTest::qWait(20);
        CHECK(in->text()==text&&list->count()>0);
        auto first=list->item(0);if(first->data(Qt::UserRole+1).toString()!=expected)
            qWarning()<<"search"<<text<<"expected"<<expected<<"actual"<<first->text()<<first->data(Qt::UserRole+1);
        CHECK(first->data(Qt::UserRole+1).toString()==expected);
        int matches=0;for(int i=0;i<list->count();++i)if(list->item(i)->data(Qt::UserRole+1).toString()==expected)++matches;
        CHECK(matches==1);
        hit.enabled=first->data(Qt::UserRole+2).toBool();hit.reason=first->data(Qt::UserRole+3).toString();
        if(!hit.enabled){
            CHECK(!hit.reason.trimmed().isEmpty());
            auto d=descriptor(w.actionInventory(),expected);hit.next=d.value("next_step").toString();CHECK(!hit.next.trimmed().isEmpty());
            // Restriction must actually be exposed in the UI, not hidden in metadata.
            CHECK(first->text().contains(hit.reason)||first->toolTip().contains(hit.reason)||
                  first->data(Qt::AccessibleDescriptionRole).toString().contains(hit.reason));
            CHECK(first->text().contains(hit.next)||first->toolTip().contains(hit.next)||
                  first->data(Qt::AccessibleDescriptionRole).toString().contains(hit.next));
        }
        done=true;
        if(run){QTest::keyClick(in,Qt::Key_Return);QTest::qWait(40);if(dlg->isVisible()&&!hit.enabled)QTest::keyClick(in,Qt::Key_Escape);}
        else QTest::keyClick(in,Qt::Key_Escape);
    });
    inspector.start();
    if(shortcut){
        if(!shortcutFocus){trigger->setFocus();shortcutFocus=trigger;}
        QTest::qWait(40);
        qInfo()<<"shortcut focus"<<w.isActiveWindow()<<QApplication::activeWindow()<<QApplication::focusWidget()<<shortcutFocus;
        CHECK(w.isActiveWindow()&&QApplication::focusWidget()==shortcutFocus&&shortcutFocus->isVisible());
        QTest::keyClick(shortcutFocus,Qt::Key_K,Qt::ControlModifier);
    }else mouse(trigger);
    if(!done)CHECK(QTest::qWaitFor([&]{return done;},2500));
    inspector.stop();watch.stop();CHECK(done);QTest::qWait(20);
    hit.completed=true;return hit;
}
void verifyDestination(Window& w,const QString& id){
    if(id=="case.scene"){CHECK(scenarioClosed);return;}
    if(id=="run.open"){CHECK(w.currentPage()==Regression);return;}
    if(id=="input.sample"){auto b=w.findChild<QLineEdit*>("sampling");CHECK(w.currentPage()==Instructions&&b&&b->isVisible());return;}
    if(id=="input.drive"){auto b=w.findChild<QComboBox*>("stimSignal");CHECK(w.currentPage()==Stimulus&&b&&b->isVisible()&&b->currentText()=="din");return;}
    const QMap<QString,QString> panes{{"check.models","validationToolsPanel"},{"check.dpi","dpiModelPanel"},{"result.assist","aiAssistPanel"}};
    if(panes.contains(id)){auto p=w.findChild<QWidget*>(panes[id]);CHECK(w.currentPage()==(id=="result.assist"?History:Cases)&&p&&p->isVisible());return;}
    if(id=="run.sweep"||id=="result.shrink"){
        auto d=w.findChild<QDialog*>(id=="run.sweep"?"parameterSweepDialog":"sequenceShrinkDialog");
        CHECK(d&&d->isVisible());QTest::keyClick(d,Qt::Key_Escape);QTest::qWait(35);return;
    }
    const QMap<QString,int> tabs{{"result.rtlcov",2},{"result.scenes",0},{"result.gap",3},{"result.merge",4},{"result.clocks",5}};
    CHECK(tabs.contains(id));auto t=w.findChild<QTabWidget*>("coverageWorkspaceTabs");
    CHECK(t&&t->isVisible()&&t->currentIndex()==tabs[id]);
}
void throughMenu(Window& w,const Route& r){
    scenarioClosed=false;auto p=primary(r.id);
    QTimer watcher;closeObservedModal(w,r.id,watcher);
    if(r.id=="run.open")CHECK(ux02_routes::nav(w,Regression,3));
    else if(p.button){CHECK(w.currentPage()==Ports);mouse(w.findChild<QPushButton*>(p.button));}
    else CHECK(ux02_routes::action(w,p.page,p.action));
    QTest::qWait(35);watcher.stop();verifyDestination(w,r.id);
}
void allowContext(Window& w,const QString& id){
    if(id.startsWith("input."))selectPort(w,"din");else nav(w,Overview);
}
int contextCheck(Window& w,const QList<Route>& routes,const QString& state,const QString& protectedRoot){
    // Per-zone actions must be visible in their mounted popup, not hidden
    // global verification actions. File-free contexts and busy controls are
    // inspected without triggering them.
    QMap<QString,bool> enabled;
    int restricted=0;
    for(auto r:routes){
        const auto p=primary(r.id);
        nav(w,p.page);
        if(p.button){
            auto* button=w.findChild<QPushButton*>(p.button);
            // Absence when there is no selectable object is permitted; guard
            // must still be disabled and give a resolvable reason via palette.
            if(button&&button->isVisible())enabled[r.id]=button->isEnabled();
            else enabled[r.id]=false;
        }else if(p.action){
            bool saw=false;
            CHECK(ux02_routes::inspect(w,-1,p.action,[&](QMenu* m,QAction* a){
                CHECK(a==w.findChild<QAction*>(p.action)&&m->actions().contains(a)&&a->isVisible());
                saw=true;enabled[r.id]=a->isEnabled();}));
            CHECK(saw);
        }
        auto old=search(w,r.label,r.id);auto now=search(w,r.path,r.id);auto label=descriptor(w.actionInventory(),r.id).value("label").toString();CHECK(!label.isEmpty());
        auto fresh=search(w,label,r.id);CHECK(old.enabled==now.enabled&&old.enabled==fresh.enabled);
        if(r.id!="run.open")CHECK(old.enabled==enabled[r.id]);
        else {
            // Run leaf remains a legal view-navigation even where launching
            // cannot occur. Verify the surface and no side effect separately.
            CHECK(w.currentPage()==Regression);
        }
        info(state,r.id,QString("old,new,path exact rank 1; enabled=%1; %2; %3").arg(old.enabled).arg(old.reason,old.next));
        if(!old.enabled){
            const auto bytes=tree(protectedRoot);auto count=launches.load();auto p=w.currentPage();auto proj=w.project();
            CHECK(!w.invokeAction(r.id));auto denied=search(w,r.label,r.id,true);CHECK(!denied.enabled);QTest::qWait(30);
            CHECK(tree(protectedRoot)==bytes&&launches.load()==count&&w.currentPage()==p&&w.project()==proj);
            info("disabled-zero-effect",r.id,QString("%1 tree entries=%2 unchanged; wrapped launch attempts before=%3 after=%4; no route change").arg(state).arg(bytes.size()).arg(count).arg(launches.load()));++restricted;
        }
    }
    return restricted;
}
void launchFixture(const QString& cli,const QString& rtl,const QString& root,bool legacy=false){
    QProcess p;auto n=launches.load();p.start(cli,legacy?QStringList{"-f",rtl,"-o",root}:QStringList{"project-ir","create",rtl,root});
    CHECK(p.waitForFinished(30000)&&p.exitStatus()==QProcess::NormalExit&&p.exitCode()==0);
    CHECK(launches.load()>n); // counter is not permanently zero
    info("process-observer","fixture",QString("real generated CLI process count before=%1 after=%2").arg(n).arg(launches.load()));
}
}
int main(int argc,char** argv){
#ifndef SVUT_UX01_PROCESS_WRAP
    qCritical()<<"UX01 actual process-attempt observer unavailable on this test build; NOT VERIFIED";
    return 77;
#else
    QTemporaryDir tmp;CHECK(tmp.isValid()&&(argc==4||(argc==5&&QString::fromLocal8Bit(argv[4])=="--later-states")));
    const bool laterOnly=argc==5;
    if(laterOnly)info("diagnostic-only","UX01","historical and busy partial run; never fulfills UX01 gate");
    for(auto name:{"HOME","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","XDG_RUNTIME_DIR"}){
        auto p=tmp.filePath(name);CHECK(QDir().mkpath(p));QFile::setPermissions(p,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner);qputenv(name,QFile::encodeName(p));}
    for(auto f:{QSettings::IniFormat,QSettings::NativeFormat}){QSettings::setPath(f,QSettings::UserScope,tmp.filePath("prefs/user"));QSettings::setPath(f,QSettings::SystemScope,tmp.filePath("prefs/system"));}
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
        const auto screen=tmp.filePath("screen.json");
        write(screen,R"json({"synchronousWindowSystemEvents":false,"windowFrameMargins":true,"screens":[{"name":"UX01","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json");
        qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(screen));
    }
    QApplication app(argc,argv);const auto routes=readRoutes(QString::fromLocal8Bit(argv[3]));QString cli=QString::fromLocal8Bit(argv[1]),rtl=QString::fromLocal8Bit(argv[2]);
    const auto projects=tmp.filePath("projects");CHECK(QDir().mkpath(projects));
    const auto normal=projects+"/normal",failed=projects+"/failed",busyProj=projects+"/busy";
    for(auto root:{normal,failed})launchFixture(cli,rtl,root);
    launchFixture(cli,rtl,busyProj,true);
    setHistory(failed);
    const auto expose=[](Window& w){w.resize(1600,930);w.move(20,20);w.show();CHECK(QTest::qWaitForWindowExposed(&w,5000));};
    const auto open=[&](Window& w,const QString& p){w.openProject(p);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==p;},20000));};
    if(!laterOnly) { Window window;expose(window);
    const int absent=contextCheck(window,routes,"no-project",projects);CHECK(absent>=13);
    open(window,normal);mutations(window,routes);
    nav(window,Overview);int restricted=contextCheck(window,routes,"ordinary",normal);CHECK(restricted>=2);
    selectPort(window,"dout");
    auto tableFocus=QApplication::focusWidget();auto table=window.findChild<QTableView*>("workingTable");
    CHECK(tableFocus&&table&&(tableFocus==table||table->isAncestorOf(tableFocus)));
    CHECK(!search(window,"为所选输入设置采样","input.sample",false,true,tableFocus).enabled);
    info("shortcut","input.sample","Ctrl+K from actual clicked port table with output guard");
    for(auto id:{QString("input.sample"),QString("input.drive")}){
        auto d=descriptor(window.actionInventory(),id);auto bytes=tree(normal);auto n=launches.load();CHECK(!search(window,d["label"].toString(),id).enabled);CHECK(!window.invokeAction(id));CHECK(tree(normal)==bytes&&launches.load()==n);
    }
    for(auto r:routes){
        allowContext(window,r.id);auto before=tree(normal);auto n=launches.load();
        throughMenu(window,r);CHECK(tree(normal)==before&&launches.load()==n);
        allowContext(window,r.id);auto focus=QApplication::focusWidget();CHECK(focus&&focus->window()==&window&&focus->isVisible());
        auto hit=search(window,r.path,r.id,true,true,focus);CHECK(hit.enabled&&hit.completed);verifyDestination(window,r.id);
        CHECK(tree(normal)==before&&launches.load()==n);info("mouse-palette-parity",r.id,"actual visible four-zone destination identical; no business write or process");
    }
    nav(window,Overview);keyboard(window,Qt::Key_J,Qt::ControlModifier);verifyDestination(window,"run.open");info("shortcut","run.open","Ctrl+J actual destination");
    // Search opens direct editors; Cancel without touching files. Search must
    // not execute a script, external AI request, evidence export or writeback.
    for(auto id:{QString("project.filelist"),QString("project.makefile")}){
        nav(window,Overview);auto before=tree(normal);auto n=launches.load();
        const auto hit=search(window,descriptor(window.actionInventory(),id)["primary_path"].toString(),id,true);
        CHECK(hit.enabled&&directClosed&&tree(normal)==before&&launches.load()==n);
        info("write-protection",id,"real direct editor opened; Esc cancels; unchanged project / zero process");
    }
    // An approved-execution or external-send route must open its real panel,
    // never commit the plan automatically. Inspect the existing unapproved
    // controls instead of invoking a hidden slot or generating a real call.
    nav(window,Overview);{
        auto before=tree(normal);auto n=launches.load();
        auto h=search(window,descriptor(window.actionInventory(),"check.python")["primary_path"].toString(),"check.python",true);
        CHECK(h.enabled);auto script=window.findChild<QPushButton*>("scriptGenerate");
        auto compare=window.findChild<QPushButton*>("scriptCompare");
        CHECK(script&&compare&&!script->isEnabled()&&!compare->isEnabled());
        CHECK(tree(normal)==before&&launches.load()==n);info("approval-preserved","check.python","neither execution button enabled; no process");
        h=search(window,descriptor(window.actionInventory(),"result.assist")["primary_path"].toString(),"result.assist",true);
        auto send=window.findChild<QPushButton*>("aiSend");CHECK(h.enabled&&send&&!send->isEnabled()&&tree(normal)==before&&launches.load()==n);
        info("approval-preserved","result.assist","no approved request; send disabled; zero process");
        // The original recovery path is only a review, and without a
        // backup it is disabled. There is no direct restore-by-search API.
        auto projectMenu=window.findChild<QMenu*>("projectMenu");auto bar=window.findChild<QMenuBar*>("studioMenu");CHECK(projectMenu&&bar);
        auto rect=bar->actionGeometry(projectMenu->menuAction());CHECK(rect.isValid());
        QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,rect.center());CHECK(QTest::qWaitFor([&]{return projectMenu->isVisible();}));
        auto restore=window.findChild<QAction*>("restore");CHECK(restore&&!restore->isEnabled());
        QTest::keyClick(projectMenu,Qt::Key_Escape);QTest::qWait(40);
        CHECK(!window.invokeAction("project.restore")&&tree(normal)==before&&launches.load()==n);
        info("approval-preserved","project.restore","no backup: real recovery action disabled; direct restore rejected; existing review regression separately required");
    }
    } // independent no-project/ordinary window ends, no cross-project edits discarded
    { Window window;expose(window);open(window,failed);nav(window,History);pick(window.findChild<QTreeWidget*>("runHistoryList"),0);pick(window.findChild<QTreeWidget*>("runHistoryTasks"),0);
    auto work=window.findChild<QWidget*>("taskWorkspace");CHECK(work&&work->property("workspaceSelection").toMap().value("seed").toString()=="00042");
    contextCheck(window,routes,"historical-failure",failed);info("fixture","failure","frozen synthetic UI failure; not formal simulator evidence");
    {
        const auto before=tree(failed);const auto n=launches.load();
        auto id=QString("result.export");auto h=search(window,descriptor(window.actionInventory(),id)["primary_path"].toString(),id,true);
        if(h.enabled){
            auto exp=window.findChild<QPushButton*>("evidenceExport");CHECK(exp&&!exp->isEnabled());
            info("approval-preserved",id,"real panel opened; export not enabled before preview");
        }else{CHECK(!window.invokeAction(id));info("approval-preserved",id,"pending/guarded route explicitly disabled, no export");}
        CHECK(tree(failed)==before&&launches.load()==n);
    }
    } // separate historical test window, preserving its stored sample
    // A real, deliberately blocked local make process makes this distinct
    // from the no-project state. It reports no success or formal result.
    const auto started=tmp.filePath("started"),release=tmp.filePath("release"),script=tmp.filePath("busy.py");
    CHECK(!QStandardPaths::findExecutable("make").isEmpty());
    qputenv("UX01_STARTED",QFile::encodeName(started));qputenv("UX01_RELEASE",QFile::encodeName(release));
    const auto py=QStandardPaths::findExecutable("python3");CHECK(!py.isEmpty());
    write(script,R"py(import os, sys, time
open(os.environ['UX01_STARTED'], 'w').close()
for _ in range(1800):
    if os.path.isfile(os.environ['UX01_RELEASE']):
        sys.exit(7)
    time.sleep(0.1)
sys.exit(7)
)py");
    // A normal real make executable runs a controlled local recipe. Use a
    // disposable legacy project (as simulation_launch's custom Makefile
    // fixture) rather than invalidating a declarative project's IR identities.
    write(busyProj+"/sim/Makefile",("# UX01 context-only fixture; never reports verification success\nall:\n\t@'"+py+"' '"+script+"'\n").toUtf8());
    { Window window;expose(window);open(window,busyProj);nav(window,Regression);
    auto tc=window.findChild<QComboBox*>("testcase");CHECK(tc&&tc->isVisible()&&tc->isEnabled());
    if(tc->currentText()!="tc_sanity"){tc->setFocus();QTest::keyClick(tc,Qt::Key_Home);QTest::qWait(20);}
    CHECK(tc->currentText()=="tc_sanity");
    auto start=window.findChild<QPushButton*>("start");auto n=launches.load();mouse(start);
    const bool entered=QTest::qWaitFor([&]{return window.loading()&&QFileInfo::exists(started);},15000);
    if(!entered){auto status=window.findChild<QLabel*>("runStatus");auto target=window.findChild<QComboBox*>("target");
        qWarning()<<"busy-preparation"<<(status?status->text():QString("missing"))<<"target"<<(target?target->currentText():QString("missing"))<<"case"<<tc->currentText()<<"loading"<<window.loading()<<"launch before"<<n<<"after"<<launches.load();}
    CHECK(entered&&launches.load()>n);
    info("process-observer","busy",QString("real blocked make entered; wrapped attempts before=%1 after=%2").arg(n).arg(launches.load()));
    auto count=contextCheck(window,routes,"busy",busyProj);CHECK(count>=12&&window.loading());
    for(auto id:{"project.filelist","project.makefile","check.python","result.assist","result.export","project.review"}){
        auto before=tree(busyProj);auto launchesBefore=launches.load();CHECK(!window.invokeAction(id));CHECK(tree(busyProj)==before&&launches.load()==launchesBefore);
    }
    write(release,"stop\n");CHECK(QTest::qWaitFor([&]{return !window.loading();},15000));
    }
    info("boundary","UX01","actual Qt routes and wrapped svut process attempts. Controlled busy/failure contexts are not real qualification; no external call, no X11/native trial.");
    return laterOnly?77:0;
#endif
}
