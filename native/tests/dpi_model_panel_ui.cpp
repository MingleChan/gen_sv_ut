#include "gui/window.hpp"
#include "gui/dpi_model_panel.hpp"
#include "third_party/json.hpp"
#include <QtTest>
#include <QtWidgets>
#include <QCryptographicHash>
using namespace svut::desktop;using J=nlohmann::json;
#define CHECK(x) do{if(!(x))qFatal("F09 actual UI line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray read(const QString& path){QFile f(path);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
void write(const QString& path,const QByteArray& bytes){QFile f(path);CHECK(f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(bytes)==bytes.size());}
J parse(const QByteArray& b){return J::parse(std::string(b.constData(),size_t(b.size())));}
QString q(const J& j){return QString::fromStdString(j.get<std::string>());}
void invoke(const QString& cli,const QStringList& args){QProcess p;p.start(cli,args);CHECK(p.waitForStarted(5000)&&p.waitForFinished(60000));if(p.exitCode())qCritical()<<p.readAllStandardOutput()<<p.readAllStandardError();CHECK(p.exitStatus()==QProcess::NormalExit&&p.exitCode()==0);}
template<class T>T* child(QWidget& root,const char* id){auto* w=root.findChild<T*>(id);CHECK(w);return w;}
void visible(QWidget* w,QPoint point){
    auto global=w->mapToGlobal(point);auto* hit=QApplication::widgetAt(global);
    const bool reachable=w->isVisible()&&w->isEnabled()&&w->visibleRegion().contains(point)&&
        (hit==w||w->isAncestorOf(hit))&&QGuiApplication::primaryScreen()->geometry().contains(global);
    if(!reachable){
        qWarning()<<"F09 exact actual mouse hit failed"<<w->objectName()<<w->metaObject()->className()
                  <<"rect"<<w->rect()<<"point"<<point<<"global"<<global<<"visible"<<w->visibleRegion()
                  <<"hit"<<(hit?hit->objectName():QString("<none>"))<<"hit_class"<<(hit?hit->metaObject()->className():"<none>")
                  <<"enabled"<<w->isEnabled()<<"visible flag"<<w->isVisible()<<"popup"<<QApplication::activePopupWidget()
                  <<"screen"<<QGuiApplication::primaryScreen()->geometry();
        for(auto* p=w->parentWidget();p;p=p->parentWidget())if(auto* a=qobject_cast<QScrollArea*>(p))
            qWarning()<<"F09 scroll ancestor"<<a->objectName()<<a->viewport()->geometry()<<"global"<<a->viewport()->mapToGlobal(QPoint{})
                      <<"vbar"<<a->verticalScrollBar()->value()<<a->verticalScrollBar()->maximum()
                      <<"hbar"<<a->horizontalScrollBar()->value()<<a->horizontalScrollBar()->maximum();
        w->window()->grab().save("F09-unreachable-"+w->objectName()+".png");
    }
    CHECK(reachable);
}
// The form changes between two layouts. Do not capture an obsolete center
// before the new QFormLayout settles (the previously hidden edit initially
// has stale geometry), or merely accept any visible part of the widget.
QPoint reveal(QWidget* w,const std::function<QPoint()>& at){
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);QTest::qWait(60);
    for(auto* p=w->parentWidget();p;p=p->parentWidget())if(auto* a=qobject_cast<QScrollArea*>(p)){
        a->ensureWidgetVisible(w,8,8);QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        auto* viewport=a->viewport();auto v=viewport->rect();auto local=viewport->mapFromGlobal(w->mapToGlobal(at()));
        if(local.y()<v.top()+10||local.y()>v.bottom()-10){auto* b=a->verticalScrollBar();CHECK(b->isEnabled()&&b->maximum()>b->minimum());b->setValue(b->value()+local.y()-v.center().y());}
        local=viewport->mapFromGlobal(w->mapToGlobal(at()));
        if(local.x()<v.left()+10||local.x()>v.right()-10){auto* b=a->horizontalScrollBar();CHECK(b->isEnabled()&&b->maximum()>b->minimum());b->setValue(b->value()+local.x()-v.center().x());}
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }
    QTest::qWait(60);auto point=at();visible(w,point);return point;
}
void click(QWidget* w){auto p=reveal(w,[w]{return w->rect().center();});QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,p);}
void input(QLineEdit* e,const QString& value){click(e);QTest::keyClick(e,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(e,value);CHECK(e->text()==value);}
void open(Window& w,QWidget* panel){auto* menu=child<QMenu>(w,"verifyMenu");auto* bar=child<QMenuBar>(w,"studioMenu");auto* action=w.findChild<QAction*>("dpiModelAction");CHECK(action&&action->isEnabled());auto p=bar->actionGeometry(menu->menuAction()).center();visible(bar,p);QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,p);CHECK(QTest::qWaitFor([&]{return menu->isVisible();},2500));QTest::qWait(QApplication::doubleClickInterval()+50);auto item=menu->actionGeometry(action).center();CHECK(menu->actionAt(item)==action&&menu->visibleRegion().contains(item)&&QApplication::activePopupWidget()==menu);QTest::keyClick(menu,Qt::Key_Home);for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=action;++i)QTest::keyClick(menu,Qt::Key_Down);CHECK(menu->activeAction()==action);QTest::keyClick(menu,Qt::Key_Return);CHECK(QTest::qWaitFor([&]{return panel->isVisible();},4000));}
void state(QWidget* panel,const QString& value){CHECK(QTest::qWaitFor([&]{return !panel->property("dpiModelBusy").toBool();},60000));if(panel->property("dpiModelState").toString()!=value)qCritical()<<child<QLabel>(*panel,"dpiModelStatus")->text();CHECK(panel->property("dpiModelState").toString()==value);}
void confirm(QCheckBox* checkbox){auto p=reveal(checkbox,[checkbox]{QStyleOptionButton op;op.initFrom(checkbox);op.text=checkbox->text();return checkbox->style()->subElementRect(QStyle::SE_CheckBoxIndicator,&op,checkbox).center();});QTest::mouseClick(checkbox,Qt::LeftButton,Qt::NoModifier,p);CHECK(checkbox->isChecked());}
}
int main(int argc,char**argv){QApplication app(argc,argv);CHECK(argc==3);const QString cli=argv[1];const auto fixture=parse(read(argv[2]));QTemporaryDir temp;CHECK(temp.isValid());const auto project=temp.filePath("fresh project"),other=temp.filePath("another project");
    auto args=QStringList{"project-ir","create",q(fixture.at("source")),project,"--clk","clk","--rst","rst_n","--elastic",q(fixture.at("protocol"))};invoke(cli,args);args[3]=other;invoke(cli,args);
    const auto marker=temp.filePath("loaded.marker"),config=temp.filePath("review.json");const auto original=read(q(fixture.at("config")));write(config,original);qputenv("F09_FIXTURE_LOADED",marker.toUtf8());
    Window w;w.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());w.resize(800,560);w.show();w.openProject(project);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==project;},20000));
    auto* panel=child<QWidget>(w,"dpiModelPanel");open(w,panel);auto* mode=child<QComboBox>(*panel,"dpiModelMode");
    // Offscreen Qt opens a popup but does not deliver the synthetic Escape
    // sent to its parent combo. Verify the real closed combo hit first,
    // then use ordinary keyboard focus and Home/Down (same native workflow
    // used by the independently tested P06 form). Never setCurrentIndex().
    reveal(mode,[mode]{return mode->rect().center();});
    CHECK(QApplication::activePopupWidget()==nullptr);
    mode->setFocus(Qt::TabFocusReason);CHECK(QApplication::focusWidget()==mode);
    QTest::keyClick(mode,Qt::Key_Home);QTest::keyClick(mode,Qt::Key_Down);
    CHECK(mode->currentIndex()==1&&mode->currentText()==QString("已有模型声明 JSON")&&QApplication::activePopupWidget()==nullptr);
    auto* cfg=child<QLineEdit>(*panel,"dpiModelConfig");input(cfg,config);auto* preview=child<QPushButton>(*panel,"dpiModelPreview");auto* apply=child<QPushButton>(*panel,"dpiModelApply");auto* approve=child<QCheckBox>(*panel,"dpiModelApprove");const auto ir=project+"/svut.project.json";const auto before=read(ir);click(preview);state(panel,"previewed");CHECK(!apply->isEnabled()&&!QFileInfo::exists(marker)&&read(ir)==before);CHECK(child<QPlainTextEdit>(*panel,"dpiModelReview")->toPlainText().contains("independent-accumulator-v1"));
    confirm(approve);CHECK(apply->isEnabled());write(config,original+"\n");click(apply);state(panel,"error");CHECK(read(ir)==before&&!QFileInfo::exists(marker));write(config,original);
    click(preview);state(panel,"previewed");confirm(approve);click(apply);CHECK(QTest::qWaitFor([&]{return !w.loading()&&QFileInfo::exists(project+"/sim/svut_dpi_bridge.cpp");},60000));CHECK(parse(read(ir)).at("extensions").contains("dpi_model")&&!QFileInfo::exists(marker));w.grab().save("F09-UI-applied-narrow.png");
    w.openProject(other);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==other;},20000));CHECK(!apply->isEnabled()&&!QFileInfo::exists(marker)&&!parse(read(other+"/svut.project.json")).at("extensions").contains("dpi_model"));qInfo()<<"F09 actual Window preview, stale config rejection, explicit apply without model load, project switch isolation PASS";return 0;}
