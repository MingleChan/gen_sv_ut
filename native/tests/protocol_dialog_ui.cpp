#include "gui/protocol_dialog.hpp"
#include <QtWidgets>
#include <iostream>
#include <stdexcept>

static void expect(bool ok,const QString& msg) {
    if(!ok)throw std::runtime_error(msg.toStdString());
}
template<class F> void until(F done) {
    QElapsedTimer elapsed;elapsed.start();
    while(!done()){
        QApplication::processEvents();
        QThread::msleep(15);
        expect(elapsed.elapsed()<160000,"dialog timeout");
    }
    QApplication::processEvents();
}
int main(int argc,char** argv) try {
    QApplication app(argc,argv);
    expect(argc>=2,"supply examples/own_dut");
    QTemporaryDir temp;
    QString dest=argc>=3?QString::fromLocal8Bit(argv[2]):temp.path();
    QDir().mkpath(dest);
    QString root=QString::fromLocal8Bit(argv[1]);
    svut::desktop::ProtocolDialog dlg;
    dlg.show();
    auto path=[&](QString id,QString file){dlg.findChild<QLineEdit*>(id)->setText(file);};
    auto profile=dlg.findChild<QComboBox*>("profile");
    auto status=dlg.findChild<QLabel*>("status");
    auto table=dlg.findChild<QTableWidget*>("roles");
    auto generate=dlg.findChild<QPushButton*>("generate");
    until([&]{return profile->isEnabled();});
    expect(profile->count()>=32,"missing templates");
    auto press=[&](const char* action) {
        dlg.findChild<QPushButton*>(action)->click();
        until([&]{return profile->isEnabled();});
    };
    // Optional full simulation mode. Keep the auto-selected profile and
    // defaults as the user changes RTL in a single Studio session.
    if(argc>=5 && QString::fromLocal8Bit(argv[3])=="--cases") {
        for(int i=4;i<argc;i++) {
            QString name=QString::fromLocal8Bit(argv[i]);
            QString folder=dest+"/"+name;
            path("rtl",root+"/rtl/"+name+".v");
            path("rm",root+"/rm/"+name+".sv");
            path("dest",folder);
            press("detect");
            expect(table->rowCount()>0 && generate->isEnabled(),status->text());
            expect(profile->currentData().toString()=="auto","manual profile");
            expect(dlg.findChild<QCheckBox*>("strict")->isChecked(),"strict disabled");
            press("run");
            expect(status->text().startsWith("PASS"),status->text()+" "+dlg.findChild<QPlainTextEdit*>()->toPlainText());
            expect(QFileInfo::exists(folder+"/report.json"),"missing simulation report");
            expect(dlg.grab().save(folder+"/studio.png"),"render failed");
            std::cout<<name.toStdString()<<" "<<status->text().toStdString()<<std::endl;
        }
        return 0;
    }
    path("rtl",root+"/rtl/axis_pack.v");
    path("rm",root+"/rm/axis_pack.sv");
    path("dest",dest+"/generated");
    dlg.findChild<QPushButton*>("detect")->click();
    until([&]{return profile->isEnabled();});
    expect(table->rowCount()==11 && generate->isEnabled(),"axis port detection failed");
    expect(dlg.findChild<QSpinBox*>("burst")->isVisible(),"stream length not offered");
    expect(!dlg.findChild<QSpinBox*>("address")->isVisible(),"unexpected I2C control");
    auto* ready=dlg.findChild<QComboBox*>("port_m_ready");
    int idx=ready->currentIndex();
    ready->setCurrentIndex(0);
    generate->click();
    expect(!QFileInfo::exists(dest+"/generated"),"unbound trigger created output");
    ready->setCurrentIndex(idx);
    dlg.findChild<QSpinBox*>("count")->setValue(333);
    generate->click();
    until([&]{return profile->isEnabled();});
    QFile f(dest+"/generated/protocol.json");
    expect(f.open(QIODevice::ReadOnly),status->text());
    auto json=QJsonDocument::fromJson(f.readAll()).object();
    expect(json["config"].toObject()["count"]==333 && json["profile"]=="axis_width","generation mismatch");
    path("dest",dest+"/executed");
    if(argc>=4) {
        dlg.findChild<QPushButton*>("run")->click();
        until([&]{return profile->isEnabled();});
        expect(status->text().startsWith("PASS"),status->text()+" "+dlg.findChild<QPlainTextEdit*>()->toPlainText());
    }
    QApplication::processEvents();
    expect(dlg.grab().save(dest+"/wizard.png"),"render failed");
    std::cout<<status->text().toStdString()<<"\n";
    path("rtl",root+"/rtl/apb_reg.v");
    path("rm",root+"/rm/apb_reg.sv");
    path("dest",dest+"/targeted");
    press("detect");
    auto* direction=dlg.findChild<QComboBox*>("access");
    expect(direction->isVisible() && !dlg.findChild<QSpinBox*>("burst")->isVisible(),"unexpected APB fields");
    direction->setCurrentIndex(direction->findData("read"));
    path("baseAddress","0x1");
    press("generate");
    QFile targeted(dest+"/targeted/protocol.json");
    expect(targeted.open(QIODevice::ReadOnly),status->text());
    auto cfg=QJsonDocument::fromJson(targeted.readAll()).object();
    expect(cfg["base"]==1 && cfg["access"]=="read" && cfg["profile"]=="apb3","APB control mismatch");
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<"\n";return 1;
}
