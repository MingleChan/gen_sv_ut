#include "on01_review_path.hpp"
#include "gui/window.hpp"
#include <QtWidgets>
#include <QTest>
#include <QJsonDocument>
#include <QScopedValueRollback>
namespace {
bool write(const QString& path,const QByteArray& bytes){
    QFile f(path);return f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size();
}
QByteArray read(const QString& path){
    QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};
}
bool containsText(QWidget* widget,const QString& text){
    for(auto* label:widget->findChildren<QLabel*>())if(label->isVisible()&&label->text().contains(text))return true;
    return false;
}
}
#define CHECK(c) do {if(!(c)){qCritical()<<__LINE__<<#c;return 1;}}while(false)
int main(int argc,char** argv){
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QTemporaryDir tmp;CHECK(tmp.isValid());
#ifdef Q_OS_UNIX
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
#endif
    QApplication app(argc,argv);
    CHECK(argc==2);
    const QString mode=QString::fromLocal8Bit(argv[1]);
    const bool tagged=mode=="ordered_tagged";
    CHECK(tagged||mode=="ordered_untagged");
    const auto src=tmp.filePath("dut.sv"),root=tmp.filePath("工程");
    const QByteArray rtl=R"sv(module app_dut(input logic clk,rst_n,req_valid,
        output logic req_ready,input logic [7:0] req_data,
        output logic rsp_valid,input logic rsp_ready,output logic [7:0] rsp_data,
        input logic [63:0] req_epoch, req_seq, output logic [63:0] rsp_epoch,rsp_seq,
        input logic [3:0] req_status, input logic req_side,
        output logic [3:0] rsp_status, output logic rsp_side,
        input logic flush,kill,input logic [63:0] kill_epoch,kill_seq);
        assign req_ready=rsp_ready;assign rsp_valid=req_valid;assign rsp_data=req_data;
        assign rsp_epoch=req_epoch;assign rsp_seq=req_seq;
        assign rsp_status=req_status;assign rsp_side=req_side;
    endmodule
)sv";
    CHECK(write(src,rtl));
    svut::desktop::Window w;w.resize(1360,850);w.show();
    auto* action=w.findChild<QAction*>("newProjectAction");CHECK(action&&action->isEnabled());
    int step=0;bool missingBlocked=false,modeSelected=false,driving=false;QString failure;
    QTimer timer;
    QObject::connect(&timer,&QTimer::timeout,&w,[&]{
        if(driving)return;
        QScopedValueRollback<bool> guard(driving,true);
        auto* modal=app.activeModalWidget();if(!modal)return;
        if(step==0){
            auto* picker=qobject_cast<QFileDialog*>(modal);if(!picker)return;
            auto* file=picker->findChild<QLineEdit*>("fileNameEdit");
            if(!file){failure="file picker";picker->reject();return;}
            ++step;if(!ux03_routes::chooseImportFile(picker,src)){failure="actual file picker path";picker->reject();}return;
        }
        if(step==1&&modal->objectName()=="newProjectSetup"){
            if(!ux03_routes::openAdvanced(modal)){failure="advanced protocol settings inaccessible";modal->close();return;}
            auto* protocol=modal->findChild<QComboBox*>("newProjectProtocolMode");
            auto* path=modal->findChild<QLineEdit*>("newProjectPath");
            auto* status=modal->findChild<QLabel*>("newProjectStatus");
            auto* buttons=modal->findChild<QDialogButtonBox*>();
            if(!protocol||!path||!status||!buttons){failure="missing P08 controls";modal->close();return;}
            if(protocol->currentData().toString()!="fixed_latency"){failure="default fixed lost";modal->close();return;}
            if(!ux03_routes::enterText(path,root)){failure="project destination input not physically reachable";modal->close();return;}
            // The offscreen Qt plugin cannot deliver popup selection
            // grabs. A focused, closed combo supports direct navigation;
            // QTest sends ordinary key presses (no setCurrentIndex or slot
            // invocation). The selected item still triggers the real signal.
            const int target=protocol->findData(mode);
            if(target<0||!protocol->isEnabled()){failure="mode control disabled or absent";modal->close();return;}
            protocol->setFocus(Qt::TabFocusReason);
            QTest::keyClick(protocol,Qt::Key_Home);
            for(int i=0;i<target;i++)QTest::keyClick(protocol,Qt::Key_Down);
            modeSelected=protocol->currentData().toString()==mode;
            qInfo()<<"P08 closed combo navigation"<<mode<<protocol->currentData().toString()
                   <<target<<protocol->currentIndex()<<modeSelected;
            if(!modeSelected){failure="protocol selection: actual "+protocol->currentData().toString();modal->close();return;}
            // Re-layout after the real mode change reveals the protocol form.
            modal->adjustSize();
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            auto* ok=buttons->button(QDialogButtonBox::Ok);
            if(!ok||!ok->isVisible()){failure="accept not visible";modal->close();return;}
            if(!on01_routes::inspect(modal,false,"绑定")){failure="unbound preflight did not refuse: "+status->text();modal->close();return;}
            missingBlocked=modal->isVisible()&&!QFileInfo::exists(root)&&!ok->isEnabled()&&status->text().contains("绑定");
            qInfo()<<"P08 unbound block"<<missingBlocked<<status->text()<<modal->isVisible()<<QFileInfo::exists(root);
            if(!missingBlocked){failure="unbound mode not refused: "+status->text();modal->close();return;}
            const QMap<QString,QString> fields={
                {"request_valid","req_valid"},{"request_ready","req_ready"},
                {"response_valid","rsp_valid"},{"response_ready","rsp_ready"},
                {"request_payload","req_data, req_status req_side"},{"response_payload","rsp_data，rsp_status rsp_side"},
                {"flush","flush"},{"request_epoch","req_epoch"},{"request_seq","req_seq"},
                {"response_epoch","rsp_epoch"},{"response_seq","rsp_seq"},
                {"kill","kill"},{"kill_epoch","kill_epoch"},{"kill_seq","kill_seq"}};
            for(auto it=fields.begin();it!=fields.end();++it){
                auto* edit=modal->findChild<QLineEdit*>("p08_"+it.key());
                if(!edit){failure="missing role "+it.key();modal->close();return;}
                const bool tagRole=QStringList{"request_epoch","request_seq","response_epoch","response_seq",
                    "kill","kill_epoch","kill_seq"}.contains(it.key());
                const bool expectedVisible=!tagRole||tagged;
                if(edit->isVisible()!=expectedVisible){
                    failure="wrong visibility for "+it.key();modal->close();return;
                }
                if(expectedVisible){
                    if(auto* scroll=modal->findChild<QScrollArea*>())scroll->ensureWidgetVisible(edit);
                    edit->setText(it.value());
                }
            }
            const QMap<QString,int> limits={{"capacity",8},{"wait_ready",12},{"wait_available",40},{"wait_consume",100}};
            for(auto it=limits.begin();it!=limits.end();++it){
                auto* spin=modal->findChild<QSpinBox*>("p08_"+it.key());
                if(!spin){failure="missing limit "+it.key();modal->close();return;}
                spin->setValue(it.value());
            }
            ++step;
            qInfo()<<"P08 submitting configured"<<mode<<path->text()<<status->text();
            if(!on01_routes::inspect(modal,true)||!ux02_routes::mouse(ok)){failure="accept not physically reachable";modal->close();return;}
        }else if(auto* warning=qobject_cast<QMessageBox*>(modal)){
            failure=warning->text();warning->reject();
        }
    });
    QTimer::singleShot(18000,&timer,[&]{
        if(timer.isActive()){failure="P08 creation watchdog";if(auto* modal=app.activeModalWidget())modal->close();}
    });
    timer.start(50);CHECK(ux03_routes::openImport(w));timer.stop();
    if(!failure.isEmpty()||step!=2||!modeSelected||!missingBlocked)
        qWarning()<<"P08 creation diagnostic"<<failure<<"step"<<step<<"selected"<<modeSelected
                  <<"unbound blocked"<<missingBlocked<<"root exists"<<QFileInfo::exists(root);
    CHECK(failure.isEmpty()&&step==2&&modeSelected&&missingBlocked);
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==root;},10000));
    auto doc=QJsonDocument::fromJson(read(root+"/svut.project.json")).object();
    CHECK(doc.value("schema").toString()=="svut.project.v1");
    const auto channels=doc.value("channels").toArray();CHECK(channels.size()==1);
    auto channel=channels[0].toObject(),protocol=channel["protocol"].toObject();
    CHECK(channel["mode"].toString()==mode&&protocol["mode"].toString()==mode);
    QMap<QString,QString> ids;
    for(const auto& p:doc["ports"].toArray()){
        const auto row=p.toObject();ids[row["name"].toString()]=row["id"].toString();
    }
    CHECK(protocol["request_valid"].toString()==ids["req_valid"]&&protocol["request_ready"].toString()==ids["req_ready"]);
    CHECK(protocol["response_valid"].toString()==ids["rsp_valid"]&&protocol["response_ready"].toString()==ids["rsp_ready"]);
    CHECK(protocol["capacity"].toInt()==8&&protocol["wait_ready"].toInt()==12&&
        protocol["wait_available"].toInt()==40&&protocol["wait_consume"].toInt()==100);
    CHECK(protocol.contains("request_epoch")==tagged);
    const QJsonArray reqExpected{ids["req_data"],ids["req_status"],ids["req_side"]};
    const QJsonArray rspExpected{ids["rsp_data"],ids["rsp_status"],ids["rsp_side"]};
    CHECK(protocol["request_payload"].toArray()==reqExpected);
    CHECK(protocol["response_payload"].toArray()==rspExpected);
    CHECK(doc["obligations"].toArray().size()==3);

    CHECK(doc["obligations"].toArray().at(0)["independent_obligations"].toBool());
    CHECK(read(root+"/tb/env/dut_monitor.sv").contains("p08_pending"));
    w.selectPageKey("overview");QTest::qWait(70);
    CHECK(containsText(&w,mode)&&containsText(&w,"req_valid/req_ready"));
    if(const auto path=qEnvironmentVariable("SVUT_P08_SCREENSHOT_DIR");!path.isEmpty())
        CHECK(w.grab().save(QDir(path).filePath(mode+".png")));
    w.selectPageKey("instructions");QTest::qWait(50);
    CHECK(containsText(&w,"弹性握手"));
    qInfo()<<"P08 Studio real new project and readback PASS"<<mode;
    CHECK(w.close());return 0;
}
