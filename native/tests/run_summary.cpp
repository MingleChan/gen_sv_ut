#include "gui/diagnostics.hpp"
#include "gui/run_summary.hpp"

using namespace svut::desktop;
#define CHECK(expr) do { if (!(expr)) { qCritical() << __LINE__ << #expr; return 1; } } while (false)

namespace {
const QString id="77777777-7777-7777-7777-777777777777";
const QString other="88888888-8888-8888-8888-888888888888";
const RunPair a{"tc_add_smoke","101"}, b{"tc_add_smoke","00102"},
              c{"tc_add_carry","101"}, d{"tc_add_carry","00102"},
              e{"tc_xor_mask","101"}, f{"tc_xor_mask","00102"};

RunRequest regression() {
    RunRequest request;
    request.runId=id;
    request.kind=RunKind::Regression;
    request.target="regress";
    request.requestedJobs=request.effectiveJobs=2;
    request.pairs={a,b,c,d,e,f};
    request.authoritativeEvents=true;
    request.requireAudit=false;
    return request;
}

QString event(const RunPair& pair,const QString& verdict={},const QString& run=id) {
    return "[SVUT_RUN_V1] "+run+(verdict.isEmpty()?" START ":" END ")+pair.first+" "+pair.second+
           (verdict.isEmpty()?QString():" "+verdict);
}

void observe(RunLedger& ledger,const QString& line) { ledger.observeLine(line); }
int checkObservedEvent(RunKind kind) {
    using P=ProcessDisposition;
    RunRequest request;
    request.kind=kind;request.runId=other;request.testcase="tc_sanity";request.seed="00041";
    request.target="all";request.auditContext.qualification="LIMITED";
    const QString begin="[SVUT_EVENTS_BEGIN_V2]";
    const QString sample=QStringLiteral(
        R"([SVUT_EVENT_V2] {"schema":"svut.event.v2","run_id":"%1","task_id":"tc_sanity_00041",)"
        R"("event_seq":1,"domain":"clk","epoch":1,"tick":1,"sim_time_fs":"15000000",)"
        R"("sample_region":"posedge","channel":"ADD","input_seq":0,"beat":0,"event":"SAMPLE",)"
        R"("field":"din","width":16,"expected":null,"compare_mask":null,"actual":"0000000000000000","result":"OK"})"
    ).arg(other);
    const QString barePass="[TB_TOP] SIMULATION PASS";
    auto fresh=[&]{
        RunLedger ledger;
        ledger.begin(request);
        ledger.beginSegment(false);
        observe(ledger,begin);observe(ledger,sample); // Ignore compiler segment.
        ledger.beginSegment(true,true);
        return ledger;
    };
    auto live=fresh();
    observe(live,begin);
    CHECK(!live.summary().tasks.first().started && live.summary().counts.queued==1);
    live.observeLine(sample,sample+"\r");
    CHECK(live.summary().tasks.first().started && live.summary().tasks.first().state==TaskState::Started);
    CHECK(live.summary().counts.running==1 && !live.summary().counts.queued && !live.singleConfirmedPass());
    auto stopped=live;
    stopped.finish(P::Stopped,{},1);
    const auto& end=stopped.summary();
    CHECK(end.tasks.first().state==TaskState::Stopped && end.counts.stopped==1 && !end.counts.completed);
    CHECK(end.judgment && end.judgment->context.execution==svut::judge::Execution::Cancelled &&
          end.judgment->audit=="INVALID" && !end.judgment->formal_pass() && !end.judgment->smoke_pass());

    auto corrupt=live;
    observe(corrupt,sample); // A later duplicate corrupts the audit, not historical dispatch.
    corrupt.finish(P::Success,{},1);
    CHECK(corrupt.summary().tasks.first().started && corrupt.summary().judgment->audit=="INVALID" &&
          !corrupt.summary().counts.passed && !corrupt.summary().counts.smokePassed);

    const QStringList complete={"[SVUT_EVENTS_END_V2] COUNT=1",
        "[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0",
        "[SVUT_FIELDS_END_V1] COUNT=1",barePass};
    auto error=live;
    observe(error,"[ERROR] runtime");
    for(const auto& line:complete){observe(live,line);observe(error,line);}
    live.finish(P::Success,{},1);error.finish(P::Success,{},1);
    CHECK(live.summary().judgment->audit=="COMPLETE" && live.summary().tasks.first().started &&
          live.summary().tasks.first().state==TaskState::Unchecked && !live.summary().counts.passed &&
          !live.summary().counts.smokePassed && live.summary().judgment->context.qualification=="LIMITED");
    CHECK(error.summary().judgment->context.execution==svut::judge::Execution::ToolError);

    for(const auto& lines:QList<QStringList>{{},{begin},{sample},{barePass},{begin,begin,sample},
             {begin,QString(sample).replace(other,id),sample},
             {begin,QString(sample).replace("00041","00057")},
             {begin,QString(sample).replace("tc_sanity","tc_other")},
             {begin,QString(sample).replace("event_seq\":1","event_seq\":2")},
             {begin,QString(sample).replace("width\":16","width\":8")},
             {begin,sample.chopped(1),sample},{begin,"[SVUT_EVENTS_END_V2] COUNT=0",sample},
             {begin,sample+QString(65536,' '),sample}}) {
        auto rejected=fresh();
        for(const auto& line:lines)observe(rejected,line);
        rejected.finish(P::Stopped,{},1);
        const auto& result=rejected.summary();
        CHECK(!result.tasks.first().started && result.tasks.first().state==TaskState::Unknown &&
              result.counts.unknown==1 && !result.counts.completed && !result.counts.collected);
    }
    auto mismatch=fresh();
    observe(mismatch,begin);
    mismatch.observeLine(sample,QString(sample).replace(other,id)); // Raw input overrides display text.
    CHECK(!mismatch.summary().tasks.first().started);
    auto cut=fresh();
    observe(cut,begin);cut.incompleteLine();observe(cut,sample);
    CHECK(!cut.summary().tasks.first().started);
    return 0;
}

QString snapshot(const RunCounts& counts) {
    return QString("%1 requested / %2 complete / %3 pass / %4 failed / %5 stopped / %6 cancelled / %7 unknown")
        .arg(counts.tasks).arg(counts.completed).arg(counts.passed).arg(counts.unpassed)
        .arg(counts.stopped).arg(counts.cancelled).arg(counts.unknown);
}
}

int main(int argc,char** argv) {
    QApplication app(argc,argv);
    QTemporaryDir root;
    CHECK(root.isValid());
    RunRecord actual;
    actual.ledger.begin(regression());
    actual.ledger.beginSegment(true);
    Diagnostics view(root.path(),actual);
    view.begin();
    auto* results=view.findChild<QTreeWidget*>("results");
    CHECK(results);

    // Strict S0 red probe: receive a valid END, even chunked/CRLF, before
    // any textual legacy summary. Conflicting later evidence retracts PASS.
    view.feed(event(b)+"\r\n"+event(b,"PASS").left(61));
    view.feed(event(b,"PASS").mid(61)+"\r\n");
    view.finish();
    CHECK(actual.regression.completed==1 && actual.regression.passed==1 &&
          actual.regression.completedPairs.contains(b) && actual.regression.outcomes.size()==1);
    CHECK(results->topLevelItemCount()==1 && results->topLevelItem(0)->text(1)=="00102" &&
          results->topLevelItem(0)->text(2)=="PASS");
    view.feed(event(b,"PASS")+"\n  tc_add_smoke SEED=00102 : PASS\n"+event(b,"FAIL",other)+"\n"
              +event({"tc_add_smoke","999"},"PASS")+"\n"+event({"tc_other","101"},"PASS")+"\n");
    view.finish();
    CHECK(actual.regression.completed==1 && actual.regression.passed==1);
    view.feed(event(b,"FAIL")+"\n");
    view.finish();
    CHECK(actual.regression.passed==0 && actual.ledger.summary().counts.unknown==1 &&
          actual.ledger.summary().tasks.at(1).state==TaskState::Conflict &&
          !actual.regression.completedPairs.contains(b));
    CHECK(results->topLevelItemCount()==1 && results->topLevelItem(0)->text(2)=="证据冲突");
    view.feed(event(a,"PASS")+QString(9000,' ')+u'\n');
    view.finish();
    CHECK(actual.ledger.summary().tasks.at(0).state==TaskState::Queued);
    qInfo().noquote()<<"Conflict observed without duplicating Qt result rows:"<<snapshot(actual.ledger.summary().counts);

    RunLedger complete;
    complete.begin(regression());
    complete.beginSegment(true);
    int peak=0;
    for (auto block:{QList<RunPair>{a,b},QList<RunPair>{c,d},QList<RunPair>{e,f}}) {
        // Reversed order in this block exercises concurrent interleaving.
        observe(complete,event(block.last()));
        observe(complete,event(block.first()));
        peak=qMax(peak,complete.summary().counts.running);
        for (const auto& pair:block) observe(complete,event(pair,pair==d?"FAIL":"PASS"));
    }
    complete.finish(ProcessDisposition::Nonzero,"one test failed",57);
    const auto& done=complete.summary();
    CHECK(peak==2 && done.tasks.at(3).pair==d && done.tasks.at(3).state==TaskState::Failed);
    CHECK(done.counts.tasks==6 && done.counts.completed==6 && done.counts.passed==5 &&
          done.counts.unpassed==1 && !done.counts.stopped && !done.counts.cancelled &&
          !done.counts.unknown && !done.counts.running && !done.counts.queued);
    qInfo().noquote()<<"Three cases × two seeds:"<<snapshot(done.counts)<<"peak"<<peak;

    RunLedger reorder;
    reorder.begin(regression());
    reorder.beginSegment(true);
    observe(reorder,event(a,"PASS")); // END may be observed before START.
    observe(reorder,event(a));
    CHECK(reorder.summary().tasks.at(0).started && reorder.summary().tasks.at(0).state==TaskState::Passed);

    for (const bool authoritative:{true,false}) {
        RunLedger stopped;
        auto spec=regression();
        spec.authoritativeEvents=authoritative;
        stopped.begin(spec);
        stopped.beginSegment(true);
        for (const auto& pair:{a,b,c}) {
            observe(stopped,event(pair));
            observe(stopped,event(pair,pair==c?"FAIL":"PASS")); // END alone must survive stop.
        }
        observe(stopped,event(d));
        stopped.finish(ProcessDisposition::Stopped,"stop test",120);
        const auto& count=stopped.summary().counts;
        CHECK(count.completed==3 && count.passed==2 && count.unpassed==1 && count.stopped==1);
        CHECK(count.cancelled==(authoritative?2:0) && count.unknown==(authoritative?0:2));
        CHECK(!count.running && !count.queued);
        observe(stopped,event(e,"PASS"));
        CHECK(count.passed==2); // No terminal state mutation after freeze.
        qInfo().noquote()<<"Stopped regression, authoritative events =" << authoritative << snapshot(count);
    }
    {
        RunLedger legacy;
        legacy.begin(regression());
        legacy.beginSegment(true);
        observe(legacy,"  tc_add_smoke SEED=00102 : PASS");
        legacy.finish(ProcessDisposition::Stopped,"summary only",5);
        CHECK(legacy.summary().counts.passed==1 && legacy.summary().counts.cancelled==0 &&
              legacy.summary().counts.unknown==5);
    }

    {
        RunLedger mixedEvidence;
        mixedEvidence.begin(regression());
        mixedEvidence.beginSegment(true);
        observe(mixedEvidence,event(a));
        observe(mixedEvidence,event(a,"PASS"));
        observe(mixedEvidence,"  tc_add_smoke SEED=00102 : PASS"); // Missing b's START.
        mixedEvidence.finish(ProcessDisposition::Stopped,"partial event source",5);
        CHECK(mixedEvidence.summary().counts.passed==2 && mixedEvidence.summary().counts.unknown==4 &&
              !mixedEvidence.summary().counts.cancelled);
    }
    const QString pass="  [TB_TOP] SIMULATION PASS  |  DUT: demo_alu";
    auto single=[&](RunKind kind,const QStringList& lines,ProcessDisposition disposition,bool dispatch,
                    QString tc="tc_add_smoke", bool combined=false) {
        RunLedger ledger;
        RunRequest request;
        request.runId=other;
        request.requireAudit=false;
        request.parentRun=kind==RunKind::Replay?id:QString();
        request.kind=kind;
        request.target=kind==RunKind::Tool?"comp":kind==RunKind::Replay?"replay":"sim";
        request.testcase=tc;
        request.seed="00102";
        request.transactions="100";
        request.pairs={a,b,c,d,e,f}; // Must never inherit these pairs.
        ledger.begin(std::move(request));
        ledger.beginSegment(false);
        observe(ledger,pass); // Compiler output does not count towards a simulation verdict.
        if (dispatch) ledger.beginSegment(true,combined);
        for (const auto& line:lines) observe(ledger,line);
        ledger.finish(disposition,{},1);
        return ledger.summary();
    };
    using P=ProcessDisposition;
    for (const auto kind:{RunKind::Single,RunKind::Replay}) {
        CHECK(checkObservedEvent(kind)==0);
        CHECK(single(kind,{pass},P::Success,true).counts.passed==1);
        CHECK(single(kind,{pass,pass},P::Success,true).tasks.first().state==TaskState::Unknown);
        CHECK(single(kind,{pass+" "+pass},P::Success,true).tasks.first().state==TaskState::Unknown);
        const auto missing=single(kind,{},P::Success,true);
        CHECK(missing.tasks.first().state==TaskState::Unknown && !missing.counts.collected &&
              missing.counts.tasks==1 && missing.counts.unknown==1);
        CHECK(single(kind,{pass,pass},P::Success,true).reason.contains("多个标准通过标记"));
        CHECK(single(kind,{"[TB_TOP] SIMULATION PASS (BYPASS_SCB UNCHECKED)  |"},
                     P::Success,true).tasks.first().state==TaskState::Unchecked);
        CHECK(single(kind,{"WATCHDOG TIMEOUT"},P::Nonzero,true).tasks.first().state==TaskState::Timeout);
        CHECK(single(kind,{pass,"[SCB MISMATCH]"},P::Success,true).tasks.first().state==TaskState::Failed);
        for (const QString& error:QList<QString>{"UVM_FATAL @ 102: failed","[ERROR] log message",
                 "[200][FATAL][uvs] log message",R"q("test.sv", 34: Error-[SV] unexpected)q",
                 R"q("FATAL": standard tool error)q"})
            CHECK(single(kind,{pass,error},P::Success,true).tasks.first().state==TaskState::Error);
        CHECK(single(kind,{pass,"No errors were found."},P::Success,true).counts.passed==1);
        CHECK(single(kind,{pass},P::Nonzero,true).tasks.first().state==TaskState::Error);
        CHECK(single(kind,{pass},P::Crashed,true).tasks.first().state==TaskState::Error);
        const auto buildError=single(kind,{pass},P::CompileFailed,false);
        CHECK(buildError.tasks.first().state==TaskState::Unknown && !buildError.counts.collected &&
              buildError.counts.unknown==1 && buildError.reason.contains("编译失败"));
        CHECK(single(kind,{},P::Stopped,true).tasks.first().state==TaskState::Stopped);
        CHECK(single(kind,{},P::Stopped,false).tasks.first().state==TaskState::Unknown);
        // A combined Make worker can be stopped in the compiler or after
        // actual simulator output. These states have different evidence.
        for(bool running : {false,true}){
            RunRequest request;
            request.kind=kind;request.runId=other;request.testcase="tc_sanity";request.seed="00041";
            request.target="all";request.requireAudit=true;
            RunLedger monitored;
            monitored.begin(request);
            monitored.beginSegment(true,true);
            if(running)observe(monitored,"[TB_TOP] Runtime override +CANCEL_AFTER_FIRST");
            monitored.finish(P::Stopped,{},1);
            const auto& stopped=monitored.summary();
            CHECK(stopped.judgment&&stopped.judgment->context.execution==svut::judge::Execution::Cancelled);
            CHECK(!stopped.counts.completed&&!stopped.counts.passed&&!stopped.counts.smokePassed);
            CHECK(stopped.tasks.first().started==running&&stopped.tasks.first().state==
                  (running?TaskState::Stopped:TaskState::Unknown));
        }
        const auto combinedBuild=single(kind,{"[ERROR] compiler rejected input"},P::Nonzero,
                                               true,"tc_add_smoke",true);
        CHECK(combinedBuild.tasks.first().state==TaskState::Unknown && !combinedBuild.tasks.first().started &&
              !combinedBuild.counts.collected && combinedBuild.reason.contains("是否启动"));
        CHECK(single(kind,{pass},P::Success,true,"tc_add_smoke",true).counts.passed==1);
        CHECK(single(kind,{"[ERROR] phase ambiguous",pass},P::Success,true,"tc_add_smoke",true)
              .tasks.first().state==TaskState::Unknown);
        CHECK(single(kind,{"[TB_TOP] SIMULATION FAIL (WATCHDOG TIMEOUT)"},P::Nonzero,
                     true,"tc_add_smoke",true).tasks.first().state==TaskState::Timeout);
    }
    const auto replay=single(RunKind::Replay,{pass},P::Success,true);
    CHECK(replay.request.parentRun==id && replay.request.runId==other &&
          replay.tasks.size()==1 && replay.tasks.first().pair.second=="00102" && replay.counts.passed==1);
    CHECK(done.counts.passed==5 && done.tasks.size()==6);
    const auto tool=single(RunKind::Tool,{pass},P::Success,true);
    CHECK(!tool.counts.applicable && tool.tasks.isEmpty() && tool.counts.tasks==0 && tool.counts.passed==0);
    const auto all=single(RunKind::Single,{pass},P::Success,true,"all");
    CHECK(all.request.testcase=="all" && all.tasks.isEmpty() && !all.counts.collected);

    RunRecord huge;
    auto large=regression();
    large.pairs.clear();
    for (int i=0;i<2001;++i) large.pairs.append({"tc_add_smoke",QString::number(i+1)});
    huge.ledger.begin(large);
    huge.ledger.beginSegment(true);
    for (const auto& pair:large.pairs)
        huge.parse(event(pair,pair==large.pairs.last()?"FAIL":"PASS"));
    huge.finishSummary(P::Nonzero,{},3);
    CHECK(huge.ledger.summary().counts.tasks==2001 && huge.ledger.summary().counts.passed==2000 &&
          huge.ledger.summary().counts.unpassed==1);
    CHECK(huge.regression.outcomes.size()==2000 && huge.regression.laterFailures.size()==1 &&
          huge.regression.retries.size()==1 && huge.regression.retries.first()==large.pairs.last());
    qInfo().noquote()<<"Last failure beyond display cap preserved:" << snapshot(huge.ledger.summary().counts);
    // Strict actual Diagnostics input preserves the raw line ordinal even when
    // ordinary log lines exceed the legacy UI presentation limit. A discarded
    // overlong line invalidates, never hides, a subsequent SVA event.
    for (const auto size:{65536,65538}) {
        RunRecord strict;
        RunRequest request;
        request.runId=id;
        request.kind=RunKind::Single;request.testcase="tc_add_smoke";request.seed="101";
        strict.ledger.begin(request);strict.ledger.beginSegment(true);
        Diagnostics actualView(root.path(),strict);
        actualView.begin();
        actualView.feed("\n"+QString(size,'x')+"\n"
            "[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0\n"
            "[SVUT_FIELDS_END_V1] COUNT=1\n"
            "[TB_TOP] SIMULATION PASS  | DUT: demo_alu | TIME: 100\n"
            "[SVA][a_no_xz_result] bad\n");
        actualView.finish();
        strict.finishSummary(P::Success,{},1);
        const auto& outcome=strict.ledger.summary().judgment;
        CHECK(outcome && outcome->audit==(size==65536?"FAIL":"INVALID") && !outcome->formal_pass());
        CHECK(!outcome->sources.empty() && outcome->sources.front().source=="SVA" && outcome->sources.front().line==6);
    }

}
