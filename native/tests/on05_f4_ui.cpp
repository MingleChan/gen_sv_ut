#include "on05_f4_driver.hpp"
using namespace f4;
namespace {
void failAt38(Window& window,const RunHistoryEntry& record,Evidence& proof,const QString& name) {
    const auto& req=record.summary.request;
    const auto saved=proof.path(name);
    write(saved+"/history.json",read(historyRecordPath(window.project(),req.runId)));
    write(saved+"/project.json",read(window.project()+"/svut.project.json"));
    write(saved+"/dut.sv",read(window.project()+"/../increment.sv"));
    proof.event("launched",{{"run",req.runId},{"seed",req.seed},{"count",req.transactions},
        {"status",record.state},{"exit",record.exitCode},{"scope",name}});
    if(!record.summary.judgment||record.summary.judgment->audit!="FAIL")qWarning()<<record.tail.right(1800);
    F4_CHECK(record.summary.judgment&&record.summary.judgment->audit=="FAIL"&&
        record.summary.judgment->context.qualification=="LIMITED"&&!record.summary.judgment->formal_pass());
    const auto raw=read(logPath(window.project(),record));
    write(saved+"/raw.log",raw);
    F4_CHECK(raw.contains("REQUIRED=50 CHECKED=50 MISSED=0 UNKNOWN=0 DIFF=1")&&raw.contains("TXN=38 CYCLE=38 FIELD=dout"));
    const auto path=historyVcdPath(window.project(),record,record.summary.tasks.first().pair);
    F4_CHECK(!path.isEmpty());
    write(saved+"/wave.vcd",read(path));
    nav(window,History);
    auto* board=field<QWidget>(window,"runHistory");
    auto* tasks=field<QTreeWidget>(*board,"runHistoryTasks");
    auto* next=field<QLabel>(*board,"on04ResultNext");
    const auto selected=QTest::qWaitFor([&]{
        return tasks->currentItem()&&tasks->currentItem()->text(1)==req.seed&&
            isExposed(next)&&next->text().contains("事务 38")&&next->text().contains("dout");
    },4500);
    proof.capture(window,name+"-summary");
    proof.event("selected-first-failure",{{"run",req.runId},{"selected",selected},{"next",next->text()}});
    F4_CHECK(selected);
    auto* first=field<QPushButton>(*board,"on05HistoryFirst");
    F4_CHECK(isExposed(first)&&first->isEnabled());
    click(first);
    auto* detail=field<QLabel>(*board,"eventTimelineDetail");
    F4_CHECK(QTest::qWaitFor([&]{
        const auto c=selection(window);
        return isExposed(detail)&&c["seed"]==req.seed&&c["field"]=="dout"&&c["transaction"].toString()=="37";
    },4000));
    proof.capture(window,name+"-issue");
}
}
int main(int argc,char** argv){
    QTemporaryDir tmp;
    F4_CHECK(tmp.isValid());
    initialize(tmp);
    QApplication app(argc,argv);
    app.setApplicationName("svut-studio");
    prepare(app.arguments(),tmp);
    Evidence proof(qEnvironmentVariable("SVUT_ON05_F4_EVIDENCE"));
    Window w;
    f2_gui::openSaved(w,tmp.filePath("A/project"),{1540,985});
    const auto parent=launch(w,"00041",1);
    failAt38(w,parent,proof,"A");
    proof.event("finished");
}
