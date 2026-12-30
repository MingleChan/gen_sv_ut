#include "ux02_visible_routes.hpp"
#include "gui/parameter_sweep.hpp"
#include "gui/window.hpp"
#include "third_party/json.hpp"
#include <QApplication>
#include <QAction>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QClipboard>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QProcess>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QDebug>
#define CHECK(x) do{if(!(x))qFatal("E07 UI line %d: %s",__LINE__,#x);}while(false)
namespace {
using J=nlohmann::json;
void put(const QString& name,const QByteArray& bytes){QFile f(name);CHECK(f.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&f.write(bytes)==bytes.size());}
J read(const QString& name){QFile f(name);CHECK(f.open(QIODevice::ReadOnly));return J::parse(f.readAll().toStdString());}
std::string str(const QString& s){return s.toUtf8().toStdString();}
}
int main(int argc,char** argv){
    QTemporaryDir tmp;CHECK(tmp.isValid()&&argc==4);
#ifdef Q_OS_UNIX
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
#endif
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    QString cli=QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
      ".exe"
#endif
    ;
    const auto rtl=tmp.filePath("param.sv"),project=tmp.filePath("project");
    put(rtl,R"SV(module param_dut #(parameter W=8, DELAY=100000)(input logic clk,rst_n,input logic [W-1:0] a,output logic [W-1:0] y);
      assign y=a; always @(posedge clk) if(DELAY>0) repeat(DELAY) #0; endmodule
    )SV");
    QProcess create;create.start(cli,{"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n","--rst_pol","low"});
    CHECK(create.waitForFinished(30000)&&create.exitCode()==0);
    J r={{"reset",false},{"drive",{{"a","ones"}}},{"expect",{{"y",{{"value","ones"},{"mask","ones"}}}}}};
    J shortRows=J::array({r}),longRows=J::array();for(int i=0;i<60;++i)longRows.push_back(r);
    J spec={{"schema","svut.parameter-sweep.v1"},{"groups",J::array({J{{"name","byte"},{"values",{{"W","8"},{"DELAY","100000"}}}}})},
        {"cases",J::array({J{{"name","short"},{"variants",{{"default",shortRows}}}},J{{"name","long"},{"variants",{{"default",longRows}}}},
                          J{{"name","unused"},{"variants",{{"default",shortRows}}}}})},
        {"seeds",J::array({"1"})},{"backend",{{"kind","icarus"},{"compiler",str(QString::fromUtf8(argv[1]))},{"runtime",str(QString::fromUtf8(argv[2]))},{"iverilog_base",str(QString::fromUtf8(argv[3]))}}},
        {"budget",{{"jobs",1},{"license_slots",1},{"memory_mib",512},{"memory_per_job_mib",256},{"disk_mib",32},{"disk_per_task_mib",1},{"timeout_seconds",60}}}};
    const auto config=tmp.filePath("config.json"),session=tmp.filePath("matrix 中文");put(config,QByteArray::fromStdString(spec.dump(2)));
    svut::desktop::Window window;window.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());window.show();window.openProject(project);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&!window.project().isEmpty();},15000));
    auto* action=window.findChild<QAction*>("parameterSweepAction");CHECK(action&&action->isEnabled());
    auto openPanel=[&](){
    CHECK(ux02_routes::action(window,svut::desktop::Regression,"parameterSweepAction",3));
    CHECK(QTest::qWaitFor([&]{auto* p=window.findChild<QWidget*>("parameterSweepPanel");return p&&p->isVisible()&&p->window()->isActiveWindow()&&!QApplication::activePopupWidget();},5000));
    auto* p=static_cast<svut::desktop::ParameterSweepPanel*>(window.findChild<QWidget*>("parameterSweepPanel"));CHECK(p);return p;
    };
    auto* panel=openPanel();
    auto mouse=[&](QWidget* w){
        CHECK(w&&w->isVisible()&&w->isEnabled());
        for(auto* parent=w->parentWidget();parent;parent=parent->parentWidget())if(auto* scroll=qobject_cast<QScrollArea*>(parent))scroll->ensureWidgetVisible(w,8,8);
        QTest::qWait(35);auto pt=w->rect().center();auto* actual=QApplication::widgetAt(w->mapToGlobal(pt));
        CHECK(w->visibleRegion().contains(pt)&&(actual==w||w->isAncestorOf(actual)));
        QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,pt);
    };
    auto paste=[&](QLineEdit* w,const QString& value){mouse(w);QTest::keyClick(w,Qt::Key_A,Qt::ControlModifier);QApplication::clipboard()->setText(value);QTest::keyClick(w,Qt::Key_V,Qt::ControlModifier);CHECK(w->text()==value);};
    auto click=[&](const char* id){mouse(panel->findChild<QPushButton*>(id));};
    auto wait=[&](const char* state,int ms=30000){
        if(!QTest::qWaitFor([&]{return panel->property("sweepState").toString()==state;},ms)){
            qCritical()<<panel->property("sweepState")<<panel->findChild<QLabel*>("sweepStatus")->text();qFatal("E07 unexpected UI state");
        }
    };
    paste(panel->findChild<QLineEdit*>("sweepConfig"),config);paste(panel->findChild<QLineEdit*>("sweepSession"),session);
    click("sweepLoad");wait("loaded");
    auto* group=panel->findChild<QTableWidget*>("sweepGroups");CHECK(group&&group->rowCount()==1);
    auto* cases=panel->findChild<QListWidget*>("sweepCases");CHECK(cases->count()==3);
    auto* unused=cases->item(2);
    for(auto* parent=cases->parentWidget();parent;parent=parent->parentWidget())if(auto* scroll=qobject_cast<QScrollArea*>(parent))scroll->ensureWidgetVisible(cases,8,8);
    cases->scrollToItem(unused,QAbstractItemView::EnsureVisible);QTest::qWait(40);
    auto rect=cases->visualItemRect(unused);auto pt=rect.center();auto* hitCase=QApplication::widgetAt(cases->viewport()->mapToGlobal(pt));
    CHECK(cases->viewport()->visibleRegion().contains(pt)&&(hitCase==cases->viewport()||cases->viewport()->isAncestorOf(hitCase))&&cases->itemAt(pt)==unused);
    QTest::mouseClick(cases->viewport(),Qt::LeftButton,Qt::NoModifier,pt);
    CHECK(cases->currentItem()==unused&&unused->checkState()==Qt::Checked);
    QTest::keyClick(cases,Qt::Key_Space);
    CHECK(unused->checkState()==Qt::Unchecked);
    click("sweepAddGroup");CHECK(group->rowCount()==2);
    // Edit the actual visible cell with keyboard, not setItem or a direct slot.
    for(auto* parent=group->parentWidget();parent;parent=parent->parentWidget())if(auto* scroll=qobject_cast<QScrollArea*>(parent))scroll->ensureWidgetVisible(group);
    auto edit=[&](int row,int col,const QString& text){
        auto* cell=group->item(row,col);CHECK(cell);
        for(auto* parent=group->parentWidget();parent;parent=parent->parentWidget())
            if(auto* scroll=qobject_cast<QScrollArea*>(parent))scroll->ensureWidgetVisible(group,8,8);
        group->scrollToItem(cell,QAbstractItemView::EnsureVisible);QTest::qWait(40);
        auto p=group->visualItemRect(cell).center();auto* hit=QApplication::widgetAt(group->viewport()->mapToGlobal(p));
        CHECK(group->viewport()->visibleRegion().contains(p)&&(hit==group->viewport()||group->viewport()->isAncestorOf(hit))&&group->itemAt(p)==cell);
        QTest::mouseClick(group->viewport(),Qt::LeftButton,Qt::NoModifier,p);CHECK(group->currentItem()==cell);
        QTest::keyClick(group,Qt::Key_F2);
        QLineEdit* editor=nullptr;
        const bool editing=QTest::qWaitFor([&]{
            auto* f=QApplication::focusWidget();editor=qobject_cast<QLineEdit*>(f);
            return editor&&editor->isVisible()&&group->isAncestorOf(editor);
        },3000);
        if(!editing){qCritical()<<"E07 real cell editor unavailable"<<QApplication::focusWidget()<<cell->text();
            panel->window()->grab().save(tmp.filePath("e07-cell-editor.png"));}
        CHECK(editing);
        qInfo()<<"E07 actual visible editor"<<editor->metaObject()->className()<<"row"<<row<<"column"<<col;
        QTest::keyClick(editor,Qt::Key_A,Qt::ControlModifier);QApplication::clipboard()->setText(text);QTest::keyClick(editor,Qt::Key_V,Qt::ControlModifier);
        CHECK(editor->text()==text);QTest::keyClick(editor,Qt::Key_Return);
        const bool committed=QTest::qWaitFor([&]{return cell->text()==text;},3000);
        if(!committed){qCritical()<<"E07 actual cell edit not committed"<<row<<col<<cell->text()<<text;
            auto shot=qEnvironmentVariable("SVUT_E07_UI_SHOT");panel->window()->grab().save(shot.isEmpty()?tmp.filePath("e07-cell-uncommitted.png"):QFileInfo(shot).absolutePath()+"/e07-cell-uncommitted.png");}
        CHECK(committed);
    };
    int wColumn=-1,delayColumn=-1;for(int c=1;c<group->columnCount();++c){if(group->horizontalHeaderItem(c)->text()=="W")wColumn=c;if(group->horizontalHeaderItem(c)->text()=="DELAY")delayColumn=c;}
    CHECK(wColumn>0&&delayColumn>0);edit(1,wColumn,"33");edit(1,delayColumn,"100000");
    click("sweepForecast");wait("review");CHECK(QFileInfo(session+"/plan.json").isFile()&&!QFileInfo::exists(session+"/groups"));
    auto plan=read(session+"/plan.json");CHECK(plan.at("forecast").at("selected")==4&&plan.at("forecast").at("filtered")==2);
    CHECK(plan.at("groups")[1].at("values").at("W")=="33");
    auto shot=qEnvironmentVariable("SVUT_E07_UI_SHOT");if(!shot.isEmpty())CHECK(panel->window()->grab().save(QFileInfo(shot).absolutePath()+"/e07-review.png"));
    click("sweepRun");wait("working");
    // Guard both the dialog and its owner while the real run is live.
    QTest::keyClick(panel->window(),Qt::Key_Escape);
    CHECK(panel->busy()&&panel->isVisible()&&!window.close()&&window.isVisible());
    auto taskPath=[&](int n){return session+"/tasks/"+QString::fromStdString(plan.at("tasks")[n].at("task_id").get<std::string>())+"/attempt-0000001";};
    CHECK(QTest::qWaitFor([&]{return QFileInfo::exists(taskPath(0)+"/result.json")&&QFileInfo::exists(taskPath(1)+"/runtime.log")&&!QFileInfo::exists(taskPath(1)+"/result.json");},45000));
    click("sweepCancel");wait("complete",30000);
    CHECK(read(taskPath(0)+"/result.json").at("state")=="SMOKE_PASS"&&read(taskPath(1)+"/result.json").at("state")=="CANCELLED");
    // Close an idle canceled-session dialog and reopen using the same
    // real menu. Opening saved evidence must not launch a new attempt.
    QTest::keyClick(panel->window(),Qt::Key_Escape);
    CHECK(QTest::qWaitFor([&]{return !window.findChild<QWidget*>("parameterSweepPanel");},3000));
    panel=openPanel();paste(panel->findChild<QLineEdit*>("sweepSession"),session);
    click("sweepOpenSession");wait("complete");
    CHECK(panel->findChild<QLabel*>("sweepDigest")->text().contains(QString::fromStdString(plan.at("plan_sha256").get<std::string>())));
    CHECK(!QFileInfo::exists(taskPath(1).replace("0000001","0000002")));
    CHECK(panel->findChild<QPushButton*>("sweepResume")->isEnabled()&&!panel->findChild<QPushButton*>("sweepRun")->isEnabled());
    click("sweepResume");wait("complete",120000);
    auto* matrix=panel->findChild<QTableWidget*>("sweepMatrix");CHECK(matrix&&matrix->rowCount()==2&&matrix->columnCount()==4);
    CHECK(matrix->item(0,1)->text().contains("有限验证通过")&&matrix->item(1,2)->text().contains("有限验证通过")&&matrix->item(1,3)->text().contains("已过滤"));
    CHECK(QFileInfo::exists(taskPath(1).replace("0000001","0000002")+"/result.json"));
    if(!shot.isEmpty())CHECK(panel->window()->grab().save(shot));
    // A refresh owns a live status CLI even when no matrix is running.
    // Request a real close before returning to the process event loop.
    click("sweepRefresh");
    QPointer<QProcess> activeQuery;
    for(auto* child:panel->findChildren<QProcess*>())
        if(child->state()!=QProcess::NotRunning && child->arguments()==QStringList{"parameter-sweep","status",session})
            activeQuery=child;
    CHECK(activeQuery);
    // The QProcess dtor itself can emit NotRunning, too late for any slots
    // that still use sibling widgets. Observe shutdown before controls die.
    QPointer<QLabel> status=panel->findChild<QLabel*>("sweepStatus");
    CHECK(status);
    bool reaped=false;
    QObject::connect(activeQuery,&QProcess::stateChanged,&window,[&](QProcess::ProcessState state){
        if(state==QProcess::NotRunning)reaped=!status.isNull();
    });
    QPointer<QWidget> dialog=panel->window();
    qInfo()<<"E07 closing with active status"<<activeQuery->arguments()<<activeQuery->state();
    QTest::keyClick(dialog,Qt::Key_Escape);
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    CHECK(!dialog && !activeQuery && reaped);
    qInfo()<<"E07 actual mounted UI group edit, filtered case, preview, physical cancel/resume and 2D limited result";
}
