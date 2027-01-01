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
    return tabs->tabText(2)=="覆盖缺口建议"?0:4;
}
