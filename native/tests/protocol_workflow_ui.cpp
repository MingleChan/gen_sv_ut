// Drive the same import dialog as the main window. No hand-authored HDL,
// command-line generation, or synthetic reports in this test.
#include "gui/window.hpp"
#include "gui/env_check_dialog.hpp"
#include "gui/protocol_dialog.hpp"
#include <QtWidgets>
#include <iostream>

namespace {
void require(bool ok,const QString& reason) {
    if(!ok)throw std::runtime_error(reason.toStdString());
}
template<class T> T* get(QWidget* w,const char* id) {
    auto* item=w->findChild<T*>(id);
    require(item,QString("missing widget %1").arg(id));return item;
}
void waitForReady(QWidget* dlg) {
    auto* profile=get<QComboBox>(dlg,"profile");
    QElapsedTimer timer;timer.start();
    while(!profile->isEnabled()){
        QApplication::processEvents();QThread::msleep(15);
        require(timer.elapsed()<300000,"GUI timeout");
    }
    QApplication::processEvents();
}
void press(QWidget* dlg,const char* id) {
    auto* btn=get<QPushButton>(dlg,id);
    require(btn->isVisible()&&btn->isEnabled(),QString("unavailable %1: %2").arg(id,get<QLabel>(dlg,"status")->text()));
    btn->click();waitForReady(dlg);
}
QString verify(QWidget* dlg,bool failure) {
    auto* history=get<QComboBox>(dlg,"protocolHistory");
    QString dir=history->currentData().toString();
    auto result=get<QLabel>(dlg,"runVerdict")->text();
    auto status=get<QLabel>(dlg,"status")->text();
    require(!dir.isEmpty()&&get<QTabWidget>(dlg,"protocolPages")->currentIndex()==1,status);
    auto* details=get<QPlainTextEdit>(dlg,"firstError");
    if(failure){
        auto text=details->toPlainText();
        require(result.startsWith("FAIL") && (text.contains("expected=")||text.contains("ap_")) &&
                !QFileInfo::exists(dir+"/report.json"),result+" / "+text);
        require(get<QTableWidget>(dlg,"sampleWindow")->rowCount()>0,"no error samples");
        require(get<QPlainTextEdit>(dlg,"rtlSnapshot")->toPlainText().contains("module "),"no snapshot");
    }else{
        require(result.startsWith("PASS")&&result.contains("LIMITED")&&QFileInfo::exists(dir+"/report.json"),
                result+" / "+status+" / "+details->toPlainText().left(500));
        require(get<QTableWidget>(dlg,"coverageMetrics")->rowCount()==6,"missing metrics");
    }
    require(dlg->grab().save(dir+"/studio.png"),"screenshot not saved");
    if(failure){
        auto* tabs=get<QTabWidget>(dlg,"protocolEvidence");
        tabs->setCurrentWidget(get<QTableWidget>(dlg,"sampleWindow"));
        require(dlg->grab().save(dir+"/samples.png"),"samples not saved");
        tabs->setCurrentIndex(0);
    }
    std::cout<<dir.toStdString()<<" "<<result.toStdString()<<std::endl;
    return dir;
}
}
int main(int argc,char** argv) try {
    QApplication app(argc,argv);
    QTemporaryDir settings;
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,settings.path());
    require(argc>=5,"expected RTL CHECKER DEST [generate|clean|fault|fill|repair] [FIXED_RTL]");
    const QString rtl=QString::fromLocal8Bit(argv[1]),rm=QString::fromLocal8Bit(argv[2]);
    const QString output=QString::fromLocal8Bit(argv[3]),mode=QString::fromLocal8Bit(argv[4]);
    const QString dest=output=="--temporary"?settings.filePath("project"):output;
    using namespace svut::desktop;
    Window window;window.show();
    QString error;bool routed=false;
    QTimer timer;
    QObject::connect(&timer,&QTimer::timeout,[&]{
        auto* dlg=QApplication::activeModalWidget();
        if(!dlg)return;
        if(dlg->objectName()=="newProjectSetup") {
            auto* btn=dlg->findChild<QPushButton*>("importProtocol");
            if(btn&&btn->isEnabled())btn->click();
            return;
        }
        if(dlg->objectName()!="protocolWorkspace")return;
        timer.stop();routed=true;
        try{
            waitForReady(dlg);
            require(get<QLineEdit>(dlg,"rtl")->text()==rtl,"RTL was not transferred");
            require(get<QTableWidget>(dlg,"roles")->rowCount()>0,"no automatic detection");
            require(get<QComboBox>(dlg,"profile")->currentData()=="auto","manual template");
            get<QLineEdit>(dlg,"rm")->setText(rm);
            get<QLineEdit>(dlg,"dest")->setText(dest);
            if(mode=="fill"){
                get<QSpinBox>(dlg,"count")->setValue(3);
                auto* pattern=get<QComboBox>(dlg,"pattern");
                pattern->setCurrentIndex(pattern->findData("continuous"));
            }
            require(get<QCheckBox>(dlg,"strict")->isChecked(),"strict disabled");
            require(dlg->grab().save(QFileInfo(dest).absolutePath()+"/"+QFileInfo(dest).fileName()+"-setup.png"),"setup capture");
            if(mode=="generate"){
                press(dlg,"generate");
                require(get<QLabel>(dlg,"runVerdict")->text().contains("未执行"),"generation claimed a result");
                require(!get<QPushButton>(dlg,"retest")->isEnabled(),"no result to retest");
                if(output=="--temporary"){
                    QFile corrupt(dest+"/tb.sv");
                    require(corrupt.open(QIODevice::Append)&&corrupt.write(" ")==1,"could not alter copy");
                    corrupt.close();
                    ProtocolDialog check(dlg,{},dest);check.show();waitForReady(&check);
                    require(get<QLabel>(&check,"runVerdict")->text().contains("不可用") &&
                        !get<QPushButton>(&check,"replay")->isEnabled(),"altered record was trusted");
                    check.close();
                }
            } else {
                press(dlg,"run");
                if(mode=="fill"){
                    require(get<QLabel>(dlg,"runVerdict")->text().contains("覆盖未满"),"expected strict gap");
                    require(get<QPlainTextEdit>(dlg,"firstError")->toPlainText().contains("bin_stall"),"wrong gap");
                    dlg->grab().save(dest+"/gap.png");
                    press(dlg,"fillGaps");
                    require(get<QComboBox>(dlg,"pattern")->currentData()=="mixed" &&
                        get<QTabWidget>(dlg,"protocolPages")->currentIndex()==0,"no fill draft");
                    require(get<QComboBox>(dlg,"protocolHistory")->count()==1,"draft executed automatically");
                    press(dlg,"run");
                    require(get<QComboBox>(dlg,"protocolHistory")->count()==2,"lost parent");
                }
                verify(dlg,mode=="fault"||mode=="repair");
                if(mode=="repair"){
                    press(dlg,"saveRegression");
                    require(QFileInfo::exists(dest+"/regression.json"),"regression not saved");
                }
            }
        }catch(const std::exception& e){error=QString::fromUtf8(e.what());}
        dlg->close();
    });
    timer.start(25);QTimer::singleShot(600000,[]{std::exit(4);});
    runImportDialogForRtl(&window,rtl);
    require(routed&&error.isEmpty(),"import failed "+error);
    if(mode=="repair"){
        require(argc==6,"missing corrected version");
        QFile good(QString::fromLocal8Bit(argv[5]));
        require(good.open(QIODevice::ReadOnly)&&QFileInfo(rtl).absolutePath()==QFileInfo(dest).absolutePath(),
                "only the temporary mutant can be replaced");
        QSaveFile file(rtl);
        require(file.open(QIODevice::WriteOnly)&&file.write(good.readAll())==good.size()&&file.commit(),"cannot save repair");
        ProtocolDialog reopened(&window,{},dest);reopened.show();waitForReady(&reopened);
        require(get<QLabel>(&reopened,"runVerdict")->text().contains("已变更"),"stale parent not marked");
        press(&reopened,"retest");
        verify(&reopened,false);
        auto* history=get<QComboBox>(&reopened,"protocolHistory");
        require(history->count()==2,"lost history");
        auto index=history->findData(dest);
        require(index>=0&&history->itemText(index).startsWith("★"),"saved sample lost");
        history->setCurrentIndex(index);history->activated(index);waitForReady(&reopened);
        press(&reopened,"replay");verify(&reopened,true);
        require(history->count()==3,"replay overwrote old run");
    }
    return 0;
} catch(const std::exception& e){
    std::cerr<<e.what()<<std::endl;return 1;
}
