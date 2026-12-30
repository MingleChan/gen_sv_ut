// Independent UX02 four-zone / late-result test. Controlled test fixtures
// exercise live Window/UI paths; do not claim simulator or onsite qualification.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/run_history.hpp"
#include "gui/pages/stimulus.hpp"
#include "mini_wave_fixture.hpp"
#include <QtTest>
#include <QtWidgets>
#include <QFutureWatcher>
#include <QThreadPool>
#include <QCryptographicHash>
#include <atomic>
using namespace svut::desktop;
#define CHECK(x) do{if(!(x))qFatal("UX02 independent line %d: %s",__LINE__,#x);}while(false)
namespace { std::atomic<unsigned long long> launches{0}; }

// Observe actual product call sites, do not stub or prevent their system calls.
// Linux integration uses --wrap with the exact symbols referenced by svut's
// static product libraries. A successful real CLI fixture and a real busy
// process must increase the counter before zero-launch guards are tested.
#ifdef SVUT_UX02_OBSERVERS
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


// Deterministic scheduling boundary: do not fake data, callbacks, or product
// methods. Retain the actual QRunnable passed by production QtConcurrent
// during a short armed UI/file-watcher interval. Later hand that same runnable
// back to the original pool; B uses ordinary scheduling throughout.
#ifdef SVUT_UX02_OBSERVERS
namespace {
struct Held { QThreadPool* pool; QRunnable* runnable; int priority; };
QList<Held> held;
bool capture=false;
}
extern "C" void __real__ZN11QThreadPool5startEP9QRunnablei(QThreadPool*,QRunnable*,int);
extern "C" void __wrap__ZN11QThreadPool5startEP9QRunnablei(QThreadPool* pool,QRunnable* r,int priority) {
    if(qApp&&QThread::currentThread()==qApp->thread()&&capture){held.append({pool,r,priority});return;}
    __real__ZN11QThreadPool5startEP9QRunnablei(pool,r,priority);
}
#endif
namespace {
constexpr int Section=Qt::UserRole+1, Stage=Qt::UserRole+4, Zone=Qt::UserRole+5;
const QStringList names={"DUT 端口","指令与采样","随机激励","测试用例","运行与结果","工程概览","参数","回归历史","回写审阅"};
void info(QString phase,QString detail){
    qInfo().noquote()<<QString::fromUtf8(QJsonDocument(QJsonObject{{"phase",phase},{"detail",detail}}).toJson(QJsonDocument::Compact));
}
void write(const QString& p,const QByteArray& data){
    CHECK(QDir().mkpath(QFileInfo(p).absolutePath()));QFile f(p);CHECK(f.open(QIODevice::WriteOnly)&&f.write(data)==data.size());
}
QByteArray read(const QString& p){QFile f(p);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
QMap<QString,QByteArray> files(const QString& root,bool allowDraft=false) {
    QMap<QString,QByteArray> out;QDir d(root);
    QDirIterator it(root,QDir::AllEntries|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot,QDirIterator::Subdirectories);
    while(it.hasNext()){
        const auto p=it.next();const auto rel=d.relativeFilePath(p);const auto f=it.fileInfo();
        // Automatic saved workspace drafts are not RTL/SV writeback. Nothing
        // else, including IR/Makefile/history directories, is excluded.
        if(allowDraft&&rel=="ut_gui_config.json")continue;
        QByteArray val;
        if(f.isSymLink())val="link:"+f.symLinkTarget().toUtf8();
        else if(f.isFile())val=QCryptographicHash::hash(read(p),QCryptographicHash::Sha256).toHex()+":"+QByteArray::number(f.lastModified().toMSecsSinceEpoch());
        else val=f.isDir()?"D":"other";
        out.insert(rel,val);
    }
    return out;
}
void unchanged(const QString& root,const QMap<QString,QByteArray>& before,bool draft=false) {
    auto after=files(root,draft);
    if(after!=before){
        for(auto it=before.cbegin();it!=before.cend();++it)if(after.value(it.key())!=it.value())qWarning()<<"changed"<<it.key();
        for(auto it=after.cbegin();it!=after.cend();++it)if(!before.contains(it.key()))qWarning()<<"created"<<it.key();
    }
    CHECK(after==before);
}
void cli(const QString& exe,const QStringList& args){
    QProcess p;const auto n=launches.load();p.start(exe,args);
    CHECK(p.waitForFinished(30000)&&p.exitStatus()==QProcess::NormalExit&&p.exitCode()==0&&launches.load()>n);
}
void visible(QWidget* w) {
    CHECK(w&&w->isVisible()&&w->isEnabled());
    // Wave indexing can resize its panel after the event row was clicked.
    // Expose the settled control, preserving the real pointer hit check.
    auto reveal=[&] {
        for(auto p=w->parentWidget();p;p=p->parentWidget())
            if(auto s=qobject_cast<QScrollArea*>(p))s->ensureWidgetVisible(w,8,8);
        return w->visibleRegion().contains(w->rect().center());
    };
    reveal();QTest::qWait(20);
    if(qobject_cast<QAbstractButton*>(w))QTest::qWaitFor(reveal,2000);
}
void hit(QWidget* w,QPoint pt) {
    if(w&&!w->visibleRegion().contains(pt)){
        qWarning()<<"clipped visible target"<<w->objectName()<<w->geometry()<<pt<<w->visibleRegion();
        for(auto* p=w->parentWidget();p;p=p->parentWidget())qWarning()<<p->objectName()<<p->geometry();
        const auto dir=qEnvironmentVariable("SVUT_UX02_SHOTS");
        if(!dir.isEmpty())w->window()->grab().save(QDir(dir).filePath("clipped-visible-target.png"));
    }
    CHECK(w&&w->isVisible()&&w->isEnabled()&&w->visibleRegion().contains(pt));
    auto actual=QApplication::widgetAt(w->mapToGlobal(pt));
    if(!actual||(actual!=w&&!w->isAncestorOf(actual)))qWarning()<<"missed visible pointer target"<<w->objectName()<<actual;
    CHECK(actual&&(actual==w||w->isAncestorOf(actual)));
}
void mouse(QWidget* w){visible(w);hit(w,w->rect().center());QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,w->rect().center());}
QWidget* focus(Window& w){
    auto f=QApplication::focusWidget();if(!f||f->window()!=&w||!f->isVisible())f=w.focusWidget();
    CHECK(f&&f->window()==&w&&f->isVisible()&&w.isActiveWindow());return f;
}
void key(Window& w,Qt::Key k,Qt::KeyboardModifiers mod=Qt::ControlModifier){
    QTest::keyClick(focus(w),k,mod);QTest::qWait(30);
}
void show(Window& w) {
    w.resize(1500,900);w.move(15,15);w.show();CHECK(QTest::qWaitForWindowExposed(&w,4000));w.activateWindow();CHECK(QTest::qWaitForWindowActive(&w,4000));
}
void shot(Window& w,const QString& name){
    const auto dir=qEnvironmentVariable("SVUT_UX02_SHOTS");if(dir.isEmpty())return;
    CHECK(QDir().mkpath(dir)&&w.grab().save(QDir(dir).filePath(name+".png")));
    info("actual-screenshot",name);
}
QVariantMap ctx(Window& w){auto s=w.findChild<QWidget*>("taskWorkspace");CHECK(s);return s->property("workspaceSelection").toMap();}
int stage(Window& w){auto s=w.findChild<QWidget*>("taskWorkspace");CHECK(s);return s->property("workspaceStage").toInt();}
void awaitProject(Window& w,const QString& p) {
    const bool opened=QTest::qWaitFor([&]{return !w.loading()&&w.project()==p;},12000);
    if(!opened){auto st=w.findChild<QLabel*>("status"),ver=w.findChild<QLabel*>("version");qWarning()<<"open fixture failed"<<w.loading()<<"actual requested root?"<<(w.project()==p)<<"status"<<(st?st->text():QString{})<<"version"<<(ver?ver->text():QString{});}
    CHECK(opened);
}
QListWidget* navigation(Window& w){auto n=w.findChild<QListWidget*>("navigation");CHECK(n&&n->isVisible());return n;}
QListWidgetItem* navItem(Window& w,int page,int requiredStage=-1){
    auto n=navigation(w);QListWidgetItem* found=nullptr;
    for(int i=0;i<n->count();++i){
        auto r=n->item(i);
        if(r->data(Section).toBool()||r->data(Qt::UserRole).toInt()!=page||(requiredStage>=0&&r->data(Stage).toInt()!=requiredStage))continue;
        CHECK(!found);found=r;
    }
    CHECK(found);return found;
}
void nav(Window& w,int page,int requiredStage=-1){
    auto n=navigation(w);auto r=navItem(w,page,requiredStage);n->scrollToItem(r);QTest::qWait(15);
    auto rect=n->visualItemRect(r).intersected(n->viewport()->rect());CHECK(rect.isValid()&&n->itemAt(rect.center())==r);
    hit(n->viewport(),rect.center());QTest::mouseClick(n->viewport(),Qt::LeftButton,Qt::NoModifier,rect.center());QTest::qWait(30);
    CHECK(w.currentPage()==page&&n->currentItem()==r);
    if(requiredStage>=0)CHECK(stage(w)==requiredStage);
}
void cell(QTableView* t,int row,int col){
    CHECK(t&&t->isVisible()&&row<t->model()->rowCount()&&col<t->model()->columnCount());visible(t);auto ix=t->model()->index(row,col);
    t->scrollTo(ix);QTest::qWait(15);auto r=t->visualRect(ix).intersected(t->viewport()->rect());
    CHECK(r.isValid()&&t->indexAt(r.center())==ix);hit(t->viewport(),r.center());QTest::mouseClick(t->viewport(),Qt::LeftButton,Qt::NoModifier,r.center());
    CHECK(t->currentIndex()==ix);
}
void row(QTreeWidget* t,int index) {
    CHECK(t&&t->isVisible()&&t->topLevelItem(index));visible(t);auto item=t->topLevelItem(index);t->scrollToItem(item);QTest::qWait(15);
    const auto r=t->visualItemRect(item).intersected(t->viewport()->rect());CHECK(r.isValid()&&t->itemAt(r.center())==item);
    hit(t->viewport(),r.center());QTest::mouseClick(t->viewport(),Qt::LeftButton,Qt::NoModifier,r.center());CHECK(t->currentItem()==item);
}
void checkTopology(Window& w) {
    auto n=navigation(w);QStringList headers;QSet<int> pages;QSet<QString> leaves;int total=0,run=0,coverage=0;
    int group=-1;
    for(int i=0;i<n->count();++i){auto item=n->item(i);
        if(item->data(Section).toBool()){++group;headers<<item->text();CHECK(!(item->flags()&Qt::ItemIsSelectable));continue;}
        CHECK(group>=0&&item->data(Zone).toInt()==group);
        const auto p=item->data(Qt::UserRole).toInt(),s=item->data(Stage).toInt();
        CHECK(p>=Ports&&p<=Review&&item->flags().testFlag(Qt::ItemIsEnabled)&&item->flags().testFlag(Qt::ItemIsSelectable));
        pages.insert(p);auto id=QString("%1:%2").arg(p).arg(s);CHECK(!leaves.contains(id));leaves.insert(id);++total;
        if(p==Regression){if(s==3)++run;else if(s==5)++coverage;else CHECK(false);}
    }
    CHECK(headers==QStringList({"工程","用例与检查","运行","结果"})&&pages.size()==9&&total==10&&run==1&&coverage==1);
    for(int i=0;i<6;++i)CHECK(!w.findChild<QPushButton*>("workspaceStage"+QString::number(i)));
    if(auto old=w.findChild<QMenu*>("verifyMenu"))CHECK(!old->menuAction()->isVisible()||old->actions().size()<14);
    info("topology",headers.join(" | ")+"; 9 pages/10 distinct leaves; no old stage-button objects; run/coverage distinct");
}
void palette(Window& w,const QString& label,int expected){
    bool acted=false;QTimer inspector;inspector.setInterval(20);
    QObject::connect(&inspector,&QTimer::timeout,&w,[&]{
        auto dlg=w.findChild<QDialog*>("commandPalette");if(!dlg||!dlg->isVisible())return;
        inspector.stop();auto* input=dlg->findChild<QLineEdit*>("commandPaletteInput");auto* list=dlg->findChild<QListWidget*>("commandPaletteList");
        CHECK(input&&list&&input->isVisible()&&list->isVisible());
        QTest::keyClick(input,Qt::Key_A,Qt::ControlModifier);QApplication::clipboard()->setText(label);QTest::keyClick(input,Qt::Key_V,Qt::ControlModifier);
        CHECK(input->text()==label&&list->count()>0&&list->currentItem());
        auto chosen=list->currentItem()->text();
        if(!list->currentItem()->data(Qt::UserRole+1).toString().isEmpty()&&!list->currentItem()->data(Qt::UserRole+2).toBool()){
            qWarning().noquote()<<"old-page alias blocked"<<label<<list->currentItem()->text();
            CHECK(false);
        }
        acted=true;info("old-page-search",label+" => "+chosen);QTest::keyClick(input,Qt::Key_Return);
    });
    inspector.start();key(w,Qt::Key_K);
    if(!acted)CHECK(QTest::qWaitFor([&]{return acted;},2500));
    inspector.stop();CHECK(QTest::qWaitFor([&]{return w.currentPage()==expected;},2000));
}
void runCoverageDistinct(Window& w){
    nav(w,Regression,3);auto run=w.findChild<QWidget*>("runPage");CHECK(run&&run->isVisible()&&stage(w)==3);
    auto t=w.findChild<QTabWidget*>("coverageWorkspaceTabs");CHECK(!t||!t->isVisible());
    nav(w,Regression,5);t=w.findChild<QTabWidget*>("coverageWorkspaceTabs");CHECK(t&&t->isVisible()&&!run->isVisible()&&stage(w)==5);
}
void shortcuts(Window& w) {
    for(auto p:{Overview,Instructions,Stimulus})nav(w,p);
    nav(w,Regression,3);nav(w,History);nav(w,Regression,5);
    const QList<int> want{Overview,Instructions,Stimulus,Regression,History,Regression};
    for(int i=0;i<6;++i){
        key(w,Qt::Key(Qt::Key_1+i));CHECK(w.currentPage()==want[i]&&stage(w)==i);
        if(i==3||i==5){auto t=w.findChild<QTabWidget*>("coverageWorkspaceTabs");auto run=w.findChild<QWidget*>("runPage");
            CHECK(run&&t&&t->isVisible()==(i==5)&&run->isVisible()==(i==3));}
        info("old-shortcut",QString("Ctrl+%1 -> page %2 stage %3").arg(i+1).arg(w.currentPage()).arg(i));
        // Ensure the actual new navigation remains focusable after each
        // keyboard route; no synthetic page setter and no hidden stage button.
    }
    key(w,Qt::Key_J);CHECK(w.currentPage()==Regression&&stage(w)==3);
    CHECK(w.findChild<QWidget*>("runPage")->isVisible()&&!w.findChild<QTabWidget*>("coverageWorkspaceTabs")->isVisible());
    key(w,Qt::Key_Return);CHECK(w.currentPage()==Review&&w.findChild<QWidget*>("reviewPage")->isVisible());
    info("old-shortcut","Ctrl+J -> actual run, Ctrl+Enter -> review only");
}
void editAndNavigate(const QString& a) {
    Window w;show(w);w.openProject(a);awaitProject(w,a);checkTopology(w);shot(w,"UX02-F1-four-zones");
    const auto disk=files(a,true);auto launch=launches.load();
    nav(w,Instructions);auto t=w.findChild<QTableView*>("workingTable");auto undo=w.findChild<QUndoStack*>();auto add=w.findChild<QPushButton*>("configAddAction");
    CHECK(t&&undo&&add&&add->isEnabled());mouse(add);CHECK(t->model()->rowCount()>0);const auto rows=t->model()->rowCount();
    cell(t,0,0);auto idx=t->currentIndex();CHECK(idx.flags().testFlag(Qt::ItemIsEditable));auto initial=idx.data().toString();int oldIndex=undo->index();
    QTest::keyClick(focus(w),Qt::Key_F2);QTest::qWait(25);auto* editor=qobject_cast<QLineEdit*>(QApplication::focusWidget());CHECK(editor&&t->isAncestorOf(editor));
    // First really commit a nonempty name. Clearing an initially empty
    // placeholder does not prove a user's changed draft was lost.
    QTest::keyClick(editor,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(editor,"UX02_BASE");
    QTest::keyClick(editor,Qt::Key_Return);QTest::qWait(40);
    CHECK(t->model()->index(0,0).data().toString()=="UX02_BASE"&&undo->index()==oldIndex+1);
    initial="UX02_BASE";oldIndex=undo->index();
    cell(t,0,0);QTest::keyClick(focus(w),Qt::Key_F2);QTest::qWait(25);editor=qobject_cast<QLineEdit*>(QApplication::focusWidget());
    CHECK(editor&&t->isAncestorOf(editor));
    // An invalid unsubmitted name must not disappear on a keyboard OR
    // pointer route. The real editor stays alive with its exact draft until
    // the user corrects it or explicitly presses Esc. c9fa860 retained the
    // actual changed value on keyboard route but destroyed it on mouse nav.
    QTest::keyClick(editor,Qt::Key_A,Qt::ControlModifier);QTest::keyClick(editor,Qt::Key_Backspace);
    CHECK(editor->text().isEmpty());
    QPointer<QLineEdit> still=editor;
    QTest::keyClick(editor,Qt::Key_3,Qt::ControlModifier);QTest::qWait(50);
    qInfo()<<"actual invalid shortcut"<<w.currentPage()<<bool(still)<< (still?still->text():QString("destroyed"))<<undo->index()<<oldIndex;
    CHECK(w.currentPage()==Instructions&&still&&still->isVisible()&&still->text().isEmpty()&&undo->index()==oldIndex);
    CHECK(t->model()->index(0,0).data().toString()==initial);
    auto* n=navigation(w);QListWidgetItem* target=nullptr;
    for(int i=0;i<n->count();++i)if(n->item(i)->data(Qt::UserRole).toInt()==Stimulus)target=n->item(i);
    CHECK(target&&n->visualItemRect(target).isValid());
    QTest::mouseClick(n->viewport(),Qt::LeftButton,Qt::NoModifier,n->visualItemRect(target).center());QTest::qWait(50);
    qInfo()<<"actual invalid mouse nav"<<w.currentPage()<<bool(still)<< (still?still->text():QString("destroyed"))<<undo->index()<<oldIndex;
    CHECK(w.currentPage()==Instructions&&still&&still->isVisible()&&still->text().isEmpty()&&undo->index()==oldIndex);
    CHECK(t->model()->index(0,0).data().toString()==initial);
    QTest::keyClick(still,Qt::Key_Escape);QTest::qWait(40);
    CHECK(w.currentPage()==Instructions&&undo->index()==oldIndex&&t->model()->index(0,0).data().toString()==initial);
    unchanged(a,disk,true);CHECK(launches.load()==launch);
    info("invalid-active-edit","invalid empty name preserved on Ctrl+3 and actual mouse navigation; Esc cancels without business file/launch/undo changes");
    // Start a fresh real edit and finish the positive route/undo below.
    cell(t,0,0);QTest::keyClick(focus(w),Qt::Key_F2);QTest::qWait(25);
    editor=qobject_cast<QLineEdit*>(QApplication::focusWidget());CHECK(editor&&t->isAncestorOf(editor));
    QTest::keyClick(editor,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(editor,"UX02_EDIT");
    CHECK(editor->text()=="UX02_EDIT"&&t->model()->index(0,0).data().toString()==initial&&undo->index()==oldIndex);
    // Reproduced on c0243b56: this real shortcut silently lost the active cell.
    QTest::keyClick(editor,Qt::Key_3,Qt::ControlModifier);QTest::qWait(40);CHECK(w.currentPage()==Stimulus);
    nav(w,Instructions);CHECK(t->model()->rowCount()==rows&&t->model()->index(0,0).data().toString()=="UX02_EDIT"&&undo->index()==oldIndex+1);
    info("cell-edit","Ctrl+3 while actual F2 editor active: original record preserved, exactly one undo entry");shot(w,"UX02-F1-retained-cell");
    for(auto p:{Overview,Ports,Parameters,Review,Instructions,Stimulus,Cases})nav(w,p);
    runCoverageDistinct(w);shot(w,"UX02-F1-coverage");nav(w,History);
    shortcuts(w);
    for(int p=Ports;p<=Review;++p){nav(w,Overview);palette(w,names.at(p),p);}
    nav(w,Instructions);CHECK(t->model()->index(0,0).data().toString()=="UX02_EDIT"&&undo->index()==oldIndex+1);
    cell(t,0,0);key(w,Qt::Key_Z);CHECK(t->model()->rowCount()==rows&&t->model()->index(0,0).data().toString()==initial&&undo->index()==oldIndex);
    QTest::qWait(400);unchanged(a,disk,true);CHECK(launches.load()==launch);
    info("single-undo","all 4 zones,9 old pages,6 shortcuts+Ctrl+J/Enter; active-cell change undone once; source/IR/Make/history files unchanged; no product launch");
}
QString runId(int i){return QString("f64033aa-114d-4ef8-9ad0-%1").arg(i,12,10,QLatin1Char('0'));}
void history(const QString& root,int i,const QString& seed) {
    auto [raw,seq]=mini_wave_fixture::events();(void)seq;auto run=runId(i);
    auto bytes=QByteArray::fromStdString(raw).replace("\"run-a\"",("\""+run+"\"").toUtf8()).replace("\"case_00042\"",("\"tc_sanity_"+seed+"\"").toUtf8());
    const auto rel="run-"+run+"/sim_tc_sanity_"+seed+".log";write(root+"/sim/log/"+rel,bytes);
    RunHistoryEntry e;e.at=QString("2026-12-28T05:00:0%1Z").arg(i);e.state="controlled UX02 historical UI fixture";e.exitCode=1;
    auto& req=e.summary.request;req.runId=run;req.target="sim";req.kind=RunKind::Single;req.testcase="tc_sanity";req.seed=seed;req.transactions="1";req.requestedJobs=req.effectiveJobs=1;
    req.pairs={{req.testcase,seed}};e.summary.tasks={{{req.testcase,seed},TaskState::Failed,true,4,{}}};e.summary.counts.tasks=e.summary.counts.completed=e.summary.counts.unpassed=e.summary.counts.failed=1;
    e.summary.counts.collected=e.summary.counts.applicable=true;e.summary.process=ProcessDisposition::Nonzero;
    e.proof.directory="run-"+run;e.proof.logs.insert(rel,QCryptographicHash::hash(bytes,QCryptographicHash::Sha256));CHECK(persistRunHistory(root,e));
}
QWidget* board(Window& w){auto h=w.findChild<QWidget*>("runHistory");CHECK(h&&h->isVisible());return h;}
QWidget* evidence(Window& w){auto e=board(w)->findChild<QWidget*>("eventEvidencePanel");CHECK(e);return e;}
void chooseFailure(Window& w,int record,const QString& seed) {
    nav(w,History);auto b=board(w);row(b->findChild<QTreeWidget*>("runHistoryList"),record);row(b->findChild<QTreeWidget*>("runHistoryTasks"),0);
    CHECK(ctx(w).value("seed").toString()==seed);
}
QVariantMap visibleEvent(Window& w,const QString& seed) {
    auto e=evidence(w);CHECK(QTest::qWaitFor([&]{return e->property("eventState").toString()=="ready";},6000));
    mouse(e->findChild<QPushButton*>("eventTimelineFirst"));auto actual=e->findChild<QPlainTextEdit*>("eventTimelineRecord");
    CHECK(actual&&!actual->toPlainText().isEmpty());
    auto c=ctx(w);CHECK(c["seed"].toString()==seed&&c["channel"].toString()=="ADD"&&c["transaction"].toString()=="7"&&c["field"].toString()=="bus");
    mouse(e->findChild<QPushButton*>("eventMiniWaveToggle"));auto wave=e->findChild<QWidget*>("miniWavePanel");
    CHECK(wave&&QTest::qWaitFor([&]{return wave->property("miniWaveState").toString()=="ready";},5000));
    mouse(wave->findChild<QPushButton*>("miniWaveZoomIn"));
    const auto lo=wave->property("miniWaveFirstTick").toULongLong(),hi=wave->property("miniWaveLastTick").toULongLong();CHECK(hi>lo&&hi-lo<64);
    CHECK(QTest::qWaitFor([&]{auto v=ctx(w);return v["windowFirst"].toString()==QString::number(lo)&&v["windowLast"].toString()==QString::number(hi);},2000));
    c=ctx(w);return c;
}
void sameFailure(const QVariantMap& a,const QVariantMap& b){
    for(auto k:{"project","run","task","case","seed","channel","transaction","field","eventSeq","windowFirst","windowLast"}){
        if(a.value(k)!=b.value(k))qWarning()<<"history context mismatch"<<k<<"prior"<<b.value(k)<<"now"<<a.value(k);
        CHECK(a.value(k)==b.value(k));
    }
}
void userOpen(Window& w,const QString& folder) {
    bool picked=false,same=false;QTimer inspector;inspector.setInterval(25);
    QObject::connect(&inspector,&QTimer::timeout,&w,[&]{
        if(auto d=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());d&&!picked) {
            auto e=d->findChild<QLineEdit*>("fileNameEdit");CHECK(e&&e->isVisible());
            picked=true;mouse(e);QTest::keyClick(e,Qt::Key_A,Qt::ControlModifier);QApplication::clipboard()->setText(folder);QTest::keyClick(e,Qt::Key_V,Qt::ControlModifier);CHECK(e->text()==folder);
            QTest::keyClick(e,Qt::Key_Return);
        } else if(auto choice=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());choice&&picked&&!same){
            for(auto b:choice->buttons())if(b->text()=="当前窗口"){same=true;inspector.stop();mouse(b);return;}
        }
    });
    inspector.start();key(w,Qt::Key_O);
    if(!same)CHECK(QTest::qWaitFor([&]{return same;},5000));
    inspector.stop();CHECK(picked&&same);
}
void draftStay(Window& w,const QString& A,const QString& B) {
    nav(w,Ports);auto t=w.findChild<QTableView*>("workingTable");CHECK(t);
    int pin=-1;for(int i=0;i<t->model()->rowCount();++i)if(t->model()->index(i,0).data().toString()=="din")pin=i;
    CHECK(pin>=0);cell(t,pin,0);mouse(w.findChild<QPushButton*>("portStimulus"));
    CHECK(w.currentPage()==Stimulus);auto pane=dynamic_cast<StimulusPage*>(w.findChild<QWidget*>("stimQuick"));CHECK(pane&&pane->isVisible());
    auto combo=pane->findChild<QComboBox*>("stimSignal");auto prev=pane->findChild<QPlainTextEdit*>("constraintPreview");CHECK(combo&&prev&&combo->currentText()=="din");
    mouse(pane->findChild<QPushButton*>("stimOne"));CHECK(pane->editing());
    const auto dump=[&](const QString& label){
        auto value=pane->findChild<QLineEdit*>("constraintValue");auto type=pane->findChild<QComboBox*>("constraintKind");
        auto mode=pane->findChild<QComboBox*>("stimWriteMode");auto problem=pane->findChild<QLabel*>("constraintError");
        auto apply=pane->findChild<QPushButton*>("stimApply");
        qInfo().noquote()<<"draft-state"<<label<<"editing"<<pane->editing()<<"pin"<<combo->currentText()
            <<"owner"<<pane->sourceSignal()<<"revision"<<QString::fromUtf8(QJsonDocument(QJsonObject{{"rev",pane->sourceRevision()}}).toJson(QJsonDocument::Compact))
            <<"type/value"<<(type?type->currentText():QString{})<<(value?value->text():QString{})<<"mode"<<(mode?mode->currentIndex():-1)
            <<"preview"<<prev->toPlainText()<<"problem"<<(problem?problem->text():QString{})<<"apply enabled"<<(apply&&apply->isEnabled());
    };
    dump("first");
    const auto text=prev->toPlainText();const auto Afiles=files(A),Bfiles=files(B);auto selected=ctx(w);auto n=launches.load();
    userOpen(w,B);auto stay=w.findChild<QPushButton*>("stimTransitionStay");CHECK(QTest::qWaitFor([&]{return stay&&stay->isVisible()&&stay->isEnabled();},2500));mouse(stay);
    CHECK(w.project()==A&&w.currentPage()==Stimulus&&pane->editing()&&combo->currentText()=="din"&&prev->toPlainText()==text&&ctx(w)==selected);
    unchanged(A,Afiles);unchanged(B,Bfiles);CHECK(launches.load()==n);info("cancel-switch","real directory chooser + current-window choice + stay: source, pin, staged value, context, files all unchanged");
    // A draft can remain open behind another task zone. Stay must return
    // the user to that *original* route/tab rather than strand them on Stimulus.
    nav(w,Regression,5);dump("hidden-on-coverage");auto tabs=w.findChild<QTabWidget*>("coverageWorkspaceTabs");CHECK(tabs&&tabs->isVisible()&&tabs->count()>2);
    auto bar=tabs->tabBar();auto point=bar->tabRect(2).center();hit(bar,point);QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,point);
    CHECK(tabs->currentIndex()==2&&pane->editing());const auto fromCoverage=ctx(w);auto guard=files(A);
    userOpen(w,B);CHECK(QTest::qWaitFor([&]{return stay->isVisible()&&stay->isEnabled();},2500));dump("second prompt");mouse(stay);dump("coverage restored");
    CHECK(w.project()==A&&w.currentPage()==Regression&&stage(w)==5&&tabs->isVisible()&&tabs->currentIndex()==2&&ctx(w)==fromCoverage);
    nav(w,Stimulus);dump("returned Stimulus");if(!(pane->editing()&&combo->currentText()=="din"&&prev->toPlainText()==text))
        qWarning().noquote()<<"hidden-stay draft: editing"<<pane->editing()<<"pin"<<combo->currentText()<<"preview"<<prev->toPlainText()<<"expected"<<text;
    CHECK(pane->editing()&&combo->currentText()=="din"&&prev->toPlainText()==text);unchanged(A,guard);unchanged(B,Bfiles);CHECK(launches.load()==n);
    info("cancel-switch-hidden-draft","stay returns original coverage stage/tab and exact task context; hidden stimulus draft preserved, no writes or process");shot(w,"UX02-F4-hidden-draft-preserved");
    mouse(pane->findChild<QPushButton*>("stimCancel"));CHECK(!pane->editing());
}
void emptyB(Window& w,const QString& B) {
    const auto c=ctx(w);CHECK(w.project()==B&&c.value("project").toString()==B);
    for(auto k:{"run","task","seed","transaction","field","eventSeq","windowFirst","windowLast","parameter"})CHECK(c.value(k).toString().isEmpty());
    auto ver=w.findChild<QLabel*>("version");CHECK(ver&&!ver->text().contains("过期")&&!ver->text().contains("待回写"));
}
#ifdef SVUT_UX02_OBSERVERS
void laterResult(Window& w,const QString& A,const QString& B) {
    // Start an actual A event load, then an independent actual stale-input
    // poll. The wrapper only changes scheduling. Neither callback is authored
    // by the test; their captured result objects are production futures.
    chooseFailure(w,1,"00042");
    CHECK(QTest::qWaitFor([&]{return evidence(w)->property("eventState").toString()=="ready";},6000));
    auto oldEvent=QPointer<QWidget>(evidence(w));auto oldBoard=QPointer<QWidget>(board(w));auto records=oldBoard->findChild<QTreeWidget*>("runHistoryList");
    const auto pre=held.size();capture=true;row(records,0);row(oldBoard->findChild<QTreeWidget*>("runHistoryTasks"),0);
    CHECK(QTest::qWaitFor([&]{return oldEvent&&oldEvent->property("eventState").toString()=="loading"&&held.size()>pre;},3000));
    capture=false;const auto eventWorkers=held.size()-pre;
    QSet<QFutureWatcherBase*> watchers;
    for(auto q:w.findChildren<QFutureWatcherBase*>(QString(),Qt::FindDirectChildrenOnly))watchers.insert(q);
    const auto before=held.size();capture=true;
    const auto rtl=A+"/tb/env/dut_rm.sv";const auto originalRtl=read(rtl);write(rtl,originalRtl+"\n// isolated UX02 delayed-poll input change\n");
    QPointer<QFutureWatcherBase> poll;
    const bool queued=QTest::qWaitFor([&]{
        if(held.size()<=before)return false;
        for(auto q:w.findChildren<QFutureWatcherBase*>(QString(),Qt::FindDirectChildrenOnly))
            if(!watchers.contains(q)&&!q->isFinished()){poll=q;return true;}
        return false;
    },5000);
    capture=false;CHECK(queued&&poll&&held.size()>before);
    bool finished=false;QObject::connect(poll.data(),&QFutureWatcherBase::finished,&w,[&]{finished=true;});
    info("late-workers-held",QString("actual A event task(s)=%1 and actual A poll queued=%2 while UI is active").arg(eventWorkers).arg(held.size()-before));
    // Other project loads are not delayed. The poll from A must still be
    // pending after B has loaded, or the experiment doesn't exercise latency.
    userOpen(w,B);awaitProject(w,B);CHECK(!oldEvent&&!oldBoard&&poll&&!poll->isFinished()&&!finished);
    emptyB(w,B);const auto Bfiles=files(B);const auto Bctx=ctx(w);auto n=launches.load();
    auto jobs=std::move(held);held.clear();
    info("late-workers-release",QString("releasing %1 original A QRunnables only after B loaded").arg(jobs.size()));
    for(auto j:jobs)__real__ZN11QThreadPool5startEP9QRunnablei(j.pool,j.runnable,j.priority);
    CHECK(QThreadPool::globalInstance()->waitForDone(15000));CHECK(QTest::qWaitFor([&]{return finished;},5000));
    QTest::qWait(200);emptyB(w,B);CHECK(ctx(w)==Bctx&&launches.load()==n);unchanged(B,Bfiles);
    nav(w,History);CHECK(board(w)->findChild<QTreeWidget*>("runHistoryList")->topLevelItemCount()==0);
    CHECK(ctx(w)["run"].toString().isEmpty());
    info("late-worker-finished","actual old poll finished signal delivered after B; old event board destroyed; B selection/stale state/files untouched, no history injected");shot(w,"UX02-B-after-old-worker");
    // Restore the temporary external-drift stimulus, after the original A
    // result has actually returned and been rejected. Reopening A now
    // tests the original valid input and immutable archived history.
    write(rtl,originalRtl);CHECK(read(rtl)==originalRtl);
    info("external-fixture-restored","A test-only source bytes restored AFTER late result while B active");
}
#endif
void historyAndSwitch(const QString& A,const QString& B,bool testDraft=true) {
    Window w;show(w);w.openProject(A);awaitProject(w,A);checkTopology(w);
    chooseFailure(w,1,"00042");auto source=visibleEvent(w,"00042");shot(w,"UX02-A-history-wave");const auto Afiles=files(A);auto n=launches.load();
    for(auto p:{Overview,Ports,Parameters,Review,Instructions,Stimulus,Cases}){nav(w,p);info("event-navigation",names.at(p));sameFailure(ctx(w),source);}
    runCoverageDistinct(w);info("event-navigation","coverage");sameFailure(ctx(w),source);nav(w,History);info("event-navigation","history");sameFailure(ctx(w),source);
    auto e=evidence(w);auto wave=e->findChild<QWidget*>("miniWavePanel");
    CHECK(wave&&wave->property("miniWaveFirstTick").toULongLong()==source["windowFirst"].toULongLong()&&wave->property("miniWaveLastTick").toULongLong()==source["windowLast"].toULongLong());
    CHECK(launches.load()==n);unchanged(A,Afiles);info("event-roundtrip","all four zones retain existing exact run/seed/transaction/field and zoom window; no run/write");
    if(testDraft)draftStay(w,A,B);
#ifdef SVUT_UX02_OBSERVERS
    laterResult(w,A,B);
#endif
    userOpen(w,A);awaitProject(w,A);chooseFailure(w,1,"00042");auto again=visibleEvent(w,"00042");
    for(auto k:{"project","run","task","case","seed","transaction","field","eventSeq"})CHECK(again[k]==source[k]);
    info("A-B-A","A→B→A went through actual directory chooser and current-window choice; original historical evidence selected again by exact seed/event, no B contamination");shot(w,"UX02-A-returned-exact-history");
}
}
int main(int argc,char**argv){
#ifndef SVUT_UX02_OBSERVERS
    qCritical()<<"UX02 actual delayed future and process observers unavailable; NOT VERIFIED";return 77;
#else
    QTemporaryDir tmp;CHECK(tmp.isValid()&&(argc==3||(argc==4&&(QString::fromLocal8Bit(argv[3])=="--later-states"||QString::fromLocal8Bit(argv[3])=="--future-only"))));
    const bool laterOnly=argc==4;
    if(laterOnly)info("diagnostic-only","UX02 historical/cancel/late callback only; never fulfills full UX02 gate");
    for(auto name:{"HOME","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","XDG_RUNTIME_DIR"}){
        auto p=tmp.filePath(name);CHECK(QDir().mkpath(p));QFile::setPermissions(p,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner);qputenv(name,QFile::encodeName(p));}
    for(auto f:{QSettings::IniFormat,QSettings::NativeFormat}){QSettings::setPath(f,QSettings::UserScope,tmp.filePath("prefs/user"));QSettings::setPath(f,QSettings::SystemScope,tmp.filePath("prefs/system"));}
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){const auto screen=tmp.filePath("screen.json");
        write(screen,R"json({"synchronousWindowSystemEvents":false,"windowFrameMargins":true,"screens":[{"name":"UX02","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json");
        qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(screen));}
    QApplication app(argc,argv);const QString exe=QString::fromLocal8Bit(argv[1]),rtl=QString::fromLocal8Bit(argv[2]);
    const auto f1=tmp.filePath("F1"),A=tmp.filePath("A"),B=tmp.filePath("B"),rtlB=tmp.filePath("B-input/increment.sv");
    auto different=read(rtl);CHECK(different.contains("W=16"));different.replace("W=16","W=9");write(rtlB,different);
    cli(exe,{"blueprint","generate","alu-pipeline",f1,"--variant","normal"});
    cli(exe,{"project-ir","create",rtl,A});cli(exe,{"project-ir","create",rtlB,B});
    history(A,1,"00042");history(A,2,"00043");
    if(!laterOnly)editAndNavigate(f1+"/project");
    historyAndSwitch(A,B,argc!=4||QString::fromLocal8Bit(argv[3])!="--future-only");
    CHECK(held.isEmpty()&&!capture);info("boundary","actual offscreen Qt UI, controlled historical-event fixture (no simulator claim), actual delayed QtConcurrent work and real product launch observer; not native desktop or designer pilot");
    return laterOnly?77:0;
#endif
}
