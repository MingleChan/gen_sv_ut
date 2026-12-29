#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/simulation.hpp"
#include <QtWidgets>
#include <QTest>
#include <iostream>
#include <stdexcept>
using namespace svut::desktop;
namespace {
void require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
QByteArray read(const QString& path){QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray();}
void write(const QString& path,const QByteArray& data){
    QFile f(path);require(f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(data)==data.size(),"fixture write");
}
void click(QWidget* b){
    require(b&&b->isVisible()&&b->isEnabled(),"visible/enabled button required");
    QApplication::processEvents();
    auto p=b->rect().center();
    require(b->visibleRegion().contains(p)&&QApplication::widgetAt(b->mapToGlobal(p))==b,"actual pointer target unavailable");
    QTest::mouseClick(b,Qt::LeftButton,Qt::NoModifier,p);QApplication::processEvents();
}
QPushButton* select(QWidget* page,const char* id,const QString& oldText){
    if(auto* b=page->findChild<QPushButton*>(id))return b;
    // The baseline had no mode-only object names: the same apparent
    // alternate action used to execute immediately. Keep a real RED path.
    for(auto* b:page->findChildren<QPushButton*>())
        if(b->isVisible()&&b->objectName()!="start"&&b->text().contains(oldText))return b;
    return nullptr;
}
}
int main(int argc,char** argv){
#ifndef Q_OS_UNIX
    std::cerr<<"requires local POSIX make fixture\n";
    return 77;
#else
    try{
        require(argc==3,"usage: run_primary_budget_test CLI RTL");
        QTemporaryDir tmp;require(tmp.isValid(),"temporary directory");
        qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
        qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        for(auto f:{QSettings::IniFormat,QSettings::NativeFormat}){
            QSettings::setPath(f,QSettings::UserScope,tmp.filePath("prefs/user"));
            QSettings::setPath(f,QSettings::SystemScope,tmp.filePath("prefs/system"));
        }
        if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
            const auto display=tmp.filePath("screen.json");
            write(display,R"json({"synchronousWindowSystemEvents":false,"windowFrameMargins":true,"screens":[{"name":"UX03","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json");
            qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(display));
        }
        QApplication app(argc,argv);
        const auto root=tmp.filePath("project");
        require(QProcess::execute(QString::fromLocal8Bit(argv[1]),{"-f",QString::fromLocal8Bit(argv[2]),"-o",root})==0,"fixture project creation");
        const auto trace=root+"/sim/launch.trace";
        // This is a real make process and timing fixture, not an EDA
        // qualification. It deliberately supplies no trusted PASS record.
        write(root+"/sim/Makefile",R"make(all:
	@echo 'all $(TC) $(SEED)' >> launch.trace
	@sleep 4
	@exit 1
regress:
	@echo 'regress $(REGRESS_TCS) $(REGRESS_SEEDS)' >> launch.trace
	@sleep 4
	@exit 1
comp:
	@echo comp >> launch.trace
)make");
        Window w;w.resize(1600,920);w.show();w.openProject(root);
        require(QTest::qWaitFor([&]{return w.project()==root&&!w.loading();},10000),"opening fixture");
        w.selectPage(Regression); // fixture setup, not claiming nav acceptance
        require(QTest::qWaitFor([&]{return w.findChild<QWidget*>("runPage")!=nullptr;},3000),"run page missing");
        auto* page=w.findChild<QWidget*>("runPage");
        auto* start=page->findChild<QPushButton*>("start");
        auto* stop=page->findChild<QPushButton*>("cancel");
        auto* target=page->findChild<QComboBox*>("target");
        auto* tc=page->findChild<QComboBox*>("testcase");
        require(page->isVisible()&&start&&stop&&target&&tc,"canonical run controls missing");
        tc->setCurrentText("tc_sanity");
        page->findChild<QLineEdit*>("cases")->setText("tc_sanity");
        page->findChild<QLineEdit*>("seeds")->setText("00042");
        page->findChild<QLineEdit*>("seed")->setText("00042");
        auto* batch=select(page,"launchBatch","启动回归");
        if(!batch||!batch->isVisible()||!batch->isEnabled()){
            qWarning()<<"target"<<target->currentText()<<"start"<<start->isEnabled()<<start->isVisible()
                      <<"run status"<<page->findChild<QLabel*>("runStatus")->text()<<"selector"<<batch;
            for(auto* b:page->findChildren<QPushButton*>())if(b->isVisible())qWarning()<<b->objectName()<<b->text()<<b->isEnabled();
        }
        click(batch);
        QTest::qWait(300);
        qInfo().noquote()<<"after alternate click: target="<<target->currentText()<<"busy="<<w.loading()
                         <<"trace="<<read(trace)<<"status="<<page->findChild<QLabel*>("runStatus")->text();
        if(!read(trace).isEmpty()||w.loading()){
            std::cerr<<"RED: a supposed mode selection actually launched make: "<<read(trace).constData()<<'\n';
            if(stop->isVisible()&&stop->isEnabled())click(stop);
            (void)QTest::qWaitFor([&]{return !w.loading();},10000);
            return 1;
        }
        require(target->currentText()=="regress","batch selection did not stage the target");
        auto* single=page->findChild<QPushButton*>("launchSingle");
        auto* compile=page->findChild<QPushButton*>("quickCompile");
        click(single);require(target->currentText()=="all"&&read(trace).isEmpty(),"single selection executed");
        click(compile);require(target->currentText()=="comp"&&read(trace).isEmpty(),"compile selection executed");
        auto* more=page->findChild<QToolButton*>("runModeMore");
        auto* menu=page->findChild<QMenu*>("runModeMoreMenu");
        require(more&&menu,"existing advanced modes are no longer discoverable");
        for(const QString option:{"sim","report","gui","cov_gui"}){
            bool selected=false;
            QTimer::singleShot(50,menu,[&,option]{
                auto* action=menu->findChild<QAction*>("runMode."+option);
                if(!menu->isVisible()||!action||!action->isEnabled()){menu->close();return;}
                QTest::keyClick(menu,Qt::Key_Home);
                for(int i=0;i<menu->actions().size()&&menu->activeAction()!=action;++i)QTest::keyClick(menu,Qt::Key_Down);
                selected=menu->activeAction()==action;
                if(selected)QTest::keyClick(menu,Qt::Key_Return);else menu->close();
            });
            click(more);require(selected&&target->currentText()==option&&read(trace).isEmpty(),"advanced mode unavailable or executed");
        }
        click(batch);require(target->currentText()=="regress"&&read(trace).isEmpty(),"second batch selection executed");
        require(start->isVisible()&&start->isEnabled()&&start->text().contains("启动回归"),"canonical button did not follow mode");
        int launchCount=0;
        for(auto* b:page->findChildren<QPushButton*>())
            if(b->isVisible()&&b->isEnabled()&&(b->text().contains("启动仿真")||b->text().contains("启动回归")))++launchCount;
        require(launchCount==1,"more than one visible enabled launch button");
        click(start);
        require(QTest::qWaitFor([&]{return w.loading()&&!read(trace).isEmpty();},6000),"actual make process did not start");
        require(read(trace)=="regress tc_sanity 00042\n","selected scope or seed changed");
        require(QTest::qWaitFor([&]{return stop->isEnabled();},1500),"running make did not enable stop");
        qInfo()<<"busy controls"<<start->isVisible()<<start->isEnabled()<<stop->isVisible()<<stop->isEnabled()
               <<"start geometry"<<start->geometry()<<"stop geometry"<<stop->geometry()<<"status"<<page->findChild<QLabel*>("runStatus")->text();
        require(!start->isEnabled()&&!start->isVisible()&&stop->isVisible()&&stop->isEnabled(),"busy page leaked a start or hid emergency stop");
        require(!more->isVisible()&&!more->isEnabled(),"busy advanced mode selection leaked");
        for(auto* b:{single,batch,compile})require(!b->isEnabled()&&!b->isVisible(),"busy page leaked mode controls");
        // A repeated application-level dispatch is also rejected by the
        // real in-flight guard. Do not rely only on button visibility.
        dispatchRunPage(page,{"tc_sanity"},true,true);
        start->click();batch->click();QTest::qWait(100);
        require(read(trace)=="regress tc_sanity 00042\n","busy reentry launched another process");
        click(stop);
        require(QTest::qWaitFor([&]{return !w.loading()&&start->isVisible()&&start->isEnabled();},12000),"stop did not restore runnable UI");
        require(read(trace)=="regress tc_sanity 00042\n","extra process after stop");
        click(compile);require(read(trace)=="regress tc_sanity 00042\n","compile chooser started");
        require(start->text().contains("编译"),"compile mode did not update start text");
        click(start);
        require(QTest::qWaitFor([&]{return !w.loading()&&read(trace)=="regress tc_sanity 00042\ncomp\n";},8000),"explicit compile did not run exactly once");
        std::cout<<"ready: one start; modes zero process; busy reentry zero; stop retained; explicit compile one process (controlled Makefile fixture)\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
#endif
}
