#include "gui/run_history.hpp"
#include "sim/trust_identity.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QMutex>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>
#include <optional>

namespace svut::desktop {
namespace {
constexpr qint64 fileLimit=8*1024*1024;
constexpr qsizetype tasksLimit=10000;
constexpr qsizetype proofLimit=5000;
constexpr qsizetype tailLimit=128*1024;
const QRegularExpression idPattern("^[A-Za-z0-9][A-Za-z0-9_.-]{0,127}$");
const QRegularExpression tcPattern("^[A-Za-z_][A-Za-z0-9_]{0,255}$");
const QRegularExpression seedPattern("^[0-9]+$");
const QRegularExpression directoryPattern(
    "^(?:run|replay)-[a-f0-9]{8}-[a-f0-9]{4}-[a-f0-9]{4}-[a-f0-9]{4}-[a-f0-9]{12}$");
const QRegularExpression hashPattern("^[0-9a-f]{64}$");

QString canonicalProject(const QString& root) {
    const QFileInfo fi(root);
    return root.isEmpty() || !fi.isDir()?QString{}:fi.canonicalFilePath();
}

QString projectKey(const QString& canonical) {
    return QString::fromLatin1(QCryptographicHash::hash(canonical.toUtf8(),QCryptographicHash::Sha256).toHex());
}

QString historyDirectory(const QString& canonical) {
    if (canonical.isEmpty()) return {};
    const auto path=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (path.isEmpty()) return {};
    const QFileInfo base(path);
    const auto normalized=base.exists()?base.canonicalFilePath():QDir::cleanPath(base.absoluteFilePath());
    if (normalized.isEmpty()) return {};
    return normalized+"/runs/"+projectKey(canonical);
}

bool validPair(const RunPair& pair) {
    return pair.first.size()<=256 && pair.second.size()<=20000 &&
           tcPattern.match(pair.first).hasMatch() && seedPattern.match(pair.second).hasMatch();
}

QString kindName(RunKind kind) {
    switch(kind) {
    case RunKind::Single:return "single";
    case RunKind::Regression:return "regression";
    case RunKind::Replay:return "replay";
    case RunKind::Tool:return "tool";
    }
    return {};
}
std::optional<RunKind> kindFrom(const QString& s) {
    if (s=="single") return RunKind::Single;
    if (s=="regression") return RunKind::Regression;
    if (s=="replay") return RunKind::Replay;
    if (s=="tool") return RunKind::Tool;
    return {};
}
RunKind legacyKind(const QString& target) {
    if (target=="regress") return RunKind::Regression;
    if (target=="replay") return RunKind::Replay;
    if (target=="sim" || target=="all") return RunKind::Single;
    return RunKind::Tool;
}
QString stateName(TaskState state) {
    switch(state) {
    case TaskState::Queued:return "QUEUED";
    case TaskState::Started:return "STARTED";
    case TaskState::Passed:return "PASS";
    case TaskState::Failed:return "FAIL";
    case TaskState::Error:return "ERROR";
    case TaskState::Timeout:return "TIMEOUT";
    case TaskState::Unchecked:return "UNCHECKED";
    case TaskState::SmokePassed:return "SMOKE_PASS";
    case TaskState::Stopped:return "STOPPED";
    case TaskState::Cancelled:return "CANCELLED";
    case TaskState::Unknown:return "UNKNOWN";
    case TaskState::Conflict:return "CONFLICT";
    }
    return {};
}
std::optional<TaskState> stateFrom(const QString& s) {
    for (const auto state:{TaskState::Queued,TaskState::Started,TaskState::Passed,TaskState::Failed,
             TaskState::Error,TaskState::Timeout,TaskState::Unchecked,TaskState::SmokePassed,TaskState::Stopped,
             TaskState::Cancelled,TaskState::Unknown,TaskState::Conflict})
        if (s==stateName(state)) return state;
    return {};
}
TaskState legacyState(const QString& s) {
    if (s=="已停止") return TaskState::Stopped;
    if (s=="已取消") return TaskState::Cancelled;
    const auto state=stateFrom(s).value_or(TaskState::Unknown);
    return state==TaskState::Queued || state==TaskState::Started?TaskState::Unknown:state;
}

RunCounts countRows(const QList<RunTask>& tasks) {
    RunCounts count;
    count.tasks=static_cast<int>(tasks.size());
    for (const auto& item:tasks) {
        switch(item.state) {
        case TaskState::Passed:   ++count.passed;++count.completed; break;
        case TaskState::Failed:
        case TaskState::Error:
        case TaskState::Timeout:
        case TaskState::Unchecked:
        case TaskState::SmokePassed:++count.unpassed;++count.completed; break;
        case TaskState::Stopped:  ++count.stopped; break;
        case TaskState::Cancelled:++count.cancelled; break;
        case TaskState::Started:  ++count.running; break;
        case TaskState::Queued:   ++count.queued; break;
        case TaskState::Conflict:
        case TaskState::Unknown:  ++count.unknown; break;
        }
        adjustDetailedRunCounts(count,item.state,1);
    }
    return count;
}

QString taskLog(const QString& dir,const RunPair& p) {
    return dir+"/sim_"+p.first+"_"+p.second+".log";
}
QString taskWaveKey(const QString& dir,const RunPair& p) {
    return dir+"/"+p.first+"/"+p.second;
}
QString taskWaveFile(const QString& dir,const RunPair& p) {
    return dir+"/wave_"+p.first+"_"+p.second+".usdb";
}
bool validDirectory(const RunRequest& request,const QString& dir) {
    if (!directoryPattern.match(dir).hasMatch()) return false;
    if (request.kind==RunKind::Replay) return dir.startsWith("replay-");
    return request.kind!=RunKind::Tool && dir=="run-"+request.runId;
}
QString bounded(const QJsonObject& object,const char* key,qsizetype max=4096) {
    return object.value(QLatin1String(key)).toString().left(max);
}

struct SessionHistory {
    QMutex mutex;
    QHash<QString,QList<RunHistoryEntry>> projects;
    QStringList rootOrder;
    QHash<QString,int> evicted;
};
SessionHistory& sessionHistory() {static SessionHistory cache;return cache;}
void keepSession(const QString& root,const RunHistoryEntry& entry,bool saved) {
    auto& cache=sessionHistory();
    QMutexLocker lock(&cache.mutex);
    cache.rootOrder.removeAll(root);
    auto& entries=cache.projects[root];
    entries.removeIf([&](const auto& e){return e.summary.request.runId==entry.summary.request.runId;});
    if (!saved) {
        auto copy=entry;
        copy.sessionOnly=true;
        entries.prepend(std::move(copy));
        if (entries.size()>32) {
            cache.evicted[root]+=int(entries.size()-32);
            entries.resize(32);
        }
        // Budget real task rows across the latest unpersisted records.
        qsizetype total=0;
        for (qsizetype i=0;i<entries.size();++i) {
            total+=entries.at(i).summary.tasks.size();
            if (total<=32000) continue;
            cache.evicted[root]+=int(entries.size()-i);
            entries.resize(i);
            break;
        }
    }
    if (entries.isEmpty()) cache.projects.remove(root);
    else cache.rootOrder.prepend(root);
    while (cache.rootOrder.size()>8) {
        const auto dropped=cache.rootOrder.takeLast();
        cache.evicted[dropped]+=int(cache.projects.take(dropped).size());
    }
}

QJsonObject proofMap(const QHash<QString,QByteArray>& map) {
    QJsonObject doc;
    for (auto it=map.cbegin();it!=map.cend();++it)
        if (it.value().size()==32) doc.insert(it.key(),QString::fromLatin1(it.value().toHex()));
    return doc;
}

QJsonObject serialize(const RunHistoryEntry& e) {
    const auto& s=e.summary;
    const auto& r=s.request;
    const auto& c=s.recordedCounts?*s.recordedCounts:s.counts;
    QJsonArray pairs;
    // Serialize original claims for history/triage, not the effective cap.
    // New runs have no recorded fields and serialize their actual judgment.
    auto jsonValue=[](const std::optional<nlohmann::json>& recorded,const std::optional<judge::Outcome>& actual){
        if(recorded)return QJsonValue(QJsonDocument::fromJson(QByteArray::fromStdString(recorded->dump())).object());
        if(actual)return QJsonValue(QJsonDocument::fromJson(QByteArray::fromStdString(actual->original_json())).object());
        return QJsonValue();
    };
    for (const auto& p:s.tasks) {
        QJsonObject item{{"testcase",p.pair.first},{"seed",p.pair.second},{"status",stateName(p.recordedState.value_or(p.state))},
                         {"started",p.started},{"evidenceSources",int(p.evidenceSources)}};
        if(p.recordedJudgment||p.judgment) item["judgment"]=jsonValue(p.recordedJudgment,p.judgment);
        pairs.append(item);
    }
    const auto dir=e.proof.directory;
    QJsonObject object={{"version",2},{"runId",r.runId},{"kind",kindName(r.kind)},{"target",r.target},{"projectKey",e.projectKey},
        {"parentRun",r.parentRun},{"at",e.at},{"state",e.state},{"command",e.command},
        {"testcase",r.testcase},{"seed",r.seed},{"transactions",r.transactions},
        {"requestedJobs",r.requestedJobs},{"effectiveJobs",r.effectiveJobs},
        {"authoritativeEvents",r.authoritativeEvents},{"elapsedMs",s.elapsedMs},{"exitCode",e.exitCode},
        {"processDisposition",int(s.process)},{"reason",s.reason},
        {"judgment",jsonValue(s.recordedJudgment,s.judgment)},
        {"applicable",c.applicable},{"collected",c.collected},
        {"total",c.tasks},{"completed",c.completed},{"passed",c.passed},{"unpassed",c.unpassed},
        {"stopped",c.stopped},{"cancelled",c.cancelled},{"unknown",c.unknown},
        {"running",c.running},{"queued",c.queued},{"pairs",pairs},
        {"revision",e.revision},{"evidenceRevision",e.evidenceRevision},{"sourceRevision",e.source.state},
        {"sourceFingerprint",e.source.inputs},{"sourceMake",e.source.make},
        {"sourceOptions",e.source.options},{"sourceProfile",e.source.profile},{"sourceProblem",e.source.problem},
        {"retryMode",e.retryMode},{"retryDifference",e.retryDifference},
        {"logSubdirectory",dir.startsWith("run-")?dir:QString{}},
        {"replaySubdirectory",dir.startsWith("replay-")?dir:QString{}},
        {"logFingerprints",proofMap(e.proof.logs)},{"waveFingerprints",proofMap(e.proof.waves)},
        {"databaseFingerprint",e.proof.database},{"tail",e.tail.right(tailLimit)}};
    if(!e.proof.fullVcds.isEmpty()) object["fullVcdFingerprints"]=proofMap(e.proof.fullVcds);
    QJsonObject jumpSources;
    for(auto it=e.proof.waveJumpSources.cbegin();it!=e.proof.waveJumpSources.cend();++it) {
        const auto bytes=QByteArray::fromStdString(it.value().dump());
        if(bytes.size()<=4096 && e.proof.logs.value(it.key()).size()==32)
            jumpSources.insert(it.key(),QJsonDocument::fromJson(bytes).object());
    }
    if(r.regressionPolicy) {
        const auto key=sim::regression_policy_key(*r.regressionPolicy);
        object["regressionPolicy"]=QString::fromLatin1(key.data(),qsizetype(key.size()));
        // Keep original counts for persisted history. Derive detail from
        // exact recorded rows so legacy/manual test snapshots cannot invent
        // a six-bin split for an aggregate-only historical result.
        auto detailed=s.tasks;
        for(auto& task:detailed)if(task.recordedState)task.state=*task.recordedState;
        const auto bins=countRows(detailed);
        object["smokePassed"]=bins.smokePassed;
        object["failed"]=bins.failed;
        object["errored"]=bins.errored;
        object["timedOut"]=bins.timedOut;
        object["unchecked"]=bins.unchecked;
    }
    if(!jumpSources.isEmpty()) object["waveJumpSources"]=jumpSources;
    if(trust::valid_run(e.trustIdentity,r.runId.toStdString()))
        object["trustIdentity"]=QJsonDocument::fromJson(QByteArray::fromStdString(e.trustIdentity.dump())).object();
    return object;
}

void copyProof(const QJsonObject& doc,RunHistoryEntry& result,int version) {
    const auto& r=result.summary.request;
    const auto dir=bounded(doc,r.kind==RunKind::Replay?"replaySubdirectory":"logSubdirectory",80);
    if (!validDirectory(r,dir)) return;
    result.proof.directory=dir;
    const auto logs=doc.value("logFingerprints").toObject();
    const auto waves=doc.value("waveFingerprints").toObject();
    const auto fullVcds=doc.value("fullVcdFingerprints").toObject();
    const auto jumpSources=doc.value("waveJumpSources").toObject();
    const auto db=bounded(doc,"databaseFingerprint",65);
    if (version==2 && hashPattern.match(db).hasMatch()) result.proof.database=db;
    const auto copy=[](const QJsonObject& values,QHash<QString,QByteArray>& to,const QString& key){
        const auto hash=values.value(key).toString();
        if (to.size()<proofLimit && hashPattern.match(hash).hasMatch())
            to.insert(key,QByteArray::fromHex(hash.toLatin1()));
    };
    for (const auto& t:result.summary.tasks) {
        if (!validPair(t.pair)) continue;
        copy(logs,result.proof.logs,taskLog(dir,t.pair));
        if (version==2) {
            copy(waves,result.proof.waves,taskWaveKey(dir,t.pair));
            const auto logKey=taskLog(dir,t.pair);
            if(result.proof.logs.value(logKey).size()==32) {
                copy(fullVcds,result.proof.fullVcds,scopedVcdRelative(dir,t.pair));
                const auto src=jumpSources.value(logKey);
                if(src.isObject() && result.proof.waveJumpSources.size()<proofLimit) {
                    const auto bytes=QJsonDocument(src.toObject()).toJson(QJsonDocument::Compact);
                    if(bytes.size()<=4096) {
                        auto j=nlohmann::json::parse(bytes.constData(),bytes.constData()+bytes.size(),nullptr,false);
                        if(j.is_object())result.proof.waveJumpSources.insert(logKey,std::move(j));
                    }
                }
            }
        }
    }
}

std::optional<RunHistoryEntry> decode(const QJsonObject& doc,QString& error) {
    const int version=doc.value("version").toInt();
    if (version!=1 && version!=2) {error="版本不支持";return {};}
    RunHistoryEntry e;
    auto& s=e.summary;
    auto& r=s.request;
    r.runId=bounded(doc,"runId",129);
    if (!idPattern.match(r.runId).hasMatch()) {error="运行编号缺失或不合法";return {};}
    r.parentRun=bounded(doc,"parentRun",129);
    if (!idPattern.match(r.parentRun).hasMatch() || r.parentRun==r.runId) r.parentRun.clear();
    r.target=bounded(doc,"target",64);
    const auto kind=version==1?std::optional<RunKind>(legacyKind(r.target)):kindFrom(bounded(doc,"kind",32));
    if (!kind) {error="运行类型不合法";return {};}
    r.kind=*kind;
    if(doc.contains("regressionPolicy")){
        if(r.kind!=RunKind::Regression||!doc.value("regressionPolicy").isString()){
            error="回归判定策略不合法";return {};
        }
        r.regressionPolicy=sim::parse_regression_policy(doc.value("regressionPolicy").toString().toStdString());
        if(!r.regressionPolicy){error="回归判定策略不合法";return {};}
    }
    r.testcase=bounded(doc,"testcase",20000);
    r.seed=bounded(doc,"seed",20000);
    r.transactions=bounded(doc,"transactions",32);
    r.requestedJobs=qBound(0,doc.value("requestedJobs").toInt(),64);
    r.effectiveJobs=qBound(0,doc.value("effectiveJobs").toInt(),r.requestedJobs);
    r.authoritativeEvents=doc.value("authoritativeEvents").toBool();
    e.at=bounded(doc,"at",64);
    e.projectKey=bounded(doc,"projectKey",65);
    e.state=bounded(doc,"state",1024);
    e.command=bounded(doc,"command",32*1024);
    e.tail=doc.value("tail").toString().right(tailLimit);
    e.revision=bounded(doc,"revision",256);
    e.evidenceRevision=bounded(doc,"evidenceRevision",256);
    e.source.state=bounded(doc,"sourceRevision",256);
    e.source.inputs=bounded(doc,"sourceFingerprint",256);
    e.source.make=bounded(doc,"sourceMake",256);
    e.source.options=bounded(doc,"sourceOptions",256);
    e.source.profile=bounded(doc,"sourceProfile",32);
    e.source.problem=bounded(doc,"sourceProblem",256);
    // Missing, malformed or future U04 proof never upgrades historical applicability.
    if(doc.value("trustIdentity").isObject())try{
        auto proof=nlohmann::json::parse(QJsonDocument(doc["trustIdentity"].toObject()).toJson(QJsonDocument::Compact).toStdString());
        if(trust::valid_run(proof,r.runId.toStdString()))e.trustIdentity=std::move(proof);
    }catch(...){}
    e.retryMode=bounded(doc,"retryMode",32);
    e.retryDifference=bounded(doc,"retryDifference",512);
    e.exitCode=doc.value("exitCode").toInt(-1);
    s.reason=bounded(doc,"reason",2048);
    s.elapsedMs=qMax<qint64>(0,doc.value("elapsedMs").toInteger());
    const auto pairs=doc.value("pairs").toArray();
    if (pairs.size()>tasksLimit) {error="任务清单超限";return {};}
    QHash<RunPair,qsizetype> index;
    bool duplicateLegacyPair=false;
    if (r.kind!=RunKind::Tool && (version==2 || r.kind==RunKind::Regression)) {
        for (const auto& value:pairs) {
            const auto o=value.toObject();
            const RunPair pair{o.value("testcase").toString(),o.value("seed").toString()};
            const bool unknownSingleSeed=version==2 && r.kind==RunKind::Single && pair.second.isEmpty() &&
                                         pair.first==r.testcase && r.seed.isEmpty() &&
                                         tcPattern.match(pair.first).hasMatch();
            if (!validPair(pair) && !unknownSingleSeed) {error="任务身份不合法";return {};}
            const auto state=version==1?std::optional<TaskState>(legacyState(bounded(o,"status",96))):
                                       stateFrom(bounded(o,"status",32));
            if (!state) {error="任务状态不合法";return {};}
            const auto present=index.constFind(pair);
            if (present!=index.cend()) {
                if (version==2) {error="任务身份重复";return {};}
                duplicateLegacyPair=true;
                auto& earlier=s.tasks[present.value()];
                if (earlier.state!=*state) earlier.state=TaskState::Conflict;
                continue;
            }
            index.insert(pair,s.tasks.size());
            s.tasks.append({pair,*state,version==2?o.value("started").toBool():*state==TaskState::Stopped,
                static_cast<quint8>(version==2?qBound(0,o.value("evidenceSources").toInt(),255):0),{}});
            if(o.value("judgment").isObject()) {
                try {
                    const auto raw=QJsonDocument(o.value("judgment").toObject()).toJson(QJsonDocument::Compact);
                    auto original=nlohmann::json::parse(raw.constData(),raw.constData()+raw.size());
                    s.tasks.last().judgment=judge::outcome_from_json(original);
                    s.tasks.last().recordedJudgment=std::move(original);
                } catch(const std::exception&) {error="任务判定证据不一致";return {};}
            }
            if(r.regressionPolicy&&(*state==TaskState::Passed||*state==TaskState::SmokePassed)){
                const auto& archived=s.tasks.last().recordedJudgment;
                // A v3 positive row must include its corresponding original
                // machine judgment; a self-consistent count alone is not even
                // a valid declared historical positive outcome.
                if(!archived||archived->value("status","")!=stateName(*state).toStdString()){
                    error="回归通过记录与逐任务判定不一致";return {};
                }
            }
            r.pairs.append(pair);
        }
    } else if (version==1 && (r.kind==RunKind::Single || r.kind==RunKind::Replay) &&
        r.testcase.compare("all",Qt::CaseInsensitive)!=0 && tcPattern.match(r.testcase).hasMatch()) {
        // Older singles/replays used top-level identity. Old child rows can
        // accidentally contain their parent's pairs, so do not import them.
        const RunPair pair{r.testcase,seedPattern.match(r.seed).hasMatch()?r.seed:QString{}};
        s.tasks.append({pair,TaskState::Unknown,false,0,{}});
        r.pairs.append(pair);
    }
    if(doc.value("judgment").isObject()) {
        try {
            const auto raw=QJsonDocument(doc.value("judgment").toObject()).toJson(QJsonDocument::Compact);
            auto original=nlohmann::json::parse(raw.constData(),raw.constData()+raw.size());
            s.judgment=judge::outcome_from_json(original);
            s.recordedJudgment=std::move(original);
        } catch(const std::exception&) {error="运行判定证据不一致";return {};}
    }
    s.counts=countRows(s.tasks);
    auto& c=s.counts;
    c.applicable=r.kind!=RunKind::Tool;
    c.collected=version==2?doc.value("collected").toBool():false;
    if (version==2) {
        const auto disposition=doc.value("processDisposition").toInt(-1);
        if (disposition>=int(ProcessDisposition::Pending) && disposition<=int(ProcessDisposition::CompileFailed)) s.process=static_cast<ProcessDisposition>(disposition);
        if (r.kind==RunKind::Tool && !pairs.isEmpty()) {error="工具记录包含任务";return {};}
        if (doc.value("total").toInt(-1)!=c.tasks || doc.value("completed").toInt(-1)!=c.completed ||
            doc.value("passed").toInt(-1)!=c.passed || doc.value("unpassed").toInt(-1)!=c.unpassed ||
            doc.value("stopped").toInt(-1)!=c.stopped || doc.value("cancelled").toInt(-1)!=c.cancelled ||
            doc.value("unknown").toInt(-1)!=c.unknown || doc.value("running").toInt(-1)!=c.running ||
            doc.value("queued").toInt(-1)!=c.queued) {
            error="摘要与任务明细不一致";
            return {};
        }
    } else if (r.kind==RunKind::Regression) {
        const int total=doc.value("total").toInt(-1),completed=doc.value("completed").toInt(-1),
                  passed=doc.value("passed").toInt(-1);
        const int missing=total-c.tasks;
        const bool valid=!duplicateLegacyPair && total>0 && total<=tasksLimit && missing>=0 && passed>=0 &&
            completed>=passed && completed<=total && passed>=c.passed &&
            completed-passed>=c.unpassed && (completed-c.completed<=missing) &&
            completed+c.stopped+c.cancelled<=total &&
            std::none_of(s.tasks.cbegin(),s.tasks.cend(),[](const auto& row){return row.state==TaskState::Conflict;});
        if (valid) {
            c.tasks=total;
            c.completed=completed;
            c.passed=passed;
            c.unpassed=completed-passed;
            c.unknown=total-completed-c.stopped-c.cancelled;
            c.collected=true;
        } else {
            c.collected=c.completed || c.stopped || c.cancelled;
            if (duplicateLegacyPair || total>0)
                s.reason="旧快照汇总与明细不一致，仅保留可核对的各项结果。";
        }
    }
    if(r.regressionPolicy&&(doc.value("smokePassed").toInt(-1)!=c.smokePassed||
        doc.value("failed").toInt(-1)!=c.failed||doc.value("errored").toInt(-1)!=c.errored||
        doc.value("timedOut").toInt(-1)!=c.timedOut||doc.value("unchecked").toInt(-1)!=c.unchecked)){
        error="六类回归摘要与任务明细不一致";return {};
    }
    copyProof(doc,e,version);
    s.historical=true;
    s.recordedCounts=c;
    // The writable history provides original labels, never live authority.
    // Defer expensive raw-log revalidation to the selected task or explicit
    // grouped audit. This keeps D08 history browsing bounded for 10k rows.
    for(auto& task:s.tasks){
        task.recordedState=task.state;
        if(task.judgment&&!task.recordedJudgment)
            task.recordedJudgment=nlohmann::json::parse(task.judgment->original_json());
        if(task.state==TaskState::Passed || task.state==TaskState::SmokePassed){
            const auto old=task.state;
            if(old==TaskState::Passed){--c.passed;++c.unpassed;}
            adjustDetailedRunCounts(c,old,-1);
            task.state=TaskState::Unchecked;
            adjustDetailedRunCounts(c,task.state,1);
        }
    }
    // Legacy aggregate-only PASS has no original row/raw proof whatsoever.
    if(c.passed>0){c.unchecked+=c.passed;c.unpassed+=c.passed;c.passed=0;}
    return e;
}

std::optional<QByteArray> exactFile(const QString& expected,qint64 limit) {
    const QFileInfo before(expected);
    if (!before.isFile() || before.canonicalFilePath()!=expected || before.size()<=0 || before.size()>limit) return {};
    QFile file(expected);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto bytes=file.read(before.size()+1);
    const QFileInfo after(expected);
    if (bytes.size()!=before.size() || file.error()!=QFile::NoError || after.size()!=before.size() ||
        after.lastModified()!=before.lastModified() || after.canonicalFilePath()!=expected) return {};
    return bytes;
}

constexpr qint64 maxFullWaveHashBytes=64*1024*1024;
constexpr qint64 maxFullDbHashBytes=256*1024*1024;
constexpr int maxFullDbFiles=10000;

QString hashSingleDb(const QDir& base,const QFileInfo& db,qint64& budget,int& fileBudget) {
    QStringList entries;
    if (db.isDir()) {
        QDirIterator it(db.absoluteFilePath(),QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System,
                        QDirIterator::Subdirectories);
        QList<QFileInfo> files;
        qint64 totalSize=0;
        while (it.hasNext()) {
            it.next();
            const auto info=it.fileInfo();
            if (info.isSymLink()) return {};
            if (info.isDir()) continue;
            if (!info.isFile() || info.size()<0) return {};
            if (info.canonicalFilePath()!=info.absoluteFilePath()) return {};
            totalSize+=info.size();
            files.append(info);
        }
        if (files.isEmpty()) return {};
        const bool fullHash=totalSize<=budget && files.size()<=fileBudget;
        if (fullHash) {
            budget-=totalSize;
            fileBudget-=int(files.size());
        }
        entries.reserve(files.size()+1);
        for (const auto& info:files) {
            const auto rel=base.relativeFilePath(info.absoluteFilePath());
            if (fullHash) {
                entries<<rel+'='+QString::fromStdString(
                    svut::sha256_file(sv::path_from_utf8(info.absoluteFilePath().toStdString())));
            } else {
                entries<<QString("meta:%1=%2:%3").arg(rel).arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch());
            }
        }
        entries.sort();
    } else {
        if (db.canonicalFilePath()!=db.absoluteFilePath()) return {};
        if (db.size()<=budget && fileBudget>0) {
            budget-=db.size();
            --fileBudget;
            entries<<QString::fromStdString(svut::sha256_file(sv::path_from_utf8(db.absoluteFilePath().toStdString())));
        } else {
            entries<<QString("meta:%1=%2:%3").arg(db.fileName()).arg(db.size()).arg(db.lastModified().toMSecsSinceEpoch());
        }
    }
    entries.prepend(db.fileName());
    return QString::fromStdString(svut::sha256(entries.join(u'\n').toStdString()));
}
}

QString computeSimDatabaseFingerprint(const QString& simDir) try {
    const QFileInfo simInfo(simDir);
    const auto sim=simInfo.canonicalFilePath();
    if (sim.isEmpty() || !simInfo.isDir()) return {};
    const QDir base(sim);
    const auto list=base.entryInfoList({"*.db","*.ddb"},
                                       QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks,
                                       QDir::Name);
    if (list.isEmpty()) return {};
    qint64 budget=maxFullDbHashBytes;
    int fileBudget=maxFullDbFiles;
    if (list.size()==1) {
        if (list.first().canonicalPath()!=sim) return {};
        return hashSingleDb(base,list.first(),budget,fileBudget);
    }
    QStringList digests;
    digests.reserve(list.size());
    for (const auto& db:list) {
        if (db.canonicalPath()!=sim) return {};
        const auto digest=hashSingleDb(base,db,budget,fileBudget);
        if (digest.isEmpty()) return {};
        digests<<db.fileName()+'='+digest;
    }
    return QString::fromStdString(svut::sha256(digests.join(u'\n').toStdString()));
} catch (const std::exception&) {
    return {};
}

QByteArray computeWaveFingerprint(const QString& wavePath) try {
    const QFileInfo before(wavePath);
    if (!before.exists() || before.isSymLink() || before.canonicalFilePath()!=wavePath) return {};
    if (before.isFile()) {
        const auto sz=before.size();
        const auto ts=before.lastModified();
        if (sz<=0) return {};
        QByteArray digest;
        if (sz<=maxFullWaveHashBytes) {
            const auto hex=svut::sha256_file(sv::path_from_utf8(wavePath.toStdString()));
            digest=QByteArray::fromHex(QByteArray::fromStdString(hex));
        } else {
            QFile file(wavePath);
            if (!file.open(QIODevice::ReadOnly)) return {};
            QCryptographicHash hasher(QCryptographicHash::Sha256);
            hasher.addData(QString("wave-sampled-v1:%1:%2:").arg(sz).arg(ts.toMSecsSinceEpoch()).toUtf8());
            constexpr qint64 chunk=1024*1024;
            const qint64 offsets[3]={0,sz/2-chunk/2,sz-chunk};
            for (qint64 off:offsets) {
                if (!file.seek(qMax<qint64>(0,off))) return {};
                const auto buf=file.read(chunk);
                if (buf.isEmpty()) return {};
                hasher.addData(buf);
            }
            digest=hasher.result();
        }
        const QFileInfo after(wavePath);
        if (!after.isFile() || after.isSymLink() || after.canonicalFilePath()!=wavePath ||
            after.size()!=sz || after.lastModified()!=ts) return {};
        return digest;
    }
    if (before.isDir()) {
        const QDir base(wavePath);
        QDirIterator it(wavePath,QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System,
                        QDirIterator::Subdirectories);
        QList<QFileInfo> files;
        qint64 totalSize=0;
        while (it.hasNext()) {
            it.next();
            const auto info=it.fileInfo();
            if (info.isSymLink()) return {};
            if (info.isDir()) continue;
            if (!info.isFile() || info.size()<0) return {};
            const auto canon=info.canonicalFilePath();
            if (canon.isEmpty() || !canon.startsWith(wavePath+'/')) return {};
            totalSize+=info.size();
            files.append(info);
        }
        if (files.isEmpty()) return {};
        const bool fullHash=totalSize<=maxFullWaveHashBytes && files.size()<=maxFullDbFiles;
        QStringList entries;
        entries.reserve(files.size()+1);
        entries<<QStringLiteral("wave-dir-v1");
        for (const auto& info:files) {
            const auto rel=base.relativeFilePath(info.absoluteFilePath());
            if (fullHash) {
                entries<<rel+'='+QString::fromStdString(
                    svut::sha256_file(sv::path_from_utf8(info.absoluteFilePath().toStdString())));
            } else {
                entries<<QString("meta:%1=%2:%3").arg(rel).arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch());
            }
        }
        std::sort(entries.begin()+1,entries.end());
        return QByteArray::fromHex(QByteArray::fromStdString(svut::sha256(entries.join(u'\n').toStdString())));
    }
    return {};
} catch (const std::exception&) {
    return {};
}

nlohmann::json triageHistoryManifest(const RunHistoryEntry& entry) {
    const auto raw=QJsonDocument(serialize(entry)).toJson(QJsonDocument::Compact);
    return nlohmann::json::parse(raw.constData(),raw.constData()+raw.size());
}

bool persistRunHistory(const QString& root,RunHistoryEntry entry) {
    const auto canonical=canonicalProject(root);
    if (canonical.isEmpty() || entry.summary.historical || !idPattern.match(entry.summary.request.runId).hasMatch()) return false;
    const auto now=QDateTime::currentDateTimeUtc();
    entry.projectKey=projectKey(canonical);
    if (entry.at.isEmpty()) entry.at=now.toString(Qt::ISODateWithMs);
    entry.tail=entry.tail.right(tailLimit);
    const auto location=historyDirectory(canonical);
    bool saved=false;
    const auto parent=QFileInfo(location).absolutePath();
    const auto data=QFileInfo(parent).absolutePath();
    // Validate each known parent before creating descendants; a replaced
    // "runs" symlink must not cause a write outside AppLocalDataLocation.
    if (!location.isEmpty() && QDir().mkpath(data) && QFileInfo(data).canonicalFilePath()==data &&
        (QFileInfo(parent).isDir() || QDir(data).mkdir("runs")) &&
        QFileInfo(parent).canonicalFilePath()==parent &&
        (QFileInfo(location).isDir() || QDir(parent).mkdir(projectKey(canonical))) &&
        QFileInfo(location).canonicalFilePath()==location) {
        const auto base=now.toString("yyyyMMddhhmmsszzz")+"-"+entry.summary.request.runId+".json";
        QSaveFile file(location+"/"+base);
        file.setDirectWriteFallback(false);
        const auto bytes=QJsonDocument(serialize(entry)).toJson(QJsonDocument::Compact);
        const QFileInfo destination(file.fileName());
        if (bytes.size()<=fileLimit && !destination.exists() && !destination.isSymLink() &&
            file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size())
            saved=file.commit();
    }
    keepSession(canonical,entry,saved);
    return saved;
}

QString historyRecordPath(const QString& root,const QString& runId){
    const auto canonical=canonicalProject(root);
    if(canonical.isEmpty()||!idPattern.match(runId).hasMatch())return {};
    const auto location=historyDirectory(canonical);
    if(location.isEmpty()||QFileInfo(location).canonicalFilePath()!=location)return {};
    const auto files=QDir(location).entryInfoList({"*-"+runId+".json"},QDir::Files|QDir::NoDotAndDotDot);
    // Multiple names for one run are ambiguous, even if the stored digest
    // might agree. C04 must not select the newest filename on our behalf.
    if(files.size()!=1)return {};
    const auto& info=files.first();
    if(info.isSymLink()||info.canonicalFilePath()!=info.absoluteFilePath()||info.size()>fileLimit)return {};
    QFile file(info.absoluteFilePath());
    if(!file.open(QIODevice::ReadOnly))return {};
    const auto bytes=file.read(fileLimit+1);
    if(bytes.size()>fileLimit)return {};
    QJsonParseError syntax;const auto doc=QJsonDocument::fromJson(bytes,&syntax);
    if(syntax.error!=QJsonParseError::NoError||!doc.isObject())return {};
    QString why;const auto entry=decode(doc.object(),why);
    if(!entry||entry->summary.request.runId!=runId||entry->projectKey!=projectKey(canonical))return {};
    return info.absoluteFilePath();
}

RunHistoryPage readRunHistory(const QString& root,int limit) {
    RunHistoryPage result;
    const auto canonical=canonicalProject(root);
    if (canonical.isEmpty()) return result;
    limit=qMax(1,limit);
    QSet<QString> ids;
    QMap<QString,int> reasons;
    const auto rejected=[&](const QString& why){++reasons[why];++result.skipped;};
    {
        auto& cache=sessionHistory();
        QMutexLocker lock(&cache.mutex);
        const int evicted=cache.evicted.value(canonical);
        if (evicted>0) {
            result.skipped+=evicted;
            reasons.insert("本次会话中更早的未落盘记录已超过保留上限",evicted);
        }
        const auto held=cache.projects.constFind(canonical);
        if (held!=cache.projects.cend()) for (const auto& entry:held.value()) {
            ids.insert(entry.summary.request.runId);
            ++result.total;
            result.entries.append(entry);
        }
    }
    const auto location=historyDirectory(canonical);
    const QFileInfo dir(location);
    if (!location.isEmpty() && dir.exists()) {
        if (!dir.isDir() || dir.canonicalFilePath()!=location) rejected("记录目录不是受管目录");
        else {
            const auto files=QDir(location).entryInfoList({"*.json"},QDir::Files|QDir::Hidden|QDir::System,
                                                        QDir::Name|QDir::Reversed);
            for (const auto& info:files) {
                if (info.canonicalFilePath()!=info.absoluteFilePath() || !info.isFile()) {
                    rejected("记录路径无效");continue;
                }
                if (info.size()>fileLimit) {rejected("记录大小超限");continue;}
                QFile file(info.absoluteFilePath());
                if (!file.open(QIODevice::ReadOnly)) {rejected("记录不可读");continue;}
                QJsonParseError syntax;
                const auto bytes=file.read(fileLimit+1);
                if (bytes.size()>fileLimit) {rejected("记录大小超限");continue;}
                const auto doc=QJsonDocument::fromJson(bytes,&syntax);
                if (syntax.error!=QJsonParseError::NoError || !doc.isObject()) {rejected("记录 JSON 损坏");continue;}
                QString reason;
                auto entry=decode(doc.object(),reason);
                if (!entry) {rejected(reason);continue;}
                const auto scope=projectKey(canonical);
                if (!entry->projectKey.isEmpty() && entry->projectKey!=scope) {
                    rejected("记录属于其他工程");continue;
                }
                entry->projectKey=scope;
                if (ids.contains(entry->summary.request.runId)) continue;
                ids.insert(entry->summary.request.runId);
                ++result.total;
                // Native records use chronological filenames; the sort below
                // interleaves any in-memory fallback without parsing tail views.
                if (result.entries.size()<limit+32) result.entries.append(std::move(*entry));
            }
        }
    }
    std::stable_sort(result.entries.begin(),result.entries.end(),[](const auto& a,const auto& b){
        const auto left=QDateTime::fromString(a.at,Qt::ISODateWithMs);
        const auto right=QDateTime::fromString(b.at,Qt::ISODateWithMs);
        return left.isValid()!=right.isValid()?left.isValid():left>right;
    });
    if (result.entries.size()>limit) result.entries.resize(limit);
    for (auto it=reasons.cbegin();it!=reasons.cend();++it)
        result.skipReasons<<QString("%1：%2").arg(it.key()).arg(it.value());
    return result;
}

QString scopedVcdRelative(const QString& directory,const RunPair& pair) {
    if(!directoryPattern.match(directory).hasMatch() || !validPair(pair)) return {};
    return directory+"/wave_"+pair.first+"_"+pair.second+".vcd";
}

QString scopedVcdPath(const QString& root,const QString& directory,const RunPair& pair) {
    const auto base=canonicalProject(root), relative=scopedVcdRelative(directory,pair);
    if(base.isEmpty() || relative.isEmpty()) return {};
    const auto path=base+"/sim/wave/"+relative;
    const QFileInfo wave(path);
    return wave.isFile() && !wave.isSymLink() && wave.size()>0 &&
        wave.canonicalFilePath()==path?path:QString{};
}

QByteArray captureFullVcdDigest(const QString& root,const QString& directory,const RunPair& pair,qint64 byteLimit) try {
    const auto path=scopedVcdPath(root,directory,pair);
    if(path.isEmpty()||byteLimit<=0) return {};
    const QFileInfo before(path);
    const auto size=before.size();
    const auto time=before.lastModified();
    if(size<=0||size>byteLimit) return {};
    // Read exactly the observed bytes, never chase a file that is growing
    // during finalization. A changed/oversize producer remains unverified.
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 remaining=size;
    while(remaining>0) {
        const auto chunk=file.read(qMin<qint64>(remaining,1024*1024));
        if(chunk.isEmpty()) return {};
        hash.addData(chunk);
        remaining-=chunk.size();
    }
    if(!file.atEnd() && !file.read(1).isEmpty()) return {};
    const auto digest=hash.result();
    const QFileInfo after(path);
    if(digest.size()!=32 || scopedVcdPath(root,directory,pair)!=path ||
       after.size()!=size || after.lastModified()!=time) return {};
    return digest;
} catch(const std::exception&) { return {}; }

QString historyVcdPath(const QString& root,const RunHistoryEntry& e,const RunPair& pair) {
    if(historyEventLogPath(root,e,pair).isEmpty() ||
       e.proof.logs.value(taskLog(e.proof.directory,pair)).size()!=32 ||
       e.proof.fullVcds.value(scopedVcdRelative(e.proof.directory,pair)).size()!=32) return {};
    return scopedVcdPath(root,e.proof.directory,pair);
}

QString historyEventLogPath(const QString& root,const RunHistoryEntry& e,const RunPair& pair) {
    const auto base=canonicalProject(root);
    const auto dir=e.proof.directory;
    if (base.isEmpty() || (!e.projectKey.isEmpty() && e.projectKey!=projectKey(base)) ||
        !validPair(pair) || !validDirectory(e.summary.request,dir) ||
        std::none_of(e.summary.tasks.cbegin(),e.summary.tasks.cend(),[&](const auto& t){return t.pair==pair;}))
        return {};
    const auto path=base+"/sim/log/"+taskLog(dir,pair);
    const QFileInfo info(path);
    return info.isFile() && !info.isSymLink() && info.canonicalFilePath()==path?path:QString();
}

std::optional<judge::Outcome> revalidateHistoryTask(const QString& root,const RunHistoryEntry& entry,
        const RunPair& pair,audit::Result* observed)try{
    const auto task=std::find_if(entry.summary.tasks.cbegin(),entry.summary.tasks.cend(),
        [&](const auto& item){return item.pair==pair;});
    if(task==entry.summary.tasks.cend())return {};
    const auto raw=historyEventLogPath(root,entry,pair);
    const auto expected=entry.proof.logs.value(taskLog(entry.proof.directory,pair));
    if(raw.isEmpty()||expected.size()!=32)return {};
    const auto rawPath=sv::path_from_utf8(raw.toStdString());
    const auto site=formal_authority::load_site();
    judge::Outcome effective;
    audit::Result audit;
    std::string actual;
    if(entry.summary.request.kind==RunKind::Regression){
        effective=judge::read_task(rawPath.parent_path(),pair.first.toStdString(),pair.second.toStdString(),
            entry.summary.request.runId.toStdString(),&actual,nullptr,observed?&audit:nullptr,&site);
        if(task->recordedJudgment&&nlohmann::json::parse(effective.original_json())!=*task->recordedJudgment)
            return {};
    }else{
        if(!task->judgment)return {};
        auto snap=judge::read_log(rawPath);
        actual=snap.digest;
        // Single/replay requires a fresh independently approved actual task
        // binding to become FULL. A stored stream claim cannot mint one.
        effective=judge::evaluate(snap.audit,task->judgment->context);
        if(observed)audit=std::move(snap.audit);
    }
    if(actual!=expected.toHex().toStdString()||
       (effective.formal_pass()&&(!site.available()||!formal_authority::still_current(site))))return {};
    if(observed)*observed=std::move(audit);
    return effective;
}catch(const std::exception&){return {};}

HistoryEvidence verifyHistoryEvidence(const QString& root,const RunHistoryEntry& e,
                                      const RunPair& pair,bool includeWave) {
    HistoryEvidence result;
    const auto base=canonicalProject(root);
    const auto dir=e.proof.directory;
    const auto& req=e.summary.request;
    if (base.isEmpty() || (!e.projectKey.isEmpty() && e.projectKey!=projectKey(base)) ||
        !validPair(pair) || !validDirectory(req,dir) ||
        std::none_of(e.summary.tasks.cbegin(),e.summary.tasks.cend(),[&](const auto& t){return t.pair==pair;})) {
        result.logProblem="缺少此运行、用例与种子对应的隔离日志证据。";
        if (includeWave) result.waveProblem="缺少此任务的隔离波形证据。";
        return result;
    }
    const auto sim=base+"/sim";
    const auto log=taskLog(dir,pair);
    const auto path=sim+"/log/"+log;
    const auto expected=e.proof.logs.value(log);
    if (expected.size()!=32) result.logProblem="原始日志未采集或未留下指纹。";
    else if (QFileInfo(path).isFile() && QFileInfo(path).canonicalFilePath()==path &&
             QFileInfo(path).size()>fileLimit) {
        result.logProblem="原日志较大，文本预览受限；使用事件后台索引核验。";
    } else {
        const auto bytes=exactFile(path,fileLimit);
        const auto got=bytes?QByteArray::fromHex(QByteArray::fromStdString(
            svut::sha256({bytes->constData(),static_cast<size_t>(bytes->size())}))):QByteArray{};
        if (!bytes || got!=expected)
            result.logProblem="原始日志缺失、路径越界或内容已变化。";
        else {result.logPath=path;result.bytes=*bytes;}
    }
    if (includeWave) {
        const auto waveExpected=e.proof.waves.value(taskWaveKey(dir,pair));
        const auto wave=sim+"/wave/"+taskWaveFile(dir,pair);
        if (waveExpected.size()!=32)
            result.waveProblem="波形未采集或未留下可核对的指纹。";
        else {
            const auto waveHash=computeWaveFingerprint(wave);
            const bool dbChecked=e.proof.database.isEmpty() ||
                (hashPattern.match(e.proof.database).hasMatch() &&
                 computeSimDatabaseFingerprint(sim)==e.proof.database);
            if (waveHash!=waveExpected || QFileInfo(sim).canonicalFilePath()!=sim || !dbChecked)
                result.waveProblem="波形路径、文件或配套编译数据库已经变化。";
            else result.wavePath=wave;
        }
    }
    return result;
}
}
