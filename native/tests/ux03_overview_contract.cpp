// UX03 independent real GUI acceptance driver. Fixture preparation is
// deliberately not a pass. Register only after UX02 prerequisite closes.
#include "ux03_acceptance_fixture.hpp"
#include "ux02_visible_routes.hpp"
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtTest>
#include <QtWidgets>
#include <atomic>
using namespace svut::desktop;
using ux03_fixture::Projects;
#define CHECK(x) do{if(!(x))qFatal("UX03 independent line %d: %s",__LINE__,#x);}while(false)
namespace { std::atomic<unsigned long long> launches{0}; }

// Observe actual product call sites, do not stub or prevent their system calls.
// Linux integration uses --wrap with the exact symbols referenced by svut's
// static product libraries. A successful real CLI fixture and a real busy
// process must increase the counter before zero-launch guards are tested.
#ifdef SVUT_UX03_OBSERVERS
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


#ifdef SVUT_UX03_OBSERVERS
// Delay the actual QtConcurrent open/verification workers, not fabricated
// results, so the no-action state is observable deterministically.
namespace {
struct HeldOpen {QThreadPool* pool;QRunnable* job;int priority;};
QList<HeldOpen> heldOpen;bool captureOpen=false;
}
extern "C" void __real__ZN11QThreadPool5startEP9QRunnablei(QThreadPool*,QRunnable*,int);
extern "C" void __wrap__ZN11QThreadPool5startEP9QRunnablei(QThreadPool* pool,QRunnable* job,int priority){
    if(captureOpen&&qApp&&QThread::currentThread()==qApp->thread()){heldOpen.push_back({pool,job,priority});return;}
    __real__ZN11QThreadPool5startEP9QRunnablei(pool,job,priority);
}
#else
namespace {QList<int> heldOpen;bool captureOpen=false;}
#endif
namespace {
using namespace ux03_fixture;
void trace(const QString& phase,const QJsonObject& data={}){
    auto row=data;row["phase"]=phase;qInfo().noquote()<<QJsonDocument(row).toJson(QJsonDocument::Compact);
}
void shot(QWidget* w,const QString& id){
    const auto dir=qEnvironmentVariable("SVUT_UX03_SHOTS");if(dir.isEmpty())return;
    CHECK(QDir().mkpath(dir)&&w->grab().save(QDir(dir).filePath(id+".png")));
    trace("actual-screenshot",{{"id",id}});
}
void visibleClick(QWidget* w){CHECK(ux02_routes::mouse(w));}
void show(Window& w){
    const auto r=QGuiApplication::primaryScreen()->availableGeometry();CHECK(r.width()>=1280&&r.height()>=900);
    w.resize(qMin(1500,r.width()-20),qMin(900,r.height()-20));w.move(r.topLeft()+QPoint(4,4));w.show();
    CHECK(QTest::qWaitForWindowExposed(&w,4000));w.activateWindow();CHECK(QTest::qWaitForWindowActive(&w,4000));
}
void home(Window& w){ if(w.currentPage()!=Overview)CHECK(ux02_routes::nav(w,Overview));QTest::qWait(40); }
void openFixture(Window& w,const QString& path){
    // Only fixture setup, not a counted user action. AC UX03-02 exercises
    // the actual file chooser separately and checks every file afterward.
    w.openProject(path);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==path;},15000));home(w);
}
QString txt(QAbstractButton* b){return b?b->text().trimmed():QString{};}
QString label(Window& w,const char* id){
    auto* l=w.findChild<QLabel*>(id);CHECK(l&&l->isVisible()&&!l->text().trimmed().isEmpty());return l->text();
}
bool actual(QWidget* w){
    if(!w||!w->isVisible()||w->rect().isEmpty())return false;
    auto p=w->rect().center();auto g=w->mapToGlobal(p);auto* hit=QApplication::widgetAt(g);
    return w->visibleRegion().contains(p)&&hit&&(hit==w||w->isAncestorOf(hit))&&w->screen()->availableGeometry().contains(g);
}
QJsonArray buttons(QWidget* container){
    CHECK(container&&container->isVisible());QJsonArray a;
    for(auto* b:container->findChildren<QAbstractButton*>()){
        if(!b->isVisible()||qobject_cast<QCheckBox*>(b)||qobject_cast<QRadioButton*>(b))continue;
        auto text=txt(b);if(text.isEmpty())text=b->accessibleName().trimmed();if(text.isEmpty())text=b->toolTip().trimmed();
        a.append(QJsonObject{{"id",b->objectName()},{"text",text},{"enabled",b->isEnabled()},{"actual_hit",actual(b)}});
    }
    return a;
}
QStringList riskHud(Window& w){
    auto* hud=w.findChild<QWidget*>("trustHud");CHECK(hud&&hud->isVisible());
    QStringList out;
    for(auto id:{"trustProject","trustSource","trustBackend","trustExecution","trustAudit","trustQualification","trustVersion","trustApplicability"}){
        auto* field=hud->findChild<QLabel*>(id);CHECK(field&&field->isVisible()&&!field->text().trimmed().isEmpty());
        CHECK(!field->accessibleDescription().isEmpty());out<<field->text();
    }
    return out;
}
QWidget* overview(Window& w){auto* h=w.findChild<QWidget*>("overviewPane");CHECK(h&&h->isVisible()&&w.currentPage()==Overview);return h;}
QAbstractButton* primary(Window& w){
    return w.findChild<QAbstractButton*>(w.project().isEmpty()?"overviewCreate":"overviewPrimary");
}
bool isNavigationOnly(const QString& id,const QString& text){
    return id.startsWith("overviewStep")&&QStringList{"检查端口","查看条件","编辑激励","选择用例"}.contains(text);
}
bool expectedText(const QString& actual,const QStringList& alternatives){
    for(const auto& x:alternatives)if(actual.contains(x))return true;
    return false;
}
QAbstractButton* state(Window& w,const QString& id,const QStringList& expected,bool requireEnabled=true){
    home(w);auto* root=overview(w);QAbstractButton* p=nullptr;
    const bool match=QTest::qWaitFor([&]{
        p=primary(w);return p&&p->isVisible()&&expectedText(txt(p),expected)&&(!requireEnabled||p->isEnabled());
    },10000);
    // Record actual observable result before failing a mismatch. Do not
    // accept a developer's claimed state enum or hidden QAction as proof.
    const auto inventory=buttons(root);const auto hud=riskHud(w);
    trace("state-budget",{{"state",id},{"primary",txt(p)},{"buttons",inventory},{"hud",QJsonArray::fromStringList(hud)},
         {"busy",w.loading()},{"launch_attempts",qint64(launches.load())}});
    shot(&w,"UX03-"+id);
    CHECK(match&&p&&actual(p));
    if(!w.project().isEmpty()){
        auto* risk=w.findChild<QLabel*>("overviewRisk");
        CHECK(risk&&risk->isVisible()&&!risk->visibleRegion().isEmpty()&&!risk->text().trimmed().isEmpty());
        const auto t=risk->text();CHECK(t.contains("LIMITED")&&expectedText(t,{"正式签核","正式功能签核","不可正式"}));
        if(id=="binding-incomplete")CHECK(t.contains("phase_a")&&t.contains("clear_a"));
        if(id=="functional-fail")CHECK(t.contains("dout")&&t.contains("0x0029")&&t.contains("0x002a")&&t.contains("00041"));
        if(id=="modified-retest")CHECK(expectedText(t,{"旧结果","过期","历史原判","原样重放"}));
        if(id=="interface-conflict-priority")CHECK(t.contains("接口")&&expectedText(t,{"审阅","禁止","不允许"}));
        if(id.startsWith("executing"))CHECK(expectedText(t,{"不能并发","停止","重复启动"}));
        if(id=="bad-evidence")CHECK(expectedText(t,{"不可核对","未采集","修复","重新采集","缺失"})&&!t.contains("KIND=DIFF"));
        trace("always-visible-risk",{{"state",id},{"text",t}});
    }
    int other=0,primaryCount=0;
    QStringList otherText;
    for(const auto& v:inventory){
        auto b=v.toObject();const auto text=b["text"].toString(),name=b["id"].toString();
        if(name==p->objectName()){++primaryCount;continue;}
        if(isNavigationOnly(name,text))continue;
        // Budget counts disabled wall entries too; hidden controls are
        // excluded by inventory. Recent links are navigation into the
        // same Open category, not extra start/run actions.
        if(w.project().isEmpty()&&(name=="recentProject"||name=="overviewRecent"||text.startsWith("打开 ")))continue;
        ++other;otherText<<text;
    }
    CHECK(primaryCount==1&&other<=2);
    // First-to-task primary must not coexist with its actual submit
    // button in another mounted panel. Observe actual visibility, not
    // just a role property on the alleged primary.
    if(id=="ready"||id=="hot-ready"||id=="modified-retest"){
        for(auto* submit:w.findChildren<QAbstractButton*>())
            if(submit->objectName()=="start"||submit->objectName()=="hotReverifyRun"||submit->objectName()=="tableRun")
                CHECK(!submit->isVisible());
    }
    if(w.project().isEmpty()){
        CHECK(other==2&&std::any_of(otherText.cbegin(),otherText.cend(),[](const QString& x){return x.contains("打开");})&&
              std::any_of(otherText.cbegin(),otherText.cend(),[](const QString& x){return x.contains("体验")||x.contains("示例");}));
        for(auto* v:root->findChildren<QTableView*>())CHECK(!v->isVisible());
        for(auto* v:root->findChildren<QPlainTextEdit*>())CHECK(!v->isVisible());
    }
    trace("entry-budget-pass",{{"state",id},{"primaryCount",primaryCount},{"secondaryCount",other}});
    return p;
}
void noRunOrWrite(const QString& path,const QMap<QString,QByteArray>& before,unsigned long long launchesBefore,bool allowDraft=false){
    CHECK(launches.load()==launchesBefore&&fingerprint(path,allowDraft)==before);
}
QWidget* runPane(Window& w){auto* p=w.findChild<QWidget*>("runPage");CHECK(p&&p->isVisible());return p;}
bool launchLabel(QAbstractButton* b){
    const QString n=b->objectName(),t=txt(b);
    return n=="start"||n=="startBatch"||n=="startDisk"||t.contains("启动仿真")||t.contains("启动回归")||t.contains("按磁盘版本运行")||t.contains("运行所选用例");
}
QAbstractButton* runBudget(Window& w,bool busy){
    auto* panel=runPane(w);QList<QAbstractButton*> visible,enabled;
    for(auto* b:panel->findChildren<QAbstractButton*>())if(b->isVisible()&&launchLabel(b)){
        visible<<b;if(b->isEnabled())enabled<<b;
    }
    trace("run-launch-budget",{{"busy",busy},{"visible",visible.size()},{"enabled",enabled.size()},{"buttons",buttons(panel)}});
    if(busy){CHECK(enabled.isEmpty());return nullptr;}
    CHECK(visible.size()==1&&enabled.size()==1&&actual(enabled.first()));
    return enabled.first();
}
void choose(QComboBox* b,const QString& value){
    CHECK(b&&b->isVisible()&&b->isEnabled()&&b->findText(value)>=0);
    if(b->currentText()==value)return;
    visibleClick(b);auto* v=b->view();CHECK(QTest::qWaitFor([&]{return v->isVisible();},2000));
    QTest::keyClick(v,Qt::Key_Home);
    for(int i=0;i<=b->count()&&v->currentIndex().row()!=b->findText(value);++i)QTest::keyClick(v,Qt::Key_Down);
    CHECK(v->currentIndex().row()==b->findText(value));QTest::keyClick(v,Qt::Key_Return);
    CHECK(b->currentText()==value);
}
void text(QLineEdit* e,const QString& value){
    CHECK(e&&e->isVisible()&&e->isEnabled());visibleClick(e);QTest::keyClick(e,Qt::Key_A,Qt::ControlModifier);
    QApplication::clipboard()->setText(value);QTest::keyClick(e,Qt::Key_V,Qt::ControlModifier);CHECK(e->text()==value);
}
QAbstractButton* namedOrText(QWidget* root,const QStringList& ids,const QStringList& words){
    for(const auto& id:ids)if(auto* b=root->findChild<QAbstractButton*>(id);b&&b->isVisible())return b;
    for(auto* b:root->findChildren<QAbstractButton*>())if(b->isVisible()&&std::any_of(words.cbegin(),words.cend(),[&](const QString& x){return txt(b).contains(x);}))return b;
    return nullptr;
}
bool actualFileMenu(Window& w,const QString& exactName){
    auto* menu=w.findChild<QMenu*>("fileMenu");auto* bar=w.findChild<QMenuBar*>("studioMenu");CHECK(menu&&bar);
    auto rect=bar->actionGeometry(menu->menuAction());CHECK(rect.isValid()&&ux02_routes::hit(bar,rect.center()));
    QTest::mouseClick(bar,Qt::LeftButton,{},rect.center());
    CHECK(QTest::qWaitFor([&]{return menu->isVisible();},2000));QAction* action=nullptr;
    for(auto* a:menu->actions())if(a->isVisible()&&a->text().contains(exactName)){CHECK(!action);action=a;}
    CHECK(action&&action->isEnabled()&&ux02_routes::menuHit(menu,action));
    // This is activation of the real opened menu, not a shortcut.
    CHECK(ux02_routes::selectMenuKey(menu,action));QTest::keyClick(menu,Qt::Key_Return);return true;
}
void busyOpenRejected(Window& w,const QString& root){
    auto* menu=w.findChild<QMenu*>("fileMenu");auto* bar=w.findChild<QMenuBar*>("studioMenu");
    CHECK(menu&&bar&&w.loading());const auto rect=bar->actionGeometry(menu->menuAction());CHECK(rect.isValid()&&ux02_routes::hit(bar,rect.center()));
    const auto n=launches.load();QTest::mouseClick(bar,Qt::LeftButton,{},rect.center());
    CHECK(QTest::qWaitFor([&]{return menu->isVisible();},2000));QAction* open=nullptr;
    for(auto* a:menu->actions())if(a->isVisible()&&a->text().contains("打开工程")){CHECK(!open);open=a;}
    CHECK(open&&ux02_routes::menuHit(menu,open));
    if(open->isEnabled()){
        // The legacy QAction may report the busy guard instead of disabling.
        // Activate the real visible item with a watchdog in case of an
        // unexpected chooser. An unexpected modal is unequivocally red.
        bool unexpected=false;QTimer t;t.setSingleShot(true);QObject::connect(&t,&QTimer::timeout,&w,[&]{
            if(auto* modal=QApplication::activeModalWidget()){unexpected=true;QTest::keyClick(modal,Qt::Key_Escape);}
        });
        t.start(1500);CHECK(ux02_routes::selectMenuKey(menu,open));QTest::keyClick(menu,Qt::Key_Return);t.stop();
        CHECK(!unexpected&&!QApplication::activeModalWidget());
    }else{
        const auto p=menu->actionGeometry(open).center();QTest::mouseClick(menu,Qt::LeftButton,{},p);
        if(menu->isVisible())QTest::keyClick(menu,Qt::Key_Escape);
    }
    QTest::qWait(30);CHECK(w.project()==root&&w.loading()&&launches.load()==n);
    trace("busy-open-blocked",{{"actual-menu-guard",true},{"no-launch",true}});
}
void actualOpen(Window& w,const QString& target,bool finish=true){
    int step=0;bool timedOut=false;QElapsedTimer elapsed;elapsed.start();QTimer timer;timer.setInterval(35);
    QObject::connect(&timer,&QTimer::timeout,&w,[&]{
        auto* modal=QApplication::activeModalWidget();if(elapsed.elapsed()>12000){timedOut=true;timer.stop();if(modal)QTest::keyClick(modal,Qt::Key_Escape);return;}
        if(step==0){
            if(auto* d=qobject_cast<QFileDialog*>(modal);d&&d->isVisible()){
                auto* f=d->findChild<QLineEdit*>("fileNameEdit");CHECK(f);text(f,target);++step;QTest::keyClick(f,Qt::Key_Return);
            }
        }else if(auto* box=qobject_cast<QMessageBox*>(modal);box&&box->isVisible()){
            auto* b=namedOrText(box,{},{"当前窗口"});CHECK(b);++step;visibleClick(b);
        }else if(!w.loading()&&w.project()==target)timer.stop();
    });
    timer.start();
    if(w.project().isEmpty())visibleClick(w.findChild<QAbstractButton*>("overviewOpen"));
    else CHECK(actualFileMenu(w,"打开工程"));
    if(finish)CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==target;},15000));
    else CHECK(w.loading()&&!heldOpen.isEmpty());
    timer.stop();CHECK(step>=1&&!timedOut);
    trace("actual-open",{{"current-window-choice",step==2},{"finished",finish}});
}
void advancedCancel(Window& w,const Projects& p,const QString& attempted,bool modify){
    const auto before=fingerprint(p.base);const auto n=launches.load();
    bool chooser=false,form=false,timedOut=false;QElapsedTimer elapsed;elapsed.start();QTimer timer;timer.setInterval(35);
    QObject::connect(&timer,&QTimer::timeout,&w,[&]{
        auto* modal=QApplication::activeModalWidget();if(elapsed.elapsed()>10000){timedOut=true;timer.stop();if(modal)QTest::keyClick(modal,Qt::Key_Escape);return;}
        if(!chooser){
            if(auto* d=qobject_cast<QFileDialog*>(modal);d&&d->isVisible()){
                auto* file=d->findChild<QLineEdit*>("fileNameEdit");CHECK(file);text(file,p.source);chooser=true;QTest::keyClick(file,Qt::Key_Return);
            }
            return;
        }
        if(!modal||modal->objectName()!="newProjectSetup"||form)return;
        form=true;timer.stop();QTest::qWait(80);
        auto* canonical=modal->findChild<QCheckBox*>("newProjectCanonical");
        auto* clock=modal->findChild<QLineEdit*>("newProjectClock");auto* edge=modal->findChild<QComboBox*>("newProjectEdge");
        auto* reset=modal->findChild<QLineEdit*>("newProjectReset");auto* polarity=modal->findChild<QComboBox*>("newProjectPolarity");
        auto* path=modal->findChild<QLineEdit*>("newProjectPath");
        CHECK(canonical&&clock&&edge&&reset&&polarity&&path);
        CHECK(!canonical->isVisible());
        auto* fold=namedOrText(modal,{"newProjectAdvancedToggle","newProjectAdvanced","newProjectMore"},{"高级配置","高级选项","更多配置"});
        CHECK(fold&&actual(fold));shot(modal,modify?"UX03-import-default":"UX03-import-other-default");
        visibleClick(fold);QTest::qWait(50);CHECK(canonical->isVisible()&&clock->isVisible()&&edge->isVisible()&&reset->isVisible()&&polarity->isVisible());
        CHECK(canonical->isChecked()&&clock->text().isEmpty()&&reset->text().isEmpty()&&edge->currentText()=="posedge"&&polarity->currentIndex()==0);
        if(modify){
            text(path,attempted);text(clock,"clk");choose(edge,"negedge");text(reset,"rst_n");choose(polarity,"high");
            visibleClick(fold);QTest::qWait(50);CHECK(!canonical->isVisible());
            QStringList summary;
            for(auto* l:modal->findChildren<QLabel*>())if(l->isVisible())summary<<l->text();
            const auto s=summary.join(" ");trace("advanced-collapsed-summary",{{"visible",s}});
            CHECK(s.contains("clk")&&s.contains("negedge")&&s.contains("rst_n")&&s.contains("high"));
            shot(modal,"UX03-import-nondefault-collapsed");
            visibleClick(fold);QTest::qWait(50);
            CHECK(clock->isVisible()&&clock->text()=="clk"&&edge->currentText()=="negedge"&&reset->text()=="rst_n"&&polarity->currentText()=="high");
            shot(modal,"UX03-import-nondefault-restored");
        }
        auto* box=modal->findChild<QDialogButtonBox*>();CHECK(box);visibleClick(box->button(QDialogButtonBox::Cancel));
    });
    timer.start();
    if(w.project().isEmpty())visibleClick(primary(w));else CHECK(actualFileMenu(w,"新建"));
    timer.stop();CHECK(chooser&&form&&!timedOut&&!QFileInfo::exists(attempted));
    noRunOrWrite(p.base,before,n);
    trace("advanced-cancel-zero-write",{{"modified",modify},{"project-still-open",!w.project().isEmpty()}});
}
void noChecks(Window& w,const QString& project,QAbstractButton* p){
    auto before=fingerprint(project);auto n=launches.load();bool editorObserved=false,visibleInvalidReason=false;QTimer timer;timer.setInterval(30);
    QObject::connect(&timer,&QTimer::timeout,&w,[&]{
        if(auto* modal=QApplication::activeModalWidget();modal&&modal->isVisible()){
            if(auto* warning=qobject_cast<QMessageBox*>(modal)){
                const QString actualMessage=warning->text()+warning->informativeText();
                auto normalized=actualMessage;normalized.remove(QRegularExpression("\\s+"));
                trace("actual-invalid-table-message",{{"text",actualMessage}});
                CHECK(project.contains("f2-invalid")&&normalized.contains("第2行")&&normalized.contains("result")&&normalized.contains("13位有符号值"));
                visibleInvalidReason=true;editorObserved=true;timer.stop();
                auto* close=warning->button(QMessageBox::Ok);CHECK(close&&close->isVisible());visibleClick(close);return;
            }
            CHECK(modal->objectName()=="tableCheckDialog"||modal->windowTitle().contains("期望"));
            auto* table=modal->findChild<QTableWidget*>("tableVectors");CHECK(table&&table->isVisible());
            auto* run=modal->findChild<QPushButton*>("tableRun");CHECK(run&&!run->isEnabled());
            editorObserved=true;timer.stop();QTest::keyClick(modal,Qt::Key_Escape);
        }
    });
    timer.start();visibleClick(p);
    // ON02 uses QDialog::open, not exec: actual modal exposure and
    // its asynchronous input/preview must finish before concluding
    // that the primary merely navigated to the owning page.
    if(w.findChild<QDialog*>("tableCheckDialog")||QApplication::activeModalWidget())
        CHECK(QTest::qWaitFor([&]{return editorObserved;},5000));
    timer.stop();
    if(!editorObserved){
        CHECK(w.currentPage()==Cases||w.currentPage()==Instructions);
        auto* open=w.findChild<QPushButton*>("tableCheckOpen");auto* add=w.findChild<QPushButton*>("caseAddShortcut");
        auto* instruction=w.findChild<QPushButton*>("configAddAction");
        CHECK((open&&open->isVisible()&&open->isEnabled()&&actual(open))||(add&&add->isVisible()&&add->isEnabled()&&actual(add))||
              (w.currentPage()==Instructions&&instruction&&instruction->isVisible()&&instruction->isEnabled()&&actual(instruction)));
    }
    noRunOrWrite(project,before,n);trace("primary-add-expectation",{{"actual_table_editor",editorObserved&&!visibleInvalidReason},{"actual_invalid_reason",visibleInvalidReason},{"actual_cases_route",w.currentPage()==Cases},{"actual_instruction_prerequisite",w.currentPage()==Instructions}});
}
void configureRun(Window& w){
    CHECK(ux02_routes::nav(w,Regression,3));auto* panel=runPane(w);
    auto* mode=panel->findChild<QAbstractButton*>("launchSingle");
    CHECK(mode&&mode->isVisible());visibleClick(mode);
    auto* target=panel->findChild<QComboBox*>("target");auto* tc=panel->findChild<QComboBox*>("testcase");
    CHECK(target&&(QStringList{"all","sim"}.contains(target->currentText()))&&tc);
    choose(tc,"tc_sanity");
    auto* seed=panel->findChild<QLineEdit*>("seed");auto* count=panel->findChild<QLineEdit*>("count");
    CHECK(seed&&count&&seed->isVisible()&&count->isVisible());
    text(seed,"00041");text(count,"1");QTest::qWait(80);
}
void startupAndAdvanced(const Projects& p){
    Window w;show(w);
    auto* create=state(w,"empty",{"导入 RTL"});
    CHECK(create==w.findChild<QAbstractButton*>("overviewCreate"));
    auto beforeExamples=fingerprint(p.base);const auto exampleLaunch=launches.load();
    auto* examples=w.findChild<QAbstractButton*>("overviewExamples");CHECK(examples&&actual(examples));visibleClick(examples);
    auto* generate=w.findChild<QPushButton*>("blueprintGenerate");auto* result=w.findChild<QWidget*>("blueprintResult");
    auto* back=w.findChild<QAbstractButton*>("overviewBackToStart");
    CHECK(generate&&generate->isVisible()&&generate->isEnabled()&&actual(generate)&&(!result||!result->isVisible())&&back&&actual(back));
    CHECK(!create->isVisible());shot(&w,"UX03-empty-examples");visibleClick(back);
    CHECK(fingerprint(p.base)==beforeExamples&&launches.load()==exampleLaunch);state(w,"empty-return",{"导入 RTL"});
    trace("examples-cancel-no-launch",{{"actual-chooser",true},{"returned-three-category-start",true}});
    const auto attempted=p.base+"/never-created/project";
    advancedCancel(w,p,attempted,true);CHECK(w.project().isEmpty());
    // Actual directory chooser schedules a real async open. Delay its
    // original workers through their observed QThreadPool boundary, so
    // the no-action/loading state cannot disappear before inspection.
#ifdef SVUT_UX03_OBSERVERS
    CHECK(heldOpen.isEmpty());captureOpen=true;actualOpen(w,p.tableReady,false);
    QTest::qWait(120);CHECK(w.loading()&&!heldOpen.isEmpty());
    for(auto id:{"overviewCreate","overviewPrimary"})if(auto* b=w.findChild<QAbstractButton*>(id))
        CHECK(!b->isVisible()||!b->isEnabled());
    auto* risk=w.findChild<QLabel*>("overviewRisk");CHECK(risk&&risk->isVisible()&&expectedText(risk->text(),{"核对","等待","读取","尚未确认"}));
    const auto no=launches.load();auto snapshot=buttons(overview(w));
    trace("no-action-actual-open",{{"held_original_workers",heldOpen.size()},{"reason",risk->text()},{"visible_controls",snapshot},{"zero-launch",true}});
    shot(&w,"UX03-loading-no-action");CHECK(launches.load()==no);
    captureOpen=false;const auto original=heldOpen;heldOpen.clear();
    for(const auto& j:original)__real__ZN11QThreadPool5startEP9QRunnablei(j.pool,j.job,j.priority);
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==p.tableReady;},15000));
    trace("no-action-open-resolved",{{"actual-loaded",true},{"released-original-workers",original.size()}});
#else
    qFatal("actual worker delay observer not available");
#endif
    QTest::qWait(500);
    const auto ready=fingerprint(p.tableReady);
    actualOpen(w,p.missing);CHECK(w.project()==p.missing);QTest::qWait(500);
    CHECK(fingerprint(p.tableReady)==ready);
    advancedCancel(w,p,p.base+"/second-never-created/project",false);
    CHECK(w.project()==p.missing&&fingerprint(p.tableReady)==ready);
    trace("advanced-isolation",{{"saved-project-reopened",true},{"other-project-defaults",true}});
}
void bindingAndChecks(const Projects& p){
    {
        Window w;show(w);openFixture(w,p.unbound);
        auto* b=state(w,"binding-incomplete",{"完成绑定"});auto before=fingerprint(p.unbound);auto n=launches.load();
        visibleClick(b);CHECK(w.currentPage()==Ports||w.currentPage()==Instructions);
        // Real unbound DUT has both phase candidates and clear_a; locate
        // the actual field/table rather than declaring a binding complete.
        auto* table=w.findChild<QTableView*>("workingTable");CHECK(table&&table->isVisible());
        QStringList values;for(int r=0;r<table->model()->rowCount();++r)for(int c=0;c<table->model()->columnCount();++c)
            values<<table->model()->index(r,c).data().toString();
        CHECK(values.join(" ").contains("phase_a")&&values.join(" ").contains("clear_a"));
        noRunOrWrite(p.unbound,before,n);trace("binding-action",{{"actual-port-candidates",true},{"not-bound",true}});
    }
    {
        Window w;show(w);openFixture(w,p.missing);auto* b=state(w,"no-effective-check",{"添加期望"});
        noChecks(w,p.missing,b);
    }
    {
        Window w;show(w);openFixture(w,p.tableInvalid);auto* b=state(w,"invalid-expectation",{"添加期望"});
        noChecks(w,p.tableInvalid,b);
    }
    {
        Window w;show(w);openFixture(w,p.tableReady);auto* b=state(w,"ready",{"运行所选用例"});
        const auto before=fingerprint(p.tableReady);const auto savedTable=read(p.tableReady+"/svut.table.json");const auto immutable=fingerprint(p.tableReady,false,true);auto n=launches.load();bool tableDialog=false;QTimer timer;timer.setInterval(35);
        QObject::connect(&timer,&QTimer::timeout,&w,[&]{
            auto* modal=QApplication::activeModalWidget();
            if(!modal)modal=w.findChild<QDialog*>("tableCheckDialog");
            if(!modal||!modal->isVisible())return;
            CHECK(modal->objectName()=="tableCheckDialog");auto* preview=modal->findChild<QPushButton*>("tablePreview");
            auto* run=modal->findChild<QPushButton*>("tableRun");CHECK(preview&&preview->isVisible()&&run);
            visibleClick(preview);CHECK(run->isVisible()&&run->isEnabled()&&actual(run));
            int launchesVisible=0;for(auto* btn:modal->findChildren<QAbstractButton*>())if(btn->isVisible()&&
                (btn==run||txt(btn).contains("运行检查")||launchLabel(btn)))++launchesVisible;
            CHECK(launchesVisible==1);tableDialog=true;timer.stop();
            // First navigation and preview cannot launch. Explicit unique
            // submit now runs real Icarus F2 with independent expectations,
            // not mock PASS; this is UX03 path evidence, not ON02 sign-off.
            noRunOrWrite(p.tableReady,before,n);auto* status=modal->findChild<QLabel*>("tableStatus");CHECK(status&&status->isVisible());
            visibleClick(run);CHECK(QTest::qWaitFor([&]{return run->isEnabled()&&status->text().contains("表格冒烟通过");},60000));
            CHECK(status->text().contains("应检 4，已检 4")&&launches.load()>n);
            trace("ready-one-real-submit",{{"actual-table-status",status->text()},{"actual-launch-delta",qint64(launches.load()-n)}});
            CHECK(read(p.tableReady+"/svut.table.json")==savedTable&&fingerprint(p.tableReady,false,true)==immutable);QTest::keyClick(modal,Qt::Key_Escape);
        });
        timer.start();visibleClick(b);
        if(w.findChild<QDialog*>("tableCheckDialog")||QApplication::activeModalWidget())
            CHECK(QTest::qWaitFor([&]{return tableDialog;},65000));
        timer.stop();
        if(!tableDialog){CHECK(w.currentPage()==Regression);runBudget(w,false);noRunOrWrite(p.tableReady,before,n);}
        trace("ready-primary-route",{{"table-dialog",tableDialog},{"run-page",w.currentPage()==Regression}});
    }
    {
        Window w;show(w);openFixture(w,p.missing);CHECK(ux02_routes::nav(w,Instructions));
        auto* add=w.findChild<QPushButton*>("configAddAction");CHECK(add&&add->isVisible());visibleClick(add);
        auto* edit=qobject_cast<QLineEdit*>(QApplication::focusWidget());CHECK(edit&&w.findChild<QTableView*>("workingTable")->isAncestorOf(edit));
        QTest::keyClicks(edit,"UX03_DRAFT");QTest::keyClick(edit,Qt::Key_Return);QTest::qWait(150);
        // No valid check and an actual unsaved edit coexist, draft priority
        // must dominate "add expectation". Review is nonmodal and does not write.
        auto* u=w.findChild<QUndoStack*>();CHECK(u&&!u->isClean());
        auto* b=state(w,"unsaved-priority",{"审阅变更"});
        const auto before=fingerprint(p.missing,true);const auto n=launches.load();
        visibleClick(b);CHECK(QTest::qWaitFor([&]{
            auto* v=w.findChild<QWidget*>("reviewPage");return w.currentPage()==Review&&v&&v->isVisible()&&!w.loading();
        },15000));noRunOrWrite(p.missing,before,n,true);
        trace("draft-review-no-write",{{"actual-nonmodal-review",true},{"no-check-conflict",true}});
    }
}
void runStates(const Projects& p){
    Window w;show(w);openFixture(w,p.hot);
    state(w,"hot-ready",{"运行所选用例"});
    p.gateRun();configureRun(w);auto* start=runBudget(w,false);
    const auto count=p.simulations();const auto launch0=launches.load();
    visibleClick(start);
    CHECK(QTest::qWaitFor([&]{return w.loading()&&QFileInfo::exists(p.started)&&p.simulations()==count+1;},20000));
    CHECK(launches.load()>launch0);
    const auto inFlight=launches.load();
    // Busy wins even if old run failed/old context is available. Open the
    // actual progress task without a second execution attempt.
    auto* progress=state(w,"executing",{"查看进度"});
    visibleClick(progress);CHECK(w.currentPage()==Regression&&w.loading());runBudget(w,true);
    auto* stop=runPane(w)->findChild<QPushButton*>("cancel");CHECK(stop&&QTest::qWaitFor([&]{return stop->isVisible()&&stop->isEnabled()&&actual(stop);},1500));
    // Attempt an actual pointer click at the original launch when still
    // displayed disabled, and navigate/re-enter progress if hidden.
    auto* hidden=runPane(w)->findChild<QAbstractButton*>("start");CHECK(hidden&&!hidden->isEnabled());
    if(hidden->isVisible()&&actual(hidden))QTest::mouseClick(hidden,Qt::LeftButton,{},hidden->rect().center());
    home(w);progress=state(w,"executing-reentry",{"查看进度"});visibleClick(progress);
    CHECK(w.loading()&&launches.load()==inFlight&&p.simulations()==count+1);runBudget(w,true);
    busyOpenRejected(w,p.hot);
    CHECK(launches.load()==inFlight&&p.simulations()==count+1);
    trace("busy-zero-reentry",{{"actual-launches-before",qint64(inFlight)},{"actual-launches-after",qint64(launches.load())},{"real-adapter-simulations",qint64(p.simulations())}});
    p.releaseRun();CHECK(QTest::qWaitFor([&]{return !w.loading()&&!readRunHistory(p.hot).entries.isEmpty();},20000));
    auto failed=readRunHistory(p.hot).entries.first();CHECK(failed.summary.judgment&&failed.summary.judgment->audit=="FAIL"&&failed.summary.judgment->context.qualification=="LIMITED"&&!failed.summary.judgment->formal_pass()&&!failed.summary.tasks.isEmpty());
    CHECK(failed.summary.request.seed=="00041");auto oldPath=historyEventLogPath(p.hot,failed,failed.summary.tasks.first().pair);
    CHECK(!oldPath.isEmpty());const auto oldBytes=read(oldPath);
    CHECK(oldBytes.contains("KIND=DIFF")&&oldBytes.contains("FIELD=dout")&&oldBytes.contains("EXP=0x0029")&&oldBytes.contains("ACT=0x002a"));
    auto* first=state(w,"functional-fail",{"查看首错"});
    const auto failLaunch=launches.load();visibleClick(first);
    CHECK(QTest::qWaitFor([&]{
        if(w.currentPage()!=History)return false;
        auto* text=w.findChild<QPlainTextEdit*>("runHistoryEvidence");
        auto* identity=w.findChild<QLabel*>("runHistoryTaskIdentity");
        if(!text||!text->isVisible()||!identity||!identity->isVisible())return false;
        const auto line=text->textCursor().block().text();
        const auto cursorRect=text->cursorRect();
        return identity->text().contains("00041")&&line.contains("FIELD=dout")&&line.contains("EXP=0x0029")&&line.contains("ACT=0x002a")&&
            !cursorRect.isEmpty()&&text->viewport()->visibleRegion().intersects(cursorRect);
    },10000));
    CHECK(launches.load()==failLaunch&&read(oldPath)==oldBytes);shot(&w,"UX03-first-error-destination");
    trace("failed-first-error-route",{{"actual-audit","FAIL"},{"field","dout"},{"expected","0x0029"},{"actual","0x002a"},{"seed","00041"}});
    // The old exact failed result must not be mutated by current-version
    // repair. Actual external header edit triggers hot capability detection.
    // Request a stronger ambient qualification than the physically
    // verified LIMITED parent. The hot-intent authorization must cap the
    // actual child; setting this request is not a site authority grant.
    CHECK(qputenv("SVUT_QUALIFICATION","FULL")&&qgetenv("SVUT_QUALIFICATION")=="FULL");
    trace("hot-qualification-escalation-attempt",{{"parent-actual","LIMITED"},{"ambient-request","FULL"},{"parent-formal",failed.summary.judgment->formal_pass()}});
    p.fixDataPath();
    auto* hot=w.findChild<QWidget*>("hotReverify");CHECK(hot);
    const bool eligible=QTest::qWaitFor([&]{return hot->property("hotState").toString()=="READY";},10000);
    if(!eligible){
        QStringList details;for(auto* l:hot->findChildren<QLabel*>())details<<l->objectName()+":"+l->text();
        auto* ws=w.findChild<QWidget*>("taskWorkspace");
        qWarning().noquote()<<"UX03 actual hot eligibility red"<<hot->property("hotState").toString()<<details.join(" | ")
            <<"current-page"<<w.currentPage()<<"selection"<<(ws?QJsonDocument::fromVariant(ws->property("workspaceSelection")).toJson(QJsonDocument::Compact):QByteArray{});
    }
    CHECK(eligible);
    auto* rerun=state(w,"modified-retest",{"复测当前版本"});const auto n=p.simulations();const auto rows=readRunHistory(p.hot).entries.size();
    p.gateRun();visibleClick(rerun);
    if(!QTest::qWaitFor([&]{return w.loading()||p.simulations()>n;},1200)){
        // Current-version retest stages the original run intent through
        // the existing HotReverify panel. The continuation must be the
        // actual guarded hot-run action, not unrelated tc_sanity start.
        auto* action=hot->findChild<QPushButton*>("hotReverifyRun");
        CHECK(action&&QTest::qWaitFor([&]{return action->isVisible()&&action->isEnabled()&&actual(action);},3000));
        CHECK(p.simulations()==n);visibleClick(action);
    }
    CHECK(QTest::qWaitFor([&]{return w.loading()&&QFileInfo::exists(p.started)&&p.simulations()==n+1;},20000));
    const auto during=launches.load();
    // Running current-version retest dominates the stale/old FAIL state.
    auto* priority=state(w,"executing-over-old-failure",{"查看进度"});visibleClick(priority);
    CHECK(w.loading()&&launches.load()==during&&p.simulations()==n+1&&read(oldPath)==oldBytes);runBudget(w,true);
    trace("busy-retake-priority",{{"before",qint64(during)},{"after",qint64(launches.load())},{"old-fail-retained",true}});
    p.releaseRun();
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&p.simulations()==n+1&&readRunHistory(p.hot).entries.size()==rows+1;},20000));
    auto finished=readRunHistory(p.hot).entries.first();CHECK(finished.summary.judgment&&finished.summary.judgment->audit=="COMPLETE"&&finished.summary.judgment->context.qualification=="LIMITED"&&!finished.summary.judgment->formal_pass());
    CHECK(finished.summary.request.parentRun==failed.summary.request.runId&&finished.summary.request.seed=="00041");
    CHECK(read(oldPath)==oldBytes&&qgetenv("SVUT_QUALIFICATION")=="FULL");
    trace("hot-qualification-cap-verified",{{"requested","FULL"},{"child-actual",QString::fromStdString(finished.summary.judgment->context.qualification)},
          {"child-formal",finished.summary.judgment->formal_pass()},{"same-parent-and-seed",true},{"original-bytes-preserved",true}});
    CHECK(qputenv("SVUT_QUALIFICATION","LIMITED"));
    auto* complete=state(w,"completed-limited",{"查看未测项","查看摘要"});
    CHECK(label(w,"trustQualification").contains("LIMITED")||label(w,"trustApplicability").contains("不可正式")||
          label(w,"trustApplicability").contains("非正式")||label(w,"trustQualification").contains("未采集"));
    const auto compLaunch=launches.load();visibleClick(complete);CHECK(w.currentPage()==History||w.currentPage()==Regression||
         (w.currentPage()==Cases&&w.findChild<QWidget*>("tableCheckOpen")->isVisible()));
    CHECK(launches.load()==compLaunch&&read(oldPath)==oldBytes);
    trace("completed-limited-original-preserved",{{"actual-audit","COMPLETE"},{"historical-fail-retained",true},{"actual-qualification",QString::fromStdString(finished.summary.judgment->context.qualification)},{"commercial-formal",finished.summary.judgment->formal_pass()}});
    // Interface changes dominate completed/retake state. Actual RTL width
    // changes; no unsafe launch and no silent accepted constraint.
    p.breakInterface();CHECK(QTest::qWaitFor([&]{return hot->property("hotState").toString()=="INTERFACE";},10000));
    auto* review=state(w,"interface-conflict-priority",{"审阅变更"});const auto frozen=fingerprint(p.hot);const auto no=launches.load();visibleClick(review);
    CHECK(QTest::qWaitFor([&]{auto* reviewPage=w.findChild<QWidget*>("reviewPage");return w.currentPage()==Review&&reviewPage&&reviewPage->isVisible()&&!w.loading();},10000));
    CHECK(launches.load()==no&&fingerprint(p.hot)==frozen&&read(oldPath)==oldBytes);
    trace("interface-conflict-block",{{"actual-interface-change",true},{"old-result-retained",true},{"no-launch-or-write",true}});
}
void badEvidence(const Projects& p){
    // Separate fixture run: real subprocess writes no audit markers and
    // exits7. Do not manufacture fake evidence or claim a formal result.
    CHECK(QFileInfo::exists(p.hotHead));p.makeBad();
    Window w;show(w);openFixture(w,p.hot);configureRun(w);const auto n=p.simulations();
    auto* start=runBudget(w,false);visibleClick(start);
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&p.simulations()==n+1&&!readRunHistory(p.hot).entries.isEmpty();},20000));
    const auto e=readRunHistory(p.hot).entries.first();
    CHECK(!e.summary.judgment||(e.summary.judgment->audit!="COMPLETE"&&!e.summary.judgment->formal_pass()));
    CHECK(!e.summary.judgment||e.summary.judgment->audit!="FAIL"||e.summary.process!=ProcessDisposition::Success);
    auto* reason=state(w,"bad-evidence",{"查看原因"});const auto no=launches.load();visibleClick(reason);
    CHECK(w.currentPage()==Regression||w.currentPage()==History);
    CHECK(launches.load()==no);trace("bad-evidence-cause-route",{{"actual-process",processDispositionKey(e.summary.process)},{"no-formal-pass",true}});
    p.clearBad();
}
void tamperedParent(const Projects& p){
    // This separate fixture already exercised an independent error run.
    // Produce a fresh physical FAIL parent; never touch the accepted retest
    // parent from runStates. Open the real hot continuation before tampering.
    Window w;show(w);openFixture(w,p.hot);configureRun(w);
    const auto n=p.simulations();const auto rows=readRunHistory(p.hot).entries.size();
    auto* start=runBudget(w,false);visibleClick(start);
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&p.simulations()==n+1&&readRunHistory(p.hot).entries.size()==rows+1;},20000));
    auto parent=readRunHistory(p.hot).entries.first();
    CHECK(parent.summary.judgment&&parent.summary.judgment->audit=="FAIL"&&parent.summary.judgment->context.qualification=="LIMITED"&&
        !parent.summary.judgment->formal_pass()&&!parent.summary.tasks.isEmpty()&&parent.summary.request.seed=="00041");
    const auto path=historyEventLogPath(p.hot,parent,parent.summary.tasks.first().pair);
    const auto record=historyRecordPath(p.hot,parent.summary.request.runId);
    CHECK(!path.isEmpty()&&!record.isEmpty());const auto original=read(path),receipt=read(record);
    CHECK(original.contains("FIELD=dout")&&original.contains("EXP=0x0029")&&original.contains("ACT=0x002a"));
    home(w);CHECK(QTest::qWaitFor([&]{return primary(w)&&primary(w)->isVisible()&&txt(primary(w)).contains("查看首错");},10000));visibleClick(primary(w));
    CHECK(QTest::qWaitFor([&]{return w.currentPage()==History;},10000));
    auto* evidence=w.findChild<QPlainTextEdit*>("runHistoryEvidence");
    auto* note=w.findChild<QLabel*>("runHistoryEvidenceStatus");
    auto* identity=w.findChild<QLabel*>("runHistoryTaskIdentity");
    CHECK(evidence&&note&&identity&&QTest::qWaitFor([&]{return evidence->isVisible()&&note->isVisible()&&
        note->text().contains("已定位经核对")&&evidence->toPlainText().contains("FIELD=dout EXP=0x0029 ACT=0x002a");},10000));
    auto* hot=w.findChild<QWidget*>("hotReverify");auto* run=hot?hot->findChild<QPushButton*>("hotReverifyRun"):nullptr;
    auto* status=hot?hot->findChild<QLabel*>("hotStatus"):nullptr;auto* toggle=w.findChild<QPushButton*>("hotReverifyToggle");
    CHECK(hot&&run&&status&&toggle);
    p.fixDataPath();
    CHECK(QTest::qWaitFor([&]{return hot->property("hotState").toString()=="READY"&&run->isEnabled();},10000));
    if(!hot->isVisible())visibleClick(toggle);
    CHECK(run->isVisible()&&actual(run)&&status->isVisible());
    const auto no=launches.load();const auto before=p.simulations();
    // A single extra byte invalidates the original archive receipt; no
    // fabricated summary and no revision change to the history JSON.
    write(path,original+"\n");CHECK(read(path)!=original&&read(record)==receipt);
    const bool rejected=QTest::qWaitFor([&]{return hot->property("hotState").toString()=="NO_FAILURE"&&!run->isEnabled()&&status->text().contains("原始日志已变化");},10000);
    if(!rejected)qWarning().noquote()<<"UX03 tampered parent not rejected with exact reason"<<hot->property("hotState").toString()<<status->text();
    CHECK(rejected&&run->isVisible()&&actual(run)&&status->isVisible());
    // The historical verdict remains FAIL, but stale verified first-error
    // text is not current evidence. The still-selected detail must visibly
    // revoke its old verification without requiring a project switch.
    const bool previewRevoked=QTest::qWaitFor([&]{const auto t=note->text();return note->isVisible()&&
        expectedText(t,{"原始日志已变化","原始日志缺失或已变化","证据已变化","原始日志或归档身份已变化","不可核对","不能继续显示"})&&
        !t.contains("已定位经核对")&&evidence->toPlainText().isEmpty()&&identity->isVisible()&&
        identity->text().contains("tc_sanity")&&identity->text().contains("00041")&&identity->text().contains("原始日志不可核对");},10000);
    if(!previewRevoked)qWarning().noquote()<<"UX03 tampered parent detail stale"<<note->text()<<evidence->toPlainText().left(200);
    CHECK(previewRevoked);
    QTest::mouseClick(run,Qt::LeftButton,{},run->rect().center());QTest::qWait(700);
    const auto unchanged=readRunHistory(p.hot);
    const auto preserved=std::find_if(unchanged.entries.cbegin(),unchanged.entries.cend(),[&](const auto& e){return e.summary.request.runId==parent.summary.request.runId;});
    CHECK(preserved!=unchanged.entries.cend()&&preserved->summary.judgment&&preserved->summary.judgment->audit=="FAIL");
    CHECK(!w.loading()&&p.simulations()==before&&launches.load()==no&&read(record)==receipt);
    shot(&w,"UX03-tampered-parent-block");
    trace("tampered-parent-block",{{"actual-parent-audit","FAIL"},{"actual-parent-qualification","LIMITED"},
        {"actual-denial",status->text()},{"zero-launch",true},{"immutable-receipt",true},
        {"history-original-judgment-retained",true},{"selected-proof-revoked",previewRevoked},{"visible-selected-proof-reason",note->text()}});
    // Restore exact raw bytes only in this deliberately corrupted test-owned
    // fixture, verify the canonical receipt stayed byte-identical.
    write(path,original);CHECK(read(path)==original&&read(record)==receipt);
    const bool reverified=QTest::qWaitFor([&]{return note->isVisible()&&note->text().contains("原日志已核对")&&
        !note->text().contains("已定位经核对")&&identity->text().contains("tc_sanity")&&identity->text().contains("00041")&&
        !identity->text().contains("不可核对")&&evidence->toPlainText().contains("FIELD=dout EXP=0x0029 ACT=0x002a");},10000);
    if(!reverified)qWarning().noquote()<<"UX03 restored parent not reverified"<<note->text()<<identity->text()<<evidence->toPlainText().left(250);
    CHECK(reverified&&read(path)==original&&read(record)==receipt&&p.simulations()==before&&launches.load()==no);
    trace("tampered-parent-restored",{{"raw-sha256",QString::fromLatin1(QCryptographicHash::hash(read(path),QCryptographicHash::Sha256).toHex())},
        {"exact-original-bytes",true},{"immutable-receipt",true},{"zero-launch",true},{"selected-exact-proof-reverified",true}});
}
}
int main(int argc,char** argv){
#ifndef SVUT_UX03_OBSERVERS
    qCritical()<<"UX03 actual process launch observers unavailable: NOT VERIFIED";return 77;
#else
    QTemporaryDir tmp;CHECK(tmp.isValid()&&(argc==6||argc==7));
    for(auto name:{"HOME","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","XDG_RUNTIME_DIR"}){
        const auto dir=tmp.filePath(name);CHECK(QDir().mkpath(dir)&&QFile::setPermissions(dir,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        qputenv(name,QFile::encodeName(dir));
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.filePath("prefs"));
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,tmp.filePath("native-prefs"));
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
        const auto screen=tmp.filePath("screen.json");
        write(screen,R"json({"synchronousWindowSystemEvents":false,"windowFrameMargins":true,"screens":[{"name":"UX03","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json");
        qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(screen));
    }
    QApplication app(argc,argv);const auto args=app.arguments();CHECK(args.size()==6||args.size()==7);
    const QString section=args.size()==7?args.last():QString{};
    CHECK(section.isEmpty()||(QStringList{"--startup-only","--binding-only","--run-only","--bad-only"}.contains(section)));
    if(!section.isEmpty())trace("diagnostic-only",{{"section",section},{"not-accepted",true}});
    // Site authority is not available. The adapter is physically executing
    // Icarus test DUT; it cannot claim a commercial/full qualification.
    qputenv("SVUT_QUALIFICATION","LIMITED");qputenv("SVUT_SMOKE","0");qputenv("SVUT_STALE_REASON","");
    auto startCount=launches.load();
    Projects p(tmp.filePath("fixtures-1"),args[1],args[2],args[3],args[4],args[5]);
    CHECK(launches.load()>startCount);
    if(section.isEmpty()||section=="--startup-only")startupAndAdvanced(p);
    if(section.isEmpty()||section=="--binding-only")bindingAndChecks(p);
    if(section.isEmpty()||section=="--run-only")runStates(p);
    // A separate independent controlled project avoids interface drift
    // contaminating the missing-evidence error case.
    if(section.isEmpty()){Projects q(tmp.filePath("fixtures-2"),args[1],args[2],args[3],args[4],args[5]);badEvidence(q);tamperedParent(q);}
    else if(section=="--bad-only")badEvidence(p);
    trace("boundary",{{"scope","actual visible Qt workflow; real Icarus DUT and controlled adapter, not commercial/native/human qualification"}});
    return section.isEmpty()?0:77;
#endif
}
