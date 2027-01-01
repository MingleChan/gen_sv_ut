// Drive the same import dialog as the main window. No hand-authored HDL,
// command-line generation, or synthetic reports in this test.
#include "gui/window.hpp"
#include "gui/env_check_dialog.hpp"
#include "gui/protocol_dialog.hpp"
#include "gui/protocol_runs.hpp"
#include <QtWidgets>
#include <iostream>
#include <cstdio>

namespace {
void require(bool ok,const QString& reason) {
    if(!ok)throw std::runtime_error(reason.toStdString());
}
template<class T> T* get(QWidget* w,const char* id) {
    auto* item=w->findChild<T*>(id);
    require(item,QString("missing widget %1").arg(id));return item;
}
QByteArray readBytes(const QString& path){
    QFile f(path);require(f.open(QIODevice::ReadOnly),path);return f.readAll();
}
void replaceCopy(const QString& path,const QByteArray& bytes,const QString& dest){
    require(QFileInfo(path).absolutePath()==QFileInfo(dest).absolutePath() &&
            QFileInfo(path).fileName().startsWith("temporary_"),"only disposable DUT/RM copies can be changed");
    QSaveFile f(path);
    require(f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size()&&f.commit(),path);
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
    if(!btn->isVisible()&&QStringList{"saveRegression","replay","reduceFailure","exportDiagnostic","relocate"}.contains(id))
        get<QToolButton>(dlg,"moreProtocolActions")->setChecked(true);
    require(btn->isVisible()&&btn->isEnabled(),QString("unavailable %1: %2").arg(id,get<QLabel>(dlg,"status")->text()));
    btn->click();waitForReady(dlg);
}
void configurePlan(QWidget* dlg,const QString& mode,const QString& dest){
    QString error;
    bool opened=false;
    QTimer::singleShot(0,dlg,[&]{
        auto* editor=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        try{
            require(editor&&editor->objectName()=="protocolPlan","missing editor");
            opened=true;
            auto* groups=get<QTableWidget>(editor,"interfaces");
            auto* rows=get<QTableWidget>(editor,"steps");
            if(mode=="compose"){
                require(groups->rowCount()==2,"auto grouping failed");
                groups->selectRow(1);
                get<QPushButton>(editor,"removeinterfaces")->click();
                get<QPushButton>(editor,"addinterfaces")->click();
                auto* choice=qobject_cast<QComboBox*>(groups->cellWidget(1,0));
                choice->setCurrentIndex(choice->findData("ready_valid"));
                groups->item(1,2)->setText("_b");
            }
            auto add=[&](QString op,QString value,QString address={},int channel=0){
                get<QPushButton>(editor,"addsteps")->click();
                int row=rows->rowCount()-1;
                auto* choice=qobject_cast<QComboBox*>(rows->cellWidget(row,0));
                choice->setCurrentIndex(choice->findData(op));
                require(choice->currentData()==op,"missing action "+op);
                rows->item(row,1)->setText(QString::number(channel));
                rows->item(row,2)->setText(value);
                rows->item(row,3)->setText("4");
                rows->item(row,4)->setText(address);
            };
            if(mode=="compose"){
                add("send","0x3c");
                add("stall","0x5a",{},1);
                get<QPushButton>(editor,"upsteps")->click();
            }else if(mode=="csr_plan"){
                add("write","0xff","3");add("read","","2");
                add("write","0x81","2");add("read","","2");
                add("write","0x11","1");add("read","","1");
                add("program","0x93");add("stall","0x5a");
                add("cancel","0x27");
            }else{
                add("program","0");add("send","0x39");
                get<QCheckBox>(editor,"planOnly")->setChecked(true);
            }
            require(editor->grab().save(dest+"-plan.png"),"plan capture");
            get<QPushButton>(editor,"applyPlan")->click();
        }catch(const std::exception& e){
            error=QString::fromUtf8(e.what());
            if(editor)editor->reject();
        }
    });
    press(dlg,"editPlan");
    require(opened&&error.isEmpty(),"plan editor "+error);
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
        require(result.startsWith("FAIL") && (text.contains("expected=")||text.contains("ap_")||text.contains("SVUT_SKIP")||text.contains("CSR ")) &&
                !QFileInfo::exists(dir+"/report.json"),result+" / "+text);
        if(!text.contains("CSR "))require(get<QTableWidget>(dlg,"sampleWindow")->rowCount()>0,"no error samples");
        require(get<QPlainTextEdit>(dlg,"rtlSnapshot")->toPlainText().contains("module "),"no snapshot");
    }else{
        require(result.startsWith("PASS")&&result.contains("LIMITED")&&QFileInfo::exists(dir+"/report.json"),
                result+" / "+status+" / "+details->toPlainText().left(500));
        require(get<QTableWidget>(dlg,"fieldAudit")->rowCount()>0&&result.contains("四态 RM"),"missing field or four-state checks");
        require(get<QTableWidget>(dlg,"coverageMetrics")->rowCount()==6,"missing metrics");
    }
    require(dlg->grab().save(dir+"/studio.png"),"screenshot not saved");
    if(failure){
        auto* tabs=get<QTabWidget>(dlg,"protocolEvidence");
        tabs->setCurrentWidget(get<QTableWidget>(dlg,"sampleWindow"));
        require(dlg->grab().save(dir+"/samples.png"),"samples not saved");
        auto* wave=get<QTableWidget>(dlg,"sampleWindow");
        if(wave->rowCount()>0&&details->toPlainText().contains("m_data expected=")){
            for(int k=0;k<wave->columnCount();k++){
                if(wave->horizontalHeaderItem(k)->text()!="m_data")continue;
                wave->cellDoubleClicked(wave->rowCount()-1,k);
                require(get<QPlainTextEdit>(dlg,"rtlSnapshot")->textCursor().hasSelection(),"signal navigation");
            }
        }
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
    require(argc>=5,"expected RTL CHECKER DEST MODE [REPLACEMENT_RTL]");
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
            if(mode=="compose"||mode=="csr_plan"||mode=="config_fill")configurePlan(dlg,mode,dest);
            if(mode=="mask")get<QComboBox>(dlg,"gate_m_flags")->setCurrentText("m_valid:3:0");
            if(mode=="csr_error")get<QLineEdit>(dlg,"baseAddress")->setText("0x2");
            if(mode=="partial"){
                get<QComboBox>(dlg,"access")->setCurrentIndex(1);
                get<QSpinBox>(dlg,"count")->setValue(1);
            }
            if(mode=="fill"){
                get<QSpinBox>(dlg,"count")->setValue(3);
                auto* pattern=get<QComboBox>(dlg,"pattern");
                pattern->setCurrentIndex(pattern->findData("continuous"));
            }
            require(get<QCheckBox>(dlg,"strict")->isChecked(),"strict disabled");
            require(dlg->grab().save(QFileInfo(dest).absolutePath()+"/"+QFileInfo(dest).fileName()+"-setup.png"),"setup capture");
            if(mode=="generate"){
                press(dlg,"generate");
                auto generated=get<QLabel>(dlg,"runVerdict")->text();
                require(generated.contains("未执行")&&!generated.contains("PASS")&&
                        !QFileInfo::exists(dest+"/report.json"),generated+" / "+get<QLabel>(dlg,"status")->text());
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
                if(mode=="partial"){
                    press(dlg,"fillGaps");
                    get<QComboBox>(dlg,"access")->setCurrentIndex(1);
                    press(dlg,"run");
                    require(get<QLabel>(dlg,"runVerdict")->text().contains("覆盖未满"),"partial child claimed full");
                    dlg->grab().save(dest+"/partial.png");
                    press(dlg,"fillGaps");
                    press(dlg,"run");
                }
                if(mode=="config_fill"){
                    auto* targets=get<QComboBox>(dlg,"gapTarget");
                    int index=targets->findData("bin_config_96");
                    require(index>0,"configuration goal missing");
                    targets->setCurrentIndex(index);
                    press(dlg,"fillGaps");
                    require(get<QPushButton>(dlg,"editPlan")->text().contains("4 步"),"no directed recipe");
                    press(dlg,"run");
                }
                if(mode=="fill"){
                    require(get<QLabel>(dlg,"runVerdict")->text().contains("覆盖未满"),"expected strict gap");
                    require(get<QPlainTextEdit>(dlg,"firstError")->toPlainText().contains("bin_stall"),"wrong gap");
                    dlg->grab().save(dest+"/gap.png");
                    auto* targets=get<QComboBox>(dlg,"gapTarget");
                    const auto id=targets->findData("bin_stall");
                    require(id>0&&targets->isVisible(),"no individual target");
                    targets->setCurrentIndex(id);
                    press(dlg,"fillGaps");
                    require(get<QLabel>(dlg,"status")->text().contains("1 项缺口"),"target lost");
                    require(get<QComboBox>(dlg,"pattern")->currentData()=="mixed" &&
                        get<QTabWidget>(dlg,"protocolPages")->currentIndex()==0,"no fill draft");
                    require(get<QComboBox>(dlg,"protocolHistory")->count()==1,"draft executed automatically");
                    press(dlg,"run");
                    require(get<QComboBox>(dlg,"protocolHistory")->count()==2,"lost parent");
                }
                verify(dlg,mode=="fault"||mode=="repair"||mode=="csr_error");
                if(mode=="switchrtl"||mode=="switchrm"||mode=="switchleaf"){
                    require(argc==6,"missing new target");
                    auto base=QFileInfo(dest).absolutePath();
                    auto entry=mode=="switchleaf"?base+"/input/rtl/current.v":mode=="switchrtl"?rtl:rm;
                    auto next=QString::fromLocal8Bit(argv[5]);
                    require(QFileInfo(entry).isSymLink()&&QFileInfo(entry).fileName().startsWith("current.")&&
                            QFileInfo(next).isFile()&&QFileInfo(entry).absolutePath()==QFileInfo(next).absolutePath()&&
                            QFileInfo(entry).absolutePath().startsWith(base+"/"),"disposable inputs only");
                    auto swap=entry+".next";
                    require(QFile::link(next,swap),"link swap preparation");
                    QElapsedTimer t;t.start();
                    require(std::rename(QFile::encodeName(swap).constData(),QFile::encodeName(entry).constData())==0,"link swap");
                    auto* notice=get<QLabel>(dlg,"protocolVersion");
                    while(!notice->isVisible()&&t.elapsed()<2000){QApplication::processEvents();QThread::msleep(2);}
                    require(notice->isVisible()&&t.elapsed()<=1000,"stale link was not detected in time");
                    std::cout<<"LINK_NOTICE "<<t.elapsed()<<std::endl;
                    press(dlg,"retest");verify(dlg,true);
                    auto* history=get<QComboBox>(dlg,"protocolHistory");
                    int original=history->findData(dest);
                    history->setCurrentIndex(original);history->activated(original);waitForReady(dlg);
                    press(dlg,"replay");verify(dlg,false);
                    press(dlg,"retest");verify(dlg,true);
                }
                if(mode=="relocate"){
                    auto* pages=get<QTabWidget>(dlg,"protocolPages");
                    auto* project=dynamic_cast<svut::desktop::ProtocolRuns*>(pages->widget(1));
                    auto folder=QFileInfo(dest).absolutePath()+"/moved";
                    require(project&&QFileInfo(rtl).fileName()=="temporary_dut.v"&&
                        QFileInfo(rm).fileName()=="temporary_rm.sv"&&QDir().mkdir(folder),"relocation setup");
                    auto design=folder+"/temporary_dut.v",model=folder+"/temporary_rm.sv";
                    require(QFile::rename(rtl,design)&&QFile::rename(rm,model),"move failed");
                    project->relocate(design,model);waitForReady(dlg);verify(dlg,false);
                    const auto good=readBytes(model);
                    auto broken=QByteArray(good).replace("push_back(s_data)", "push_back(~s_data)");
                    replaceCopy(model,broken,folder+"/safety");
                    press(dlg,"retest");verify(dlg,true);
                    press(dlg,"reduceFailure");
                    auto smaller=verify(dlg,true);
                    require(QJsonDocument::fromJson(readBytes(smaller+"/studio.json")).object()["same_failure"].toBool(),
                            "reduction changed failure signature");
                    press(dlg,"saveRegression");
                    const auto packet=dest+"/diagnostic.json";
                    require(project->exportDiagnostic(packet)&&!readBytes(packet).contains(folder.toUtf8())&&
                        svut::desktop::ProtocolRuns::checkDiagnostic(packet).contains("仅供诊断"),"diagnostic failed");
                    QFile corrupt(dest+"/altered.json");
                    auto changed=readBytes(packet).replace("RM m_data","RM s_data");
                    require(corrupt.open(QIODevice::NewOnly|QIODevice::WriteOnly)&&corrupt.write(changed)==changed.size(),"test packet");
                    corrupt.close();
                    require(svut::desktop::ProtocolRuns::checkDiagnostic(corrupt.fileName()).contains("校验失败"),"trusted changed packet");
                    QJsonArray times;
                    for(int i=0;i<30;i++){
                        QElapsedTimer timer;timer.start();
                        project->load(dest,smaller);
                        require(get<QTableWidget>(dlg,"sampleWindow")->rowCount()>0,"missing sample window");
                        times.append(timer.nsecsElapsed()/1.e6);
                    }
                    QFile timing(dest+"/index_ms.json");
                    require(timing.open(QIODevice::NewOnly|QIODevice::WriteOnly),"sample timing");
                    timing.write(QJsonDocument(times).toJson());
                    replaceCopy(model,good,folder+"/safety");
                    press(dlg,"retest");verify(dlg,false);
                }
                if(mode=="versions"){
                    press(dlg,"saveRegression");
                    require(argc==6,"missing faulty input");
                    replaceCopy(rtl,readBytes(QString::fromLocal8Bit(argv[5])),dest);
                    press(dlg,"retest");verify(dlg,true);
                    auto* h=get<QComboBox>(dlg,"protocolHistory");
                    auto first=h->findData(dest);h->setCurrentIndex(first);h->activated(first);waitForReady(dlg);
                    press(dlg,"replay");verify(dlg,false);
                    press(dlg,"retest");verify(dlg,true);
                }
                if(mode=="replay"){
                    auto* files=get<QComboBox>(dlg,"sourceFile");
                    const auto leaf=files->findText("masked_stage.v",Qt::MatchContains);
                    require(leaf>0,"leaf missing from snapshot");
                    files->setCurrentIndex(leaf);
                    require(get<QPlainTextEdit>(dlg,"rtlSnapshot")->toPlainText().contains("module masked_stage"),"wrong leaf");
                    press(dlg,"replay");verify(dlg,false);
                    press(dlg,"retest");verify(dlg,false);
                }
                if(mode=="hot"||mode=="hot_axi"){
                    const bool multi=mode=="hot_axi";
                    const auto leaf=multi?QFileInfo(rtl).absolutePath()+"/rtl/temporary_stage.v":rtl;
                    const auto design=readBytes(leaf),model=readBytes(rm);
                    QJsonArray timings;
                    for(int i=1;i<=10;i++){
                        // Different combinational logic AND expected values. No re-use of results.
                        auto delta=QByteArray::number(i);
                        auto d=QByteArray(design).replace("m_data <= s_data;", "m_data <= s_data + 8'd"+delta+";");
                        auto c=QByteArray(model).replace("push_back(s_data)", "push_back(s_data + 8'd"+delta+")");
                        if(multi){
                            d=QByteArray(design).replace("s_data ^ mask;","s_data ^ mask ^ 8'd"+delta+";");
                            c=QByteArray(model).replace("s_data ^ mask[7:0]","s_data ^ mask[7:0] ^ 8'd"+delta);
                        }
                        require(d!=design&&c!=model,"hot input anchors changed");
                        QElapsedTimer t;t.start();
                        replaceCopy(leaf,d,multi?QFileInfo(dest).absolutePath()+"/rtl/guard":dest);
                        replaceCopy(rm,c,dest);
                        while(!get<QLabel>(dlg,"protocolVersion")->isVisible()&&t.elapsed()<3000){
                            QApplication::processEvents();QThread::msleep(2);
                        }
                        auto notice=t.elapsed();t.restart();
                        press(dlg,"retest");
                        auto ms=t.elapsed();auto child=verify(dlg,false);
                        const auto archived=multi?"/source/tree/rtl/temporary_stage.v":"/source/"+QFileInfo(rtl).fileName();
                        require(readBytes(child+archived)==d&&
                                readBytes(child+"/user_rm.sv")==c,"stale hot run");
                        timings.append(QJsonObject{{"trial",i},{"save_ms",notice},{"result_ms",ms},
                                                   {"run",QFileInfo(child).fileName()}});
                        std::cout<<"HOT "<<i<<" "<<notice<<" "<<ms<<std::endl;
                    }
                    QFile out(dest+"/hot.json");
                    require(out.open(QIODevice::NewOnly|QIODevice::WriteOnly),"cannot write timings");
                    out.write(QJsonDocument(timings).toJson());out.close();
                    for(auto row:timings)require(row.toObject()["save_ms"].toInt()<=1000&&
                        row.toObject()["save_ms"].toInt()+row.toObject()["result_ms"].toInt()<=10000,"hot timing limit exceeded");
                }
                if(mode=="cancel"){
                    for(auto action:{"retest","replay"}){
                        get<QPushButton>(dlg,action)->click();
                        QElapsedTimer t;t.start();
                        auto* stop=get<QPushButton>(dlg,"stopRun");
                        while(!stop->isVisible()&&t.elapsed()<5000)QApplication::processEvents();
                        require(stop->isVisible(),"missing cancel");
                        while(t.elapsed()<650)QApplication::processEvents();
                        stop->click();waitForReady(dlg);
                        require(get<QLabel>(dlg,"status")->text().contains("取消"),"stop did not cancel");
                        require(get<QLineEdit>(dlg,"rtl")->text()==rtl&&get<QLineEdit>(dlg,"rm")->text()==rm,
                                "cancel changed working inputs");
                        auto* h=get<QComboBox>(dlg,"protocolHistory");
                        require(h->count()>1,"missing cancellation record");
                        if(QString(action)=="retest"){
                            int index=h->findData(dest);
                            h->setCurrentIndex(index);h->activated(index);waitForReady(dlg);
                        }
                    }
                    press(dlg,"retest");verify(dlg,false);
                }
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
    if(mode=="versions"){
        ProtocolDialog reopened(&window,{},dest);reopened.show();waitForReady(&reopened);
        auto* h=get<QComboBox>(&reopened,"protocolHistory");
        require(h->count()==4,"missing replay chain");
        h->setCurrentIndex(1);h->activated(1);waitForReady(&reopened);
        press(&reopened,"replay");verify(&reopened,false);reopened.close();
        ProtocolDialog again(&window,{},dest);again.show();waitForReady(&again);
        press(&again,"retest");verify(&again,true);
    }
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
        press(&reopened,"retest");verify(&reopened,false);
    }
    return 0;
} catch(const std::exception& e){
    std::cerr<<e.what()<<std::endl;return 1;
}
