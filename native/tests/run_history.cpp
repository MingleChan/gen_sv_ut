#include "gui/run_history.hpp"
#include "core/sv_text.hpp"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QDebug>
#include <algorithm>

#define CHECK(c) do { if (!(c)) { qCritical().noquote()<<__LINE__<<#c; return 1; } } while (false)

namespace {
QByteArray digest(const QString& text) {
    return QCryptographicHash::hash(text.toUtf8(),QCryptographicHash::Sha256);
}

QString historyPath(const QString& root) {
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/runs/"+
        QString::fromLatin1(digest(QFileInfo(root).canonicalFilePath()).toHex());
}

bool write(const QString& path,const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size();
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray{};
}
}


namespace {
using namespace svut::desktop;
QString runId(int n) {
    return QString("f65b1df2-1d30-4a7d-a548-%1").arg(n,12,16,QChar(u'0'));
}
RunHistoryEntry single(int id,TaskState result=TaskState::Passed,
                       ProcessDisposition process=ProcessDisposition::Success) {
    RunHistoryEntry entry;
    auto& s=entry.summary;
    auto& r=s.request;
    r.runId=runId(id);
    r.kind=RunKind::Single;
    r.target="sim";
    r.testcase="tc_add_smoke";
    r.seed="00102";
    r.pairs={{r.testcase,r.seed}};
    r.transactions="25";
    r.requestedJobs=r.effectiveJobs=1;
    s.tasks={{r.pairs.first(),result,true,quint8(result==TaskState::Unknown?0:1)}};
    s.counts.tasks=1;
    s.counts.unknown=result==TaskState::Unknown?1:0;
    s.counts.passed=result==TaskState::Passed?1:0;
    s.counts.unpassed=result==TaskState::Timeout || result==TaskState::Unchecked?1:0;
    s.counts.completed=s.counts.passed+s.counts.unpassed;
    s.counts.collected=result!=TaskState::Unknown;
    s.process=process;
    s.elapsedMs=1234;
    entry.at=QString("2026-12-21T12:00:%1.000Z").arg(id,2,10,QChar(u'0'));
    entry.state="执行结果";
    entry.exitCode=process==ProcessDisposition::Nonzero?2:0;
    entry.tail="a session transcript, not a verdict";
    return entry;
}
}

int main(int argc,char** argv) {
    QTemporaryDir fixture;
    CHECK(fixture.isValid());
    qputenv("XDG_DATA_HOME",fixture.filePath("app-data").toUtf8());
    qputenv("APPDATA",fixture.filePath("app-data").toUtf8());
    qputenv("LOCALAPPDATA",fixture.filePath("app-data").toUtf8());
    QCoreApplication app(argc,argv);
    QCoreApplication::setOrganizationName("SVUT-Test");
    QCoreApplication::setApplicationName("run-history-fixtures");
    const auto root=fixture.filePath("workbench-A"),other=fixture.filePath("workbench-B");
    CHECK(QDir().mkpath(root) && QDir().mkpath(other));
    const auto loc=historyPath(root);
    CHECK(QDir().mkpath(loc));
    const auto old=loc+"/000-legacy-single.json", oldReg=loc+"/001-legacy-totals.json";
    const QByteArray original=R"json({"version":1,"runId":"legacy-single","target":"sim","at":"2026-12-21T08:00:00.000Z","state":"执行完成","testcase":"tc_add_smoke","seed":"00102","completed":0,"total":0,"passed":0,"exitCode":0,"pairs":[],"tail":"not a trusted result"})json";
    const QByteArray aggregate=R"json({"version":1,"runId":"legacy-totals","target":"regress","at":"2026-12-21T08:00:01.000Z","total":6,"completed":6,"passed":5,"pairs":[]})json";
    CHECK(write(old,original) && write(oldReg,aggregate));
    const auto baseline=readRunHistory(root);
    CHECK(baseline.total==2 && baseline.entries.size()==2);
    CHECK(readRunHistory(other).entries.isEmpty() && read(old)==original);
    const auto typed=baseline.entries.last().summary;
    CHECK(typed.request.runId=="legacy-single" && typed.counts.tasks==1 && !typed.counts.collected &&
          typed.tasks.size()==1 && typed.tasks.first().pair==RunPair("tc_add_smoke","00102") &&
          typed.tasks.first().state==TaskState::Unknown);
    const auto totals=baseline.entries.first().summary;
    CHECK(totals.request.runId=="legacy-totals" && totals.tasks.empty() && totals.counts.collected &&
          totals.counts.tasks==6 && totals.counts.completed==6&&totals.historical&&totals.recordedCounts &&
          totals.recordedCounts->passed==5&&totals.recordedCounts->unpassed==1&&
          totals.counts.passed==0&&totals.counts.unpassed==6);

    // 33 valid records overall: 2 legacy + 30 ordinary v2 + 1 large v2.
    for (int n=1;n<=30;++n) {
        const auto state=n==1?TaskState::Timeout:n==2?TaskState::Unknown:
                         n==3?TaskState::Unchecked:TaskState::Passed;
        auto row=single(n,state);
        if (n==2) {
            // A custom Makefile need not expose its default seed. Keep the
            // verified TC identity and unknown outcome, but no proof jump.
            row.summary.request.seed.clear();
            row.summary.request.pairs[0].second.clear();
            row.summary.tasks[0].pair.second.clear();
        }
        CHECK(persistRunHistory(root,row));
    }
    // C04 requires a unique exact on-disk original, never a similar run
    // name, another project's record or a session-only fallback.
    const auto exactRecord=historyRecordPath(root,runId(1));
    CHECK(!exactRecord.isEmpty()&&QFileInfo(exactRecord).isFile());
    CHECK(historyRecordPath(other,runId(1)).isEmpty()&&historyRecordPath(root,"../"+runId(1)).isEmpty());
    const auto duplicate=historyPath(root)+"/duplicate-"+runId(1)+".json";
    CHECK(write(duplicate,read(exactRecord))&&historyRecordPath(root,runId(1)).isEmpty());
    CHECK(QFile::remove(duplicate)&&historyRecordPath(root,runId(1))==exactRecord);
    RunHistoryEntry large=single(31);
    auto& all=large.summary;
    all.request.kind=RunKind::Regression;
    all.request.target="regress";
    all.request.requestedJobs=all.request.effectiveJobs=2;
    all.request.pairs.clear();
    all.tasks.clear();
    for (int n=1;n<=2001;++n) {
        const RunPair key{"tc_add_smoke",QString::number(n)};
        all.request.pairs.append(key);
        all.tasks.append({key,n==2001?TaskState::Failed:TaskState::Passed,true,3});
    }
    all.counts.tasks=all.counts.completed=2001;
    all.counts.passed=2000;
    all.counts.unpassed=1;
    const auto dir="run-"+all.request.runId;
    const auto final=all.tasks.last().pair;
    const auto logRel=dir+"/sim_tc_add_smoke_2001.log";
    const auto waveKey=dir+"/tc_add_smoke/2001";
    const auto waveRel=dir+"/wave_tc_add_smoke_2001.usdb";
    const QByteArray evidence("[SVUT_PROBE] exact sample only for this pair\n");
    const QByteArray wave("wave fixture\n");
    const QByteArray db("design fixture\n");
    CHECK(QDir().mkpath(root+"/sim/log/"+dir) && QDir().mkpath(root+"/sim/wave/"+dir));
    CHECK(write(root+"/sim/log/"+logRel,evidence) && write(root+"/sim/wave/"+waveRel,wave));
    CHECK(write(root+"/sim/design.db",db));
    large.proof.directory=dir;
    large.proof.logs.insert(logRel,QCryptographicHash::hash(evidence,QCryptographicHash::Sha256));
    large.proof.waves.insert(waveKey,QCryptographicHash::hash(wave,QCryptographicHash::Sha256));
    large.proof.database=QString::fromLatin1(digest("design.db\n"+QString::fromLatin1(
        QCryptographicHash::hash(db,QCryptographicHash::Sha256).toHex())).toHex());
    CHECK(persistRunHistory(root,large));
    CHECK(write(loc+"/zzz-broken.json","{malformed"));
    {
        QFile oversize(loc+"/zzz-oversize.json");
        CHECK(oversize.open(QIODevice::WriteOnly) && oversize.resize(8*1024*1024+1));
    }
    const auto page=readRunHistory(root);
    CHECK(page.total==33 && page.entries.size()==32 && page.skipped==2 &&
          page.skipReasons.join(" ").contains("JSON") && page.skipReasons.join(" ").contains("大小"));
    const auto older=readRunHistory(root,64);
    CHECK(older.entries.size()==33 && older.entries.last().summary.request.runId=="legacy-single");
    CHECK(read(old)==original && read(oldReg)==aggregate && readRunHistory(other).total==0);
    const auto e=page.entries.first();
    CHECK(e.summary.request.runId==runId(31) && e.summary.counts.tasks==2001 &&
          e.summary.recordedCounts&&e.summary.recordedCounts->passed==2000&&e.summary.recordedCounts->unpassed==1&&
          e.summary.counts.passed==0&&e.summary.counts.unpassed==2001&&
          e.summary.tasks.first().recordedState==TaskState::Passed&&e.summary.tasks.first().state==TaskState::Unchecked&&
          e.summary.tasks.size()==2001 && e.summary.tasks.last().pair==final &&
          e.summary.tasks.last().state==TaskState::Failed);
    const auto passed=older.entries[older.entries.size()-6].summary;
    const auto timeout=older.entries[older.entries.size()-3].summary;
    const auto unknown=older.entries[older.entries.size()-4].summary;
    const auto unchecked=older.entries[older.entries.size()-5].summary;
    CHECK(passed.recordedCounts&&passed.recordedCounts->passed==1&&passed.counts.passed==0&&
          passed.tasks.first().recordedState==TaskState::Passed&&passed.tasks.first().state==TaskState::Unchecked&&
          timeout.tasks.first().state==TaskState::Timeout &&
          unknown.tasks.first().state==TaskState::Unknown && unknown.tasks.first().pair.second.isEmpty() &&
          unknown.counts.unknown==1 && !unknown.counts.collected &&
          unchecked.tasks.first().state==TaskState::Unchecked && unchecked.counts.unpassed==1);
    const auto proof=verifyHistoryEvidence(root,e,final,true);
    CHECK(proof.bytes==evidence && !proof.logPath.isEmpty() && !proof.wavePath.isEmpty() &&
          proof.logProblem.isEmpty() && proof.waveProblem.isEmpty());
    CHECK(verifyHistoryEvidence(root,e,{"tc_add_smoke","02001"},true).bytes.isEmpty());
    CHECK(verifyHistoryEvidence(other,e,final,true).wavePath.isEmpty());
    CHECK(write(root+"/sim/log/"+logRel,evidence+"changed"));
    CHECK(verifyHistoryEvidence(root,e,final,false).logPath.isEmpty());
    CHECK(write(root+"/sim/log/"+logRel,evidence));
    CHECK(write(root+"/sim/design.db",db+"recompiled"));
    CHECK(verifyHistoryEvidence(root,e,final,true).wavePath.isEmpty());
    auto traversal=e;
    traversal.proof.directory="../log";
    CHECK(verifyHistoryEvidence(root,traversal,final,true).logPath.isEmpty());
#ifndef Q_OS_WIN
    const auto outside=fixture.filePath("unscoped.log");
    CHECK(write(outside,evidence) && QFile::remove(root+"/sim/log/"+logRel) &&
          QFile::link(outside,root+"/sim/log/"+logRel));
    CHECK(verifyHistoryEvidence(root,e,final).logPath.isEmpty());
    CHECK(QFile::remove(root+"/sim/log/"+logRel) && write(root+"/sim/log/"+logRel,evidence));
#endif

    // Occupy the expected directory with a regular file. This deterministic
    // failure does not rely on chmod (root or Windows could still write).
    const auto stash=loc+"-temporary";
    CHECK(QDir().rename(loc,stash) && write(loc,"occupied"));
    auto held=single(32);
    CHECK(!persistRunHistory(root,held));
    CHECK(!persistRunHistory(root,single(30))); // same existing disk ID
    CHECK(readRunHistory(root).entries.first().sessionOnly);
    CHECK(QFile::remove(loc) && QDir().rename(stash,loc));
    const auto merged=readRunHistory(root,64);
    CHECK(merged.total==34 && merged.entries.size()==34 && merged.entries.first().sessionOnly &&
          merged.entries.first().summary.request.runId==runId(32));
    CHECK(std::count_if(merged.entries.cbegin(),merged.entries.cend(),[](const auto& row){
          return row.summary.request.runId==runId(30);})==1);
    CHECK(readRunHistory(other).total==0 && read(old)==original);
    const auto diskFiles=QDir(loc).entryList({"*"+runId(31)+".json"},QDir::Files);
    const auto otherHistory=historyPath(other);
    CHECK(diskFiles.size()==1 && QDir().mkpath(otherHistory) &&
          QFile::copy(loc+"/"+diskFiles.first(),otherHistory+"/copied-v2.json"));
    const auto rejected=readRunHistory(other);
    CHECK(rejected.total==0 && rejected.skipped==1 && rejected.skipReasons.join(" ").contains("其他工程"));
    // D10 full VCD proof is independent of the sampled legacy waveform
    // fingerprint. Original task/path/zero-padded seed and full digest must survive
    // the actual v2 history serializer; an absent proof must never be promoted.
    auto vcd=single(33);
    const auto vp=vcd.summary.tasks.first().pair;
    vcd.proof.directory="run-"+vcd.summary.request.runId;
    const auto vrel=vcd.proof.directory+"/wave_"+vp.first+"_"+vp.second+".vcd";
    const auto vpath=QFileInfo(root).canonicalFilePath()+"/sim/wave/"+vrel;
    const auto vLog=vcd.proof.directory+"/sim_"+vp.first+"_"+vp.second+".log";
    CHECK(QDir().mkpath(QFileInfo(vpath).absolutePath()));
    CHECK(QDir().mkpath(root+"/sim/log/"+vcd.proof.directory));
    const QByteArray vcdBytes="$timescale 1 ns $end\n$enddefinitions $end\n#0\n";
    CHECK(write(vpath,vcdBytes)&&write(root+"/sim/log/"+vLog,"original event bytes"));
    const auto exactDigest=QCryptographicHash::hash(vcdBytes,QCryptographicHash::Sha256);
    CHECK(captureFullVcdDigest(root,vcd.proof.directory,vp,1024)==exactDigest);
    CHECK(captureFullVcdDigest(root,vcd.proof.directory,vp,4).isEmpty());
    CHECK(captureFullVcdDigest(root,"../wave",vp,1024).isEmpty());
    CHECK(captureFullVcdDigest(root,vcd.proof.directory,{vp.first,"102"},1024).isEmpty());
    vcd.proof.logs.insert(vLog,digest("original event bytes"));
    vcd.proof.waves.insert(vcd.proof.directory+"/"+vp.first+"/"+vp.second,exactDigest);
    CHECK(historyVcdPath(root,vcd,vp).isEmpty()); // sampled/legacy proof never enough
    vcd.proof.fullVcds.insert(vrel,exactDigest);
    CHECK(persistRunHistory(root,vcd));
    const auto vloaded=readRunHistory(root,64).entries.first();
    CHECK(vloaded.summary.request.runId==vcd.summary.request.runId);
    CHECK(vloaded.proof.fullVcds.value(vrel)==exactDigest);
    CHECK(historyVcdPath(root,vloaded,vp)==vpath);
    CHECK(historyVcdPath(root,vloaded,{vp.first,"102"}).isEmpty());
    CHECK(historyVcdPath(other,vloaded,vp).isEmpty());
    auto noLog=vloaded;noLog.proof.logs.clear();
    CHECK(historyVcdPath(root,noLog,vp).isEmpty());
    // The UI's worker rehashes exact bytes against the pinned digest; ensure
    // capture is content based and not indiscriminately returning a prior digest.
    CHECK(write(vpath,vcdBytes+"#1\n"));
    CHECK(captureFullVcdDigest(root,vcd.proof.directory,vp,1024)!=exactDigest);
#ifndef Q_OS_WIN
    CHECK(QFile::remove(vpath)&&QFile::link(outside,vpath));
    CHECK(captureFullVcdDigest(root,vcd.proof.directory,vp,1024).isEmpty());
    CHECK(historyVcdPath(root,vloaded,vp).isEmpty());
#endif
    // New explicit policy history: original smoke stays separate from
    // currently checked evidence; a selected task must re-audit exact raw.
    const auto policyRoot=fixture.filePath("on03-policy-history");
    auto marked=single(34,TaskState::SmokePassed);
    auto& ps=marked.summary;
    ps.request.kind=RunKind::Regression;
    ps.request.target="regress";
    ps.request.regressionPolicy=svut::sim::RegressionPolicy::AllowSmoke;
    ps.counts.tasks=ps.counts.completed=ps.counts.unpassed=ps.counts.smokePassed=1;
    ps.counts.passed=0;ps.counts.collected=true;
    marked.proof.directory="run-"+ps.request.runId;
    const auto pair=ps.tasks.front().pair;
    const auto folder=policyRoot+"/sim/log/"+marked.proof.directory;
    const auto name="sim_"+pair.first+"_"+pair.second+".log";
    const QByteArray smokeRaw("[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1\n"
        "[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD=result_o REQUIRED=12 CHECKED=12 MISSED=0 UNKNOWN=0 DIFF=0 UNREACHED=0 WAIVED=0 MASK=1fff REASON=-\n"
        "[SVUT_OBLIGATIONS_END_V1] COUNT=1\n"
        "[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1\n[TB_TOP] SIMULATION PASS\n");
    CHECK(QDir().mkpath(folder)&&write(folder+"/"+name,smokeRaw));
    const auto rawDigest=QCryptographicHash::hash(smokeRaw,QCryptographicHash::Sha256);
    marked.proof.logs[marked.proof.directory+"/"+name]=rawDigest;
    svut::judge::Context context;context.expected_event_run=ps.request.runId.toStdString();
    auto observed=svut::judge::capture_task(svut::sv::path_from_utf8(folder.toStdString()),pair.first.toStdString(),
        pair.second.toStdString(),context,rawDigest.toHex().toStdString());
    CHECK(observed.smoke_pass()&&!observed.formal_pass());
    ps.tasks.front().judgment=observed;
    CHECK(ps.regressionAccepted());
    CHECK(persistRunHistory(policyRoot,marked));
    const auto policyOriginal=historyRecordPath(policyRoot,ps.request.runId);
    const auto policyBytes=read(policyOriginal);
    const auto loadedPolicy=readRunHistory(policyRoot).entries.first();
    const auto& stored=loadedPolicy.summary;
    CHECK(stored.historical&&!stored.regressionAccepted()&&stored.request.regressionPolicy==ps.request.regressionPolicy&&
        stored.recordedCounts&&stored.recordedCounts->smokePassed==1&&stored.counts.smokePassed==0&&
        stored.tasks.front().recordedState==TaskState::SmokePassed&&stored.tasks.front().state==TaskState::Unchecked);
    const auto originalManifest=triageHistoryManifest(loadedPolicy);
    CHECK(originalManifest["regressionPolicy"]=="allow-smoke"&&originalManifest["smokePassed"]==1&&
        originalManifest["pairs"][0]["status"]=="SMOKE_PASS");
    const auto actualSelected=revalidateHistoryTask(policyRoot,loadedPolicy,pair);
    CHECK(actualSelected&&actualSelected->smoke_pass()&&!actualSelected->formal_pass());
    CHECK(write(folder+"/"+name,smokeRaw+"modified\n"));
    const auto changed=revalidateHistoryTask(policyRoot,loadedPolicy,pair);
    CHECK(!changed||!changed->smoke_pass());
    CHECK(read(policyOriginal)==policyBytes&&!persistRunHistory(policyRoot,loadedPolicy));
    auto forged=QJsonDocument::fromJson(policyBytes).object();
    forged["runId"]=runId(35);
    forged["passed"]=1;forged["unpassed"]=0;forged["smokePassed"]=0;
    auto forgedPairs=forged["pairs"].toArray();auto first=forgedPairs.first().toObject();
    first["status"]="PASS";forgedPairs[0]=first;forged["pairs"]=forgedPairs;
    CHECK(write(historyPath(policyRoot)+"/forged-policy.json",QJsonDocument(forged).toJson()));
    const auto checkedPolicy=readRunHistory(policyRoot);
    CHECK(checkedPolicy.total==1&&checkedPolicy.skipped==1&&
          checkedPolicy.skipReasons.join(" ").contains("逐任务判定")&&read(policyOriginal)==policyBytes);
    qInfo()<<"legacy v1 unchanged; pagination 32/33; two rejected snapshots; archived tasks 2001;"
              " log and wave proofs scoped; newest write failure merged once beside disk records";
    return 0;
}
