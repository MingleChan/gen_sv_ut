#include "gui/action_routes.hpp"
#include <QCoreApplication>
#include <QJsonArray>
#include <QFile>
#include <QJsonObject>
#include <QSet>
#include <iostream>
#include <stdexcept>

using namespace svut::desktop;
namespace {
void require(bool condition,const char* detail) { if(!condition) throw std::runtime_error(detail); }
QJsonArray replace(QJsonArray input,const QString& id,const QString& key,const QJsonValue& value) {
    for(qsizetype i=0;i<input.size();++i){
        auto row=input[i].toObject();
        if(row.value("task_id").toString()!=id) continue;
        row[key]=value;input[i]=row;return input;
    }
    throw std::runtime_error("mutation fixture missing action");
}
void reject(const QJsonArray& inventory,const QSet<QString>& targets,const QString& id,const char* name) {
    auto errors=validateActionInventory(inventory,targets);
    require(!errors.isEmpty(),name);
    require(errors.join('\n').contains(id),"validation error did not identify task ID");
    std::cout<<name<<": "<<errors.join("; ").toStdString()<<'\n';
}
}
int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    try {
        QSet<QString> targets,ids,planned;
        QJsonArray inventory;
        for(const auto& route:actionRoutes()){
            require(!ids.contains(route.id),"duplicate stable metadata ID");
            ids.insert(route.id);
            if(route.planned) planned.insert(route.id);
            require(routeMatch(route,route.id)==0,"ID should match exactly");
            require(routeMatch(route,route.label)==0,"new label should match exactly");
            require(routeMatch(route,route.primary)==0,"full primary path should match exactly");
            for(const auto& alias:route.aliases) require(routeMatch(route,alias)==0,"old alias should match exactly");
            // A fixture tests only the structural validation API. It is NOT a
            // claim these targets exist in the real Window. GUI test obtains
            // the independently bound live target set from Window itself.
            auto row=actionRouteJson(route);
            targets.insert(route.target);
            row["surface"]="menu:fixture."+route.id;
            row["objectName"]="fixture."+route.id;
            row["target"]=route.target;
            row["delivered"]=true;
            row["status"]="bound";
            inventory.append(row);
        }
        require(planned.size()==28,"frozen routes.psv size");
        // Optional direct check of the authoritative frozen source, so the
        // CTest registration can catch silent label or path drift.
        if(argc>1) {
            QFile contract(QString::fromUtf8(argv[1]));
            require(contract.open(QIODevice::ReadOnly),"cannot open routes.psv");
            const auto lines=QString::fromUtf8(contract.readAll()).split('\n',Qt::SkipEmptyParts);
            QSet<QString> frozenIds;
            for(qsizetype i=1;i<lines.size();++i) {
                const auto columns=lines[i].trimmed().split('|');
                require(columns.size()==7,"malformed frozen route row");
                const ActionRoute* found=nullptr;
                for(const auto& route:actionRoutes())if(route.id==columns[1]){found=&route;break;}
                require(found&&found->planned,"contract route omitted");
                require(!frozenIds.contains(found->id),"duplicate frozen route");
                require(found->primary==columns[2],"frozen primary path mismatch");
                require(found->owner==columns[6],"frozen owner mismatch");
                require(found->aliases.contains(columns[0]),"frozen old label missing");
                frozenIds.insert(found->id);
            }
            require(frozenIds==planned,"planned ID mismatch with routes.psv");
            std::cout<<"routes.psv: "<<frozenIds.size()<<" exact IDs, owners, paths and legacy labels\n";
        }
        for(const auto& id:{"run.open","case.scene","check.models","check.dpi","result.assist",
                            "run.sweep","result.rtlcov","result.scenes","result.gap","result.merge",
                            "result.clocks","result.shrink","input.sample","input.drive"})
            require(planned.contains(id),"old validation task missing");
        require(ids.contains("check.fixed")&&ids.contains("check.golden")&&ids.contains("check.python")&&
                ids.contains("run.source")&&ids.contains("result.history"),"independent user task missing");
        const auto& routes=actionRoutes();
        // UX00 captured the actual mouse labels as well as the planning
        // aliases. The exact product action must win over broad matches.
        const QList<QPair<QString,QString>> oldLabels{
            {"设置采样条件","input.sample"},{"配置随机激励","input.drive"},
            {"从 DUT 新建工程…","project.import"},{"从经典模块开始","project.examples"},
            {"输入与期望","check.table"},{"导出团队证据包","result.export"}
        };
        for(const auto& [label,id]:oldLabels){
            QStringList exact;
            for(const auto& route:routes)if(routeMatch(route,label)==0)exact.append(route.id);
            require(exact==QStringList{id},"actual legacy label does not resolve exactly to one task");
        }
        std::cout<<"exact real legacy mouse labels: "<<oldLabels.size()<<" unique targets\n";
        for(const auto& route:routes) if(route.id=="case.scene"){
            require(routeMatch(route,"场景编辑器…")==0,"old ellipsis spelling");
            require(routeMatch(route,"  场景编辑器...  ")==0,"ASCII ellipsis and whitespace normalization");
            require(routeMatch(route,"case.s")==1,"prefix search");
            require(routeMatch(route,"ase.sc")==2,"substring search");
            require(routeMatch(route,"!不存在!")==-1,"unrelated search");
        }
        const auto valid=validateActionInventory(inventory,targets);
        require(valid.isEmpty(),valid.join("; ").toStdString().c_str());
        std::cout<<"structural fixture: "<<inventory.size()<<" rows; "<<planned.size()<<" frozen planned IDs\n";
        reject(replace(inventory,"run.open","primary_path",QString()),targets,"run.open","missing primary path");
        reject(replace(inventory,"case.scene","task_id","run.open"),targets,"run.open","duplicate ID");
        reject(replace(inventory,"run.open","target","unregistered.target"),targets,"run.open","unbound target");
        reject(replace(inventory,"run.open","surface","cli-only"),targets,"run.open","GUI flag with CLI-only path");
        reject(replace(inventory,"run.open","objectName",QString()),targets,"run.open","GUI objectName missing");
        reject(replace(inventory,"run.open","surface","command-palette"),targets,"run.open","palette-only path");
        reject(replace(inventory,"run.open","surface","right-click"),targets,"run.open","context-menu-only path");
        reject(replace(inventory,"run.open","primary_path",QJsonArray{"运行 › 任务","结果 › 任务"}),targets,"run.open","nonunique primary path");
        reject(replace(inventory,"run.open","requires_gui",false),targets,"run.open","cannot reclassify GUI task");
        auto pending=replace(inventory,"run.policy","delivered",false);
        pending=replace(pending,"run.policy","status","pending");
        pending=replace(pending,"run.policy","surface",QString());
        pending=replace(pending,"run.policy","objectName",QString());
        pending=replace(pending,"run.policy","target",QString());
        require(validateActionInventory(pending,targets).isEmpty(),"explicit deferred task must remain distinguishable");
        std::cout<<"route registry structural tests: PASS (no GUI acceptance claim)\n";
    } catch(const std::exception& error) {
        std::cerr<<error.what()<<'\n';return 1;
    }
}
