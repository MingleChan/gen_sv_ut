#pragma once
#include "on05_f4_driver.hpp"

namespace f4 {
// Reopen B after working in A. Both original records and all replays use
// tc_sanity. An exact UUID and the raw (zero-padded) seed are indispensable.
inline void revisitWaves(const QTemporaryDir& tmp,const RunHistoryEntry& none,
                         const RunHistoryEntry& large,Evidence& proof){
    const auto root=tmp.filePath("B/project"),source=tmp.filePath("B/increment.sv");
    auto orig=read(source),fix=orig;
    fix.replace(" + (din == 37)","");
    const auto trace=tmp.filePath("B/trace");
    const auto firstBytes=read(trace).size();
    auto count=2;
    Window again;
    f2_gui::openSaved(again,root,{1540,985});
    auto* toggle=field<QPushButton>(again,"hotReverifyToggle");
    auto* hot=field<QWidget>(again,"hotReverify");
    auto* retest=field<QPushButton>(*hot,"hotReverifyRun");
    for(const auto* original:{&none,&large}){
        const auto& request=original->summary.request;
        const auto mode=original==&none?QString("none"):QString("large");
        const auto file=historyRecordPath(root,request.runId);
        const auto prior=read(file),priorLog=read(logPath(root,*original));
        const auto pair=original->summary.tasks.first().pair;
        const auto path=scopedVcdPath(root,original->proof.directory,pair);
        const auto priorWave=path.isEmpty()?QString():sha(read(path));
        const auto before=read(trace);
        write(tmp.filePath("B/kind"),mode.toLatin1());
        nav(again,History);
        auto* board=field<QWidget>(again,"runHistory");
        auto* runs=field<QTreeWidget>(*board,"runHistoryList");
        QTreeWidgetItem* target=nullptr;
        for(int j=0;j<runs->topLevelItemCount();++j){
            auto* row=runs->topLevelItem(j);
            if(row->toolTip(0).startsWith(request.runId))target=row;
        }
        F4_CHECK(target&&history_ui::pick(runs,target));
        F4_CHECK(QTest::qWaitFor([&]{
            return selection(again)["run"]==request.runId&&selection(again)["seed"]==request.seed;
        },3000));
        auto* exact=field<QPushButton>(*board,"runHistoryStageExact");
        F4_CHECK(exact->isEnabled());
        if(toggle->isChecked())click(toggle);
        click(exact);
        auto* run=field<QWidget>(again,"runPage");
        F4_CHECK(again.currentPage()==Regression&&visibleLabel(*run,"runHistoryIntent").contains("原样复现"));
        F4_CHECK(read(trace)==before&&field<QLineEdit>(*run,"seed")->text()==request.seed);
        click(field<QPushButton>(*run,"start"));
        auto keep=[&](const QString& variant,bool repaired){
            const auto entry=newest(again,++count,request.seed);
            const auto& req=entry.summary.request;
            const auto type=mode+"-"+variant;
            F4_CHECK(entry.summary.tasks.first().started);
            F4_CHECK(entry.projectKey==original->projectKey&&req.parentRun==request.runId&&req.runId!=req.parentRun);
            F4_CHECK(entry.retryMode==(repaired?"热复测":"原样复现")&&entry.summary.judgment&&
                entry.summary.judgment->context.qualification=="LIMITED"&&
                entry.summary.judgment->audit==(repaired?"COMPLETE":"FAIL")&&
                !entry.summary.judgment->formal_pass()&&!entry.summary.judgment->smoke_pass());
            auto log=read(logPath(root,entry));
            F4_CHECK(log.contains(repaired?"REQUIRED=50 CHECKED=50 MISSED=0 UNKNOWN=0 DIFF=0":
                "TXN=38 CYCLE=38 FIELD=dout EXP=0x0028 ACT=0x0029"));
            const auto archived=scopedVcdPath(root,entry.proof.directory,pair);
            F4_CHECK(read(file)==prior&&read(logPath(root,*original))==priorLog);
            if(mode=="large"){
                F4_CHECK(!archived.isEmpty()&&archived!=path&&QFileInfo(archived).size()>16*1024*1024&&
                    sha(read(path))==priorWave&&entry.proof.fullVcds.isEmpty()&&entry.proof.waveJumpSources.size()==1);
                write(proof.path(type+"/wave.vcd"),read(archived));
            }else F4_CHECK(path.isEmpty()&&archived.isEmpty()&&entry.proof.waveJumpSources.isEmpty());
            write(proof.path(type+"/history.json"),read(historyRecordPath(root,req.runId)));
            write(proof.path(type+"/raw.log"),log);
            write(proof.path(type+"/dut.sv"),read(source));
            proof.event("replayed",{{"scenario",type},{"seed",req.seed},{"run",req.runId},{"parent",req.parentRun},
                {"parent-sha",sha(prior)},{"parent-log-sha",sha(priorLog)},{"parent-wave-sha",priorWave}});
        };
        keep("exact",false);
        nav(again,History);
        if(!toggle->isChecked())click(toggle);
        auto* identity=field<QLabel>(*hot,"hotIdentity");
        F4_CHECK(QTest::qWaitFor([&]{
            return isExposed(identity)&&identity->text().contains(request.runId)&&hot->property("hotState")=="UNCHANGED";
        },6500));
        write(source,fix);
        F4_CHECK(QTest::qWaitFor([&]{return hot->property("hotState")=="READY"&&isExposed(retest)&&retest->isEnabled();},5000));
        proof.capture(again,mode+"-ready");
        click(retest);
        keep("fixed",true);
        nav(again,History);
        auto* displayed=field<QLabel>(*hot,"hotAfter");
        F4_CHECK(QTest::qWaitFor([&]{
            return isExposed(displayed)&&displayed->text().contains("COMPLETE")&&
                identity->text().contains(request.runId)&&selection(again)["run"]==request.runId;
        },6000));
        proof.capture(again,mode+"-fixed");
        write(source,orig);
        F4_CHECK(QTest::qWaitFor([&]{return hot->property("hotState")=="UNCHANGED";},5000));
        click(toggle);
    }
    write(proof.path("trace.txt"),read(trace).mid(firstBytes));
    proof.event("finished",{{"retained-B",count}});
}
} // namespace f4
