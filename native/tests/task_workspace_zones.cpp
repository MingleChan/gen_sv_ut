#include "gui/task_workspace.hpp"
#include "gui/editor.hpp"
#include <QApplication>
#include <QPushButton>
#include <QToolButton>
#include <QLabel>
#include <QRegularExpression>
#include <iostream>
#include <stdexcept>

using namespace svut::desktop;
namespace {
void require(bool condition,const char* explanation) {
    if(!condition) throw std::runtime_error(explanation);
}
}
int main(int argc,char** argv) {
    QApplication app(argc,argv);
    try {
        TaskWorkspace strip;
        strip.resize(1100,100);
        strip.show();app.processEvents();
        // The four-zone sidebar belongs to Window. This component must no
        // longer have another independent stage navigation (even hidden).
        const auto obsolete=strip.findChildren<QPushButton*>(QRegularExpression("^workspaceStage[0-5]$"));
        require(obsolete.isEmpty(),"second six-stage navigation still exists");
        int legacy[]={Overview,Instructions,Stimulus,Regression,History,Regression};
        for(int s=0;s<6;++s)require(strip.route(s)==legacy[s],"legacy default route drift");
        strip.resetProject("/workspace/fixture-A");
        strip.setParameterGroup("default","default","fixture-revision");
        strip.selectParameter("WIDTH","13");
        strip.selectCase("tc_case",true);
        require(strip.canStageCase(),"registered case cannot be staged");
        // Logical stage (including Review as legacy stage 1) remains
        // compatible, while the displayed task zone follows the true page.
        struct Route {int stage,page,zone;};
        const Route routes[]={{0,Overview,0},{0,Ports,0},{0,Parameters,0},{1,Review,0},
                              {1,Instructions,1},{2,Stimulus,1},{2,Cases,1},
                              {3,Regression,2},{4,History,3},{5,Regression,3}};
        auto* coverage=strip.findChild<QPushButton*>("workspaceCoverageConfig");
        require(coverage,"coverage configuration control was lost");
        for(const auto& r:routes) {
            strip.setStage(r.stage,r.page);
            require(strip.stage()==r.stage && strip.route(r.stage)==r.page,"legacy route/cache not preserved");
            require(strip.property("workspaceStage").toInt()==r.stage,"logical stage property drift");
            require(strip.zone()==r.zone && TaskWorkspace::zoneForRoute(r.stage,r.page)==r.zone,
                    "route-to-zone calculation drift");
            require(strip.property("workspaceZone").isValid() && strip.property("workspaceZone").toInt()==r.zone,
                    "display zone not consistent with page and logical stage");
            require(coverage->isVisible()==(r.stage==5),"coverage control shown on the wrong task");
        }
        require(strip.route(0)==Parameters&&strip.route(1)==Instructions&&strip.route(2)==Cases,
                "per-legacy-stage page cache lost");
        strip.setStage(4,History);
        strip.selectTask("history","original-run","tc_case_00042","tc_case","00042");
        strip.activateSource("history");
        const auto previous=strip.selection();
        strip.setStage(2,Cases);
        strip.setStage(0,Parameters);
        strip.setStage(4,History);
        strip.activateSource("history");
        require(strip.selection().value("seed").toString()=="00042","original seed spelling lost");
        require(strip.selection().value("run")==previous.value("run"),"original task identity lost");
        require(strip.selection().value("parameter").toString()=="WIDTH","parameter identity lost");

        require(TaskWorkspace::zoneName(0)=="工程"&&TaskWorkspace::zoneName(1)=="用例与检查"&&
                TaskWorkspace::zoneName(2)=="运行"&&TaskWorkspace::zoneName(3)=="结果","four zone names/order drift");
        // A single contextual task control may be attached to the strip.
        auto* taskControl=new QToolButton;
        taskControl->setObjectName("zoneTaskActions");
        strip.mountTaskControl(taskControl);
        strip.mountTaskControl(taskControl); // idempotent, no additional layout entry
        app.processEvents();
        require(taskControl->parentWidget()==&strip&&taskControl->isVisible()&&
                strip.findChildren<QToolButton*>("zoneTaskActions").size()==1,"contextual task control unavailable or duplicated");

        // The shared accessory is not navigation. Its compact and expanded
        // surfaces must still be mounted and the host must own them.
        auto* compact=new QPushButton("Hot retest");
        auto* expanded=new QLabel("Review differences");
        strip.mountAccessory(compact,expanded);
        app.processEvents();
        require(compact->parentWidget()==&strip&&compact->isVisible(),"hot-retest compact control inaccessible");
        require(expanded->parentWidget()==&strip&&!expanded->isVisible(),"expanded hot-retest control state drift");
        expanded->show();require(expanded->isVisible(),"expanded accessory could not be opened");
        strip.resetProject("/workspace/fixture-B");
        require(strip.stage()==0 && strip.property("workspaceZone").toInt()==0,"project reset did not return to engineering");
        require(strip.selection().value("project").toString()=="/workspace/fixture-B" &&
            strip.selection().value("run").toString().isEmpty() &&
            strip.selection().value("seed").toString().isEmpty() &&
            strip.selection().value("parameter").toString().isEmpty(),"old workspace selection leaked");
        for(int s=0;s<6;++s)require(strip.route(s)==legacy[s],"old project route/cache leaked");
        require(!coverage->isVisible(),"old coverage control leaked into new project");
        std::cout<<"four-zone strip/legacy route/cache/selection/accessory contract: PASS\n";
    }catch(const std::exception& err) {
        std::cerr<<"four-zone component: "<<err.what()<<'\n';return 1;
    }
}
