#include "gui/env_check_dialog.hpp"
#include "gui/protocol_dialog.hpp"
#include "sim/edition.hpp"
#include "gui/window.hpp"
#include <QtWidgets>
#include <iostream>

int main(int argc,char** argv){
    QApplication app(argc,argv);
    svut::desktop::Window window;
    for(auto name:{"aiPolicyPath","aiRequestPath","aiPrivacyScroll","aiSend","aiApproved",
                   "aiEphemeralCredential","aiStagedEndpoint","aiDiagStageProjection"}){
        if(window.findChild<QObject*>(name)){
            std::cerr<<"Unexpected online control: "<<name<<'\n';
            return 1;
        }
    }
    auto* tabs=window.findChild<QTabWidget*>("aiAssistTabs");
    if(!tabs||tabs->count()!=3)return 2;
    for(auto name:{"aiDiagProject","aiDraftPanel","aiAssistAction","protocolQuickAction"}){
        if(!window.findChild<QObject*>(name)){
            std::cerr<<"Missing local tool: "<<name<<'\n';
            return 3;
        }
    }
    const bool site=svut::edition::uvs();
    auto tools=svut::desktop::collectEnvCheckReport();
    QSet<QString> ids;
    for(const auto& item:tools.items)ids.insert(item.id);
    for(const auto& key:{"iverilog","vvp","make","verilator","verilator_coverage","cxx"})
        if(ids.contains(key)==site)return 5;
    if(ids.contains("uvs")!=site||ids.contains("uvd")!=site)return 6;
    svut::desktop::ProtocolDialog editor;
    editor.show();
    if(!editor.findChild<QPushButton*>("protocolEnvironment")||
       !ids.contains("edition")||tools.toJson()["edition"].toString()!=(site?"UVS":"OPEN"))return 9;
    auto* profile=editor.findChild<QComboBox*>("profile");
    QElapsedTimer timer;
    timer.start();
    while(profile&&(!profile->isEnabled()||profile->count()<2)&&timer.elapsed()<5000)
        QApplication::processEvents(QEventLoop::AllEvents,50);
    if(!profile||profile->count()<2||!profile->isEnabled())return 8;
    for(auto id:{"openUvdWave","openUvdCoverage"}){
        auto* button=editor.findChild<QPushButton*>(id);
        if(bool(button)!=site||(button&&button->isEnabled()))return 7;
    }
    return tabs->tabText(2)=="覆盖缺口建议"?0:4;
}
