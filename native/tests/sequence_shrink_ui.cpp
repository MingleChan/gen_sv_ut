#include "gui/sequence_shrink.hpp"
#include "gui/window.hpp"
#include "third_party/json.hpp"
#include <QtWidgets>
#include <QtTest>
using namespace svut::desktop;
using J=nlohmann::json;
#define CHECK(x) do{if(!(x))qFatal("R04 UI actual line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray read(const QString& p){QFile f(p);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
J parse(const QByteArray& b){return J::parse(std::string(b.constData(),b.size()));}
QString str(const J& j){return QString::fromStdString(j.get<std::string>());}
template<class T>T* find(QWidget* owner,const char* name){auto* w=owner->findChild<T*>(name);CHECK(w);return w;}
void click(QWidget* w){
    for(auto* p=w->parentWidget();p;p=p->parentWidget())
        if(auto* s=qobject_cast<QScrollArea*>(p))s->ensureWidgetVisible(w,5,5);
    QTest::qWait(35);
    const auto center=w->rect().center();const auto global=w->mapToGlobal(center);auto* hit=QApplication::widgetAt(global);
    if(!(w->isVisible()&&w->isEnabled()&&w->visibleRegion().contains(center)&&
         (hit==w||w->isAncestorOf(hit))&&QGuiApplication::primaryScreen()->geometry().contains(global))){
        qCritical()<<"R04 actual click unreachable"<<w->objectName()<<w->visibleRegion()<<global<<hit;
        w->window()->grab().save("R04-unreachable-"+w->objectName()+".png");
        CHECK(false);
    }
    QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,center);
}
void openMenu(Window& window){
    auto* menu=find<QMenu>(&window,"verifyMenu");auto* bar=find<QMenuBar>(&window,"studioMenu");
    auto* action=window.findChild<QAction*>("sequenceShrinkAction");CHECK(action);
    const auto line=bar->actionGeometry(menu->menuAction());CHECK(!line.isEmpty());
    auto point=line.center();auto global=bar->mapToGlobal(point);auto* hit=QApplication::widgetAt(global);
    CHECK(bar->visibleRegion().contains(point)&&(hit==bar||bar->isAncestorOf(hit)));
    QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,point);
    CHECK(QTest::qWaitFor([&]{return menu->isVisible();},2500));
    QTest::qWait(QApplication::doubleClickInterval()+50);
    const auto item=menu->actionGeometry(action);CHECK(!item.isEmpty()&&action->isEnabled());
    point=item.center();global=menu->mapToGlobal(point);hit=QApplication::widgetAt(global);
    CHECK(menu->visibleRegion().contains(point)&&QGuiApplication::primaryScreen()->geometry().contains(global)&&
          (hit==menu||menu->isAncestorOf(hit))&&menu->actionAt(point)==action&&QApplication::activePopupWidget()==menu);
    // Same actual popup selection mechanism as the existing offscreen
    // validation-tools mouse/keyboard fixture, not QAction::trigger().
    QTest::keyClick(menu,Qt::Key_Home);
    for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=action;++i)QTest::keyClick(menu,Qt::Key_Down);
    CHECK(menu->activeAction()==action&&action->isEnabled());
    QTest::keyClick(menu,Qt::Key_Return);
    CHECK(QTest::qWaitFor([&]{auto* dialog=window.findChild<QDialog*>("sequenceShrinkDialog");return dialog&&dialog->isVisible();},4000));
}
void input(QWidget* w,const char* name,const QString& text){
    auto* field=find<QLineEdit>(w,name);click(field);
    QTest::keyClick(field,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(field,text);
    CHECK(field->text()==text);
}
}
int main(int argc,char** argv){
    QTemporaryDir prefs;CHECK(argc==3&&prefs.isValid());
    qputenv("XDG_DATA_HOME",QFile::encodeName(prefs.filePath("data")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(prefs.filePath("config")));
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    for(auto f:{QSettings::IniFormat,QSettings::NativeFormat}){
        QSettings::setPath(f,QSettings::UserScope,prefs.filePath("prefs/user"));
        QSettings::setPath(f,QSettings::SystemScope,prefs.filePath("prefs/system"));
    }
    QApplication app(argc,argv);
    const QString cli=QString::fromLocal8Bit(argv[1]);
    const auto fixture=parse(read(QString::fromLocal8Bit(argv[2])));
    const auto project=str(fixture.at("project")),bundle=str(fixture.at("bundle")),plan=str(fixture.at("plan")),simulator=str(fixture.at("simulator"));
    const auto reference=parse(read(str(fixture.at("report"))));
    CHECK(reference.at("status")=="DONE"&&reference.at("original_rows")==50&&reference.at("best_rows")==6&&reference.at("local_minimal")==true);
    QString adjacent=QCoreApplication::applicationDirPath()+"/svut";
#ifdef Q_OS_WIN
    adjacent+=".exe";
#endif
    CHECK(QFileInfo(adjacent).canonicalFilePath()==QFileInfo(cli).canonicalFilePath());
    QWidget owner;owner.resize(300,200);owner.show();bool ready=false,busy=false;int starts=0,finishes=0;
    showSequenceShrink(&owner,project,cli,[&]{return ready;},[&](bool value){busy=value;if(value)++starts;else ++finishes;});
    auto* panel=find<QDialog>(&owner,"sequenceShrinkDialog");CHECK(panel->isVisible()&&!panel->isModal());
    QTemporaryDir output;CHECK(output.isValid());auto result=output.filePath("new-result");
    input(panel,"shrinkBundle",bundle);input(panel,"shrinkPlan",plan);input(panel,"shrinkSimulator",simulator);
    input(panel,"shrinkOutput",output.path()); // an existing path must never be overwritten
    auto* preview=find<QPushButton>(panel,"shrinkPreview");auto* run=find<QPushButton>(panel,"shrinkRun");
    auto* table=find<QTableWidget>(panel,"shrinkProtectedTable");auto* status=find<QLabel>(panel,"shrinkStatus");
    click(preview);CHECK(!run->isEnabled()&&status->text().contains("变化"));
    ready=true;click(preview);
    CHECK(run->isEnabled()&&table->rowCount()==47&&table->item(0,0)->text()=="init"&&table->item(0,2)->text().contains("保护"));
    click(run);CHECK(!busy&&starts==0&&status->text().contains("新目录"));
    input(panel,"shrinkOutput",result);
    CHECK(!QFileInfo::exists(result));click(run);CHECK(busy&&starts==1);
    CHECK(QTest::qWaitFor([&]{return !panel->property("shrinkBusy").toBool();},220000));
    CHECK(!busy&&finishes==1);
    if(panel->property("shrinkState").toString()!="DONE")qCritical()<<status->text()<<find<QPlainTextEdit>(panel,"shrinkReport")->toPlainText();
    CHECK(panel->property("shrinkState").toString()=="DONE"&&panel->property("shrinkBestRows").toUInt()==6&&panel->property("shrinkLocalMinimal").toBool());
    const auto actual=parse(read(result+"/report.json"));
    CHECK(actual.at("baseline_signature")==reference.at("baseline_signature")&&actual.at("best").at("signature")==reference.at("best").at("signature")&&
          actual.at("best").at("kept_rows")==reference.at("best").at("kept_rows"));
    CHECK(actual.at("formal_signoff")==false&&actual.at("single_deletion_legal")==1&&actual.at("single_deletion_definitive")==1);
    CHECK(read(result+"/original/scenario.memh")==read(bundle+"/scenario.memh"));
    const auto best=result+"/"+str(actual.at("best").at("bundle"))+"/scenario.memh";CHECK(QFileInfo(best).isFile());
    const auto display=find<QPlainTextEdit>(panel,"shrinkReport")->toPlainText();
    CHECK(display.contains("原始证据")&&display.contains("NO_RECONSTRUCTABLE_REQUEST")&&display.contains(result));
    CHECK(status->text().contains("局部最小")&&status->text().contains("LIMITED"));
    const auto shot=qEnvironmentVariable("SVUT_R04_SHOT");if(!shot.isEmpty()){QTest::qWait(50);CHECK(panel->grab().save(shot));}
    click(find<QPushButton>(panel,"shrinkCopyResult"));CHECK(QApplication::clipboard()->text()==result);
    panel->close();owner.hide();
    qInfo()<<"R04 actual QTest protected preview, not-ready and existing-output refusals, real DUT CLI 50->6 and exact reference passed";
    // The owner-independent actual run above exercises the pane's explicit
    // ready/busy callbacks. Separately test the real Window menu mount,
    // including the physically visible popup/action on the virtual screen.
    Window window;window.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());window.show();window.openProject(project);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==project;},10000));
    openMenu(window);auto* mounted=find<QDialog>(&window,"sequenceShrinkDialog");
    CHECK(mounted->isVisible()&&!mounted->isModal()&&mounted->property("shrinkProject").toString()==project&&!mounted->property("shrinkBusy").toBool());
    CHECK(find<QPushButton>(mounted,"shrinkPreview")->isEnabled()&&!find<QPushButton>(mounted,"shrinkRun")->isEnabled());
    const auto mountShot=qEnvironmentVariable("SVUT_R04_MENU_SHOT");if(!mountShot.isEmpty()){QTest::qWait(50);CHECK(mounted->grab().save(mountShot));}
    mounted->close();qInfo()<<"R04 actual Window verify menu opens the same project-bound modeless panel";
    return 0;
}
