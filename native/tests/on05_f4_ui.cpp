#include "on05_f4_replay.hpp"
#include "on05_wave_replay.hpp"
using namespace f4;
namespace {
void failAt38(Window& window,const RunHistoryEntry& record,Evidence& proof,const QString& name,const QString& mode="small") {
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
    const auto candidate=scopedVcdPath(window.project(),record.proof.directory,record.summary.tasks.first().pair);
    if(mode=="small"){
        F4_CHECK(!path.isEmpty()&&candidate==path&&QFileInfo(path).size()<=16*1024*1024);
        write(saved+"/wave.vcd",read(path));
    }else if(mode=="none"){
        F4_CHECK(path.isEmpty()&&candidate.isEmpty()&&record.proof.waveJumpSources.isEmpty());
    }else{
        F4_CHECK(mode=="large"&&path.isEmpty()&&QFileInfo(candidate).size()>16*1024*1024);
        const auto bytes=read(candidate);
        write(saved+"/wave.vcd",bytes);
        proof.event("large-vcd",{{"run",req.runId},{"bytes",bytes.size()},{"sha256",sha(bytes)}});
    }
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
    const auto note=visibleLabel(*board,"runHistoryEvidenceStatus");
    proof.event("summary-wave",{{"run",req.runId},{"mode",mode},{"status",note}});
    F4_CHECK(mode=="none"?note.contains("波形未采集"):
        note.contains("VCD")&&note.contains("核验")&&!note.contains("波形未采集")&&
        (mode=="small"?note.contains("微波形"):note.contains("外部")));
    auto* first=field<QPushButton>(*board,"on05HistoryFirst");
    F4_CHECK(QTest::qWaitFor([&]{return isExposed(first)&&first->isEnabled();},5000));
    QElapsedTimer locating;
    locating.start();
    click(first);
    auto* detail=field<QLabel>(*board,"eventTimelineDetail");
    F4_CHECK(QTest::qWaitFor([&]{
        const auto c=selection(window);
        return isExposed(detail)&&c["seed"]==req.seed&&c["field"]=="dout"&&c["transaction"].toString()=="37";
    },4000));
    const auto firstNs=locating.nsecsElapsed();
    proof.capture(window,name+"-issue");
    const auto context=visibleLabel(*board,"on05HistoryContext");
    F4_CHECK(context.contains("38")&&context.contains("dout")&&context.contains(req.seed));
    auto* events=field<QWidget>(*board,"eventEvidencePanel");
    auto* original=field<QPlainTextEdit>(*events,"eventTimelineRecord");
    const auto receipt=json(original->toPlainText().toUtf8());
    F4_CHECK(receipt["run_id"]==req.runId&&receipt["task_id"]=="tc_sanity_"+req.seed&&
        receipt["tick"]==38&&receipt["event_seq"]==114&&receipt["field"]=="dout"&&receipt["result"]=="DIFF");
    const int expected=window.project().endsWith("A/project")?38:40;
    F4_CHECK(receipt["expected"].toString().toInt(nullptr,2)==expected&&receipt["actual"].toString().toInt(nullptr,2)==expected+1);
    proof.event("summary-to-first",{{"navigation",1},{"event",receipt},{"title",context},{"elapsed-ns",firstNs}});
    auto* timeline=field<QTableView>(*events,"eventTimelineTable");
    const auto hex=[](int n){return QString("0x%1").arg(n,4,16,QChar('0'));};
    const int selectedRow=timeline->currentIndex().row();
    F4_CHECK(selectedRow>=0&&timeline->model()->index(selectedRow,7).data().toString().contains(hex(expected))&&
        timeline->model()->index(selectedRow,8).data().toString().contains(hex(expected+1)));
    // The physical input observation immediately preceding this comparison
    // has a different field but is attached to this same exact transaction.
    auto select=[&](int seq,const QString& pin) {
        int n=0;
        while(n<timeline->model()->rowCount()&&timeline->model()->index(n,0).data(Qt::UserRole).toInt()!=seq)++n;
        const auto ix=timeline->model()->index(n,0);F4_CHECK(ix.isValid());
        timeline->scrollTo(ix,QAbstractItemView::PositionAtCenter);
        const auto point=timeline->visualRect(ix).intersected(timeline->viewport()->rect()).center();
        F4_CHECK(timeline->indexAt(point)==ix&&ux02_routes::hit(timeline->viewport(),point));
        QTest::mouseClick(timeline->viewport(),Qt::LeftButton,{},point);
        F4_CHECK(selection(window)["field"]==pin&&selection(window)["transaction"].toString()=="37");
        const auto item=json(original->toPlainText().toUtf8());
        F4_CHECK(item["event_seq"]==seq&&item["tick"]==38&&item["run_id"]==req.runId);
        if(pin=="din")F4_CHECK(item["actual"].toString().toInt(nullptr,2)==37);
        proof.event("select-original-field",{{"event",item}});
    };
    select(112,"din");select(114,"dout");
    click(field<QPushButton>(*events,"eventMiniWaveToggle"));
    auto* wave=field<QWidget>(*events,"miniWavePanel");
    F4_CHECK(QTest::qWaitFor([&]{return wave->property("miniWaveState")=="ready";},8000));
    const auto level=wave->property("miniWaveLevel").toString();
    const auto lo=wave->property("miniWaveFirstTick").toInt(),hi=wave->property("miniWaveLastTick").toInt();
    auto* scroll=field<QScrollArea>(*board,"on05IssueScroll");
    auto* reason=field<QLabel>(*wave,"miniWaveSource");
    scroll->ensureWidgetVisible(reason,4,4);
    QTest::qWait(35);
    proof.capture(window,name+"-wave");
    proof.event("micro-wave",{{"mode",mode},{"run",req.runId},{"level",level},{"first",lo},{"last",hi},{"reason",reason->text()}});
    F4_CHECK(isExposed(reason)&&lo==6&&hi==70);
    F4_CHECK(level==(mode=="small"?"waveform":"samples"));
    if(mode=="large")F4_CHECK(reason->text().contains("16 MiB")&&reason->text().contains("外部"));
    if(mode=="none")F4_CHECK(reason->text().contains("缺失"));
    F4_CHECK(ux02_routes::key(window,Qt::Key_Escape,Qt::NoModifier));
    F4_CHECK(QTest::qWaitFor([&]{return isExposed(first)&&!isExposed(field<QPushButton>(*board,"on05IssueBack"));},2000));
    F4_CHECK(selection(window)["eventSeq"].toString()=="114");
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
    auto runSibling=[&](const QString& mode,const QString& seed,int total){
        Window sibling;
        write(tmp.filePath("B/kind"),mode.toUtf8());
        f2_gui::openSaved(sibling,tmp.filePath("B/project"),{1540,985});
        const auto other=launch(sibling,seed,total);
        failAt38(sibling,other,proof,"B-"+mode,mode);
        proof.event("sibling-version",{{"project",other.projectKey},{"group",QString::fromStdString(other.trustIdentity.at("origin").at("parameter_id").get<std::string>())}});
        return other;
    };
    Window w;
    f2_gui::openSaved(w,tmp.filePath("A/project"),{1540,985});
    const auto parent=launch(w,"00041",1);
    failAt38(w,parent,proof,"A");
    w.hide();
    const auto b=runSibling("none","00057",1);
    F4_CHECK(parent.projectKey!=b.projectKey&&parent.trustIdentity.at("origin").at("parameter_id")!=b.trustIdentity.at("origin").at("parameter_id"));
    const auto large=runSibling("large","00041",2);
    F4_CHECK(large.projectKey==b.projectKey&&large.summary.request.runId!=parent.summary.request.runId);
    w.show();w.activateWindow();
    F4_CHECK(QTest::qWaitForWindowActive(&w,4000));
    F4_CHECK(selection(w)["run"]==parent.summary.request.runId&&selection(w)["seed"]=="00041");
    Replay replay{w,parent,proof};
    replay.exactAndMacro();
    replay.interface(app.arguments()[1]);
    replay.measurement();
    replay.abnormal("watchdog");
    replay.abnormal("cancel");
    write(proof.path("A/trace.txt"),read(tmp.filePath("A/trace")));
    write(proof.path("B-trace.txt"),read(tmp.filePath("B/trace")));
    w.hide();
    Evidence additional(proof.path("replays"));
    revisitWaves(tmp,b,large,additional);
    proof.event("finished",{{"total-A",replay.total},{"total-B",2}});
}
