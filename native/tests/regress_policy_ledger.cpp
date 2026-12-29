// ON03 ledger contract: controlled F3 classification only. Real transport
// and raw sidecars are separately exercised by regress_policy.py and Qt UI.
#include "gui/run_summary.hpp"
#include <QCoreApplication>
#include <QDebug>
#include <map>
#include <sstream>
using namespace svut::desktop;
#define CHECK(c) do { if(!(c)) {qCritical().noquote()<<__LINE__<<#c;return 1;} } while(false)
namespace {
const QString run="e4cdf55a-1cf9-4514-a0f5-3dc61b2aa8db";
const QString seed="0009";
const std::map<QString,std::string> samples{
    {"PASS","[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0\n"
            "[SVUT_FIELDS_END_V1] COUNT=1\n[TB_TOP] SIMULATION PASS\n"},
    {"SMOKE_PASS","[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1\n"
                 "[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD=result_o REQUIRED=12 CHECKED=12 MISSED=0 UNKNOWN=0 DIFF=0 UNREACHED=0 WAIVED=0 MASK=1fff REASON=-\n"
                 "[SVUT_OBLIGATIONS_END_V1] COUNT=1\n"
                 "[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1\n[TB_TOP] SIMULATION PASS\n"},
    {"UNCHECKED","[TB_TOP] SIMULATION PASS (BYPASS_SCB UNCHECKED)\n"},
    {"FAIL","[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=1\n"
            "[SVUT_FIELDS_END_V1] COUNT=1\n[TB_TOP] SIMULATION FAIL\n"},
    {"ERROR","[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1\n[TB_TOP] SIMULATION PASS\n"},
    {"TIMEOUT","[TB_TOP][WATCHDOG] DRAIN TIMEOUT\n[TB_TOP] SIMULATION FAIL (WATCHDOG TIMEOUT)\n"}
};
svut::judge::Outcome audited(const QString& kind){
    std::istringstream stream(samples.at(kind));
    return svut::judge::evaluate(svut::audit::read(stream),svut::judge::Context{});
}
RunRequest request(const QList<RunPair>& pairs){
    RunRequest r;r.kind=RunKind::Regression;r.runId=run;r.target="regress";
    r.pairs=pairs;r.requestedJobs=r.effectiveJobs=2;r.authoritativeEvents=true;
    return r;
}
QString event(const RunPair& p,const QString& status={}){
    return "[SVUT_RUN_V1] "+run+(status.isEmpty()?" START ":" END ")+p.first+" "+p.second+
           (status.isEmpty()?QString():" "+status);
}
QString row(const RunPair& p,const QString& status){
    return p.first+" SEED="+p.second+" : "+status;
}
RunLedger one(const QString& transport,const QString& raw,bool stale=false,bool malformed=false){
    const RunPair p{"tc_one",seed};RunLedger l;
    l.begin(request({p}));l.beginSegment(true);
    l.observeLine(event(p));l.observeLine(event(p,transport));l.observeLine(row(p,transport));
    if(malformed)l.observeLine("[SVUT_RUN_V1] "+run+" END tc_one "+seed+" NO_SUCH_STATUS");
    l.finish(ProcessDisposition::Success,"controlled raw verdict",1);
    l.applyTaskAudit(p,audited(raw),stale);
    return l;
}
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    QList<RunPair> pairs;
    QList<QString> buckets;
    for(const auto& [kind,raw]:samples){
        (void)raw;
        const auto judgment=audited(kind);
        CHECK(QString::fromStdString(judgment.status())==(kind=="PASS"?"UNCHECKED":kind));
        pairs.append({"tc_"+kind.toLower(),seed});buckets.append(kind);
    }
    RunLedger ledger;
    ledger.begin(request(pairs));ledger.beginSegment(true);
    for(int i=0;i<pairs.size();++i){
        const auto& p=pairs[i];const auto& kind=buckets[i];
        ledger.observeLine(event(p));
        ledger.observeLine(event(p,kind));ledger.observeLine(row(p,kind));
    }
    // Neither transport PASS nor SMOKE_PASS alone is trusted.
    for(int i=0;i<pairs.size();++i)if(buckets[i]=="PASS"||buckets[i]=="SMOKE_PASS")
        CHECK(taskStateKey(ledger.summary().tasks[i].state)=="UNCHECKED");
    ledger.finish(ProcessDisposition::Nonzero,"controlled mixed raw verdict",10);
    for(int i=0;i<pairs.size();++i)ledger.applyTaskAudit(pairs[i],audited(buckets[i]),false);
    for(int i=0;i<pairs.size();++i){
        const auto& task=ledger.summary().tasks[i];
        CHECK(task.pair.second==seed&&task.judgment);
        const auto effective=buckets[i]=="PASS"?QString("UNCHECKED"):buckets[i];
        CHECK(QString::fromStdString(task.judgment->status())==effective);
        CHECK(taskStateKey(task.state)==effective); // old code merges SMOKE_PASS into UNCHECKED
        CHECK(!task.judgment->formal_pass());
        CHECK(task.judgment->smoke_pass()==(buckets[i]=="SMOKE_PASS"));
    }
    const auto& counts=ledger.summary().counts;
    CHECK(counts.tasks==6&&counts.completed==6&&counts.passed==0&&counts.unpassed==6&&counts.unknown==0);
    CHECK(counts.smokePassed==1&&counts.unchecked==2&&counts.failed==1&&counts.errored==1&&counts.timedOut==1);
    // F3's controlled formal+smoke positive is a PURE aggregation test.
    // Never manufacture a judge Outcome with protected site authority.
    using svut::sim::RegressionPolicy;
    using svut::sim::regression_policy_accepts;
    CHECK(!regression_policy_accepts(RegressionPolicy::Strict,2,1,1));
    CHECK(regression_policy_accepts(RegressionPolicy::AllowSmoke,2,1,1));
    CHECK(regression_policy_accepts(RegressionPolicy::Strict,2,2,0));
    CHECK(!regression_policy_accepts(RegressionPolicy::AllowSmoke,3,1,1));
    CHECK(!regression_policy_accepts(RegressionPolicy::AllowSmoke,2,2,1));
    CHECK(!regression_policy_accepts(RegressionPolicy::AllowSmoke,0,0,0));
    for(auto policy:{RegressionPolicy::Strict,RegressionPolicy::AllowSmoke}){
        const RunPair p{"tc_smoke",seed};auto r=request({p});r.regressionPolicy=policy;
        RunLedger trial;trial.begin(r);trial.beginSegment(true);
        trial.observeLine(event(p));trial.observeLine(event(p,"SMOKE_PASS"));
        trial.finish(ProcessDisposition::Success,"actual raw marker",1);
        trial.applyTaskAudit(p,audited("SMOKE_PASS"),false);
        CHECK(trial.summary().regressionAccepted()==(policy==RegressionPolicy::AllowSmoke));
        CHECK(trial.summary().counts.passed==0&&trial.summary().counts.smokePassed==1);
    }
    auto assertConflict=[&](const QString& transport,const QString& raw){
        const auto tested=one(transport,raw);
        const auto& task=tested.summary().tasks.front();
        return task.judgment&&task.judgment->audit=="INVALID"&&!task.judgment->formal_pass()&&!task.judgment->smoke_pass()
            &&taskStateKey(task.state)=="ERROR";
    };
    CHECK(assertConflict("UNCHECKED","SMOKE_PASS"));
    CHECK(assertConflict("PASS","SMOKE_PASS"));
    const auto unauthorised=one("SMOKE_PASS","PASS");
    CHECK(unauthorised.summary().tasks.front().judgment&&!unauthorised.summary().tasks.front().judgment->formal_pass()
          &&!unauthorised.summary().tasks.front().judgment->smoke_pass());
    auto stale=one("SMOKE_PASS","SMOKE_PASS",true);
    CHECK(!stale.summary().tasks.front().judgment->smoke_pass()
        &&taskStateKey(stale.summary().tasks.front().state)=="UNCHECKED");
    auto malformed=one("SMOKE_PASS","SMOKE_PASS",false,true);
    CHECK(malformed.summary().tasks.front().judgment->audit=="INVALID"
        &&!malformed.summary().tasks.front().judgment->smoke_pass());
    qInfo()<<"Controlled F3 pure mixed formal/smoke aggregation; actual ledger rejects unbound FULL and transport conflicts";
    return 0;
}
