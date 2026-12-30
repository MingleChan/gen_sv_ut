#pragma once
#include "on05_f4_driver.hpp"
#include "on05_rtl_editor.hpp"

namespace f4 {
struct Replay {
    Window& w;
    const RunHistoryEntry& parent;
    Evidence& proof;
    QString root=w.project(),base=QFileInfo(root).absolutePath();
    QString source=base+"/increment.sv",trace=base+"/trace";
    QString id=parent.summary.request.runId;
    QString parentPath=historyRecordPath(root,id),initialLog=logPath(root,parent);
    QString wave=historyVcdPath(root,parent,parent.summary.tasks.first().pair);
    QByteArray receipt=read(parentPath),failure=read(initialLog),vcd=read(wave),original=read(source);
    QByteArray ir=read(root+"/svut.project.json"),state=read(root+"/.ut-state.json");
    QWidget* board=field<QWidget>(w,"runHistory");
    QWidget* form=field<QWidget>(w,"runPage");
    QPushButton* start=field<QPushButton>(*form,"start");
    QPushButton* exact=field<QPushButton>(*board,"runHistoryStageExact");
    QWidget* hot=field<QWidget>(w,"hotReverify");
    QPushButton* toggle=field<QPushButton>(w,"hotReverifyToggle");
    QPushButton* go=field<QPushButton>(*hot,"hotReverifyRun");
    QLabel* status=field<QLabel>(*hot,"hotStatus");
    QLabel* after=field<QLabel>(*hot,"hotAfter");
    int total=1;

    void unchanged() const {
        F4_CHECK(read(parentPath)==receipt&&read(initialLog)==failure&&read(wave)==vcd);
        F4_CHECK(read(root+"/svut.project.json")==ir&&read(root+"/.ut-state.json")==state);
    }
    void selectParent(){
        if(w.currentPage()!=History)nav(w,History);
        auto* list=field<QTreeWidget>(*board,"runHistoryList");
        if(selection(w)["run"]!=id){
            QTreeWidgetItem* found=nullptr;
            for(int i=0;i<list->topLevelItemCount();++i){
                auto* item=list->topLevelItem(i);
                if(item->toolTip(0).startsWith(id))found=item;
            }
            F4_CHECK(found&&history_ui::pick(list,found));
        }
        F4_CHECK(QTest::qWaitFor([&]{return selection(w)["run"]==id&&selection(w)["seed"]=="00041";},3500));
    }
    void displayHot(){
        selectParent();
        if(!toggle->isChecked())click(toggle);
        F4_CHECK(QTest::qWaitFor([&]{return isExposed(hot)&&field<QLabel>(*hot,"hotIdentity")->text().contains(id);},4500));
    }
    RunHistoryEntry child(const QString& kind,const QString& mode) {
        const auto entry=newest(w,++total,"00041");
        const auto& request=entry.summary.request;
        F4_CHECK(request.parentRun==id&&request.runId!=id&&entry.retryMode==mode);
        const auto output=proof.path(kind);
        write(output+"/history.json",read(historyRecordPath(root,request.runId)));
        write(output+"/dut.sv",read(source));
        const auto path=logPath(root,entry);
        if(!path.isEmpty()){
            F4_CHECK(path!=initialLog);write(output+"/raw.log",read(path));
        }
        const auto waveform=historyVcdPath(root,entry,entry.summary.tasks.first().pair);
        if(!waveform.isEmpty()){
            F4_CHECK(waveform!=wave);write(output+"/wave.vcd",read(waveform));
        }
        unchanged();
        proof.event("child",{{"kind",kind},{"mode",mode},{"run",request.runId},{"parent",request.parentRun},
            {"seed",request.seed},{"case",request.testcase},{"count",request.transactions},{"diff",entry.retryDifference},
            {"outcome",entry.state},{"process",processDispositionKey(entry.summary.process)},
            {"state",taskStateKey(entry.summary.tasks.first().state)},{"unchanged",sha(receipt)}});
        F4_CHECK(!entry.summary.counts.passed&&!entry.summary.counts.smokePassed);
        F4_CHECK(entry.summary.tasks.first().started);
        return entry;
    }
    void exactAndMacro(){
        selectParent();
        const auto prior=read(trace);
        if(!exact->isEnabled())qWarning()<<exact->toolTip();
        click(exact);
        auto* intent=field<QLabel>(*form,"runHistoryIntent");
        F4_CHECK(w.currentPage()==Regression&&isExposed(intent)&&intent->text().contains("原样复现")&&start->isEnabled());
        F4_CHECK(field<QLineEdit>(*form,"seed")->text()=="00041"&&field<QLineEdit>(*form,"count")->text()=="50"&&
            field<QComboBox>(*form,"testcase")->currentText()=="tc_sanity"&&read(trace)==prior);
        proof.capture(w,"staged-exact");
        // Invalidate *after* selection. Launch must independently recheck.
        qputenv("DEFINES","F4_DEBUG=1");
        click(start);
        const auto reason=visibleLabel(*form,"runStatus");
        proof.capture(w,"blocked-macro");
        proof.event("macro-rejected",{{"reason",reason},{"launches",read(trace).count("sim ")}});
        F4_CHECK(reason.contains("原样复现已阻止")&&reason.contains("宏")&&!w.loading()&&read(trace)==prior);
        unchanged();
        qunsetenv("DEFINES");
        click(start);
        const auto same=child("exact","原样复现");
        F4_CHECK(same.retryDifference=="输入已核对"&&same.summary.judgment&&same.summary.judgment->audit=="FAIL");
        const auto log=read(logPath(root,same));
        F4_CHECK(log.contains("TXN=38 CYCLE=38 FIELD=dout EXP=0x0026 ACT=0x0027")&&
            log.contains("REQUIRED=50 CHECKED=50 MISSED=0 UNKNOWN=0 DIFF=1"));
        displayHot();
        F4_CHECK(QTest::qWaitFor([&]{return hot->property("hotState")=="UNCHANGED"&&!go->isEnabled();},4000));
        const auto count=read(trace);
        qputenv("DEFINES","F4_DEBUG=1");
        F4_CHECK(QTest::qWaitFor([&]{
            return !go->isEnabled()&&hot->property("hotState")=="UNVERIFIED"&&isExposed(status);
        },6000));
        proof.capture(w,"hot-macro-blocked");
        proof.event("macro-hot-rejected",{{"message",status->text()},{"parent",id}});
        F4_CHECK(read(trace)==count);
        qunsetenv("DEFINES");
        F4_CHECK(QTest::qWaitFor([&]{return hot->property("hotState")=="UNCHANGED";},6000));
        proof.capture(w,"parent-reselected");
    }
    void interface(const QString& cli){
        const auto prior=read(trace);
        auto changed=original;
        changed.replace("output logic [15:0] dout","output logic [16:0] dout");
        F4_CHECK(changed!=original);
        write(source,changed);
        auto* impact=field<QPushButton>(*hot,"hotImpact");
        F4_CHECK(QTest::qWaitFor([&]{return hot->property("hotState")=="INTERFACE"&&isExposed(impact);},4000));
        F4_CHECK(!go->isEnabled()&&status->text().contains("I04"));
        // An action staged before the watcher completed still has to
        // revalidate the exact inputs when activated.
        if(exact->isEnabled())click(exact);
        F4_CHECK(w.currentPage()==History&&!exact->isEnabled()&&read(trace)==prior);
        proof.event("interface-exact-rejected",{{"message",exact->toolTip()},{"parent",id}});
        click(field<QPushButton>(*hot,"hotImpactCopy"));
        const auto raw=QApplication::clipboard()->text().toUtf8();
        const auto report=json(raw);
        F4_CHECK(report["interface_changed"]==true);
        bool width=false;
        for(auto c:report["changes"].toArray()){
            const auto change=c.toObject();
            if(change["name"]=="dout")width=change["old"].toObject()["width"]==16&&change["new"].toObject()["width"]==17;
        }
        F4_CHECK(width);
        write(proof.path("interface/changed.sv"),changed);
        write(proof.path("interface/impact.json"),raw);
        proof.capture(w,"interface");
        click(impact);
        F4_CHECK(w.currentPage()==Review&&read(trace)==prior);
        proof.capture(w,"interface-review");
        proof.event("interface-review",{{"changed","dout[15:0] -> dout[16:0]"},{"status",status->text()},{"unchanged",sha(receipt)}});
        unchanged();
        // Import independently as if the designer had replaced their live
        // state and source together. The frozen parent still describes 16 bits.
        QProcess reimport;
        reimport.start(cli,{"project-ir","create",source,base+"/alternate",
            "--clk","clk","--rst","rst_n","--rst_pol","low","-P","STEP=1"});
        F4_CHECK(reimport.waitForFinished(20000)&&reimport.exitCode()==0);
        const auto wider=read(base+"/alternate/.ut-state.json");
        F4_CHECK(wider!=state);
        write(proof.path("interface/alternate.json"),read(base+"/alternate/svut.project.json"));
        write(proof.path("interface/alternate-state.json"),wider);
        write(root+"/.ut-state.json",wider);
        write(source,changed+"\n// independently refreshed state\n");
        displayHot();
        F4_CHECK(QTest::qWaitFor([&]{return hot->property("hotState")=="INTERFACE"&&
            isExposed(impact)&&status->text().contains("冻结声明")&&!go->isEnabled();},6000));
        click(field<QPushButton>(*hot,"hotImpactCopy"));
        const auto mixed=QApplication::clipboard()->text().toUtf8();
        F4_CHECK(json(mixed)["reviewed_ir_mismatch"]==true&&json(mixed)["interface_changed"]==true);
        F4_CHECK(read(trace)==prior&&read(root+"/svut.project.json")==ir);
        proof.capture(w,"mixed-interface");
        write(proof.path("interface/mixed-impact.json"),mixed);
        proof.event("mixed-interface",{{"parent",id},{"status",status->text()},{"state",sha(wider)}});
        write(root+"/.ut-state.json",state);
        write(source,original);
        F4_CHECK(QTest::qWaitFor([&]{return hot->property("hotState")=="UNCHANGED";},4000));
        unchanged();
    }
    void readyAfterSave(const QByteArray& content,QElapsedTimer& elapsed,bool edit){
        const auto before=hot->property("hotStableKey").toString();
        const auto prior=read(trace);
        if(edit){
            repairInEditor(source,content,elapsed,proof,"din + STEP + (din == 37)","din + STEP");
            w.raise();w.activateWindow();
        }else{
            write(source,content);
            elapsed.start();
        }
        auto* badge=field<QLabel>(w,"hotBadge");
        const auto ready=QTest::qWaitFor([&]{
            return hot->property("hotState")=="READY"&&go->isEnabled()&&isExposed(go)&&
                isExposed(badge)&&badge->text()=="已检测保存"&&
                badge->fontMetrics().horizontalAdvance(badge->text())<=badge->contentsRect().width()&&
                !hot->property("hotStableKey").toString().isEmpty()&&hot->property("hotStableKey").toString()!=before;
        },7500);
        if(!ready){
            proof.capture(w,"no-hot-action");
            qWarning()<<hot->property("hotState")<<status->text()<<before<<hot->property("hotStableKey");
        }
        F4_CHECK(ready&&read(trace)==prior&&read(source)==content&&status->text().contains("LIMITED"));
    }
    void measurement(){
        QByteArray fixed=original;
        fixed.replace(" + (din == 37)","");
        F4_CHECK(fixed!=original);
        QList<qint64> saves,reruns;
        bool fast=true;
        for(int i=0;i<=10;++i){
            const auto name=i?QString("run-%1").arg(i):QString("warm");
            const auto text=i?fixed+"\n// stable implementation "+QByteArray::number(i)+"\n":fixed;
            QElapsedTimer elapsed;
            readyAfterSave(text,elapsed,i==0);
            const auto notice=elapsed.nsecsElapsed();
            proof.event("stable-save",{{"index",i},{"ns",notice},{"input",sha(text)},{"status",visibleLabel(*hot,"hotStatus")}});
            if(!i)proof.capture(w,"fixed-before-retest");
            const auto n=read(trace).count("sim ");
            elapsed.restart();
            click(go);
            F4_CHECK(w.currentPage()==Regression);
            F4_CHECK(QTest::qWaitFor([&]{return !w.loading()&&readRunHistory(root).total==total+1;},20000));
            displayHot();
            const auto complete=QTest::qWaitFor([&]{
                return isExposed(after)&&after->text().contains("COMPLETE")&&hot->property("hotState")=="DONE";
            },10000);
            const auto refresh=elapsed.nsecsElapsed();
            if(!complete){
                proof.capture(w,"no-hot-comparison");
                qWarning()<<hot->property("hotState")<<after->text()<<status->text();
            }
            F4_CHECK(complete&&visibleLabel(*hot,"hotBefore").contains("FAIL")&&read(trace).count("sim ")==n+1);
            proof.event("refresh",{{"index",i},{"ns",refresh},{"after",after->text()},{"parent",id}});
            if(!i||i==10)proof.capture(w,name+"-after");
            const auto repaired=child(name,"热复测");
            F4_CHECK(repaired.summary.judgment&&repaired.summary.judgment->audit=="COMPLETE"&&
                repaired.summary.judgment->context.qualification=="LIMITED"&&repaired.summary.counts.unchecked==1&&
                !repaired.summary.judgment->formal_pass()&&!repaired.summary.judgment->smoke_pass());
            F4_CHECK(!repaired.retryDifference.isEmpty()&&repaired.retryDifference!="输入已核对");
            F4_CHECK(after->text().contains(repaired.retryDifference));
            const auto bytes=read(logPath(root,repaired));
            F4_CHECK(bytes.contains("REQUIRED=50 CHECKED=50 MISSED=0 UNKNOWN=0 DIFF=0")&&!bytes.contains("[SVUT_ISSUE_V1]"));
            if(i){saves<<notice;reruns<<refresh;}
        }
        for(auto* samples:{&saves,&reruns}){
            F4_CHECK(samples->size()==10);
            std::sort(samples->begin(),samples->end());
            fast=fast&&samples->last()<=(samples==&saves?1000000000ll:10000000000ll);
            proof.event("timing",{{"kind",samples==&saves?"save":"refresh"},{"median-ns",(samples->at(4)+samples->at(5))/2},
                        {"max-ns",samples->last()}});
        }
        F4_CHECK(fast);
    }
    void abnormal(const QByteArray& mode){
        const auto n=read(trace).count("sim ");
        auto text=original;
        text.replace(" + (din == 37)","");
        text+="\n// negative "+mode+"\n";
        write(base+"/kind",mode);
        QElapsedTimer timer;
        readyAfterSave(text,timer,false);
        click(go);
        if(mode=="cancel"){
            auto* stop=field<QPushButton>(*form,"cancel");
            F4_CHECK(QTest::qWaitFor([&]{
                const auto history=read(trace).trimmed();
                if(!w.loading()||history.count("sim ")!=n+1||!isExposed(stop)||!stop->isEnabled())return false;
                const auto run=history.split('\n').last().split(' ').value(5);
                QFile current(root+"/sim/log/run-"+QString::fromLatin1(run)+"/sim_tc_sanity_00041.log");
                if(!current.open(QIODevice::ReadOnly))return false;
                const auto recorded=current.readAll();
                return recorded.count("[SVUT_EVENT_V2]")==3&&recorded.contains("\"result\":\"MATCH\"")&&
                    recorded.contains(run)&&recorded.contains("tc_sanity_00041");
            },9000));
            proof.capture(w,"cancel-running");
            click(stop);
        }
        const auto bad=child(QString::fromLatin1(mode),"热复测");
        F4_CHECK(read(trace).count("sim ")==n+1);
        if(mode=="watchdog"){
            F4_CHECK(bad.summary.judgment&&bad.summary.judgment->audit=="FAIL"&&
                bad.summary.judgment->context.execution==svut::judge::Execution::Timeout&&
                bad.summary.tasks.first().state==TaskState::Timeout&&read(logPath(root,bad)).contains("WATCHDOG TIMEOUT"));
        }else{
            F4_CHECK(mode=="cancel"&&bad.summary.process==ProcessDisposition::Stopped&&bad.summary.judgment&&
                bad.summary.judgment->context.execution==svut::judge::Execution::Cancelled&&
                bad.summary.tasks.first().started&&bad.summary.tasks.first().state==TaskState::Stopped&&
                !bad.summary.counts.completed&&bad.summary.counts.stopped==1);
            const auto partial=read(logPath(root,bad));
            F4_CHECK(partial.count("[SVUT_EVENT_V2]")==3&&partial.contains("\"result\":\"MATCH\"")&&
                !partial.contains("[SVUT_EVENTS_END_V2]")&&!partial.contains("SIMULATION PASS"));
        }
        displayHot();
        F4_CHECK(QTest::qWaitFor([&]{return isExposed(after)&&!after->text().contains("COMPLETE")&&
            hot->property("hotState")!="RUNNING"&&hot->property("hotState")!="CHECKING";},6000));
        F4_CHECK(visibleLabel(*hot,"hotBefore").contains("FAIL")&&selection(w)["run"]==id&&
            after->text().contains(mode=="cancel"?"CANCELLED":"TIMEOUT")&&after->text().contains("原始失败保留"));
        proof.event("retained",{{"negative",QString::fromLatin1(mode)},{"before",visibleLabel(*hot,"hotBefore")},
            {"after",after->text()},{"history",sha(read(parentPath))},{"raw",sha(read(initialLog))},{"wave",sha(read(wave))}});
        proof.capture(w,QString::fromLatin1(mode)+"-parent");
        unchanged();
    }
};
} // namespace f4
