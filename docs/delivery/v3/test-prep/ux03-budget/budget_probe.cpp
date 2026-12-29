// UX03 baseline preparation only: actual Qt Window, real file dialogs and
// input. Do not register or use as evidence of a later implemented UX03.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "ux02_visible_routes.hpp"
#include <QtTest>
#include <QtWidgets>
using namespace svut::desktop;
#define REQUIRE(c) do{if(!(c))qFatal("UX03 baseline line %d: %s",__LINE__,#c);}while(false)
namespace {
QString out;
bool actual(QWidget* w){
    if(!w||!w->isVisible())return false;
    const auto p=w->rect().center(),g=w->mapToGlobal(p);
    auto* hit=QApplication::widgetAt(g);
    return w->visibleRegion().contains(p)&&hit&&(hit==w||w->isAncestorOf(hit))&&
        w->screen()->availableGeometry().contains(g);
}
QJsonArray buttons(QWidget* root){
    QJsonArray result;for(auto* b:root->findChildren<QAbstractButton*>())if(b->isVisible()&&!b->text().isEmpty()){
        const auto& g=b->geometry();
        result.append(QJsonObject{{"object",b->objectName()},{"text",b->text()},{"enabled",b->isEnabled()},
            {"actual_hit",actual(b)},{"runPrimary",b->property("runPrimary").toBool()},
            {"studioLink",b->property("studioLink").toBool()},
            {"geometry",QJsonArray{g.x(),g.y(),g.width(),g.height()}}});
    }return result;
}
void save(const QString& name,const QJsonObject& j,QWidget* w){
    QFile f(out+"/"+name+".json");REQUIRE(f.open(QIODevice::WriteOnly));
    f.write(QJsonDocument(j).toJson(QJsonDocument::Indented));
    REQUIRE(w->grab().save(out+"/"+name+".png"));
}
}
int main(int argc,char** argv){
    QTemporaryDir temp;REQUIRE(temp.isValid()&&argc==4);out=QString::fromLocal8Bit(argv[3]);
    REQUIRE(QDir().mkpath(out));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(temp.filePath("config")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(temp.filePath("data")));
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.filePath("prefs"));
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    const QString cli=QString::fromLocal8Bit(argv[1]),rtl=QString::fromLocal8Bit(argv[2]);
    const auto rtlCopy=temp.filePath("increment.sv"),project=temp.filePath("ready");
    REQUIRE(QFile::copy(rtl,rtlCopy));
    REQUIRE(QProcess::execute(cli,{"project-ir","create",rtlCopy,project,"-m","increment","--clk","clk","--rst","rst_n","--rst_pol","low"})==0);
    Window w;w.resize(1440,920);w.move(20,20);w.show();
    REQUIRE(QTest::qWaitForWindowExposed(&w));
    QTest::qWait(150);
    qInfo()<<"UX03 tested screen/DPR"<<app.primaryScreen()->geometry()<<app.primaryScreen()->devicePixelRatio();
    auto* overview=w.findChild<QWidget*>("overviewPane");REQUIRE(overview&&overview->isVisible()&&w.project().isEmpty());
    const auto emptyButtons=buttons(overview);
    save("empty-overview",{{"overview_visible_buttons",emptyButtons}},&w);
    bool chooser=false,setupSeen=false,advancedShown=false;QString attempted;QTimer inspector;inspector.setInterval(30);
    QElapsedTimer elapsed;elapsed.start();
    QObject::connect(&inspector,&QTimer::timeout,&w,[&]{
        auto* modal=QApplication::activeModalWidget();
        if(elapsed.elapsed()>8000){inspector.stop();if(modal)QTest::keyClick(modal,Qt::Key_Escape);return;}
        if(auto* d=qobject_cast<QFileDialog*>(modal);d&&!chooser){
            auto* edit=d->findChild<QLineEdit*>("fileNameEdit");
            REQUIRE(edit&&QTest::qWaitForWindowExposed(d)&&ux02_routes::mouse(edit));
            QTest::keyClick(edit,Qt::Key_A,Qt::ControlModifier);QApplication::clipboard()->setText(rtlCopy);QTest::keyClick(edit,Qt::Key_V,Qt::ControlModifier);
            REQUIRE(edit->text()==rtlCopy);chooser=true;QTest::keyClick(edit,Qt::Key_Return);
        }else if(modal&&modal->objectName()=="newProjectSetup"&&!setupSeen){
            REQUIRE(QTest::qWaitForWindowExposed(modal));
            setupSeen=true;inspector.stop();QTest::qWait(80);
            QJsonArray controls;
            for(auto id:{"newProjectSource","newProjectModule","newProjectCanonical","newProjectClock","newProjectEdge","newProjectReset","newProjectPolarity","newProjectPath"}){
                auto* c=modal->findChild<QWidget*>(id);REQUIRE(c);
                controls.append(QJsonObject{{"object",id},{"logical_visible",c->isVisible()},{"actual_hit",actual(c)},{"enabled",c->isEnabled()}});
                if(QString::fromLatin1(id)=="newProjectCanonical"&&c->isVisible())advancedShown=true;
            }
            attempted=modal->findChild<QLineEdit*>("newProjectPath")->text();
            REQUIRE(!QFileInfo::exists(attempted));
            save("import-default",{{"controls",controls},{"buttons",buttons(modal)},{"advanced_format_visible",advancedShown}},modal);
            auto* box=modal->findChild<QDialogButtonBox*>();
            REQUIRE(box&&ux02_routes::mouse(box->button(QDialogButtonBox::Cancel)));
        }
    });
    inspector.start();REQUIRE(ux02_routes::mouse(w.findChild<QPushButton*>("overviewCreate")));
    inspector.stop();REQUIRE(chooser&&setupSeen&&w.project().isEmpty()&&!QFileInfo::exists(attempted));
    // Only the prepared test fixture is opened programmatically here. This
    // is a setup precondition, not a measured/counted end-user task.
    w.openProject(project);REQUIRE(QTest::qWaitFor([&]{return !w.loading()&&w.project()==project;},15000));
    QTest::qWait(150);
    save("loaded-overview",{{"overview_visible_buttons",buttons(overview)}},&w);
    REQUIRE(ux02_routes::nav(w,Regression,3));
    auto* panel=w.findChild<QWidget*>("runPage");REQUIRE(panel&&panel->isVisible());
    auto* target=panel->findChild<QComboBox*>("target");auto* tc=panel->findChild<QComboBox*>("testcase");
    REQUIRE(target&&tc);
    auto choose=[&](QComboBox* box,const QString& choice){
        if(box->currentText()==choice)return;
        REQUIRE(box->findText(choice)>=0&&ux02_routes::mouse(box));
        auto* view=box->view();REQUIRE(QTest::qWaitFor([&]{return view&&view->isVisible();},1500));
        QTest::keyClick(view,Qt::Key_Home);
        for(int i=0;i<=box->count()&&view->currentIndex().row()!=box->findText(choice);++i)QTest::keyClick(view,Qt::Key_Down);
        REQUIRE(view->currentIndex().row()==box->findText(choice));QTest::keyClick(view,Qt::Key_Return);
        REQUIRE(box->currentText()==choice);
    };
    choose(target,"all");choose(tc,"tc_sanity");QTest::qWait(140);
    const auto runButtons=buttons(panel);int launchCount=0;QStringList launchLabels;
    for(const auto& v:runButtons){auto j=v.toObject();auto text=j["text"].toString();
        if(text.contains("启动仿真")||text.contains("启动回归")||text.contains("按磁盘版本运行")){
            ++launchCount;launchLabels<<text;
        }}
    save("run-default",{{"buttons",runButtons},{"visible_launch_count",launchCount},{"visible_launch_labels",QJsonArray::fromStringList(launchLabels)}},&w);
    // These are intentional negative checks of the old product; no actual
    // simulator process is requested or allowed by this read-only probe.
    qInfo()<<"UX03 baseline red: advanced project format initially visible"<<advancedShown<<"run launch count"<<launchCount<<launchLabels;
    const bool red=advancedShown||launchCount>1;
    return red?3:0;
}
