#include "gui/hot_reverify.hpp"
#include "gui/run_history.hpp"
#include "sim/wave_jump.hpp"
#include "gui/trust_hud.hpp"
#include "gui/case_identity.hpp"
#include "gui/workspace_split.hpp"
#include "gui/diagnostics.hpp"
#include "gui/studio.hpp"
#include "gui/table_widths.hpp"
#include "sim/sim.hpp"
#include "sim/cache_explain.hpp"
#include "sim/triage.hpp"
#include "sim/events.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "core/workbench.hpp"
#include <QtConcurrentRun>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <tlhelp32.h>
#endif
#include <QtWidgets>
#include <QStringDecoder>
#include <limits>
#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

namespace svut::desktop {
namespace {
// Stylesheet drop-downs can lose their native indicator on X11.
class Choice final : public QComboBox {
    void paintEvent(QPaintEvent* event) override {
        QComboBox::paintEvent(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(palette().color(QPalette::Text),1.5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        const int x=width()-14,y=height()/2;
        painter.drawPolyline(QPolygon{{x-4,y-2},{x,y+2},{x+4,y-2}});
    }
};

// Compare only editable values, like workbench reconciliation. Never probe
// files or predict a cache hit while the user is choosing a target.
bool sameRows(const QJsonArray& current,const QJsonArray& snapshot) {
    if (current.size()!=snapshot.size()) return false;
    for (qsizetype i=0;i<current.size();++i) {
        if (current[i]==snapshot[i]) continue;
        auto a=current[i].toObject(), b=snapshot[i].toObject();
        a.remove("meta");
        b.remove("meta");
        if (a!=b) return false;
    }
    return true;
}

QString diskNotice(const QJsonObject& gui,const QJsonObject& meta,bool dirty,bool stale) {
    const bool draft=gui["draft"].toBool();
    QStringList parts;
    if (stale) parts<<"读取当前磁盘 SV，外部变化待核对";
    else if (dirty || draft) parts<<"读取回写前的磁盘 SV";
    else parts<<"读取当前磁盘 SV，已同步"<<"以下参数仅用于本次运行";
    if (draft || dirty) parts<<"有修改尚未回写到 SV";
    if (dirty || draft) {
        const auto proto=meta["proto_snapshot"].toObject();
        const auto unknown=meta["proto_unparsed"].toObject();
        QStringList changed,unverified;
        auto compare=[&](QString title,QJsonValue value,QJsonValue base,bool unparsed){
            if (unparsed || base.isUndefined() || value.type()!=base.type()) unverified<<title;
            else if (value.isArray() ? !sameRows(value.toArray(),base.toArray()) : value!=base)
                changed<<title;
        };
        compare("采样",gui["in_cond"],proto["in_cond"],unknown["in_cond"].toBool());
        compare("指令",gui["instrs"],proto["instrs"],unknown["instrs"].toBool());
        compare("激励",gui["stim"],meta["stim_snapshot"],meta["stim_unparsed"].toBool());
        compare("用例与 RM",gui["cases"],meta["cases_snapshot"],false);
        if (!changed.isEmpty()) parts<<"与载入时磁盘 SV 的差异  "+changed.join("、");
        if (!unverified.isEmpty()) parts<<"待核对  "+unverified.join("、");
        else if (changed.isEmpty()) parts<<"与载入时 SV 配置无差异";
    }
    return parts.join("  ·  ")+"。仅运行可信工程。";
}

QString buildNotice(const QString& target,const QString& mode) {
    if (target=="regress")
        return "运行时判定  ·  由 make regress 先执行 comp，源码、编译选项与产物均未变化时自动复用编译结果，否则重新编译。";
    if (target!="sim" && target!="all") return {};
    if (mode=="normal")
        return "运行时判定  ·  默认工程由原生编译规则核对完整编译依赖和执行产物；匹配则复用。自定义规则保持原始执行流程。";
    return "运行时判定  ·  由 make all 的编译规则决定。默认工程在输入、调试/覆盖率选项与数据库均未变化时复用，否则重新编译。";
}

struct Build {
    std::string inputs, binary;
    bool wantWave=false, wantCov=false;
    bool artifactsReady=false;
    bool stampValid=false;
    bool supportsSkipComp=false;
    QString mode;
    QString regressTop, regressFailPattern;
    QString cachePreview;
    std::string key() const {
        return inputs.empty() || binary.empty() ? std::string{} : inputs+binary;
    }
};

svut::sim::Args parseShellWords(const QString& line) {
    svut::sim::Args out;
    QString cur;
    bool inToken=false;
    QChar quote;
    for (int i=0;i<line.size();++i) {
        const QChar c=line[i];
        if (!quote.isNull()) {
            if (c==quote) { quote=QChar(); continue; }
            if (quote==u'"' && c==u'\\' && i+1<line.size()) { cur+=line[++i]; continue; }
            cur+=c;
            continue;
        }
        if (c==u' ' || c==u'\t' || c==u'\r') {
            if (inToken) { out.push_back(cur.toStdString()); cur.clear(); inToken=false; }
            continue;
        }
        inToken=true;
        if (c==u'\'' || c==u'"') { quote=c; continue; }
        if (c==u'\\' && i+1<line.size()) { cur+=line[++i]; continue; }
        cur+=c;
    }
    if (inToken) out.push_back(cur.toStdString());
    return out;
}

bool requiredBuildArtifactsExist(const QString& simDir,bool wantWave,bool wantCov) {
    if (wantWave) {
        const bool hasDb=!QDir(simDir).entryInfoList({"*.db","*.ddb"},
            QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot).isEmpty();
        if (!hasDb) return false;
    }
    if (wantCov) {
        if (!QFileInfo::exists(simDir+"/cov/uvs.cdb") ||
            !QFileInfo::exists(simDir+"/cov/.comp_base.cdb")) return false;
    }
    return true;
}

// Only infer the command for the exact bundled normal-mode recipe. Any
// custom rules or untracked compile switches must go back through make all.
Build inspectBuild(const QString& root) try {
    using namespace svut::sim;
    const auto dir=root+"/sim/";
    QFile state(root+"/.ut-state.json"), make(dir+"Makefile");
    if (!state.open(QIODevice::ReadOnly) || !make.open(QIODevice::ReadOnly)) return {};
    const auto metadata=QJsonDocument::fromJson(state.readAll());
    const auto name=metadata["dut"]["module"].toString().toStdString();
    const auto recipe=make.readAll().toStdString();
    if (name.empty() || recipe!=builtin_makefile(name) ||
        metadata["files"]["sim/Makefile"].toString().toStdString()!=sha256(recipe) ||
        QFileInfo::exists(dir+"GNUmakefile")) return {};
#ifndef Q_OS_WIN
    if (QFileInfo::exists(dir+"makefile")) return {};
#endif
    const auto cwd=sv::path_from_utf8(dir.toStdString());
    const auto key=fingerprint(cwd,{"uvs","-filelist","../rtl/rtl.f","-filelist","../tb/tb.f"});
    if (key.empty()) return {};
    Build out;
    out.inputs=key;
    out.binary=executable_id(cwd/"uvsim");
    out.artifactsReady=true;
    out.mode="normal";
    return out;
} catch (const std::exception&) { return {}; }

QString resolveProgramFromEnv(const QString& program,const QProcessEnvironment& env) {
    if (QFileInfo(program).isAbsolute() || program.contains('/') || program.contains('\\')) return program;
    const auto paths=env.value("PATH").split(QDir::listSeparator(),Qt::SkipEmptyParts);
    for (const auto& dir : paths) {
        const QString cand=QDir(dir).filePath(program);
        const QFileInfo info(cand);
        if (info.isFile() && info.isExecutable()) return cand;
    }
    return program;
}

// Inspect any sim/Makefile (stock, edited, or legacy pre-380fbd8) via `make -n comp`
// to extract the exact expanded UVS compile command and verify .uvs-key + artifacts.
Build inspectMakeBuild(const QString& root,const QProcessEnvironment& env,
                       const QString& mode,bool wantWave,bool wantCov) try {
    using namespace svut::sim;
    const QString simDir=root+"/sim";
    QFile mf(simDir+"/Makefile");
    if (!mf.open(QIODevice::ReadOnly)) return {};
    const QString makeText=QString::fromUtf8(mf.readAll());
    if (!makeText.contains(QLatin1String("uvs"),Qt::CaseInsensitive)) return {};
    if (makeText.contains(QLatin1String("SKIP_COMP")) && !QFileInfo(simDir+"/uvsim").isExecutable()) return {};

    EnvMap extraEnv;
    for (const auto& k : env.keys())
        extraEnv[k.toStdString()]=env.value(k).toStdString();
    QString topName, failPattern="(\\[FAIL\\]|\\[ERROR\\]|TEST_FAIL|assert on)";
    static const QRegularExpression exportRe(R"(^\s*export\s+([A-Za-z_][A-Za-z0-9_]*)\s*(?::=|\?=|=)\s*(.*)$)");
    static const QRegularExpression topRe(R"(^\s*TOP\s*(?::=|\?=|=)\s*(\S+))");
    static const QRegularExpression failRe(R"(^\s*FAIL_PATTERN\s*(?::=|\?=|=)\s*(.+)$)");
    for (const auto& rawLine : makeText.split('\n')) {
        const auto line=rawLine.trimmed();
        if (line.isEmpty() || line.startsWith('#')) continue;
        if (const auto m=exportRe.match(line); m.hasMatch()) {
            const auto var=m.captured(1).toStdString();
            const auto val=m.captured(2).trimmed();
            if (!val.isEmpty() && !val.contains('$')) extraEnv[var]=val.toStdString();
        } else if (topName.isEmpty()) {
            if (const auto m=topRe.match(line); m.hasMatch()) topName=m.captured(1).trimmed();
        }
        if (const auto m=failRe.match(line); m.hasMatch()) {
            const auto pat=m.captured(1).trimmed();
            if (!pat.isEmpty()) failPattern=pat;
        }
    }

    QProcess dryRun;
    dryRun.setWorkingDirectory(simDir);
    dryRun.setProcessEnvironment(env);
    dryRun.setProcessChannelMode(QProcess::MergedChannels);
    const QString makeExe=resolveProgramFromEnv(QStringLiteral("make"),env);
    dryRun.start(makeExe,{"--no-print-directory","-n","comp","MODE="+mode,
                          "WAVE="+QString::number(wantWave),"COV="+QString::number(wantCov),
                          "LOG_DIR=log"});
    if (!dryRun.waitForFinished(5000) || dryRun.exitStatus()!=QProcess::NormalExit || dryRun.exitCode()!=0)
        return {};
    const QString dryOut=QString::fromUtf8(dryRun.readAllStandardOutput());
    Args uvsArgs;
    for (const auto& rawLine : dryOut.split('\n')) {
        const auto line=rawLine.trimmed();
        if (line.isEmpty()) continue;
        const auto tokens=parseShellWords(line);
        if (tokens.size()<2) continue;
        bool matched=false;
        for (size_t i=0;i+2<tokens.size();++i) {
            if (tokens[i]=="uvs" && tokens[i+1]=="compile") {
                uvsArgs.assign(tokens.begin()+ptrdiff_t(i+2),tokens.end());
                matched=true;
                break;
            }
        }
        if (matched) break;
        if (tokens.size()>=3 && QString::fromStdString(tokens[1]).endsWith("uvs_tools.py")) {
            uvsArgs.assign(tokens.begin()+2,tokens.end());
            break;
        }
        const auto base=QFileInfo(QString::fromStdString(tokens[0])).fileName();
        const bool hasCompFlag=std::any_of(tokens.begin()+1,tokens.end(),[](const std::string& a){
            return a=="-filelist" || a=="-f" || a=="-F" || a=="-top";
        });
        if (hasCompFlag && (base=="uvs" || base.contains("uvs") || tokens[0].find("uvs")!=std::string::npos ||
                            QFileInfo(simDir+"/"+QString::fromStdString(tokens[0])).isExecutable())) {
            uvsArgs=tokens;
            break;
        }
    }
    if (uvsArgs.empty()) return {};
    const auto cwd=sv::path_from_utf8(simDir.toStdString());
    const auto key=fingerprint(cwd,uvsArgs,extraEnv);
    // Read-only preflight is explanatory only. The real native compiler
    // rechecks under its lock; a GUI prediction never grants SKIP_COMP.
    const auto decision=cache_decision(cwd,uvsArgs,extraEnv);
    const auto binary=executable_id(cwd/"uvsim");
    const bool ready=requiredBuildArtifactsExist(simDir,wantWave,wantCov);
    Build out;
    out.inputs=key;
    out.binary=binary;
    out.wantWave=wantWave;
    out.wantCov=wantCov;
    out.artifactsReady=ready;
    out.stampValid=!binary.empty() && ready && decision.value("decision",std::string{})=="HIT";
    const auto first=decision.value("first_change",nlohmann::json{});
    out.cachePreview=QString("编译预检（非实际判定）：%1").arg(QString::fromStdString(decision.value("reason",std::string{})));
    if(first.is_object())out.cachePreview+=" · "+QString::fromStdString(first.value("field",std::string{}));
    out.supportsSkipComp=makeText.contains("SKIP_COMP");
    out.mode=mode;
    out.regressTop=topName;
    out.regressFailPattern=failPattern;
    return out;
} catch (const std::exception&) { return {}; }

class Session final : public QWidget {
public:
    explicit Session(QWidget* parent) : QWidget(parent) {}
    mutable bool strict=false;
    bool inFlight=false;
    bool quickMode=false;
    bool finalizing=false;
    std::shared_ptr<RunRecord> record;
    std::function<void()> runNext;
    std::function<void()> updatePrimary;
    std::function<void(const RunSnapshot&)> refresh;
    std::function<void(const QStringList&,bool,bool)> dispatch;
    std::function<void(const HistoryIntent&)> stage;
    std::function<void(const HistoryGroupIntent&)> stageGroup;
    HistoryIntent intent;
    QString hotKey;
    struct HotGate {
        HistoryIntent original;
        QString parentQualification;
        QByteArray parentFingerprint;
        judge::Context ambient,child;
    };
    // A hot retry alone may consume a verified diagnostic failure. Freeze
    // the original ambient context and its independently capped child; never
    // reuse this exception for an ordinary or group replay.
    std::optional<HotGate> hotGate;
    std::function<QString(const HistoryIntent&)> hotLaunch;
    HistoryGroupIntent groupIntent;
    std::function<void(bool)> configure;
    std::function<void(bool)> failures;
    QStringDecoder decoder{QStringDecoder::Utf8};
    Build compiling;
    Build pendingStamp;
    QStringList afterCompile;
    struct ReplayQueue {
        QList<RunPair> pairs;
        std::optional<HistoryGroupIntent> group;
        int started=0, problems=0, skipped=0;
    } replay;
    Diagnostics* diagnostics=nullptr;
    RunSnapshot view;
    QByteArray confirmation;
    QSet<QString> availableCases;
    QString requestTarget;
    QElapsedTimer clock;
    QDateTime startedAt;

    QHash<QString,QString> designProofs;
    QHash<QString,QByteArray> waveProofs;
    int exitCode=-1;
    QString launchedRecipe, executionStage;
    QDateTime executionStart;
    QElapsedTimer executionClock;
    qint64 executionDuration=-1;
    bool canLeave() const {
        return !quickMode && !checking && process.state()==QProcess::NotRunning && !stopping && !inFlight;
    }
    QProcess process;
    QObject* checking=nullptr;
    bool stopping=false;
    bool reusedBuild=false;
    QString reuseProbeTail;
    qint64 group=0;
#ifdef Q_OS_WIN
    HANDLE job=nullptr;
    // Start make suspended. Even a very short-lived parent must not have
    // time to spawn an untracked simulator before assignment to the job.
    bool attach() {
        job=CreateJobObjectW(nullptr,nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION options{};
        options.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job || !SetInformationJobObject(job,JobObjectExtendedLimitInformation,&options,sizeof(options)))
            return false;
        HANDLE leader=OpenProcess(PROCESS_SET_QUOTA|PROCESS_TERMINATE,FALSE,DWORD(group));
        if (!leader) return false;
        const bool assigned=AssignProcessToJobObject(job,leader);
        CloseHandle(leader);
        if (!assigned) return false;
        HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
        if (snapshot==INVALID_HANDLE_VALUE) return false;
        THREADENTRY32 entry{};
        entry.dwSize=sizeof(entry);
        bool resumed=false;
        for (BOOL ok=Thread32First(snapshot,&entry);ok;ok=Thread32Next(snapshot,&entry)) {
            if (entry.th32OwnerProcessID!=DWORD(group)) continue;
            if (HANDLE thread=OpenThread(THREAD_SUSPEND_RESUME,FALSE,entry.th32ThreadID)) {
                resumed=ResumeThread(thread)!=DWORD(-1);
                CloseHandle(thread);
            }
            break;
        }
        CloseHandle(snapshot);
        return resumed;
    }
    void release(bool viewer) {
        if (!job) return;
        if (viewer) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION options{};
            SetInformationJobObject(job,JobObjectExtendedLimitInformation,&options,sizeof(options));
        }
        CloseHandle(job);
        job=nullptr;
    }
#endif
    ~Session() override {
        process.disconnect(this);
#ifdef Q_OS_WIN
        release(false);
#else
        if (group>0) ::kill(-group,SIGKILL);
#endif
        if (process.state()!=QProcess::NotRunning) {
            process.kill();
            process.waitForFinished(2000);
        }
    }
};

QString bundledCli() {
    return QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
        ".exe"
#endif
    ;
}

QString cliCheckError(const QString& cli) {
    const QFileInfo info(cli);
    if (!info.isFile() || !info.isExecutable())
        return QString("未在程序目录找到原生 CLI (%1)，已阻止运行以避免误调用 PATH 中的其他脚本").arg(cli);
    QFile file(cli);
    if (file.open(QIODevice::ReadOnly)) {
        const auto head=file.read(4096);
        if (head.startsWith("#!") || head.contains("gen_sv_ut.py"))
            return QString("程序目录中的 %1 不是原生 C++ CLI（疑似旧版 Python 打包脚本），已阻止运行").arg(cli);
    }
    return {};
}

QProcessEnvironment environment() {return studioRunEnvironment();}
}

namespace {
QSet<QString> configuredCases(const QJsonObject& doc) {
    QSet<QString> names;
    const auto gui=doc["gui"].toObject(), meta=doc["sync_meta"].toObject();
    for (const auto name:meta["builtin_cases"].toArray()) names.insert(name.toString());
    for (QJsonValue value:gui["cases"].toArray()) {
        if (value["meta"]["origin"]=="external") names.insert(value["name"].toString());
        else {
            auto name=value["name"].toString().toLower();
            if (!name.startsWith("tc_")) name.prepend("tc_");
            names.insert(name);
        }
    }
    names.remove(QString());
    names.remove("all");
    return names;
}

QByteArray gateKey(const RunSnapshot& snap) {
    return QJsonDocument(QJsonObject{{"revision",snap.document["_revision"]},
        {"gui",snap.document["gui"]},{"dirty",snap.dirty},{"stale",snap.stale}}).toJson(QJsonDocument::Compact);
}

struct MakeChoice {
    QString file, identity, evidenceIdentity, error;
    bool standard=false;
    bool regressionProtocol=false;
};

MakeChoice selectMake(const QString& root,const QString& /*module*/) {
    MakeChoice candidate;
    if (root.isEmpty()) {candidate.error="请先打开工程。";return candidate;}
    const QString selected=root+"/sim/Makefile";
    const QFileInfo info(selected);
    candidate.file=info.canonicalFilePath();
    if (!info.isFile() || candidate.file.isEmpty() || !info.isReadable()) {
        candidate.error="无法读取仿真 Makefile："+selected;
        return candidate;
    }
    candidate.identity="Makefile:"+candidate.file;
    candidate.evidenceIdentity="Makefile";
    candidate.standard=true;
    candidate.regressionProtocol=true;
    return candidate;
}

struct DiskInputs {
    QSet<QString> registered;
    QJsonValue revision;
    bool standard=false,hasDraft=false;
    QString makeIdentity, error;
    MakeChoice recipe;
    QString sampledCondition;
    QJsonArray diskStimulus;
};
DiskInputs readDiskInputs(const QString& root,const std::map<std::string,std::string>& hotSources={}) try {
    EditRequest req;
    req.include_case_identities=true;
    req.hot_source_observations=hotSources;
    auto result=edit_project(sv::path_from_utf8(root.toStdString()),req);
    const auto data=QJsonDocument::fromJson(QByteArray::fromStdString(result.document)).object();
    DiskInputs inputs;
    inputs.revision=data["_revision"];
    inputs.hasDraft=data["gui"]["draft"].toBool();
    const auto protocol=data["sync_meta"];
    inputs.diskStimulus=protocol["stim_snapshot"].toArray();
    const auto condition=protocol["proto_snapshot"]["in_cond"];
    if (condition.isString() && !protocol["proto_unparsed"]["in_cond"].toBool())
        inputs.sampledCondition=condition.toString().isEmpty()?QStringLiteral("默认条件"):condition.toString();
    const auto identities=scannedRegistrations(data.value("_case_identities").toObject());
    inputs.registered=QSet<QString>(identities.begin(),identities.end());
    // Builtins are derived from the disk document, not the editable combo.
    for (const auto v:data["sync_meta"]["builtin_cases"].toArray()) inputs.registered.insert(v.toString());
    inputs.recipe=selectMake(root,data["dut"]["module"].toString());
    inputs.makeIdentity=inputs.recipe.evidenceIdentity;
    inputs.standard=inputs.recipe.standard;
    inputs.error=inputs.recipe.error;
    inputs.registered.remove("all");
    if (!data.contains("_revision")) inputs.error="无法读取磁盘工程版本";
    return inputs;
} catch (const std::exception& e) {
    DiskInputs failed;failed.error=QString::fromUtf8(e.what());return failed;
}

QString replayBlock(const QString& /*root*/,const DiskInputs& disk,const RegressionRecord& /*original*/) {
    if (!disk.error.isEmpty()) return disk.error;
    return {};
}

QString projectDirectory(const QString& root,const QString& relative) {
    const auto project=QFileInfo(root).canonicalFilePath();
    if (project.isEmpty()) return {};
    const auto expected=project+"/"+relative;
    const QFileInfo directory(expected);
    return directory.isDir() && directory.canonicalFilePath()==expected?expected:QString{};
}

QString databaseIdentity(const QString& root) {
    const auto base=projectDirectory(root,"sim");
    return base.isEmpty()?QString{}:computeSimDatabaseFingerprint(base);
}

QString scopedWave(const QString& root,const QString& directory,const RunPair& pair) {
    static const QRegularExpression identity("^(?:run|replay)-[0-9a-f-]{36}$");
    static const QRegularExpression testcase("^[A-Za-z_][A-Za-z0-9_]*$"), seed("^[0-9]+$");
    if (!identity.match(directory).hasMatch() || !testcase.match(pair.first).hasMatch() ||
        !seed.match(pair.second).hasMatch()) return {};
    const auto canonical=projectDirectory(root,"sim");
    const auto path=canonical+"/wave/"+directory+"/wave_"+pair.first+"_"+pair.second+".usdb";
    const QFileInfo wave(path);
    if (canonical.isEmpty() || !wave.exists() || wave.isSymLink() || wave.canonicalFilePath()!=path) return {};
    if (wave.isFile() && wave.size()<=0) return {};
    if (!wave.isFile() && !wave.isDir()) return {};
    return path;
}

QString waveProofKey(const QString& directory,const RunPair& pair) {
    return directory+"/"+pair.first+"/"+pair.second;
}

QList<RunPair> collectWavePairs(const RunRecord& record) {
    QList<RunPair> pairs;
    if (record.replayDir.isEmpty() && record.regression.requested) {
        pairs=record.regression.retries; // prioritise actionable failures
        for (const auto& pair:record.regression.completedPairs)
            if (!record.regression.seen.contains(pair)) pairs.append(pair);
    } else pairs.append({record.testcase,record.seed});
    return pairs;
}

QHash<QString,QByteArray> computeWaveProofs(const QString& root,const QString& directory,
                                            const QList<RunPair>& pairs,int existingCount) {
    QHash<QString,QByteArray> out;
    for (const auto& pair:pairs) {
        if (existingCount+out.size()>=5000) break;
        const auto path=scopedWave(root,directory,pair);
        if (path.isEmpty()) continue;
        const auto value=computeWaveFingerprint(path);
        if (!value.isEmpty()) out.insert(waveProofKey(directory,pair),value);
    }
    return out;
}

// Strict full-content VCD proof is separate from sampled .usdb fingerprints.
QHash<QString,QByteArray> computeFullVcdProofs(const QString& root,const QString& directory,
                                               const QList<RunPair>& pairs,int existingCount) {
    QHash<QString,QByteArray> out;
    qint64 budget=32*1024*1024;
    for(const auto& pair:pairs) {
        if(budget<=0 || existingCount+out.size()>=5000) break;
        const auto path=scopedVcdPath(root,directory,pair);
        if(path.isEmpty()) continue;
        const auto before=QFileInfo(path).size();
        if(before<=0 || before>qMin<qint64>(budget,16*1024*1024)) continue;
        const auto digest=captureFullVcdDigest(root,directory,pair,before);
        budget-=before;
        if(digest.size()==32) out.insert(scopedVcdRelative(directory,pair),digest);
    }
    return out;
}

// Only called by the completed producer worker, after obtaining the exact
// original log digest. For commercial databases no precision or hierarchy is
// inferred from the simulation options. Total full-content work stays bounded.
QHash<QString,nlohmann::json> captureWaveJumpSources(const QString& root,const QString& directory,
        const QString& run,const QList<RunPair>& pairs,const QHash<QString,QByteArray>& logs,
        const QHash<QString,QByteArray>& vcds,int existingCount) {
    using namespace wave_jump;
    QHash<QString,nlohmann::json> out;
    const auto canonical=QFileInfo(root).canonicalFilePath();
    const auto sim=canonical+"/sim";
    if(canonical.isEmpty()||QFileInfo(sim).canonicalFilePath()!=sim)return out;
    std::optional<Artifact> db;
    std::uint64_t remaining=wave_budget.bytes;
    unsigned entries=wave_budget.entries;
    bool checkedDb=false;
    for(const auto& pair:pairs) {
        if(existingCount+out.size()>=5000)break;
        const auto vcdKey=scopedVcdRelative(directory,pair);
        if(vcdKey.isEmpty())continue;
        const auto task=pair.first+"_"+pair.second;
        const auto logKey=directory+"/sim_"+task+".log";
        const auto digest=logs.value(logKey);
        if(digest.size()!=32)continue;
        try {
            const auto base=sim+"/wave/"+directory+"/wave_"+task;
            QStringList proprietary;
            for(const auto& extension:{"usdb","fsdb","fst"}) {
                const auto path=base+"."+extension;const QFileInfo fi(path);
                if(fi.exists()&&!fi.isSymLink()&&fi.canonicalFilePath()==path)proprietary<<path;
            }
            std::optional<Artifact> wave;
            if(proprietary.size()==1&&remaining&&entries) {
                try {
                    if(proprietary.first().endsWith(".usdb")&&!checkedDb) {
                        checkedDb=true;
                        const auto candidates=QDir(sim).entryInfoList({"*.db","*.ddb"},
                            QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System);
                        if(candidates.size()==1 && !candidates.first().isSymLink() &&
                           candidates.first().canonicalPath()==sim)
                            db=capture_artifact(candidates.first().absoluteFilePath().toUtf8().toStdString(),database_budget);
                    }
                    if(db || !proprietary.first().endsWith(".usdb"))
                        wave=capture_artifact(proprietary.first().toUtf8().toStdString(),{remaining,entries});
                    if(wave){
                        remaining-=qMin<std::uint64_t>(remaining,wave->bytes);
                        entries-=qMin<unsigned>(entries,wave->entries);
                    }
                } catch(const std::exception&) {wave.reset();remaining=0;}
            }
            // D10 recorded the VCD hash at this same completion; do not
            // create fresh proof by reading a historical/current file later.
            if(!wave&&vcds.value(vcdKey).size()==32) {
                const auto path=scopedVcdPath(root,directory,pair);
                if(!path.isEmpty())wave=Artifact{path.toUtf8().toStdString(),
                    vcds.value(vcdKey).toHex().toStdString(),ArtifactKind::file,0,0};
            } else if(!wave&&remaining&&entries) {
                // Oversized for the inline VCD reader. Only this producer
                // may attest the original for a separately confirmed jump.
                // Charge the entire file to the existing viewer budget.
                const auto path=scopedVcdPath(root,directory,pair);
                const auto size=path.isEmpty()?0:QFileInfo(path).size();
                if(size>16*1024*1024&&static_cast<std::uint64_t>(size)<=remaining){
                    remaining-=static_cast<std::uint64_t>(size);
                    --entries;
                    wave=capture_artifact(path.toUtf8().toStdString(),{static_cast<std::uint64_t>(size),1});
                    if(wave->bytes!=static_cast<std::uint64_t>(size))continue;
                }
            }
            if(!wave)continue;
            Source source{run.toStdString(),task.toStdString(),directory.toStdString(),
                digest.toHex().toStdString(),*wave,{}};
            if(QString::fromStdString(wave->path).endsWith(".usdb"))source.database=db;
            out.insert(logKey,encode_source(canonical.toUtf8().toStdString(),source));
        } catch(const std::exception&) { /* never manufacture a partial proof */ }
    }
    return out;
}

QList<RunPair> collectLogPairs(const RunRecord& record) {
    QList<RunPair> pairs;
    if (record.replayDir.isEmpty() && record.regression.requested) {
        // Prioritize failed pairs, then passed ones. Do not drop the result
        // itself if the log snapshot budget does not permit certifying it.
        pairs=record.regression.retries;
        for (const auto& pair:record.regression.completedPairs)
            if (!record.regression.seen.contains(pair)) pairs.append(pair);
    } else if (!record.testcase.isEmpty() && !record.seed.isEmpty()) pairs.append({record.testcase,record.seed});
    return pairs;
}

QHash<QString,QByteArray> computeLogDigests(const QString& root,const QString& subdir,
                                            const QList<RunPair>& pairs,int existingCount) {
    QHash<QString,QByteArray> out;
    if (subdir.isEmpty()) return out;
    const auto base=projectDirectory(root,"sim/log");
    if (base.isEmpty()) return out;
    auto budget=qint64(32*1024*1024);
    static const QRegularExpression tc("^[A-Za-z_][A-Za-z0-9_]*$"), seed("^[0-9]+$");
    for (const auto& pair:pairs) {
        if (budget<=0 || existingCount+out.size()>=5000) break;
        if (!tc.match(pair.first).hasMatch() || !seed.match(pair.second).hasMatch()) continue;
        const auto relative=subdir+"/sim_"+pair.first+"_"+pair.second+".log";
        const auto path=base+"/"+relative;
        const QFileInfo info(path);
        const auto size=info.size();
        const auto written=info.lastModified();
        if (!info.isFile() || info.canonicalFilePath()!=path || size<=0 ||
            size>qMin<qint64>(budget,8*1024*1024)) continue;
        try {
            const auto hex=svut::sha256_file(sv::path_from_utf8(path.toStdString()));
            const QFileInfo after(path);
            if (after.size()!=size || after.lastModified()!=written) continue;
            budget-=size;
            out.insert(relative,QByteArray::fromHex(QByteArray::fromStdString(hex)));
        } catch (const std::exception&) {
            continue;
        }
    }
    return out;
}

struct FinishWorkResult {
    bool invalidateReplayProof=false,batchEvidenceInvalid=false,cacheProofInvalid=false;
    QString dbProof,cacheReceiptSummary,cacheReceiptJson;
    QHash<QString,QByteArray> newWaveProofs;
    QHash<QString,QByteArray> newLogDigests, newFullVcds;
    QHash<QString,nlohmann::json> newWaveJumpSources;
    QString nextReplayBlock;
    std::optional<audit::Result> singleAudit;
    QHash<RunPair,judge::Outcome> taskAudits;
    nlohmann::json trustIdentity;
};

QString argument(const QStringList& args,const QString& key) {
    const auto prefix=key+"=";
    for (const auto& arg:args) if (arg.startsWith(prefix)) return arg.mid(prefix.size());
    return {};
}

bool storeCurrentRun(const QString& root,const RunRecord& record,const QString& reason,int exitCode,
                     const QHash<QString,QString>& databaseProof,
                     const QHash<QString,QByteArray>& waveProofs) {
    RunHistoryEntry entry;
    entry.summary=record.ledger.summary();
    entry.at=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    entry.state=reason;
    entry.command=record.command;
    entry.tail=record.tail.right(128*1024);
    entry.exitCode=exitCode;
    entry.revision=record.revision;
    entry.evidenceRevision=record.evidenceRevision;
    entry.source=record.source;
    entry.trustIdentity=record.trustIdentity;
    entry.retryMode=record.retryMode;
    entry.retryDifference=record.retryDifference;
    // A tool may use a previous run's artifacts, but its own record must not
    // claim those as newly produced evidence. A replay child owns only its
    // own subdirectory; parent hashes stay in the parent snapshot.
    if (entry.summary.request.kind!=RunKind::Tool) {
        entry.proof.directory=record.replayDir.isEmpty()?record.evidenceDir:record.replayDir;
        if (!entry.proof.directory.isEmpty()) {
            entry.proof.database=databaseProof.value(entry.proof.directory);
            const auto prefix=entry.proof.directory+"/";
            for (auto it=record.logDigests.cbegin();it!=record.logDigests.cend();++it)
                if (it.key().startsWith(prefix)) entry.proof.logs.insert(it.key(),it.value());
            for(auto it=record.fullVcdDigests.cbegin();it!=record.fullVcdDigests.cend();++it)
                if(it.key().startsWith(prefix)) entry.proof.fullVcds.insert(it.key(),it.value());
            for(auto it=record.waveJumpSources.cbegin();it!=record.waveJumpSources.cend();++it)
                if(it.key().startsWith(prefix)) entry.proof.waveJumpSources.insert(it.key(),it.value());
            for (auto it=waveProofs.cbegin();it!=waveProofs.cend();++it)
                if (it.key().startsWith(prefix)) entry.proof.waves.insert(it.key(),it.value());
        }
    }
    return persistRunHistory(root,std::move(entry));
}
Session* makeSession(QWidget* owner,const QString& root,const RunSnapshot& initial,
                     std::shared_ptr<RunRecord> previous,
                     std::function<RunSnapshot()> snapshot,std::function<void(Jump)> onJump,
                     std::function<void(bool)> onBusy,bool strict,bool allowJump,bool isolated=false) {
    auto* session=new Session(owner);
    auto& dialog=*session;
    dialog.setObjectName(strict?"runPage":"activity");
    dialog.strict=strict;
    dialog.view=initial;
    if (!previous) previous=std::make_shared<RunRecord>();
    dialog.record=std::move(previous);
    auto& last=*dialog.record;
    const auto document=initial.document;
    const QString projectRoot=root;
    auto isPending=[&dialog]{
        return dialog.view.dirty || dialog.view.stale || dialog.view.document.value("gui")["draft"].toBool();
    };
    auto layout=new QVBoxLayout(&dialog);
    layout->setContentsMargins(strict?0:20,strict?0:18,strict?0:20,strict?0:16);
    layout->setSpacing(strict?14:12);
    auto gui=document["gui"].toObject(), run=gui["run"].toObject();
    const bool pending=isPending();
    auto header=new QHBoxLayout;
    header->setSpacing(10);
    auto title=new QLabel(strict?"运行与结果":"仿真与回归");
    title->setObjectName("heading");
    header->addWidget(title);
    if (!strict) {
        auto tag=new QLabel("磁盘 SV");
        tag->setObjectName("count");
        header->addWidget(tag);
        auto module=new QLabel(document["dut"]["module"].toString());
        module->setObjectName("summary");
        module->setTextFormat(Qt::PlainText);
        header->addWidget(module,1);
    }
    auto state=new QLabel(last.state.isEmpty()?"就绪":"上次运行    "+last.state);
    state->setObjectName("runStatus");
    state->setTextFormat(Qt::PlainText);
    state->setAlignment((strict?Qt::AlignLeft:Qt::AlignRight)|Qt::AlignVCenter);
    state->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    header->addWidget(state,2);
    auto trialButton=new QPushButton("草稿试跑",&dialog);
    trialButton->setObjectName("draftTrial");
    trialButton->setToolTip("准备独立副本，核对草稿后手动启动。关闭副本后不保留试跑结果。");
    trialButton->hide();
    if (strict && !isolated) {
        header->addWidget(trialButton);
        QObject::connect(trialButton,&QPushButton::clicked,&dialog,[=,&dialog]{
            if (dialog.canLeave() && onJump) onJump({Jump::TrialRun,{},{}});
        });
    }
    QPushButton *openHistory=nullptr,*returnCases=nullptr;
    QLabel *executionSummary=nullptr;
    if (strict) {
        openHistory=new QPushButton("◷  查看已有记录",&dialog);
        returnCases=new QPushButton("‹  返回用例",&dialog);
        header->addWidget(returnCases);
        header->addWidget(openHistory);
    }
    layout->addLayout(header);
    if (strict) {
        executionSummary=new QLabel(&dialog);
        executionSummary->setObjectName("runExecutionSummary");
        executionSummary->setTextFormat(Qt::PlainText);
        executionSummary->setWordWrap(true);
        executionSummary->setTextInteractionFlags(Qt::TextSelectableByMouse);
        executionSummary->hide();
        layout->addWidget(executionSummary);
    }

    QLabel *hint=nullptr,*rule=nullptr;
    if (!strict) {
        hint=new QLabel;
        hint->setObjectName("summary");
        hint->setWordWrap(true);
        rule=new QLabel;
        rule->setObjectName("summary");
        rule->setAccessibleName("编译与复用规则");
        rule->setWordWrap(true);
    }
    auto preview=new QPushButton("预览回写");
    preview->setObjectName("previewRun");
    preview->setVisible(pending && allowJump);
    const auto card=[](const QString& name,QVBoxLayout*& body,int inset=16) {
        auto frame=new QFrame;
        frame->setObjectName(name);
        frame->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Preferred);
        body=new QVBoxLayout(frame);
        body->setContentsMargins(inset,inset,inset,inset);
        body->setSpacing(12);
        return frame;
    };
    const auto section=[](const QString& text){
        auto label=new QLabel(text);
        label->setObjectName("module");
        return label;
    };
    QScrollArea* rail=nullptr;
    QFrame* setup=nullptr;
    QVBoxLayout* settings=nullptr;
    if (!strict) {
        rail=new QScrollArea;
        rail->setObjectName("runScroll");
        rail->setWidgetResizable(true);
        rail->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setup=card("settings",settings,14);
        settings->setSpacing(7);
        rail->setWidget(setup);
    }
    QVBoxLayout *singleBody=nullptr,*regBody=nullptr,*guardBody=nullptr,*metricsBody=nullptr,*queueBody=nullptr;
    QFrame *single=nullptr,*regressionForm=nullptr,*guardCard=nullptr,*metrics=nullptr,*queueCard=nullptr;
    QHBoxLayout *singleTop=nullptr,*regTop=nullptr,*singleActions=nullptr,*regActions=nullptr,*guardActions=nullptr;
    QGridLayout *singleFields=nullptr,*regFields=nullptr;
    QLabel *pendingMessage=nullptr,*registrationNote=nullptr,*compiledNote=nullptr,*relation=nullptr,*relationHead=nullptr,*originNote=nullptr;
    QTreeWidget* guardTable=nullptr;
    QProgressBar* progress=nullptr;
    QLabel *stats=nullptr,*metricsTitle=nullptr,*finishedTotals=nullptr,*queueMeta=nullptr,*statusBanner=nullptr;
    QWidget* completedMetrics=nullptr;
    QList<QLabel*> metricNumbers;
    QPushButton* resultToggle=nullptr;
    QHBoxLayout *metricsHeader=nullptr,*queueHeader=nullptr;

    auto output=new Diagnostics(root,last,strict);
    dialog.diagnostics=output;
    auto queue=new QTreeWidget;
    queue->setObjectName("runQueue");
    queue->setRootIsDecorated(false);
    queue->setUniformRowHeights(true);
    queue->setHeaderLabels({"用例","seed","状态"});
    queue->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
    queue->setMinimumHeight(strict?130:86);
    if (!strict) queue->setMaximumHeight(132);
    TableWidths::attach(queue,queue->header())->configure("runQueue",{"name","seed","status"},false);
    queue->hide();
    auto outputPane=new QWidget;
    outputPane->setObjectName("runOutputCanvas");
    auto outputLayout=new QVBoxLayout(outputPane);
    outputLayout->setContentsMargins(0,0,0,0);
    outputLayout->setSpacing(strict?14:6);

    if (strict) {
        dialog.setAttribute(Qt::WA_StyledBackground);
        single=card("runSingleCard",singleBody);
        regressionForm=card("runRegressionCard",regBody);
        guardCard=card("runCard",guardBody);
        metrics=card("runCard",metricsBody);
        queueCard=card("runCard",queueBody);
        singleTop=new QHBoxLayout;
        regTop=new QHBoxLayout;
        singleFields=new QGridLayout;
        regFields=new QGridLayout;
        singleFields->setSpacing(6);
        regFields->setSpacing(6);
        singleActions=new QHBoxLayout;
        regActions=new QHBoxLayout;
        guardActions=new QHBoxLayout;
        pendingMessage=new QLabel;
        pendingMessage->setWordWrap(true);
        pendingMessage->setObjectName("runWarning");
        guardTable=new QTreeWidget;
        guardTable->setObjectName("runGuardSources");
        guardTable->setHeaderLabels({"来源","工程来源","内容","参与本次运行"});
        guardTable->setRootIsDecorated(false);
        guardTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        guardTable->setSelectionMode(QAbstractItemView::NoSelection);
        guardTable->setMinimumHeight(86);
        guardTable->setMaximumHeight(96);
        TableWidths::attach(guardTable,guardTable->header())->configure("runGuardSources",{"source","path","message","status"},false);
        registrationNote=new QLabel;
        registrationNote->setObjectName("runVerified");
        registrationNote->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Preferred);
        compiledNote=new QLabel(isolated?"本次使用隔离副本中的草稿 SV。":"读取磁盘输入；条件与编译可复用性在运行时核对。");
        compiledNote->setObjectName("summary");
        compiledNote->setWordWrap(false);
        compiledNote->setToolTip(compiledNote->text());
        compiledNote->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        relation=new QLabel;
        relation->setTextFormat(Qt::PlainText);
        relation->setObjectName("summary");
        relation->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        relation->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
        relationHead=new QLabel("所属指令 / 模型");
        relationHead->setObjectName("summary");
        originNote=new QLabel("sim/Makefile    ·    运行时显示实际命令");
        originNote->setObjectName("summary");
        originNote->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);

        progress=new QProgressBar;
        progress->setObjectName("runProgress");
        progress->setTextVisible(false);
        progress->setFixedHeight(6);
        stats=new QLabel;
        stats->setObjectName("summary");
        metricsTitle=section("正在回归");
        finishedTotals=new QLabel(metrics);
        finishedTotals->setObjectName("runFinishedTotals");
        finishedTotals->setWordWrap(true);
        finishedTotals->hide();
        completedMetrics=new QWidget(metrics);
        auto values=new QHBoxLayout(completedMetrics);
        values->setContentsMargins(0,0,0,0);
        values->setSpacing(18);
        const auto columns=QStringList{"已完成","正式通过","非正式/未通过","并行数","耗时"};
        for (int i=0;i<columns.size();++i) {
            auto column=new QWidget;
            column->setObjectName("runMetricColumn");
            auto item=new QVBoxLayout(column);
            item->setContentsMargins(0,0,0,0);
            item->setSpacing(4);
            auto name=new QLabel(columns.at(i));
            name->setObjectName("summary");
            auto value=new QLabel("—");
            value->setObjectName("runMetricValue");
            if (i==1 || i==2) value->setProperty("verdict",i==1?"pass":"fail");
            item->addWidget(name);
            item->addWidget(value);
            metricNumbers.append(value);
            values->addWidget(column,1);
        }
        queueMeta=new QLabel;
        queueMeta->setTextFormat(Qt::PlainText);
        queueMeta->setObjectName("summary");
        resultToggle=new QPushButton("查看结果");
        metricsHeader=new QHBoxLayout;
        queueHeader=new QHBoxLayout;
        statusBanner=new QLabel;
        statusBanner->setObjectName("runWarning");
        statusBanner->setWordWrap(true);

        single->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        regressionForm->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        single->setMinimumHeight(104);
        regressionForm->setMinimumHeight(104);

        // Build Single Simulation card with scrollable body and pinned footer
        singleBody->setContentsMargins(0,0,0,0);
        singleBody->setSpacing(0);
        auto singleHeaderWrap=new QWidget;
        auto singleHeaderBox=new QHBoxLayout(singleHeaderWrap);
        singleHeaderBox->setContentsMargins(14,8,14,4);
        singleHeaderBox->setSpacing(8);
        singleTop->addWidget(section("单次仿真"));
        singleTop->addWidget(registrationNote);
        singleTop->addStretch();
        singleHeaderBox->addLayout(singleTop,1);
        singleBody->addWidget(singleHeaderWrap);

        auto singleScroll=new QScrollArea;
        singleScroll->setObjectName("runSingleScroll");
        singleScroll->setFrameShape(QFrame::NoFrame);
        singleScroll->setWidgetResizable(true);
        singleScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto singleContent=new QWidget;
        auto singleContentLayout=new QVBoxLayout(singleContent);
        singleContentLayout->setContentsMargins(14,2,14,4);
        singleContentLayout->setSpacing(6);
        singleContentLayout->addLayout(singleFields);
        auto binding=new QHBoxLayout;
        binding->addWidget(relationHead);
        binding->addWidget(relation,1);
        singleContentLayout->addLayout(binding);
        singleContentLayout->addWidget(compiledNote);
        singleContentLayout->addStretch(1);
        singleScroll->setWidget(singleContent);
        singleBody->addWidget(singleScroll,1);

        auto singleFooter=new QFrame;
        singleFooter->setObjectName("runCardFooter");
        auto singleFooterBox=new QHBoxLayout(singleFooter);
        singleFooterBox->setContentsMargins(14,6,14,6);
        singleFooterBox->setSpacing(8);
        singleActions->setContentsMargins(0,0,0,0);
        singleActions->addWidget(originNote);
        singleFooterBox->addLayout(singleActions,1);
        singleBody->addWidget(singleFooter);

        // Build Batch Regression card with scrollable body and pinned footer (equal height to Single card)
        regBody->setContentsMargins(0,0,0,0);
        regBody->setSpacing(0);
        auto regHeaderWrap=new QWidget;
        auto regHeaderBox=new QHBoxLayout(regHeaderWrap);
        regHeaderBox->setContentsMargins(14,8,14,4);
        regHeaderBox->setSpacing(8);
        regTop->addWidget(section("批量回归"));
        regTop->addStretch();
        regHeaderBox->addLayout(regTop,1);
        regBody->addWidget(regHeaderWrap);

        auto regScroll=new QScrollArea;
        regScroll->setObjectName("runRegressionScroll");
        regScroll->setFrameShape(QFrame::NoFrame);
        regScroll->setWidgetResizable(true);
        regScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto regContent=new QWidget;
        auto regContentLayout=new QVBoxLayout(regContent);
        regContentLayout->setContentsMargins(14,2,14,4);
        regContentLayout->setSpacing(6);
        regContentLayout->addLayout(regFields);
        regContentLayout->addStretch(1);
        regScroll->setWidget(regContent);
        regBody->addWidget(regScroll,1);

        auto regFooter=new QFrame;
        regFooter->setObjectName("runCardFooter");
        auto regFooterBox=new QHBoxLayout(regFooter);
        regFooterBox->setContentsMargins(14,6,14,6);
        regFooterBox->setSpacing(8);
        regActions->setContentsMargins(0,0,0,0);
        regFooterBox->addLayout(regActions,1);
        regBody->addWidget(regFooter);

        // Conditional inline guard card (shown at top of right column only when disk differs)
        auto guardHeading=new QHBoxLayout;
        guardHeading->addWidget(section("运行前核对"));
        auto risk=new QLabel("需要确认");
        risk->setObjectName("runRisk");
        guardHeading->addWidget(risk);
        guardHeading->addStretch();
        guardBody->setContentsMargins(12,8,12,8);
        guardBody->setSpacing(6);
        guardBody->addLayout(guardHeading);
        guardBody->addWidget(pendingMessage);
        guardBody->addWidget(guardTable);
        guardBody->addLayout(guardActions);
        preview->setText("先审阅回写");
        preview->setProperty("runPrimary",false);
        guardActions->addWidget(preview);

        metricsHeader->addWidget(metricsTitle);
        metricsHeader->addStretch();
        metricsHeader->addWidget(resultToggle);
        metricsBody->setContentsMargins(12,8,12,8);
        metricsBody->addLayout(metricsHeader);
        metricsBody->addWidget(progress);
        metricsBody->addWidget(stats);
        metricsBody->addWidget(completedMetrics);
        metricsBody->addWidget(finishedTotals);
        queueHeader->addWidget(section("任务队列"));
        queueHeader->addStretch();
        queueHeader->addWidget(queueMeta);
        queueBody->setContentsMargins(12,8,12,8);
        queueBody->addLayout(queueHeader);
        queueBody->addWidget(queue,1);

        auto outputSplit=new WorkspaceSplit("runQueueContentSplit");
        outputSplit->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        outputSplit->setHandleWidth(12);
        outputSplit->addWidget(queueCard);
        outputSplit->addWidget(output);
        outputSplit->configure("run/queue-content",Qt::Horizontal,false,4800);
        outputPane->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        outputLayout->setSpacing(10);
        outputLayout->addWidget(guardCard);
        outputLayout->addWidget(metrics);
        outputLayout->addWidget(outputSplit,1);
        outputLayout->addWidget(statusBanner);

        // Left column: Single & Regression cards split 50/50 vertically -> identical height,
        // bottom edge of Batch Regression aligns flush with bottom edge of Results/Diagnostics.
        auto leftCol=new QWidget;
        leftCol->setObjectName("runLeftColumn");
        leftCol->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        auto leftLayout=new QBoxLayout(QBoxLayout::TopToBottom,leftCol);
        leftLayout->setContentsMargins(0,0,0,0);
        leftLayout->setSpacing(10);
        leftLayout->addWidget(single,1);
        leftLayout->addWidget(regressionForm,1);

        auto upperSplit=new WorkspaceSplit("runSettingsSplit");
        upperSplit->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        upperSplit->setHandleWidth(12);
        upperSplit->addWidget(leftCol);
        upperSplit->addWidget(outputPane);
        upperSplit->setStretchFactor(0,0);
        upperSplit->setStretchFactor(1,1);
        upperSplit->configure("run/settings-content",Qt::Horizontal,false,3950);

        // Full-width bottom Live Output card aligned flush with left edge of Single/Regression
        // and right edge of Results/Diagnostics.
        auto outerSplit=new WorkspaceSplit("runUpperConsoleSplit");
        outerSplit->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        outerSplit->setOrientation(Qt::Vertical);
        outerSplit->setHandleWidth(10);
        outerSplit->addWidget(upperSplit);
        if (auto* consoleCard=output->takeTerminalCard()) {
            consoleCard->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
            consoleCard->setMinimumHeight(110);
            outerSplit->addWidget(consoleCard);
        }
        outerSplit->setStretchFactor(0,72);
        outerSplit->setStretchFactor(1,28);
        outerSplit->configure("run/upper-console",Qt::Vertical,false,7200);
        // The fixed header/identity and console used to consume the entire
        // short window. Keep the existing upper/console split scrollable as
        // a unit, allowing its controls and results their real minimum
        // working height instead of compressing the run cards to a few px.
        auto* bodyScroll=new QScrollArea;
        bodyScroll->setObjectName("runBodyScroll");bodyScroll->setFrameShape(QFrame::NoFrame);
        bodyScroll->setWidgetResizable(true);bodyScroll->setMinimumSize(0,0);
        bodyScroll->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
        bodyScroll->setWidget(outerSplit);layout->addWidget(bodyScroll,1);
    } else {
        auto notice=new QHBoxLayout;
        auto messages=new QVBoxLayout;
        messages->setSpacing(3);
        messages->addWidget(hint);
        messages->addWidget(rule);
        notice->addLayout(messages,1);
        notice->addWidget(preview);
        layout->addLayout(notice);
        auto center=new WorkspaceSplit("runSettingsSplit");
        center->setHandleWidth(18);
        layout->addWidget(center,1);
        rail->setMinimumWidth(190);
        rail->setMaximumWidth(410);
        settings->addWidget(section("运行设置"));
        center->addWidget(rail);
        outputLayout->addWidget(queue);
        outputLayout->addWidget(output,1);
        center->addWidget(outputPane);
        center->configure("run/settings-content",Qt::Horizontal,false,2300);
    }
    auto field=[&](QString title,QWidget* control,QString id) {
        auto text=new QLabel(title);
        text->setObjectName(strict?"runField":"summary");
        text->setBuddy(control);
        control->setObjectName(id);
        control->setAccessibleName(title);
        control->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        if (settings) {
            settings->addWidget(text);
            settings->addWidget(control);
        }
        return text;
    };
    auto target=new Choice;
    target->addItems({"all","comp","sim","regress","report","gui","cov_gui"});
    if (strict) {
        target->setParent(&dialog);
        target->setObjectName("target");
        target->setAccessibleName("目标");
        target->hide();
    } else {
        field("目标",target,"target");
    }
    auto mode=new Choice;
    mode->addItems({"normal","debug","coverage"});
    auto modeTitle=field("模式",mode,"mode");
    mode->setMinimumContentsLength(9);
    mode->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    mode->setMinimumWidth(100);
    mode->setSizePolicy(QSizePolicy::MinimumExpanding,QSizePolicy::Fixed);
    // New Studio regression policy is a one-run choice, independent of
    // backend qualification. Changing it never starts a process.
    auto regressionPolicy=new Choice;
    regressionPolicy->setParent(&dialog);
    regressionPolicy->setObjectName("regressionPolicy");
    regressionPolicy->setAccessibleName("批量回归判定要求");
    regressionPolicy->addItem("严格（默认）",QString("strict"));
    regressionPolicy->addItem("仅本次允许冒烟",QString("allow-smoke"));
    regressionPolicy->setToolTip("严格要求每项正式通过；仅本次允许真实冒烟通过，不升级签核。失败、未检查、错误及超时仍不通过。");
    regressionPolicy->setCurrentIndex(0);
    QLabel* regressionPolicyLabel=nullptr;
    auto* regressionPolicyNote=new QLabel(&dialog);
    regressionPolicyNote->setObjectName("regressionPolicyNote");
    regressionPolicyNote->setWordWrap(true);
    regressionPolicyNote->setTextFormat(Qt::PlainText);
    const auto showPolicy=[=]{
        regressionPolicyNote->setText(regressionPolicy->currentData().toString()=="allow-smoke"?
            "仅本次允许真实冒烟通过（非正式签核）；其他未通过仍阻断。":
            "默认严格 · 冒烟不能当正式通过，未检查或失败不放行。");
    };
    showPolicy();
    QObject::connect(regressionPolicy,qOverload<int>(&QComboBox::currentIndexChanged),&dialog,[=](int){showPolicy();});
    if(!strict){regressionPolicy->hide();regressionPolicyNote->hide();}
    const auto projectKey=QString::fromLatin1(QCryptographicHash::hash(QFileInfo(projectRoot).canonicalFilePath().toUtf8(),
                                                                      QCryptographicHash::Sha256).toHex());
    const auto jobsKey="runPreferences/"+projectKey+"/jobs";
    const auto savedJobs=QSettings("SVUT","Studio").value(jobsKey,"1").toString();
    QSpinBox* jobs=nullptr;
    QLineEdit* rawJobs=nullptr;
    QWidget* jobsField=nullptr;
    if (strict) {
        rawJobs=new QLineEdit(savedJobs);
        jobsField=rawJobs;
    } else {
        jobs=new QSpinBox(setup);
        jobs->setButtonSymbols(QAbstractSpinBox::PlusMinus);
        jobs->setRange(1,64);
        jobsField=jobs;
    }
    auto jobsTitle=field("并发数（1–64）",jobsField,"jobs");
    auto tc=new Choice;
    tc->setEditable(true);
    for (QJsonValue name : document["sync_meta"]["builtin_cases"].toArray()) tc->addItem(name.toString());
    for (QJsonValue item : gui["cases"].toArray()) {
        auto name=item["name"].toString();
        if (item["meta"]["origin"]!="external") {
            name=name.toLower();
            if (!name.startsWith("tc_")) name.prepend("tc_");
        }
        tc->addItem(name);
    }
    auto& availableCases=dialog.availableCases;
    availableCases=configuredCases(document);
    if (!strict) tc->addItem("all");
    else { tc->setEditable(false); tc->setCurrentIndex(-1); }
    if (!run["case"].toString().isEmpty()) tc->setCurrentText(run["case"].toString());
    auto caseTitle=field("用例",tc,"testcase");
    auto seed=new QLineEdit(run["seed"].toString());
    seed->setPlaceholderText("默认 123456");
    auto seedTitle=field("种子",seed,"seed");
    auto count=new QLineEdit(run["txn_num"].toString());
    count->setPlaceholderText("默认 100");
    auto countTitle=field("事务数",count,"count");
    auto cases=new QLineEdit(strict?QString():QString("all"));
    auto casesTitle=field("回归用例    空格分隔",cases,"cases");
    auto seeds=new QLineEdit("101 102 103 104 105");
    auto seedsTitle=field("回归种子",seeds,"seeds");
    QPushButton *allCases=nullptr,*seedTools=nullptr;
    QLabel* workload=nullptr;
    QWidget* rangeBox=nullptr;
    if (strict) {
        allCases=new QPushButton("选择全部可运行项");
        allCases->setObjectName("allRunCases");
        workload=new QLabel;
        workload->setObjectName("summary");
        workload->setToolTip("实际并行数受许可证和内存限制。");
        workload->setWordWrap(false);
        workload->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        seedTools=new QPushButton("生成连续种子");
        seedTools->setObjectName("seedRangeTools");
        seedTools->setCheckable(true);
        rangeBox=new QWidget;
        auto range=new QHBoxLayout(rangeBox);
        range->setContentsMargins(0,0,0,0);
        range->setSpacing(5);
        auto seedFrom=new QLineEdit("101"), seedCount=new QLineEdit("5");
        seedFrom->setObjectName("firstRegressionSeed");
        seedCount->setObjectName("regressionSeedCount");
        seedFrom->setAccessibleName("起始种子");
        seedFrom->setToolTip("起始种子（非负整数）");
        seedCount->setAccessibleName("种子个数");
        seedCount->setToolTip("连续种子个数（1–1000）");
        auto fillSeeds=new QPushButton("填入");
        fillSeeds->setObjectName("fillRegressionSeeds");
        range->addWidget(seedFrom,2);
        range->addWidget(seedCount,1);
        range->addWidget(fillSeeds);
        QObject::connect(seedTools,&QPushButton::toggled,rangeBox,[rangeBox](bool expanded){
            rangeBox->setEnabled(expanded);
            rangeBox->setVisible(expanded);
        });
        QObject::connect(fillSeeds,&QPushButton::clicked,&dialog,[=]{
            static const QRegularExpression figures("^[0-9]+$");
            bool firstOK=false,countOK=false;
            const auto first=seedFrom->text().toULongLong(&firstOK);
            const auto amount=seedCount->text().toUInt(&countOK);
            if (!firstOK || !countOK || !figures.match(seedFrom->text()).hasMatch() ||
                !figures.match(seedCount->text()).hasMatch() || amount<1 || amount>1000 ||
                first>std::numeric_limits<qulonglong>::max()-(amount-1)) {
                state->setText("起始种子必须非负，连续种子个数必须为 1–1000，且序列不得溢出。");
                return;
            }
            QStringList generated;
            generated.reserve(amount);
            for (uint i=0;i<amount;++i) generated.append(QString::number(first+i));
            seeds->setText(generated.join(' ')); // only edits the form; never starts a run
        });
    }
    auto wave=new QCheckBox("波形"), cov=new QCheckBox("覆盖率");
    cov->setChecked(true);
    auto checks=new QHBoxLayout;
    checks->addWidget(wave);
    checks->addWidget(cov);
    if (strict) {
        auto place=[](QGridLayout* grid,QWidget* title,QWidget* widget,int row,int col,int span=1) {
            grid->addWidget(title,row,col);
            grid->addWidget(widget,row,col+1,1,span);
        };
        regTop->insertWidget(1,workload,1);
        regTop->addWidget(allCases);
        place(singleFields,caseTitle,tc,0,0,1);
        place(singleFields,modeTitle,mode,0,2,1);
        place(singleFields,seedTitle,seed,1,0,1);
        place(singleFields,countTitle,count,1,2,1);
        singleFields->setColumnStretch(1,2);
        singleFields->setColumnStretch(3,1);
        casesTitle->setText("用例");
        place(regFields,casesTitle,cases,0,0,3);
        place(regFields,seedsTitle,seeds,1,0,2);
        regFields->addWidget(seedTools,1,3);
        regFields->addWidget(rangeBox,2,0,1,4);
        jobsTitle->setText("并行数");
        place(regFields,jobsTitle,jobsField,3,0,1);
        // Avoid a second source of transaction-count truth: the two cards
        // edit exactly the same canonical field.
        auto localCount=new QLineEdit(count->text());
        localCount->setObjectName("regressionCount");
        localCount->setAccessibleName("回归事务数");
        localCount->setPlaceholderText(count->placeholderText());
        auto localCountTitle=new QLabel("事务数");
        localCountTitle->setObjectName("runField");
        localCountTitle->setBuddy(localCount);
        regFields->addWidget(localCountTitle,3,2);
        regFields->addWidget(localCount,3,3);
        regressionPolicyLabel=new QLabel("判定要求");
        regressionPolicyLabel->setObjectName("runField");regressionPolicyLabel->setBuddy(regressionPolicy);
        regFields->addWidget(regressionPolicyLabel,4,0);
        regFields->addWidget(regressionPolicy,4,1,1,3);
        regFields->addWidget(regressionPolicyNote,5,0,1,4);
        regFields->setColumnStretch(1,1);
        regFields->setColumnStretch(3,1);
        regActions->insertLayout(0,checks);
        QObject::connect(count,&QLineEdit::textChanged,localCount,&QLineEdit::setText);
        QObject::connect(localCount,&QLineEdit::textChanged,count,&QLineEdit::setText);
        cases->setPlaceholderText("从测试用例页选择，或填写已注册的用例名");
    } else {
        settings->addLayout(checks);
        settings->addStretch();
    }
    auto updateNotice=[=,&dialog]{
        const auto gui=dialog.view.document["gui"].toObject();
        const auto description=diskNotice(gui,dialog.view.document["sync_meta"].toObject(),dialog.view.dirty,dialog.view.stale);
        if (hint) {
            hint->setText(description);
            hint->setProperty("pendingDisk",isPending());
        }
        if (rule) {
            const auto policy=buildNotice(target->currentText(),mode->currentText());
            rule->setText(policy);
            rule->setVisible(!policy.isEmpty());
        }
        if (strict) {
            pendingMessage->setText(description);
            auto context=QString("选择用例后查看");
            const auto selected=tc->currentText();
            if (!selected.isEmpty()) {
                context="未识别";
                for (const QJsonValue item:gui["cases"].toArray()) {
                    auto name=item["name"].toString();
                    if (item["meta"]["origin"]!="external") {
                        name=name.toLower();
                        if (!name.startsWith("tc_")) name.prepend("tc_");
                    }
                    if (name!=selected) continue;
                    const auto kind=item["kind"].toString();
                    if (!kind.isEmpty()) context=kind+(isPending()?"（当前配置）":"");
                    break;
                }
            }
            relation->setText(context);
            registrationNote->setText(isolated?"✓ 草稿副本已核对":isPending()?"磁盘版本待核对":"✓ 磁盘版本已核对");
            registrationNote->setProperty("verified",!isPending());
            registrationNote->style()->unpolish(registrationNote);
            registrationNote->style()->polish(registrationNote);
            guardTable->clear();
            const auto revision=dialog.view.document["_revision"].toString();
            new QTreeWidgetItem(guardTable,{"磁盘 SV","工程目录 / tb、rtl",
                revision.isEmpty()?"版本暂未识别":"已加载版本 "+revision.left(12),"是"});
            new QTreeWidgetItem(guardTable,{dialog.view.stale?"外部变化":"本地编辑 / 草稿",
                "工作台当前配置","不自动回写或覆盖磁盘文件","否"});
        }
    };
    auto update=[=]{
        const auto t=target->currentText();
        updateNotice();
        const bool reg=t=="regress", single=t=="all" || t=="sim" || t=="gui" || t=="cov_gui";
        auto show=[](bool enabled,QList<QWidget*> widgets){
            for (auto w:widgets) { w->setEnabled(enabled); w->setVisible(enabled); }
        };
        show(strict || reg,{cases,seeds,jobsField,wave,cov,casesTitle,seedsTitle,jobsTitle});
        if (strict) {
            show(seedTools->isChecked(),{rangeBox});
        }
        show(strict || single,{tc,seed,caseTitle,seedTitle});
        show(strict || t=="sim" || t=="all" || reg,{count,countTitle});
        show(strict || t=="comp" || reg || t=="sim" || t=="all",{mode,modeTitle});
    };
    QObject::connect(target,&QComboBox::currentTextChanged,&dialog,update);
    QObject::connect(mode,&QComboBox::currentTextChanged,&dialog,updateNotice);
    if (strict) QObject::connect(tc,&QComboBox::currentTextChanged,&dialog,updateNotice);
    update();
    auto bar=new QHBoxLayout;
    if (!strict) layout->addLayout(bar);
    const auto sim=projectRoot+"/sim";
    auto button=[&](QString text,QString id,QHBoxLayout* to=nullptr){
        auto b=new QPushButton(text);
        b->setObjectName(id);
        b->setAutoDefault(false);
        if (to) to->addWidget(b);
        return b;
    };
    auto folder=button("打开日志","folder",bar);
    folder->setToolTip("打开当前选中任务对应的 .log 日志文件");
    auto rm=button("用例与 RM","runCase",bar), timing=button("查看配置时序","runTiming",bar);
    timing->setToolTip("打开配置中的理论时序");
    auto waveform=button("查看波形","waveform",bar);
    waveform->setToolTip("兼容入口：打开当前波形文件，不核验原始事件或跳时。原始证据定位请使用事件的波形跳时。");
    if (strict) {
        waveform->setProperty("runPrimary",false);
        bar->setContentsMargins(0,0,0,0);
        bar->setSpacing(6);
        output->mountRunLinks(bar);
    } else bar->addStretch();
    auto ack=new QCheckBox(strict?"我已核对差异，确认本次使用磁盘 SV":"确认用磁盘 SV");
    ack->setObjectName("ackDisk");
    ack->setVisible(pending);
    if (strict) guardBody->insertWidget(guardBody->count()-1,ack);
    else bar->addWidget(ack);
    auto cancel=button(strict?"×  取消运行":"停止","cancel",strict?header:bar);
    auto start=button(strict?"▷  启动仿真":"▷  执行","start",strict?nullptr:bar);
    auto retryBanner=new QWidget(&dialog);
    retryBanner->hide();
    auto retryBox=new QHBoxLayout(retryBanner);
    retryBox->setContentsMargins(0,0,0,0);
    auto retryText=new QLabel;
    retryText->setObjectName("runHistoryIntent");
    retryText->setTextFormat(Qt::PlainText);
    retryText->setWordWrap(true);
    retryBox->addWidget(retryText,1);
    auto clearRetry=button("退出重跑","runHistoryClearIntent",retryBox);
    if (strict) layout->insertWidget(qMax(0,layout->count()-1),retryBanner);
    const auto resetRetry=[=,&dialog]{
        dialog.intent={};
        dialog.groupIntent={};
        retryBanner->hide();
        retryText->clear();
    };
    QObject::connect(clearRetry,&QPushButton::clicked,&dialog,resetRetry);
    auto recipe=std::make_shared<MakeChoice>();
    QWidget* recipeBox=nullptr;
    QLabel* recipeSummary=nullptr;
    if (strict) {
        *recipe=selectMake(projectRoot,initial.document["dut"]["module"].toString());
        recipeBox=new QWidget;
        recipeBox->setObjectName("runRecipe");
        auto recipeLayout=new QVBoxLayout(recipeBox);
        recipeLayout->setContentsMargins(0,0,0,0);
        recipeSummary=new QLabel;
        recipeSummary->setTextFormat(Qt::PlainText);
        recipeSummary->setWordWrap(true);
        recipeSummary->setTextInteractionFlags(Qt::TextSelectableByMouse);
        recipeSummary->setObjectName("runRecipeSummary");
        recipeLayout->addWidget(recipeSummary);
        recipeBox->hide();
        layout->insertWidget(qMax(0,layout->count()-1),recipeBox);
    }
    const auto recipeBlock=[=]{
        if (!strict) return QString{};
        return recipe->error;
    };
    const auto updateRecipe=[=,&dialog]{
        if (!strict) return;
        const auto blocked=recipeBlock();
        recipeBox->setVisible(dialog.canLeave() && !blocked.isEmpty());
        originNote->setText("sim/Makefile");
        recipeSummary->setText(blocked);
    };
    struct LaunchButtons { QPushButton *compile=nullptr, *single=nullptr, *batch=nullptr; QToolButton* more=nullptr; };
    auto launchButtons=std::make_shared<LaunchButtons>();
    const auto updateStart=[=,&dialog]{
        const bool idle=dialog.canLeave();
        const bool pendingConfirmation=isPending()&&!ack->isChecked();
        const QString blockedTip=!idle?QString("运行进行中；可查看进度或停止，不允许重复启动"):
            pendingConfirmation?QString("存在未回写草稿或未核对更改，请先点击「核对磁盘版本」确认或前往回写审阅"):
            recipeBlock();
        const bool allowed=idle&&!pendingConfirmation&&recipeBlock().isEmpty();
        start->setEnabled(allowed);
        regressionPolicy->setEnabled(idle);
        start->setToolTip(blockedTip.isEmpty()?QString("执行已选择的运行方式"):blockedTip);
        // Exactly one current primary action: a required review is primary
        // before acknowledgement; afterward the gated start is primary.
        const auto markPrimary=[](QPushButton* b,bool primary){
            if(b->property("runPrimary").toBool()==primary)return;
            b->setProperty("runPrimary",primary);
            b->style()->unpolish(b);b->style()->polish(b);
        };
        markPrimary(start,allowed);
        if(strict)markPrimary(preview,idle&&pendingConfirmation&&preview->isEnabled()&&
                   !preview->isHidden()&&guardCard&&!guardCard->isHidden());
        // Choosing scope is not execution. Keep mode selectors usable while
        // idle even when a review/tool check blocks the actual start.
        for(auto* b:{launchButtons->compile,launchButtons->single,launchButtons->batch})
            if(b)b->setEnabled(idle);
        if(launchButtons->more)launchButtons->more->setEnabled(idle);
    };
    const auto updateExecution=[=,&dialog,&last] {
        if (!strict || dialog.quickMode) return;
        const bool active=dialog.inFlight;
        const bool recorded=!dialog.requestTarget.isEmpty() || !last.command.isEmpty();
        const auto selected=recorded?dialog.requestTarget:target->currentText();
        const bool single=selected=="all" || selected=="sim" || selected=="replay";
        QStringList summary;
        if (!recorded) {
            summary<<(isolated?QStringLiteral("草稿副本"):QString("工程 %1").arg(QFileInfo(projectRoot).fileName()))
                   <<QString("目标 %1").arg(selected)
                   <<QString("sim/Makefile");
        } else {
            if (!selected.isEmpty()) summary<<QString("目标 %1").arg(selected);
            if (!dialog.executionStage.isEmpty()) summary<<QString("实际命令 make %1").arg(dialog.executionStage);
        }
        if(selected=="regress"){
            const auto policy=recorded&&last.ledger.active()?last.ledger.summary().request.regressionPolicy:
                sim::parse_regression_policy(regressionPolicy->currentData().toString().toStdString());
            const auto prefix=recorded&&!active?QString("上次策略："):QString("本次策略：");
            summary<<prefix+(policy==sim::RegressionPolicy::AllowSmoke?
                QString("允许冒烟（非正式）"):QString("严格"));
        }
        if (single) {
            const auto name=recorded?last.testcase:tc->currentText().simplified();
            const auto token=recorded?last.seed:seed->text().simplified();
            summary<<QString("TC %1").arg(name.isEmpty()?QString("未选择"):name)
                   <<QString("seed %1").arg(token.isEmpty()?QString("未指定"):token);
        }
        if (dialog.executionStart.isValid()) summary<<QString("开始 %1").arg(dialog.executionStart.toString("HH:mm:ss"));
        const qint64 elapsed=active && dialog.executionClock.isValid()?dialog.executionClock.elapsed():dialog.executionDuration;
        if (elapsed>=0) summary<<QString("耗时 %1 s").arg(elapsed/1000.0,0,'f',1);
        if (recorded && !active && !last.state.isEmpty()) {
            summary<<last.state;
            if (selected=="comp" || selected=="report" || selected=="gui" || selected=="cov_gui")
                summary<<(dialog.exitCode>=0 && last.state!="已停止"?QString("退出码 %1").arg(dialog.exitCode):QString("退出码未采集"));
        } else if (active) summary<<(dialog.executionStage.isEmpty()?QString("准备启动"):QString("运行中"));
        executionSummary->setText(summary.join("  ·  "));
        executionSummary->setToolTip((summary.join("\n")+
            (last.command.isEmpty()?QString{}:"\n\n"+last.command)).toHtmlEscaped());
        executionSummary->show();
    };
    auto executionTimer=new QTimer(&dialog);
    executionTimer->setInterval(250);
    QObject::connect(executionTimer,&QTimer::timeout,&dialog,updateExecution);
    if (strict) {
        auto reviewVersion=new QPushButton("核对磁盘版本");
        reviewVersion->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Fixed);
        auto tuneRun=new QPushButton("调整运行设置");
        tuneRun->setObjectName("runTuneSettings");
        guardActions->insertWidget(0,tuneRun);
        singleTop->addWidget(reviewVersion);
        auto quickCompile=new QPushButton("仅编译");
        quickCompile->setObjectName("quickCompile");
        quickCompile->setAutoDefault(false);
        quickCompile->setCheckable(true);
        quickCompile->setToolTip("选择仅编译方式；点击当前唯一主按钮才执行 make comp");
        auto fillFailed=new QPushButton("填入回归");
        fillFailed->setObjectName("fillFailedToReg");
        fillFailed->setAutoDefault(false);
        fillFailed->setToolTip("将所有未通过用例与原始种子一键填入左侧批量回归表单");
        fillFailed->hide();
        metricsHeader->addWidget(fillFailed);
        QObject::connect(fillFailed,&QPushButton::clicked,&dialog,[=,&last]{
            if (last.regression.retries.isEmpty()) return;
            QStringList tcList, seedList;
            for (const auto& pair:last.regression.retries) {
                if (!tcList.contains(pair.first)) tcList.append(pair.first);
                if (!seedList.contains(pair.second)) seedList.append(pair.second);
            }
            cases->setText(tcList.join(' '));
            seeds->setText(seedList.join(' '));
            state->setText(QString("已将 %1 项未通过任务填入左侧批量回归表单").arg(last.regression.retries.size()));
        });
        auto launchSingle=new QPushButton("选择单次仿真");
        auto launchBatch=new QPushButton("选择批量回归");
        launchSingle->setObjectName("launchSingle");
        launchBatch->setObjectName("launchBatch");
        launchButtons->compile=quickCompile;
        launchButtons->single=launchSingle;
        launchButtons->batch=launchBatch;
        for(auto* selector:{launchSingle,launchBatch}){
            selector->setAutoDefault(false);selector->setCheckable(true);
            selector->setToolTip("仅选择运行范围，不启动进程");
            selector->setProperty("runPrimary",false);
        }
        // Reuse the existing card heading position so the staged mode and
        // the current form are obvious without growing a third launch row.
        const auto replaceHeading=[](QHBoxLayout* row,QPushButton* selector){
            auto* first=row->takeAt(0);
            if(first){delete first->widget();delete first;}
            row->insertWidget(0,selector);
        };
        replaceHeading(singleTop,launchSingle);
        replaceHeading(regTop,launchBatch);
        auto* moreMode=new QToolButton;
        moreMode->setObjectName("runModeMore");
        moreMode->setText("更多方式");
        moreMode->setAccessibleName("更多运行方式");
        moreMode->setToolTip("仅选择运行方式；不会启动进程");
        moreMode->setPopupMode(QToolButton::InstantPopup);
        launchButtons->more=moreMode;
        auto* modeMenu=new QMenu(moreMode);
        modeMenu->setObjectName("runModeMoreMenu");
        moreMode->setMenu(modeMenu);
        auto chooseMode=[=,&dialog](const QString& choice){
            if(!dialog.canLeave())return;
            if(target->currentText()!=choice){
                resetRetry();
                target->setCurrentText(choice);
            }
            // target change resets the per-request disk acknowledgement
            // through the existing signal; mode choice never calls start.
            dialog.updatePrimary();
        };
        for(const auto& option:QList<QPair<QString,QString>>{
                {"sim","仅仿真"},{"report","生成报告"},{"gui","查看波形"},{"cov_gui","打开覆盖率"}}){
            auto* action=modeMenu->addAction(option.second);
            action->setObjectName("runMode."+option.first);
            QObject::connect(action,&QAction::triggered,&dialog,[chooseMode,choice=option.first]{chooseMode(choice);});
        }
        singleActions->addWidget(quickCompile);
        singleActions->addWidget(moreMode);
        singleActions->addStretch();
        regActions->addStretch();
        guardActions->insertStretch(0);
        const auto moveStart=[=,&dialog](QHBoxLayout* slot){
            if (slot->indexOf(start)>=0) {
                // The page can have just become visible after a layout
                // transfer. Reassert the single primary control's visibility.
                start->show();
                return;
            }
            for (auto row:{singleActions,regActions,guardActions,header}) row->removeWidget(start);
            slot->insertWidget(slot==guardActions?1:slot->count(),start);
            // Reparenting between a card and the page header hides a QWidget
            // until a queued show. The same gated action must be available
            // immediately after switching pages/targets, not after another
            // user event. Ancestor visibility still controls hidden pages.
            start->show();
            slot->invalidate();
            if(dialog.layout())dialog.layout()->activate();
        };
        auto inspectResults=std::make_shared<bool>(false);
        auto stagedSettings=std::make_shared<bool>(false);
        dialog.updatePrimary=[=,&dialog,&last]{
            // Compact layouts put the formal launch button in the shared
            // header. Hiding only the form would leave a second launch path.
            state->setVisible(!dialog.quickMode);
            if(dialog.quickMode){
                regressionPolicy->setCurrentIndex(0);
                start->hide();
                start->setEnabled(false);
                trialButton->hide();
                return;
            }
            const bool busy=dialog.inFlight, guarded=isPending();
            if (busy) *inspectResults=false;
            const bool guardVisible=guarded && !*stagedSettings && !busy;
            guardCard->setVisible(guardVisible);
            const bool batchRun=last.ledger.active() &&
                last.ledger.summary().request.kind==RunKind::Regression;
            const bool queueMode=batchRun && (busy || last.state=="已停止") && !*inspectResults &&
                                 !last.regression.requestedPairs.isEmpty();
            queueCard->setVisible(queueMode);
            metrics->setVisible(batchRun);
            metricsTitle->setVisible(queueMode);
            progress->setVisible(queueMode);
            stats->setVisible(queueMode);
            completedMetrics->setVisible(!queueMode);
            finishedTotals->setVisible(batchRun && !busy);
            fillFailed->setVisible(batchRun && !busy && !last.regression.retries.isEmpty());
            metrics->setMinimumHeight(queueMode?108:0);
            metricsBody->setSpacing(queueMode?8:0);
            metricsHeader->setSpacing(queueMode?8:0);
            output->setRunPresentation(queueMode);
            statusBanner->setVisible(queueMode);
            statusBanner->setText(busy?"⚠  取消会停止整组进程，并清空待启动项。已完成项与日志保留。":
                                       "✓  停止完成。已完成项与部分日志保留；未启动项不会自动恢复。");
            statusBanner->setProperty("stopped",!busy);
            statusBanner->style()->unpolish(statusBanner);
            statusBanner->style()->polish(statusBanner);
            resultToggle->setVisible(!busy && last.state=="已停止");
            resultToggle->setText(*inspectResults?"返回任务队列":"查看回归结果");
            ack->setVisible(guardVisible);
            returnCases->setVisible(guardVisible && !isolated);
            const bool showReviewBtn=guarded && *stagedSettings && !busy;
            reviewVersion->setVisible(showReviewBtn);
            registrationNote->setVisible(!showReviewBtn);
            openHistory->setVisible(!busy && !isolated);
            trialButton->setVisible(!isolated && guarded && !busy);
            trialButton->setEnabled(!dialog.view.stale);
            cancel->setVisible(busy);
            const auto selectedTarget=target->currentText();
            const bool batch=selectedTarget=="regress";
            regressionPolicy->setVisible(batch&&!busy);
            regressionPolicyNote->setVisible(batch&&!busy);
            if(regressionPolicyLabel)regressionPolicyLabel->setVisible(batch&&!busy);
            const bool standardSingle=selectedTarget=="all";
            const auto launchLabel=selectedTarget=="comp"?QString("▷  编译"):
                selectedTarget=="report"?QString("▷  生成报告"):
                selectedTarget=="gui"?QString("▷  查看波形"):
                selectedTarget=="cov_gui"?QString("▷  打开覆盖率"):
                batch?QString("▷  启动回归"):QString("▷  启动仿真");
            // The identical, gated primary action moves to the persistent
            // header on short/narrow viewports; no duplicate launch path.
            single->setEnabled(!busy);
            regressionForm->setEnabled(!busy);
            clearRetry->setEnabled(!busy);
            if(!busy) {
                moveStart(dialog.property("runResponsiveCompact").toBool()?header:guardVisible?guardActions:batch?regActions:singleActions);
            } else start->hide();
            // These are mode fields, not starts. When executing, no
            // alternate launcher or configuration control remains active.
            for(auto* selector:{launchSingle,launchBatch,quickCompile})selector->setVisible(!busy);
            moreMode->setVisible(!busy);
            launchSingle->setChecked(standardSingle);
            launchBatch->setChecked(batch);
            quickCompile->setChecked(selectedTarget=="comp");
            start->setText(guardVisible?QString("按磁盘版本运行"):launchLabel);
            updateRecipe();
            updateStart();
            updateExecution();
        };
        QObject::connect(target,&QComboBox::currentTextChanged,&dialog,[&dialog]{ dialog.updatePrimary(); });
        QObject::connect(quickCompile,&QPushButton::clicked,&dialog,[chooseMode]{chooseMode("comp");});
        QObject::connect(launchSingle,&QPushButton::clicked,&dialog,[chooseMode]{chooseMode("all");});
        QObject::connect(launchBatch,&QPushButton::clicked,&dialog,[chooseMode]{chooseMode("regress");});
        QObject::connect(tuneRun,&QPushButton::clicked,&dialog,[=,&dialog]{
            *stagedSettings=true;
            dialog.updatePrimary();
        });
        QObject::connect(reviewVersion,&QPushButton::clicked,&dialog,[=,&dialog]{
            *stagedSettings=false;
            dialog.updatePrimary();
        });
        QObject::connect(openHistory,&QPushButton::clicked,&dialog,[=]{if(onJump) onJump({Jump::RunHistory,{},{}});});
        QObject::connect(returnCases,&QPushButton::clicked,&dialog,[=]{if(onJump) onJump({Jump::CaseList,{},{}});});
        QObject::connect(resultToggle,&QPushButton::clicked,&dialog,[=,&dialog]{
            *inspectResults=!*inspectResults;
            dialog.updatePrimary();
        });
        dialog.configure=[=,&dialog](bool staged){
            *inspectResults=false;
            *stagedSettings=staged;
            dialog.updatePrimary();
        };
        QObject::connect(start,&QPushButton::clicked,&dialog,[=]{
            *inspectResults=false;
        });
        // Keep the canonical run controls available to cross-page actions and
        // test drivers even when the form is not the active page.
        dialog.updatePrimary();
    }
    cancel->setEnabled(false);
    updateStart();
    QObject::connect(ack,&QCheckBox::toggled,&dialog,[=,&dialog](bool yes){
        dialog.confirmation=yes?gateKey(dialog.view):QByteArray();
        updateStart();
    });
    QObject::connect(ack,&QCheckBox::toggled,output,&Diagnostics::allowReplay);
    if (strict) {
        const auto resetAck=[=]{ if (ack->isChecked()) ack->setChecked(false); updateRecipe();updateStart();updateExecution(); };
        for (auto combo:{target,mode,tc,regressionPolicy}) QObject::connect(combo,&QComboBox::currentTextChanged,&dialog,resetAck);
        QObject::connect(target,&QComboBox::currentTextChanged,&dialog,[=](const QString& choice){
            if(choice!="regress")regressionPolicy->setCurrentIndex(0);
        });
        for (auto field:{seed,count,cases,seeds,rawJobs}) QObject::connect(field,&QLineEdit::textChanged,&dialog,resetAck);
        for (auto field:{wave,cov}) QObject::connect(field,&QCheckBox::toggled,&dialog,resetAck);
    }
    QObject::connect(folder,&QPushButton::clicked,&dialog,[=]{ output->openSelectedLogFile(); });
    auto navigate=[=](Jump::Target where){
        if (onJump) onJump({where,output->testcase(),output->failureContext()});
    };
    auto links=[=,&last](bool enabled){
        preview->setEnabled(enabled);
        rm->setEnabled(enabled && allowJump && !last.command.isEmpty());
        timing->setEnabled(rm->isEnabled());
        waveform->setEnabled(enabled && !last.command.isEmpty());
        ack->setEnabled(enabled);
        output->allowReplay(enabled && (!isPending() || ack->isChecked()));
    };
    links(true);
    QObject::connect(preview,&QPushButton::clicked,&dialog,[=]{navigate(Jump::Preview);});
    QObject::connect(rm,&QPushButton::clicked,&dialog,[=]{navigate(Jump::Case);});
    QObject::connect(timing,&QPushButton::clicked,&dialog,[=]{navigate(Jump::Timing);});
    QObject::connect(waveform,&QPushButton::clicked,&dialog,[=,&dialog,&last]{
        const auto tcName=output->testcase().isEmpty()?last.testcase:output->testcase();
        const auto seedName=output->seed().isEmpty()?last.seed:output->seed();
        if (tcName.isEmpty()) {
            state->setText("请先选择用例和种子");
            return;
        }
        if (strict) {
            QFile mf(sim+"/Makefile");
            const bool usesUsdb=mf.open(QIODevice::ReadOnly) && mf.readAll().contains("usdb");
            if (usesUsdb) {
                const auto effectiveSeed=seedName.isEmpty()?QString("123456"):seedName;
                auto waveSubdir=last.regression.debugDirs.value({tcName,effectiveSeed});
                if (waveSubdir.isEmpty() && !seedName.isEmpty())
                    waveSubdir=last.regression.debugDirs.value({tcName,seedName});
                if (waveSubdir.isEmpty()) waveSubdir=last.evidenceDir;
                const QString relWave=(waveSubdir.isEmpty()?QString("wave/"):("wave/"+waveSubdir+"/"))
                                      +"wave_"+tcName+"_"+effectiveSeed+".usdb";
                const bool hasDb=!QDir(sim).entryInfoList({"*.db","*.ddb"},
                    QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot).isEmpty();
                const bool hasWave=QFileInfo::exists(sim+"/"+relWave);
                if (!hasDb || !hasWave) {
                    const QString shortMsg="未找到波形数据库，请先使用 debug 模式运行该用例";
                    state->setProperty("problem",true);
                    state->style()->unpolish(state);
                    state->style()->polish(state);
                    state->setText(shortMsg);
                    state->setToolTip(shortMsg);
                    output->feed(QString("提示：未找到用例 %1 (seed=%2) 的%3，请切换为 debug 模式重新运行仿真以生成波形。\n")
                        .arg(tcName,effectiveSeed,!hasDb && !hasWave?"设计库 (*.db/*.ddb) 和波形数据库 ("+relWave+")":
                             !hasDb?"设计库 (*.db/*.ddb)":"波形数据库 ("+relWave+")"));
                    QMessageBox box(&dialog);
                    box.setObjectName("missingWaveformDialog");
                    box.setIcon(QMessageBox::Information);
                    box.setWindowTitle("未找到波形数据库");
                    box.setText(QString("未找到用例 %1（seed=%2）对应的波形数据库或设计库。").arg(tcName,effectiveSeed));
                    box.setInformativeText("请先使用 debug 模式运行该用例以生成设计库（*.db/*.ddb）和波形数据库（.usdb），再点击「查看波形」。");
                    auto* switchDebug=box.addButton("切换到 debug 模式",QMessageBox::AcceptRole);
                    box.addButton("知道了",QMessageBox::RejectRole);
                    box.exec();
                    if (box.clickedButton()==switchDebug) {
                        mode->setCurrentText("debug");
                        state->setText("已切换为 debug 模式，点击「启动仿真」即可生成波形");
                    }
                    return;
                }
            }
        }
        const auto prevTarget=target->currentText();
        {
            // Preserve an explicit disk-SV acknowledgement instead of triggering resetAck.
            const QSignalBlocker bt(target), bc(tc), bs(seed);
            target->setCurrentText("gui");
            tc->setCurrentText(tcName);
            seed->setText(seedName);
        }
        updateStart();
        if (!start->isEnabled()) {
            {
                const QSignalBlocker bt(target);
                target->setCurrentText(prevTarget);
            }
            if (dialog.updatePrimary) dialog.updatePrimary();
            state->setText("存在未回写草稿，请先确认使用磁盘 SV 后再查看波形");
            return;
        }
        start->click();
        {
            const QSignalBlocker bt(target);
            target->setCurrentText(prevTarget=="gui"?"all":prevTarget);
        }
        if (dialog.updatePrimary) dialog.updatePrimary();
    });
    auto& proc=dialog.process;
    proc.setWorkingDirectory(sim);
    proc.setProcessEnvironment(environment());
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.setStandardInputFile(QProcess::nullDevice());
#ifdef Q_OS_UNIX
    proc.setChildProcessModifier([]{if (::setpgid(0,0)!=0) ::_exit(126);});
#else
    proc.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args){
        args->flags|=CREATE_SUSPENDED;
    });
#endif
    QHash<RunPair,QTreeWidgetItem*>* queueRows=new QHash<RunPair,QTreeWidgetItem*>;
    // The bounded display does not truncate the actual requested task set.
    QObject::connect(queue,&QObject::destroyed,[queueRows]{delete queueRows;});
    auto cachedSeedRun=std::make_shared<QString>();
    auto refreshQueue=[=,&last,&dialog] {
        const auto& reg=last.regression;
        const bool showQueue=strict && !queueRows->empty();
        if (queue->isVisible()!=showQueue) queue->setVisible(showQueue);
        if (strict && last.ledger.active() &&
            last.ledger.summary().request.kind==RunKind::Regression) {
            const auto& summary=last.ledger.summary();
            const auto& totals=summary.counts;
            const bool live=summary.process==ProcessDisposition::Pending;
            progress->setRange(0,qMax(1,totals.tasks));
            progress->setValue(totals.completed);
            stats->setText(QString("%1 已完成 / %2 项    ·    %3 正式通过    ·    %4 非正式/未通过    ·    %5 运行中    ·    并行 %6")
                .arg(totals.completed).arg(totals.tasks).arg(totals.passed).arg(totals.unpassed)
                .arg(totals.running).arg(summary.request.effectiveJobs));
            const auto runLabel=QString("R-%1    ·    ").arg(summary.request.runId.left(8));
            metricsTitle->setText(runLabel+(live?"正在回归":reg.stopped?"已停止":"本次回归结果"));
            if (*cachedSeedRun!=summary.request.runId) {
                *cachedSeedRun=summary.request.runId;
                QStringList frozenSeeds;
                QSet<QString> listed;
                for (const auto& pair:summary.request.pairs) if (!listed.contains(pair.second)) {
                    listed.insert(pair.second);
                    if (frozenSeeds.size()<12) frozenSeeds<<pair.second;
                }
                queueMeta->setText("seed    "+frozenSeeds.join(' ')+(listed.size()>12?"…":""));
            }
            metricNumbers[0]->setText(QString("%1 / %2").arg(totals.completed).arg(totals.tasks));
            metricNumbers[1]->setText(QString::number(totals.passed));
            metricNumbers[2]->setText(QString::number(totals.unpassed));
            metricNumbers[3]->setText(QString::number(summary.request.effectiveJobs));
            metricNumbers[4]->setText(QString::number((live?dialog.clock.elapsed():summary.elapsedMs)/1000.0,'f',1)+" s");
            if (!live) {
                const auto selectedPolicy=summary.request.regressionPolicy==sim::RegressionPolicy::AllowSmoke?
                    QString("仅本次允许冒烟"):summary.request.regressionPolicy?QString("严格"):QString("历史未记录策略");
                finishedTotals->setText(QString("完成 %1 / %2 · %3 · 正式通过 %4 · 冒烟通过 %5 · 未检查 %6 · 失败 %7 · 错误 %8 · 超时 %9")
                    .arg(totals.completed).arg(totals.tasks).arg(selectedPolicy).arg(totals.passed).arg(totals.smokePassed)
                    .arg(totals.unchecked).arg(totals.failed).arg(totals.errored).arg(totals.timedOut)+
                    QString(" · 停止 %1 · 取消 %2 · 未知 %3").arg(totals.stopped).arg(totals.cancelled).arg(totals.unknown));
            }
        }
        for (auto it=queueRows->cbegin();it!=queueRows->cend();++it) {
            const auto nextState=reg.taskStates.value(it.key(),QStringLiteral("待分配"));
            if (it.value()->text(2)!=nextState) it.value()->setText(2,nextState);
        }
        const bool active=dialog.inFlight && dialog.requestTarget=="regress";
        if (active && reg.total>0)
            state->setText(QString("回归中    %1 / %2").arg(reg.completed).arg(reg.total));
    };
    auto queueTimer=new QTimer(&dialog);
    queueTimer->setInterval(125);
    QObject::connect(queueTimer,&QTimer::timeout,&dialog,refreshQueue);
    auto& decoder=dialog.decoder;
    auto drain=[output,&decoder,&proc,&dialog]{
        const QString text=decoder.decode(proc.readAllStandardOutput());
        if (!dialog.reusedBuild && !text.isEmpty()) {
            static constexpr QStringView marker=u"UVS inputs unchanged, reusing uvsim";
            const QString probe=dialog.reuseProbeTail+text;
            if (probe.contains(marker)) dialog.reusedBuild=true;
            else dialog.reuseProbeTail=probe.right(marker.size());
        }
        output->feed(text);
    };
    auto highlightStatus=[state](bool failed){
        state->setProperty("problem",failed);
        state->style()->unpolish(state);
        state->style()->polish(state);
    };
    auto& compiling=dialog.compiling;
    auto& afterCompile=dialog.afterCompile;
    auto& replay=dialog.replay;
    auto& runNext=dialog.runNext;
    auto finish=[=,&dialog,&last,&compiling,&afterCompile,&replay,&runNext](QString text,bool completed=false){
        if (!dialog.inFlight || dialog.finalizing) return; // A process error and its completion can both signal.
        const auto requestedKind=last.ledger.summary().request.kind;
        const bool explicitCompile=dialog.requestTarget=="comp"&&text.startsWith("执行完成");
        const auto disposition=text=="已停止"?ProcessDisposition::Stopped:
            text.startsWith("进程异常")?ProcessDisposition::Crashed:
            text.startsWith("无法启动") || text.startsWith("Makefile 在实际启动前")?ProcessDisposition::LaunchFailed:
            text=="编译核验失败" || (dialog.executionStage=="comp" && !afterCompile.isEmpty() && dialog.exitCode!=0)
                ?ProcessDisposition::CompileFailed:
            dialog.exitCode>0?ProcessDisposition::Nonzero:
            dialog.exitCode==0?ProcessDisposition::Success:ProcessDisposition::LaunchFailed;
        if (strict && last.ledger.active() && !explicitCompile) {
            const auto elapsed=dialog.clock.isValid()?dialog.clock.elapsed():0;
            last.finishSummary(disposition,text,elapsed);
            output->refreshSummary();
        }
        compiling={};
        dialog.pendingStamp={};
        afterCompile.clear();
        if (!text.startsWith("执行完成") && dialog.executionStage!="sim" &&
            dialog.executionStage!="gui" && dialog.executionStage!="cov_gui" && dialog.executionStage!="report")
            last.normalBuild.clear();
        dialog.stopping=false;
        dialog.group=0;
#ifdef Q_OS_WIN
        dialog.release((dialog.requestTarget=="gui" || dialog.requestTarget=="cov_gui") && text=="执行完成");
#endif
        auto& reg=last.regression;
        const bool isRegressFinish=strict && !reg.requestedPairs.empty() && last.replayDir.isEmpty() && dialog.requestTarget=="regress";
        if (isRegressFinish) {
            reg.stopped=disposition==ProcessDisposition::Stopped;
            queueTimer->stop();
            refreshQueue();
        }
        const auto subdir=last.replayDir.isEmpty()?last.evidenceDir:last.replayDir;
        const bool needWaveProof=strict && !subdir.isEmpty() &&
            (dialog.requestTarget=="all" || dialog.requestTarget=="sim" ||
             dialog.requestTarget=="replay" || dialog.requestTarget=="regress") &&
            text!="已停止" && QFileInfo::exists(projectRoot+"/sim/wave/"+subdir);
        const bool needLogSnapshot=strict && last.ledger.active() && requestedKind!=RunKind::Tool && !last.command.isEmpty();
        const bool needNextReplayCheck=strict && !replay.pairs.empty() && completed && replay.started<replay.pairs.size();

        auto completeFinish=[=,&dialog,&last,&replay,&runNext](FinishWorkResult work) mutable {
            dialog.finalizing=false;
            last.cacheReceiptSummary=std::move(work.cacheReceiptSummary);
            last.cacheReceiptJson=std::move(work.cacheReceiptJson);
            output->showCacheReceipt();
            // The explicit compiler-only action may not imply success when
            // the real native compiler's receipt now references a replaced
            // executable or invalid manifest. Do not synthesize a stamp.
            if(explicitCompile) {
                if(work.cacheProofInvalid) {
                    text="编译核验失败";
                    last.failed=true;
                } else if(last.cacheDecisionId.isEmpty()) {
                    text+=" · 未取得原生编译凭据";
                }
                if(strict&&last.ledger.active())
                    last.finishSummary(work.cacheProofInvalid?ProcessDisposition::CompileFailed:disposition,text,
                        dialog.clock.isValid()?dialog.clock.elapsed():0);
            }
            if(!work.trustIdentity.is_null())last.trustIdentity=std::move(work.trustIdentity);
            if(last.trustByRun.size()<5000&&trust::valid_run(last.trustIdentity,last.runId.toStdString()))
                last.trustByRun.insert(last.runId,last.trustIdentity);
            auto& regRef=last.regression;
            if (work.invalidateReplayProof || work.batchEvidenceInvalid) {
                regRef.sourceInputs.clear();
                last.source.problem=work.invalidateReplayProof?"运行期间输入变化，不能原样复现":
                    "回归收口期间原始证据或资格变化，不能原样复现";
                last.source.inputs.clear();
            }
            if(strict && last.ledger.active()) {
                if(work.singleAudit) last.ledger.applySingleAudit(*work.singleAudit,work.invalidateReplayProof);
                for(auto i=work.taskAudits.cbegin();i!=work.taskAudits.cend();++i)
                    last.ledger.applyTaskAudit(i.key(),i.value(),work.invalidateReplayProof);
                last.syncSummary();
                const auto& summary=last.ledger.summary();
                if(summary.request.kind!=RunKind::Tool && text.startsWith("执行完成")) {
                    if(summary.request.kind==RunKind::Regression){
                        if(!summary.regressionAccepted())text="执行完成    本次回归判定要求未满足";
                        else if(summary.counts.smokePassed>0)text="执行完成    本次允许冒烟策略满足（非正式签核）";
                        else text="执行完成    本次严格回归通过";
                    }
                    else if(summary.judgment && summary.judgment->audit=="FAIL")
                        text="执行完成    日志含未通过项";
                    else if(summary.judgment && !summary.judgment->formal_pass() && !summary.judgment->smoke_pass())
                        text="执行完成    未确认仿真通过";
                    else if(summary.counts.passed==summary.counts.tasks && summary.counts.tasks>0 && !last.failed)
                        text="执行完成";
                }
                if(summary.judgment && (summary.judgment->audit=="FAIL" || summary.judgment->audit=="INVALID"))last.failed=true;
                output->refreshSummary();
            }
            if (isRegressFinish) refreshQueue();
            if (!work.dbProof.isEmpty())
                dialog.designProofs.insert(subdir,work.dbProof);
            for (auto it=work.newWaveProofs.cbegin();it!=work.newWaveProofs.cend();++it)
                dialog.waveProofs.insert(it.key(),it.value());
            for (auto it=work.newLogDigests.cbegin();it!=work.newLogDigests.cend();++it)
                last.logDigests.insert(it.key(),it.value());
            for(auto it=work.newFullVcds.cbegin();it!=work.newFullVcds.cend();++it)
                last.fullVcdDigests.insert(it.key(),it.value());
            for(auto it=work.newWaveJumpSources.cbegin();it!=work.newWaveJumpSources.cend();++it)
                last.waveJumpSources.insert(it.key(),it.value());
            if (strict && requestedKind!=RunKind::Tool) output->indexCompletedRun();
            if (strict && !isolated && last.ledger.active() &&
                !storeCurrentRun(projectRoot,last,text,dialog.exitCode,dialog.designProofs,dialog.waveProofs))
                text+=" · 历史仅保留在本次会话";
            if (!last.command.isEmpty()) {
                last.history.prepend(QDateTime::currentDateTime().toString("yyyy-MM-dd  HH:mm:ss")+"    "+text+
                    "    "+last.command+"\n\n"+last.tail.right(128*1024));
                if (last.history.size()>8) last.history.removeLast();
            }
            if (!replay.pairs.empty()) {
                if (completed) {
                    if (!text.startsWith("执行完成") || last.failed ||
                        (strict && last.ledger.summary().counts.passed!=1)) ++replay.problems;
                    if (replay.started<replay.pairs.size()) {
                        const auto block=strict?work.nextReplayBlock:QString();
                        if (block.isEmpty()) {
                            if(replay.group && replay.started%2000==0) {
                                state->setText(QString("第 %1 批完成，准备下一批 · %2 / %3")
                                    .arg(replay.started/2000).arg(replay.started).arg(replay.pairs.size()));
                                QTimer::singleShot(0,&dialog,[&runNext]{runNext();});
                                return;
                            }
                            return runNext();
                        }
                        text=block;
                        last.failed=true;
                    } else {
                        text=(replay.group?QStringLiteral("分组重跑 %1 项    异常 %2    跳过 %3"):
                                            QStringLiteral("调试 %1 项    异常 %2    跳过 %3"))
                            .arg(replay.started).arg(replay.problems).arg(replay.skipped);
                        last.failed=replay.problems>0 || replay.skipped>0;
                    }
                }
                replay={}; // Stop, launch error and crash also discard the remaining pairs.
            }
            last.state=text;
            highlightStatus(last.failed || text.contains("失败") || text.startsWith("进程异常") || text.contains("无法"));
            state->setText(text);
            state->setToolTip(text.toHtmlEscaped());
            if (setup) setup->setEnabled(true);
            dialog.inFlight=false;
            executionTimer->stop();
            if (dialog.executionClock.isValid()) dialog.executionDuration=dialog.executionClock.elapsed();
            if (strict) refreshQueue();
            if (dialog.updatePrimary) dialog.updatePrimary();
            if (onBusy) onBusy(false);
            if (strict) ack->setChecked(false); // A disk acknowledgement is per request.
            links(true);
            updateStart();
            cancel->setEnabled(false);
        };

        const auto frozenSource=last.source;
        const auto hotKey=last.retryMode=="热复测"?dialog.hotKey:QString{};
        const auto trustRequest=last.trustRequest;
        const auto trustOrigin=last.trustOrigin;
        const auto cacheId=last.cacheDecisionId;
        const bool cacheAmbiguous=last.cacheMarkerAmbiguous;
        if (!isRegressFinish && !needWaveProof && !needLogSnapshot && !needNextReplayCheck && !frozenSource.usable() && !trustRequest && cacheId.isEmpty() && !cacheAmbiguous) {
            completeFinish({});
            return;
        }
        dialog.finalizing=true;
        cancel->setEnabled(false);
        const auto wavePairs=needWaveProof?collectWavePairs(last):QList<RunPair>{};
        const auto logPairs=needLogSnapshot?collectLogPairs(last):QList<RunPair>{};
        const auto requestedPairs=last.ledger.summary().request.pairs;
        const auto expectedRun=last.ledger.summary().request.runId.toStdString();
        const bool exactGroup=replay.group.has_value();
        const auto nextPair=needNextReplayCheck?replay.pairs.at(replay.started):RunPair{};
        const int existingWaves=dialog.waveProofs.size();
        const int existingLogs=last.logDigests.size(), existingVcds=last.fullVcdDigests.size(), existingJumps=last.waveJumpSources.size();
        const RegressionRecord regCopy=(isRegressFinish || needNextReplayCheck)?reg:RegressionRecord{};
        auto* watch=new QFutureWatcher<FinishWorkResult>(&dialog);
        QObject::connect(watch,&QFutureWatcher<FinishWorkResult>::finished,&dialog,[watch,completeFinish=std::move(completeFinish)]() mutable {
            auto result=watch->result();
            watch->deleteLater();
            completeFinish(std::move(result));
        });
        watch->setFuture(QtConcurrent::run([projectRoot,subdir,isRegressFinish,needWaveProof,
                                            needLogSnapshot,needNextReplayCheck,wavePairs,logPairs,
                                            existingWaves,existingLogs,existingVcds,existingJumps,regCopy,frozenSource,requestedPairs,requestedKind,expectedRun,exactGroup,nextPair,trustRequest,trustOrigin,cacheId,cacheAmbiguous,explicitCompile,hotKey]() {
            FinishWorkResult result;
            auto boundTrust=trustRequest;
            bool hotCacheVerified=false;
            if(cacheAmbiguous) {
                result.cacheReceiptSummary="编译缓存：多个或不合法的实际判定标记，拒绝关联凭据";
                result.cacheProofInvalid=explicitCompile;
            }
            else if(!cacheId.isEmpty())try {
                const auto receipt=svut::sim::cache_explanation(sv::path_from_utf8((projectRoot+"/sim").toUtf8().toStdString()),cacheId.toStdString());
                result.cacheReceiptSummary=QString("编译缓存实际判定：%1 · %2").arg(
                    QString::fromStdString(receipt.at("decision").get<std::string>()),
                    QString::fromStdString(receipt.at("reason").get<std::string>()));
                if(receipt.at("first_change").is_object())result.cacheReceiptSummary+=" · 首因 "+QString::fromStdString(receipt.at("first_change").at("field").get<std::string>());
                result.cacheReceiptJson=QString::fromStdString(receipt.dump(2));
                // Bind the exact original compiler receipt to the actual run.
                // Never use a preview/ambient Make environment or the newest
                // receipt from another process as provenance.
                if(boundTrust)trust::bind_compile_receipt(*boundTrust,receipt);
                if(!hotKey.isEmpty()){
                    const auto cwd=svut::sv::path_from_utf8((projectRoot+"/sim").toUtf8().toStdString());
                    const auto decision=receipt.at("decision").get<std::string>();
                    if(decision=="HIT"||decision=="REBUILT"){
                        const auto binary=receipt.at(decision=="HIT"?"current_binary_id":"published_binary_id").get<std::string>();
                        const auto key=receipt.at("current").at("key").get<std::string>();
                        hotCacheVerified=!binary.empty()&&binary==svut::sim::executable_id(cwd/"uvsim")&&
                            svut::sim::native_cache_matches(cwd,key,binary);
                    }
                }
                if(explicitCompile) {
                    const auto cwd=svut::sv::path_from_utf8((projectRoot+"/sim").toUtf8().toStdString());
                    const auto decision=receipt.at("decision").get<std::string>();
                    const auto binary=receipt.at(decision=="HIT"?"current_binary_id":"published_binary_id").get<std::string>();
                    const auto actual=svut::sim::executable_id(cwd/"uvsim");
                    const auto key=receipt.at("current").at("key").get<std::string>();
                    result.cacheProofInvalid=binary.empty()||binary!=actual||
                        (decision!="REBUILT_UNPROVEN"&&
                            !svut::sim::native_cache_matches(cwd,key,binary));
                    if(result.cacheProofInvalid)
                        result.cacheReceiptSummary+=" · 实际产物或原始编译凭据已变化，拒绝核验";
                }
            } catch(const std::exception&) {
                result.cacheReceiptSummary="编译缓存：本次判定原始凭据缺失、过期或损坏，未核验";
                result.cacheProofInvalid=explicitCompile;
            }
            if(boundTrust && trust::valid(trustOrigin)) {
                if(trust::verified(trustOrigin)){
                    const auto after=trust::capture(*boundTrust);
                    result.trustIdentity=trust::run_proof(expectedRun,trustOrigin,after.identity,after.build);
                }else result.trustIdentity=trust::run_proof(expectedRun,trustOrigin,trustOrigin);
            }
            if (frozenSource.usable() && !frozenSource.difference(captureSource(projectRoot,frozenSource.profile)).isEmpty())
                result.invalidateReplayProof=true;
            if(!hotKey.isEmpty()){
                auto current=captureHotInputs(projectRoot,frozenSource.profile);
                if(!hotCacheVerified){
                    result.cacheReceiptSummary+=" · 热复测实际原生编译产物未核验";
                    result.invalidateReplayProof=true;
                }
                if(!current.ready()||current.key!=hotKey||!frozenSource.difference(current.source).isEmpty())
                    result.invalidateReplayProof=true;
            }
            DiskInputs disk;
            if (isRegressFinish || needNextReplayCheck) disk=readDiskInputs(projectRoot);
            if (isRegressFinish && !replayBlock(projectRoot,disk,regCopy).isEmpty())
                result.invalidateReplayProof=true;
            if (needNextReplayCheck) {
                result.nextReplayBlock=replayBlock(projectRoot,disk,regCopy);
                if(exactGroup && (result.invalidateReplayProof || !disk.registered.contains(nextPair.first) ||
                    result.nextReplayBlock.size()))
                    result.nextReplayBlock="分组原样重跑已阻止：输入或用例注册已变化，剩余任务未运行";
            }
            if (needWaveProof) {
                result.dbProof=databaseIdentity(projectRoot);
                result.newWaveProofs=computeWaveProofs(projectRoot,subdir,wavePairs,existingWaves);
                result.newFullVcds=computeFullVcdProofs(projectRoot,subdir,wavePairs,existingVcds);
            }
            std::unique_ptr<judge::TaskBatchReader> batch;
            if (needLogSnapshot) {
                result.newLogDigests=computeLogDigests(projectRoot,subdir,logPairs,existingLogs);
                // Audit actual scoped logs and their per-task execution proof
                // independently of display and historical digest limits.
                const auto base=projectDirectory(projectRoot,"sim/log");
                const auto folder=base+"/"+subdir;
                const bool safe=!base.isEmpty() && !subdir.isEmpty() &&
                                QFileInfo(folder).isDir() && QFileInfo(folder).canonicalFilePath()==folder;
                const auto path=sv::path_from_utf8(folder.toStdString());
                if(safe&&requestedKind==RunKind::Regression)
                    batch=std::make_unique<judge::TaskBatchReader>(path,expectedRun);
                for(const auto& pair:requestedPairs) {
                    const auto tc=pair.first.toStdString(),seed=pair.second.toStdString();
                    if(requestedKind==RunKind::Regression) {
                        if(safe) {
                            std::string digest;
                            result.taskAudits.insert(pair,batch->read(tc,seed,&digest));
                            const auto key=subdir+"/sim_"+pair.first+"_"+pair.second+".log";
                            if (!digest.empty() && (result.newLogDigests.contains(key) ||
                                existingLogs+result.newLogDigests.size()<5000))
                                result.newLogDigests.insert(key,QByteArray::fromHex(QByteArray::fromStdString(digest)));
                        }
                        else {
                            audit::Result missing;missing.verdict="UNVERIFIED";missing.reason="cannot read simulation log";
                            judge::Context context;context.execution=judge::Execution::NotStarted;
                            result.taskAudits.insert(pair,judge::evaluate(missing,context));
                        }
                    } else if(safe) {
                        auto snapshot=judge::read_log(path/("sim_"+tc+"_"+seed+".log"));
                        result.singleAudit=std::move(snapshot.audit);
                        const auto key=subdir+"/sim_"+pair.first+"_"+pair.second+".log";
                        if (!snapshot.digest.empty() && (result.newLogDigests.contains(key) ||
                            existingLogs+result.newLogDigests.size()<5000))
                            result.newLogDigests.insert(key,QByteArray::fromHex(QByteArray::fromStdString(snapshot.digest)));
                    }
                    else {
                        audit::Result missing;missing.verdict="UNVERIFIED";missing.reason="cannot read simulation log";
                        result.singleAudit=missing;
                    }
                }
            }
            if(needWaveProof && needLogSnapshot && !result.invalidateReplayProof)
                result.newWaveJumpSources=captureWaveJumpSources(projectRoot,subdir,QString::fromStdString(expectedRun),
                    wavePairs,result.newLogDigests,result.newFullVcds,existingJumps);
            // The optional waveform scan may be long. Validate the frozen
            // batch as the final worker operation before publishing results.
            if(batch){
                const auto integrity=batch->finish();
                result.batchEvidenceInvalid=!integrity.global_reason.empty()||!integrity.task_reasons.empty();
                for(auto it=result.taskAudits.begin();it!=result.taskAudits.end();++it){
                    const auto pair=it.key();
                    const auto local=integrity.task_reasons.find({pair.first.toStdString(),pair.second.toStdString()});
                    const auto reason=!integrity.global_reason.empty()?integrity.global_reason:
                        local!=integrity.task_reasons.end()?local->second:std::string{};
                    if(reason.empty())continue;
                    judge::invalidate_batch(it.value(),reason);
                    result.newLogDigests.remove(subdir+"/sim_"+pair.first+"_"+pair.second+".log");
                }
                if(result.batchEvidenceInvalid)result.newWaveJumpSources.clear();
            }
            return result;
        }));
    };
    auto check=[=,&dialog](auto done){
        auto watch=new QFutureWatcher<Build>(&dialog);
        dialog.checking=watch;
        cancel->setEnabled(true);
        state->setText("正在核对编译输入和产物…");
        QObject::connect(watch,&QFutureWatcher<Build>::finished,&dialog,[=,&dialog]{
            watch->deleteLater();
            if (dialog.checking!=watch) return;
            dialog.checking=nullptr;
            cancel->setEnabled(false);
            done(watch->result());
        });
        watch->setFuture(QtConcurrent::run(inspectBuild,projectRoot));
    };
    auto checkStrict=[=,&dialog](const QProcessEnvironment& env,const QString& modeName,bool wantWave,bool wantCov,auto done){
        auto watch=new QFutureWatcher<Build>(&dialog);
        dialog.checking=watch;
        cancel->setEnabled(true);
        state->setText("正在核对编译输入和产物…");
        QObject::connect(watch,&QFutureWatcher<Build>::finished,&dialog,[=,&dialog]{
            watch->deleteLater();
            if (dialog.checking!=watch) return;
            dialog.checking=nullptr;
            cancel->setEnabled(false);
            done(watch->result());
        });
        watch->setFuture(QtConcurrent::run(inspectMakeBuild,projectRoot,env,modeName,wantWave,wantCov));
    };
    auto launchProcess=[=,&dialog,&last,&decoder,&replay,&proc](const QStringList& args,QString note=QString(),
                                                         QString program=QStringLiteral("make"),
                                                         QString stageOverride=QString()){
        // The displayed command must match the actual target, including
        // fallback to all. Never pass the display string through a shell.
        auto display=args;
        for (auto& arg:display) if (arg.contains(' ')) {
            const auto key=arg.indexOf('=');
            // Options like -f point to a path: quote the entire path even
            // when the filename itself contains an '='.
            arg.insert(arg.startsWith('/') || QDir::isAbsolutePath(arg) || key<0?0:key+1,'"');
            arg+='"';
        }
        const QString displayProg=program=="make"?QStringLiteral("make"):QFileInfo(program).fileName();
        const auto cmd=displayProg+" "+display.join(" ");
        if (last.command.isEmpty()) {
            last.command=cmd;
            output->begin();
        } else {
            last.command+=" && "+cmd;
            output->feed("$ "+cmd+"\n");
        }
        if (!note.isEmpty()) output->feed(note+"\n");
        decoder.resetState();
        const QString stage=stageOverride.isEmpty()?args.first():stageOverride;
        state->setText(replay.pairs.empty() ? "运行中    make "+stage :
            replay.group ? QString("正在分组重跑    %1 / %2    ·    第 %3 批")
                .arg(replay.started).arg(replay.pairs.size()).arg((replay.started-1)/2000+1):
            QString("正在调试    %1 / %2").arg(replay.started).arg(replay.pairs.size()));
        dialog.executionStage=stage;
        updateExecution();
#ifdef Q_OS_UNIX
        const bool viewerTarget=program=="make" && (args.first()=="gui" || args.first()=="cov_gui");
        proc.setChildProcessModifier([viewerTarget]{
            if (viewerTarget) ::signal(SIGPIPE,SIG_IGN);
            if (::setpgid(0,0)!=0) ::_exit(126);
        });
#endif
        proc.start(resolveProgramFromEnv(program,proc.processEnvironment()),args);
    };
    // Same sequential native process queue as existing replay. Exact group
    // tasks additionally freeze the original source/profile/parent. A
    // pre-launch drift never creates a fabricated result for the next pair.
    auto abortGroup=[=,&last,&replay,&dialog](const QString& why) {
        const auto left=replay.pairs.size()-replay.started;
        replay={};
        last.failed=true;last.state=why+QString(" · 剩余 %1 项未运行").arg(left);
        highlightStatus(true);state->setText(last.state);state->setToolTip(last.state.toHtmlEscaped());
        dialog.inFlight=false;dialog.finalizing=false;executionTimer->stop();
        if(setup)setup->setEnabled(true);
        if(dialog.updatePrimary)dialog.updatePrimary();
        if(onBusy)onBusy(false);
        if(strict)ack->setChecked(false);
        links(true);updateStart();cancel->setEnabled(false);
    };
    auto qualificationReady=[](const HistoryGroupIntent& group){
        try {
            const auto ctx=judge::environment();
            return (group.maxQualification=="FULL"||group.maxQualification=="LIMITED")&&
                (ctx.qualification=="FULL"||ctx.qualification=="LIMITED")&&
                (group.launchQualification.isEmpty()||group.launchQualification==QString::fromStdString(ctx.qualification))&&
                ctx.reasons.empty()&&!ctx.smoke;
        }catch(const std::exception&) {return false;}
    };
    const auto groupChildContext=[](judge::Context ctx,const HistoryGroupIntent& group){
        if(group.maxQualification=="LIMITED")ctx.qualification="LIMITED";
        ctx.smoke=false;return ctx;
    };
    // Verify the exact archived pair, log and E01 outcome, then bind the
    // proof's original identity. Reading it again at the real launch edge
    // detects a replaced parent even after asynchronous input capture.
    struct HotParentProof { QString qualification; QByteArray fingerprint; };
    const auto hotParentProof=[projectRoot](const HistoryIntent& intent,const HotInputs& inputs)
        -> std::optional<HotParentProof> {
        try {
            for(const auto& parent:readRunHistory(projectRoot).entries) {
                if(parent.summary.request.runId!=intent.parent)continue;
                if(parent.summary.request.transactions!=intent.transactions ||
                   !parent.source.difference(intent.original).isEmpty() ||
                   !compatibleHotFailure(parent,inputs))return {};
                const auto qualification=hotFailureQualification(parent,intent.pair);
                if(qualification.isEmpty())return {};
                const auto evidence=inspectHotEvidence(projectRoot,parent,intent.pair);
                if(!evidence.valid||!evidence.failed)return {};
                const auto task=std::find_if(parent.summary.tasks.cbegin(),parent.summary.tasks.cend(),
                    [&](const RunTask& t){return t.pair==intent.pair;});
                if(task==parent.summary.tasks.cend()||!task->judgment)return {};
                const auto logKey=parent.proof.directory+"/sim_"+intent.pair.first+"_"+intent.pair.second+".log";
                const auto digest=parent.proof.logs.value(logKey);
                if(digest.size()!=32)return {};
                const nlohmann::json identity={{"run",intent.parent.toStdString()},
                    {"task",intent.pair.first.toStdString()},{"seed",intent.pair.second.toStdString()},
                    {"transactions",intent.transactions.toStdString()},{"log",digest.toHex().toStdString()},
                    {"qualification",qualification.toStdString()},{"trust",parent.trustIdentity},
                    {"judgment",nlohmann::json::parse(task->judgment->json())}};
                return HotParentProof{qualification,QCryptographicHash::hash(
                    QByteArray::fromStdString(identity.dump()),QCryptographicHash::Sha256)};
            }
        }catch(const std::exception&){}
        return {};
    };
    const auto sameQualification=[](const judge::Context& a,const judge::Context& b) {
        return a.qualification==b.qualification&&a.smoke==b.smoke&&a.reasons==b.reasons;
    };
    // Recheck precisely the selected child's original evidence at its actual
    // launch edge. Do not re-read the entire parent manifest per child.
    const auto groupMemberStillSafe=[=](const HistoryGroupIntent& group,qsizetype i) {
        try {
            if(i<0||i>=group.pairs.size()||group.manifestIdentity.empty())return false;
            namespace fs=std::filesystem;
            const auto root=fs::canonical(sv::path_from_utf8(projectRoot.toStdString()));
            const auto directory="sim/log/run-"+group.parent.toStdString()+"/";
            const auto& pair=group.pairs.at(i);
            const auto tag=pair.first.toStdString()+"_"+pair.second.toStdString();
            const auto& member=group.selectedGroup.at("members").at(i);
            const auto safeFile=[&](const std::string& rel) {
                const auto file=root/sv::path_from_utf8(rel);
                if(!fs::is_regular_file(fs::symlink_status(file))||fs::canonical(file)!=file)
                    throw std::runtime_error("historical evidence path changed");
                return file;
            };
            const auto manifest=safeFile(directory+"triage_run.json");
            if(events::file_identity(sv::utf8(manifest))!=group.manifestIdentity)return false;
            const auto check=[&](const char* pathKey,const char* hashKey,const std::string& expected) {
                if(member.at(pathKey)!=expected)return false;
                const auto file=safeFile(expected);
                const auto before=events::file_identity(sv::utf8(file));
                return member.at(hashKey)==svut::sha256_file(file)&&
                    before==events::file_identity(sv::utf8(file))&&fs::canonical(file)==file;
            };
            return member.at("case")==pair.first.toStdString()&&member.at("seed")==pair.second.toStdString()&&
                check("log","raw_sha256",directory+"sim_"+tag+".log")&&
                check("sidecar","sidecar_sha256",directory+"judgment_"+tag+".json")&&
                events::file_identity(sv::utf8(manifest))==group.manifestIdentity;
        }catch(...){return false;}
    };
    const auto originalStillSafe=[=,&last,&replay,&dialog] {
        if(!replay.group && last.retryMode!="原样复现" && last.retryMode!="热复测")return true;
        if(last.retryMode=="热复测"){
            const auto hot=captureHotInputs(projectRoot,last.source.profile);
            if(!hot.ready()||hot.key!=dialog.hotKey||!last.source.difference(hot.source).isEmpty()||!dialog.hotGate)return false;
            const auto& gate=*dialog.hotGate;
            const auto verified=hotParentProof(gate.original,hot);
            if(!verified||verified->qualification!=gate.parentQualification||
               verified->fingerprint!=gate.parentFingerprint)return false;
            try {
                const auto now=judge::environment();
                const auto& frozen=last.ledger.summary().request.auditContext;
                // Match the original requested context, rather than
                // comparing an ambient FULL to the deliberately capped
                // LIMITED child. The actual child environment must also
                // carry the same frozen qualification; no stale or smoke
                // execution can inherit permission from the parent.
                const auto env=dialog.process.processEnvironment();
                auto processQualification=env.value("SVUT_QUALIFICATION","FULL");
                if(processQualification.isEmpty())processQualification="FULL";
                const auto processSmoke=env.value("SVUT_SMOKE");
                return sameQualification(now,gate.ambient)&&sameQualification(frozen,gate.child)&&
                    processQualification.toStdString()==gate.child.qualification&&
                    (processSmoke.isEmpty()||processSmoke=="0")&&env.value("SVUT_STALE_REASON").isEmpty()&&
                    last.source.usable()&&last.source.difference(captureSource(projectRoot,last.source.profile)).isEmpty();
            }catch(const std::exception&){return false;}
        }
        const auto profile=last.source.profile;
        if(!last.source.usable() || !last.source.difference(captureSource(projectRoot,profile)).isEmpty())return false;
        if(replay.group && (!qualificationReady(*replay.group)||
            !groupMemberStillSafe(*replay.group,replay.started-1)))return false;
        try {
            auto now=judge::environment();
            const auto original=last.ledger.summary().request.auditContext;
            if(replay.group){
                now=groupChildContext(now,*replay.group);
                const auto env=dialog.process.processEnvironment();
                const auto actual=env.value("SVUT_QUALIFICATION","FULL");
                if(actual.toStdString()!=now.qualification||env.value("SVUT_SMOKE")!="0")return false;
            }
            return now.qualification==original.qualification && now.smoke==original.smoke && now.reasons==original.reasons;
        }catch(...){return false;}
    };
    const auto rejectOriginal=[=,&dialog,&last,&replay] {
        if(replay.group) {
            // The just-assigned child has not started at all. Include it in
            // the remaining count, and create no fabricated child history.
            if(replay.started>0)--replay.started;
            abortGroup("分组原样重跑已阻止：启动前输入、原始证据或审计资格已变化");
        }else finish(last.retryMode=="热复测"?"无法启动：热复测输入或审计资格已变化":"无法启动：原样复现的输入或审计资格已变化");
    };
    auto launch=[=,&dialog,&last,&proc](const QStringList& args,QString note=QString(),
                                       QString program=QStringLiteral("make"),QString stageOverride=QString()) {
        // First actual child process of a verification request, including
        // replay. Capture the real launch environment without GUI blocking.
        // Subsequent compile/sim segments retain this immutable observation.
        if(!strict || !last.ledger.active() || last.ledger.summary().request.kind==RunKind::Tool)
            return launchProcess(args,note,program,stageOverride);
        if(last.trustRequest) {
            // A separate compile/sim segment still obeys the existing exact
            // replay gate immediately before its real subprocess launch.
            if(!originalStillSafe())return rejectOriginal();
            return launchProcess(args,note,program,stageOverride);
        }
        auto profile=last.source.profile;
        if(profile.isEmpty()) {
            auto selected=argument(args,"MODE");if(selected.isEmpty())selected="normal";
            profile=runProfile(selected,argument(args,"WAVE")=="1",argument(args,"COV")=="1");
        }
        last.trustRequest=trustRunRequest(projectRoot,profile,last.ledger.summary().request,proc.processEnvironment());
        const auto run=last.ledger.summary().request.runId;
        auto* watch=new QFutureWatcher<trust::Capture>(&dialog);
        dialog.checking=watch;
        state->setText("正在读取本次验证输入身份…");cancel->setEnabled(true);
        QObject::connect(watch,&QFutureWatcher<trust::Capture>::finished,&dialog,
            [=,&dialog,&last]{
                watch->deleteLater();
                if(dialog.checking!=watch || !dialog.inFlight || last.ledger.summary().request.runId!=run)return;
                dialog.checking=nullptr;cancel->setEnabled(false);
                last.trustOrigin=watch->result().identity;
                // The background U04 scan introduces an event-loop interval
                // after R03/D08's previous exact-input gate. Recheck the
                // frozen source and qualification at the actual launch edge;
                // a stale exact/group replay must never launch the worker.
                if(!originalStillSafe())return rejectOriginal();
                launchProcess(args,note,program,stageOverride);
            });
        auto pre=*last.trustRequest;pre.observeBuild=false;
        watch->setFuture(QtConcurrent::run(trust::capture,pre));
    };
    runNext=[=,&last,&replay,&dialog]{
        if(replay.group && (!qualificationReady(*replay.group) || !groupMemberStillSafe(*replay.group,replay.started) || !replay.group->original.difference(
            captureSource(projectRoot,replay.group->original.profile)).isEmpty())) {
            abortGroup("分组原样重跑已阻止：输入、原始证据或审计资格已变化");
            return;
        }
        dialog.clock.restart();
        dialog.startedAt=QDateTime::currentDateTime();
        dialog.exitCode=-1;
        const auto pair=replay.pairs.at(replay.started++);
        auto history=std::move(last.history);
        auto original=std::move(last.regression);
        const auto evidenceDir=last.evidenceDir;
        const auto revision=original.sourceRevision;
        auto originalDigests=std::move(last.logDigests);
        auto originalVcds=std::move(last.fullVcdDigests);
        auto originalJumps=std::move(last.waveJumpSources);
        auto originalTrust=std::move(last.trustByRun);
        last={};
        last.history=std::move(history);
        last.regression=std::move(original);
        last.evidenceDir=evidenceDir;
        last.revision=revision;
        last.evidenceRevision=revision;
        last.parentEvidenceRun=replay.group?replay.group->parent:last.regression.runId;
        if(replay.group) {
            last.source=replay.group->original;
            last.retryMode="原样分组重跑";last.retryDifference="输入已核对";
        }
        last.logDigests=std::move(originalDigests);
        last.fullVcdDigests=std::move(originalVcds);
        last.waveJumpSources=std::move(originalJumps);
        last.trustByRun=std::move(originalTrust);
        last.runId=QUuid::createUuid().toString(QUuid::WithoutBraces);
        last.testcase=pair.first;
        last.seed=pair.second;
        last.replayDir="replay-"+QUuid::createUuid().toString(QUuid::WithoutBraces);
        last.regression.debugDirs.insert(pair,last.replayDir);
        last.regression.debugRunIds.insert(pair,last.runId);
        if (strict) {
            RunRequest request;
            try {request.auditContext=judge::environment();request.auditContext.smoke=false;
                if(replay.group)request.auditContext=groupChildContext(request.auditContext,*replay.group);
                judge::bind_project(request.auditContext,sv::path_from_utf8(projectRoot.toStdString()));}
            catch(const std::exception&) {request.auditContext.qualification="UNSUPPORTED";}
            request.runId=last.runId;
            request.parentRun=last.parentEvidenceRun;
            request.kind=RunKind::Replay;
            request.target="all";
            request.testcase=pair.first;
            request.seed=pair.second;
            request.transactions=last.regression.transactions.isEmpty()?QString("100"):last.regression.transactions;
            request.requestedJobs=request.effectiveJobs=1;
            request.pairs={pair};
            last.ledger.begin(std::move(request));
        }
        const auto profile=replay.group?replay.group->original.profile:QStringLiteral("debug/1/0");
        target->setCurrentText("all");
        mode->setCurrentText(profile.section('/',0,0));
        tc->setCurrentText(pair.first);
        seed->setText(pair.second);
        count->setText(last.regression.transactions);
        QStringList args{"all","MODE="+profile.section('/',0,0),"TC="+pair.first,"SEED="+pair.second,
                         "WAVE="+profile.section('/',1,1),"COV="+profile.section('/',2,2),
                         "LOG_DIR=log/"+last.replayDir,"WAVE_DIR=wave/"+last.replayDir};
        if (!last.regression.transactions.isEmpty()) args<<"TXN_NUM="+last.regression.transactions;
        cancel->setEnabled(false);
        if (strict) {
            auto replayEnv=environment();
            replayEnv.insert("SVUT_SMOKE","0");replayEnv.insert("SVUT_REGRESS_POLICY","strict");
            if(replay.group&&last.ledger.active())replayEnv.insert("SVUT_QUALIFICATION",
                QString::fromStdString(last.ledger.summary().request.auditContext.qualification));
            replayEnv.remove("SVUT_RUN_EVENTS");
            replayEnv.remove("SVUT_WAVE_DIR");
            replayEnv.insert("SVUT_EVENT_RUN",last.runId);
            dialog.process.setProcessEnvironment(replayEnv);
        }
        launch(args,(replay.group?QStringLiteral("分组重跑 %1 / %2    %3    SEED=%4"):
                                  QStringLiteral("调试 %1 / %2    %3    SEED=%4"))
               .arg(replay.started).arg(replay.pairs.size()).arg(pair.first,pair.second));
    };
    auto enqueue=[=,&dialog,&last,&availableCases,&replay,&runNext](bool selected){
        if (!start->isEnabled() || !last.regression.requested || (selected && !output->hasSelection())) return;
        // Pairs come only from the strict result parser. Never use the editable
        // combo's current text as proof that an old case still exists.
        auto registry=availableCases;
        if (strict) {
            if (snapshot) dialog.refresh(snapshot());
            if (!start->isEnabled()) return;
            const auto disk=readDiskInputs(projectRoot);
            if (!disk.error.isEmpty() || disk.revision!=dialog.view.document["_revision"]) {
                highlightStatus(true);
                state->setText("磁盘版本无法核对，请重新加载后重试");
                return;
            }
            const auto block=replayBlock(projectRoot,disk,last.regression);
            if (!block.isEmpty()) {
                highlightStatus(true);
                state->setText(block);
                state->setToolTip(block.toHtmlEscaped());
                return;
            }
            registry=disk.registered;
            dialog.launchedRecipe=disk.recipe.identity;
        }
        const auto candidates=selected ? QList<RunPair>{{output->testcase(),output->seed()}} : last.regression.retries;
        for (const auto& pair:candidates) {
            if (registry.contains(pair.first)) replay.pairs.append(pair);
            else ++replay.skipped;
        }
        if (replay.pairs.empty()) {
            highlightStatus(true);
            state->setText(QString("用例已失效    跳过 %1 项").arg(replay.skipped));
            state->setToolTip(state->text());
            replay={};
            return;
        }
        links(false);
        if (setup) setup->setEnabled(false);
        start->setEnabled(false);
        highlightStatus(false);
        dialog.inFlight=true;
        if (dialog.updatePrimary) dialog.updatePrimary();
        dialog.requestTarget="replay";
        dialog.executionStage.clear();
        dialog.executionStart=QDateTime::currentDateTime();
        dialog.executionClock.restart();
        dialog.executionDuration=-1;
        if (strict) executionTimer->start();
        dialog.exitCode=-1;
        dialog.clock.restart();
        if (onBusy) onBusy(true);
        runNext();
    };
    QObject::connect(output->debugSelected,&QPushButton::clicked,&dialog,[=]{enqueue(true);});
    QObject::connect(output->retryFailed,&QPushButton::clicked,&dialog,[=]{enqueue(false);});
    QObject::connect(&proc,&QProcess::readyReadStandardOutput,&dialog,drain);
    QObject::connect(&proc,&QProcess::errorOccurred,&dialog,[=,&proc](QProcess::ProcessError error){
        if (error==QProcess::FailedToStart) {
            output->finish();
            finish("无法启动 make    "+proc.errorString());
        }
    });
    QObject::connect(&proc,&QProcess::finished,&dialog,[=,&dialog,&last,&compiling,&afterCompile,&proc](int rc,QProcess::ExitStatus how){
        drain();
        if (!dialog.stopping) dialog.exitCode=how==QProcess::NormalExit?rc:-1;
        // The actual top-level native/legacy recipe completed. Do not
        // manufacture proof from an observed executable or a success exit.
        dialog.pendingStamp={};
        output->finish();
        if (dialog.stopping) return;
        if (how==QProcess::CrashExit) {
#ifdef Q_OS_UNIX
            if (dialog.group>0) ::kill(-dialog.group,SIGKILL);
#endif
            finish("进程异常结束");
        } else if (rc!=0) finish(QString("执行失败    返回码 %1").arg(rc),true);
        else if (last.failed) finish("执行完成    日志含未通过项",true);
        else if (strict && dialog.requestTarget=="regress" && last.regression.requested &&
                 (!last.regression.total || last.regression.completed!=last.regression.total))
            finish("执行结束    回归结果不完整",true);
        else if (strict &&
                 (last.ledger.summary().request.kind==RunKind::Single ||
                  last.ledger.summary().request.kind==RunKind::Replay) &&
                 !last.ledger.singleConfirmedPass())
            finish("执行完成    未确认仿真通过",true);
        else finish("执行完成",true);
    });
    QObject::connect(&proc,&QProcess::started,&dialog,[=,&dialog,&proc,&last]{
        dialog.group=proc.processId();
#ifdef Q_OS_WIN
        if (!dialog.attach()) {
            proc.kill();
            output->feed("无法建立 Windows 进程组，已拒绝运行。\n");
            return;
        }
#endif
        if (strict) last.ledger.beginSegment(dialog.executionStage!="comp" &&
            last.ledger.summary().request.kind!=RunKind::Tool,dialog.executionStage=="all");
        cancel->setEnabled(true);
    });
    QObject::connect(cancel,&QPushButton::clicked,&dialog,[=,&dialog,&last,&proc]{
        if (dialog.checking) {
            // The worker owns only a path. Its eventual result must never
            // start make after a cancellation, even if another run has begun.
            dialog.checking=nullptr;
            if (last.command.isEmpty()) output->begin();
            output->finish();
            return finish("已停止");
        }
        const auto id=dialog.group;
        if (id<=0) return;
        dialog.stopping=true;
        cancel->setEnabled(false);
        state->setText("正在停止进程组…");
#ifdef Q_OS_UNIX
        ::kill(-id,SIGTERM);
#else
        TerminateJobObject(dialog.job,1);
#endif
        QTimer::singleShot(1200,&dialog,[=,&dialog,&proc]{
#ifdef Q_OS_UNIX
            // The make leader may exit before an unresponsive simulator.
            ::kill(-id,SIGKILL);
#else
            if (proc.processId()==id) proc.kill();
#endif
            if (proc.state()==QProcess::NotRunning) finish("已停止");
            else QObject::connect(&proc,&QProcess::finished,&dialog,[=,&dialog,&last,&compiling,&afterCompile]{finish("已停止");},Qt::SingleShotConnection);
        });
    });
    QObject::connect(start,&QPushButton::clicked,&dialog,[=,&dialog,&last,&proc,&compiling,&afterCompile,&replay,&runNext]{
        if (!dialog.canLeave()) return;
        const auto displayedRevision=dialog.view.document.value("_revision");
        if (strict && snapshot) dialog.refresh(snapshot());
        if (isPending() && (!ack->isChecked() || dialog.confirmation!=gateKey(dialog.view))) return;
        const auto t=target->currentText();
        DiskInputs disk;
        auto invalid=[=](const QString& error){
            highlightStatus(true);
            state->setText(error);
            state->setToolTip(error.toHtmlEscaped());
        };
        HotInputs hotInputs;
        const bool hotRequested=strict&&!dialog.intent.hotKey.isEmpty();
        if(hotRequested){
            hotInputs=captureHotInputs(projectRoot,dialog.intent.original.profile);
            if(!hotInputs.ready()||hotInputs.key!=dialog.intent.hotKey||
               !dialog.intent.hotExpected.difference(hotInputs.source).isEmpty())
                return invalid("热复测观察已失效，等待稳定保存");
            if(dialog.view.dirty||dialog.view.document.value("gui")["draft"].toBool())
                return invalid("热复测不可使用草稿或未应用配置");
        }
        if (strict) {
            disk=readDiskInputs(projectRoot,hotInputs.observedDrift);
            *recipe=disk.recipe;
            if (!disk.error.isEmpty()) return invalid("无法核对磁盘工程    "+disk.error);
            if(hotRequested&&disk.hasDraft)return invalid("磁盘存在未应用草稿，请先审阅，未启动热复测");
            if (!hotRequested && (disk.revision!=dialog.view.document["_revision"] || disk.revision!=displayedRevision)) {
                ack->setChecked(false);
                return invalid("磁盘版本已变化，请重新加载后重试");
            }
            if (!recipeBlock().isEmpty()) return invalid(recipeBlock());
            if (t=="regress" || t=="report" || t=="comp" || t=="all") {
                if (const auto err=cliCheckError(bundledCli()); !err.isEmpty()) return invalid(err);
            }
        }
        if(strict && !dialog.groupIntent.parent.isEmpty()) {
            auto group=dialog.groupIntent;
            if(t!="all" || group.pairs.isEmpty() || group.pairs.size()>10000 ||
               mode->currentText()!=group.original.profile.section('/',0,0) ||
               tc->currentText()!=group.pairs.first().first || seed->text()!=group.pairs.first().second ||
               count->text()!=group.transactions || !group.original.usable() || !qualificationReady(group) ||
               !group.original.difference(captureSource(projectRoot,group.original.profile)).isEmpty())
                return invalid("原样分组参数、输入或审计资格已变化；请退出后重新选择分组");
            try {
                namespace fs=std::filesystem;
                const auto root=fs::canonical(sv::path_from_utf8(projectRoot.toStdString()));
                const auto manifestPath=root/sv::path_from_utf8("sim/log/run-"+group.parent.toStdString()+"/triage_run.json");
                if(!fs::is_regular_file(fs::symlink_status(manifestPath))||fs::canonical(manifestPath)!=manifestPath)
                    return invalid("分组原始清单路径已变化");
#ifdef Q_OS_WIN
                // The parent manifest is shared by every child. Hold its read
                // handle without write/delete sharing so an ordinary Windows
                // writer cannot replace the accepted parent between children.
                const auto handle=CreateFileW(manifestPath.c_str(),GENERIC_READ,FILE_SHARE_READ,
                    nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
                if(handle==INVALID_HANDLE_VALUE)return invalid("无法锁定分组原始清单；未启动");
                group.manifestReadGuard=std::shared_ptr<void>(handle,[](void* h){CloseHandle(h);});
#endif
                group.manifestIdentity=events::file_identity(sv::utf8(manifestPath));
                const auto index=triage::inspect_history(sv::path_from_utf8(projectRoot.toStdString()),group.manifest);
                const auto checked=triage::summarize(index).json;
                const auto& groups=checked.at("groups");
                auto found=std::find(groups.begin(),groups.end(),group.selectedGroup);
                if(found==groups.end() || index.run!=group.parent.toStdString() ||
                   index.transactions!=group.transactions.toStdString() ||
                   index.profile!=group.original.profile.toStdString() ||
                   index.parameters!=group.original.state.toStdString() ||
                   index.context.at("build_inputs")!=group.original.inputs.toStdString() ||
                   index.context.at("rules_and_make")!=group.original.make.toStdString() ||
                   index.context.at("model_and_options")!=group.original.options.toStdString())
                    return invalid("分组原始证据或身份已变化，请刷新历史后再试");
                const auto& members=found->at("members");
                if(members.size()!=static_cast<size_t>(group.pairs.size()))
                    return invalid("分组任务数量不一致");
                const auto digest=svut::sha256_file(manifestPath);
                if(events::file_identity(sv::utf8(manifestPath))!=group.manifestIdentity||
                   fs::canonical(manifestPath)!=manifestPath)
                    return invalid("分组原始清单在核对期间变化");
                QSet<RunPair> unique;
                for(int i=0;i<group.pairs.size();++i) {
                    const auto& pair=group.pairs.at(i);
                    const auto& member=members.at(i);
                    if(!member.value("retryable",false) || member.at("run_manifest_sha256")!=digest ||
                       member.at("case")!=pair.first.toStdString() || member.at("seed")!=pair.second.toStdString() ||
                       !disk.registered.contains(pair.first) || unique.contains(pair))
                        return invalid("分组含未核验、失效或重复的任务；未启动");
                    unique.insert(pair);
                }
            }catch(const std::exception&) {return invalid("无法重新核对分组历史清单及原始日志；未启动");}
            auto history=std::move(last.history);
            last={};last.history=std::move(history);
            last.regression.runId=group.parent;
            last.regression.transactions=group.transactions;
            last.regression.sourceRevision=disk.revision.toString();
            last.regression.sourceMake=group.original.make;
            last.regression.sourceInputs=group.original.inputs;
            last.evidenceDir="run-"+group.parent;
            last.evidenceRevision=disk.revision.toString();
            group.launchQualification=QString::fromStdString(judge::environment().qualification);
            replay={};replay.pairs=group.pairs;replay.group=group;
            resetRetry();
            links(false);
            if(setup) setup->setEnabled(false);
            start->setEnabled(false);highlightStatus(false);
            dialog.launchedRecipe=disk.recipe.identity;
            dialog.inFlight=true;dialog.requestTarget="replay";dialog.executionStage.clear();
            dialog.executionStart=QDateTime::currentDateTime();
            dialog.executionClock.restart();dialog.executionDuration=-1;
            executionTimer->start();dialog.exitCode=-1;dialog.clock.restart();
            if(dialog.updatePrimary)dialog.updatePrimary();
            if(onBusy)onBusy(true);
            runNext();
            return;
        }
        const auto intent=dialog.intent;
        const bool fromHistory=strict && !intent.parent.isEmpty() && (t=="sim" || t=="all");
        const bool exact=fromHistory && intent.exact;
        const bool hot=fromHistory && !intent.hotKey.isEmpty();
        if(!intent.hotKey.isEmpty()&&!hot)return invalid("热复测只允许使用原始单任务配对");
        if(hot && (dialog.view.dirty||dialog.view.document.value("gui")["draft"].toBool()))
            return invalid("热复测不可使用草稿或未应用配置");
        const auto selectedMode=mode->currentText();
        bool requestWave=t=="regress"?wave->isChecked():selectedMode=="debug";
        bool requestCov=t=="regress"?cov->isChecked():selectedMode=="coverage";
        if (exact || hot) {
            if (!intent.original.usable() || intent.original.profile.section('/',0,0)!=selectedMode ||
                tc->currentText()!=intent.pair.first || seed->text()!=intent.pair.second ||
                count->text()!=intent.transactions)
                return invalid("原样复现的用例、种子、事务数或模式已改变，请退出重跑后再设置");
            requestWave=intent.original.profile.section('/',1,1)=="1";
            requestCov=intent.original.profile.section('/',2,2)=="1";
        }
        SourceSnapshot source;
        if (strict && (t=="sim" || t=="all" || t=="regress"))
            source=captureSource(projectRoot,runProfile(selectedMode,requestWave,requestCov));
        QString difference;
        if (fromHistory) {
            difference=intent.original.difference(source);
            if (exact && !difference.isEmpty()) return invalid("原样复现已阻止  "+difference);
            if (tc->currentText()!=intent.pair.first || seed->text()!=intent.pair.second ||
                count->text()!=intent.transactions)
                difference+=(difference.isEmpty()?"":"、")+QStringLiteral("用例、种子或事务数");
        }
        QStringList args{t,"MODE="+selectedMode};
        std::optional<Session::HotGate> hotGate;
        if(hot) {
            const auto checked=captureHotInputs(projectRoot,intent.original.profile);
            if(!checked.ready()||checked.key!=intent.hotKey||!intent.hotExpected.difference(checked.source).isEmpty()||
               !intent.hotExpected.difference(source).isEmpty())
                return invalid("热复测输入或接口在确认前已变化，等待稳定保存");
            const auto proof=hotParentProof(intent,checked);
            if(!proof)return invalid("热复测原失败任务的归档证据不再可核验");
            try {
                auto context=judge::environment();
                if(context.smoke||!context.reasons.empty()||
                   (context.qualification!="FULL"&&context.qualification!="LIMITED"))
                    return invalid("热复测资格变化，原失败任务未启动");
                auto child=context;
                // Allow a physical, non-smoke LIMITED functional failure to
                // be diagnosed, not signed off. The new child is judged on
                // its own original evidence and cannot exceed its parent.
                if(proof->qualification=="LIMITED")child.qualification="LIMITED";
                hotGate=Session::HotGate{intent,proof->qualification,proof->fingerprint,context,child};
            }catch(const std::exception&){return invalid("热复测资格变化，原失败任务未启动");}
        }
        if (exact || hot) args<<"WAVE="+QString::number(requestWave)<<"COV="+QString::number(requestCov);
        auto append=[&](QString key,QString value,const QRegularExpression& re,bool optional=false){
            value=value.simplified();
            if (optional && value.isEmpty()) return true;
            if (!re.match(value).hasMatch()) {
                highlightStatus(true);
                state->setText("参数无效    "+key);
                return false;
            }
            args<<key+"="+value;
            return true;
        };
        static const QRegularExpression nameRe("^[A-Za-z_][A-Za-z0-9_]*$");
        static const QRegularExpression digitsRe("^[0-9]+$");
        static const QRegularExpression posIntRe("^[1-9][0-9]*$");
        static const QRegularExpression namesListRe("^[A-Za-z_][A-Za-z0-9_]*( [A-Za-z_][A-Za-z0-9_]*)*$");
        static const QRegularExpression seedsListRe("^[0-9]+( [0-9]+)*$");
        const bool attachesCase=t=="all" || t=="sim" || t=="gui" || t=="cov_gui";
        const bool attachesCount=t=="all" || t=="sim" || t=="regress";
        if (attachesCase) {
            if (!append("TC",tc->currentText(),nameRe) || !append("SEED",seed->text(),digitsRe,true)) return;
            if (strict && !disk.registered.contains(tc->currentText()))
                return invalid("该用例未在磁盘注册，请回写或选择已注册用例");
        }
        if (attachesCount && !append("TXN_NUM",count->text(),posIntRe,true)) return;
        if (t=="regress") {
            auto names=cases->text().simplified().split(' ',Qt::SkipEmptyParts);
            auto seedTokens=seeds->text().simplified().split(' ',Qt::SkipEmptyParts);
            names.removeDuplicates();
            seedTokens.removeDuplicates(); // text tokens; preserve leading zeroes
            if (!append("REGRESS_TCS",names.join(' '),namesListRe) ||
                !append("REGRESS_SEEDS",seedTokens.join(' '),seedsListRe)) return;
            const auto jobText=strict?rawJobs->text():QString::number(jobs->value());
            static const QRegularExpression jobPattern("^(?:[1-9]|[1-5][0-9]|6[0-4])$");
            if (!jobPattern.match(jobText).hasMatch()) return invalid("并发数必须为 1–64 的整数，无前导零");
            if (strict) {
                for (const auto& n:names) if (!disk.registered.contains(n))
                    return invalid("无法回归未注册或失效的磁盘用例    "+n);
                QSet<QString> numericalSeeds;
                for (const auto& token:seedTokens) {
                    auto normalized=token;
                    while (normalized.size()>1 && normalized.front()==u'0') normalized.remove(0,1);
                    if (numericalSeeds.contains(normalized))
                        return invalid("存在数值相同但拼写不同的种子，请保留一种写法");
                    numericalSeeds.insert(normalized);
                }
                if (seedTokens.size()>1000 || names.size()>10000/seedTokens.size() ||
                    names.join(' ').toUtf8().size()+seedTokens.join(' ').toUtf8().size()>20000)
                    return invalid("任务或参数过多，请拆批回归");
            }
            args<<"REGRESS_JOBS="+jobText<<"REGRESS_WAVE="+QString::number(wave->isChecked())
                <<"REGRESS_COV="+QString::number(cov->isChecked());
        }
        QString explicitWave;
        if (strict && t=="gui") {
            const RunPair pair{tc->currentText(),seed->text().simplified()};
            explicitWave=last.regression.debugDirs.value(pair);
            if (explicitWave.isEmpty()) explicitWave=last.evidenceDir;
        }
        auto history=std::move(last.history);
        auto proof=std::move(last.normalBuild);
        RegressionRecord original;
        QString evidenceDir, evidenceRevision, parentEvidenceRun;
        const auto runId=QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (strict && (t=="regress" || t=="all" || t=="sim" || t=="comp")) {
            evidenceDir="run-"+runId;
            evidenceRevision=disk.revision.toString();
            args<<"LOG_DIR=log/"+evidenceDir<<"WAVE_DIR=wave/"+evidenceDir;
        } else if (strict && (t=="report" || t=="gui" || t=="cov_gui")) {
            evidenceDir=last.evidenceDir;
            evidenceRevision=last.evidenceRevision;
            parentEvidenceRun=last.parentEvidenceRun.isEmpty()?last.runId:last.parentEvidenceRun;
            if (t=="report" && !evidenceDir.isEmpty()) args<<"LOG_DIR=log/"+evidenceDir;
        }
        if (fromHistory) parentEvidenceRun=intent.parent;
        auto env=strict?environment():proc.processEnvironment();
        const auto selectedPolicy=t=="regress"&&regressionPolicy->currentData().toString()=="allow-smoke"?
            sim::RegressionPolicy::AllowSmoke:sim::RegressionPolicy::Strict;
        if(strict){
            // Per-launch context overrides inherited smoke/policy.
            // Raw evidence and independent protected authority still
            // determine the actual per-task verdict and qualification.
            env.insert("SVUT_SMOKE","0");
            env.insert("SVUT_REGRESS_POLICY",QString::fromLatin1(sim::regression_policy_key(selectedPolicy).data()));
        }
        if(hotGate&&hotGate->child.qualification!=hotGate->ambient.qualification)
            env.insert("SVUT_QUALIFICATION",QString::fromStdString(hotGate->child.qualification));
        // The event stream must carry the same run UUID as the RunRequest.
        // Historical replay creates a new UUID while retaining parentRun in
        // the ledger, rather than masquerading as original evidence.
        if (strict && (t=="all" || t=="sim" || t=="regress"))
            env.insert("SVUT_EVENT_RUN",runId);
        else env.remove("SVUT_EVENT_RUN");
        env.remove("SVUT_TRIAGE_CONTEXT");
        if (strict && t=="regress") {
            env.insert("SVUT_RUN_EVENTS",runId);
            if(source.usable()) {
                const auto txn=argument(args,"TXN_NUM").isEmpty()?env.value("TXN_NUM","100"):argument(args,"TXN_NUM");
                nlohmann::json context={{"project",projectKey.toStdString()},{"run_id",runId.toStdString()},
                    {"revision",source.state.toStdString()},{"build_inputs",source.inputs.toStdString()},
                    {"rules_and_make",source.make.toStdString()},{"model_and_options",source.options.toStdString()},
                    {"profile",source.profile.toStdString()},{"transactions",txn.toStdString()}};
                env.insert("SVUT_TRIAGE_CONTEXT",QString::fromStdString(context.dump()));
            }
            if (!evidenceDir.isEmpty()) env.insert("SVUT_WAVE_DIR","wave/"+evidenceDir);
        } else {
            env.remove("SVUT_RUN_EVENTS");
            env.remove("SVUT_WAVE_DIR");
        }
        proc.setProcessEnvironment(env);
        QString waveDir;
        QHash<QString,QByteArray> savedDigests,savedVcds;
        QHash<QString,nlohmann::json> savedTrust,savedJumps;
        if ((t=="gui" || (strict && (t=="report" || t=="cov_gui"))) && last.regression.requested) {
            original=std::move(last.regression);
            savedDigests=std::move(last.logDigests);
            savedVcds=std::move(last.fullVcdDigests);
            savedJumps=std::move(last.waveJumpSources);
            savedTrust=std::move(last.trustByRun);
            if (!strict) waveDir=original.debugDirs.value({tc->currentText().simplified(),seed->text().simplified()});
        }
        if (strict) waveDir=explicitWave;
        if (!waveDir.isEmpty()) args<<"WAVE_DIR=wave/"+waveDir;
        last={};
        last.runId=runId;
        last.evidenceDir=evidenceDir;
        last.evidenceRevision=evidenceRevision;
        last.parentEvidenceRun=parentEvidenceRun;
        last.source=source;
        last.sampledCondition=disk.sampledCondition;
        last.diskStimulus=disk.diskStimulus;
        if (fromHistory) {
            last.retryMode=hot?"热复测":exact?"原样复现":"当前工程重跑";
            last.retryDifference=difference.isEmpty()?"输入已核对":difference;
        }
        dialog.hotKey=hot?intent.hotKey:QString{};
        dialog.hotGate=std::move(hotGate);
        if (fromHistory || t=="regress") resetRetry();
        last.logDigests=std::move(savedDigests);
        last.fullVcdDigests=std::move(savedVcds);
        last.waveJumpSources=std::move(savedJumps);
        last.trustByRun=std::move(savedTrust);
        last.revision=disk.revision.toString();
        queueRows->clear();
        queue->clear();
        dialog.requestTarget=t;
        dialog.executionStage.clear();
        dialog.executionStart=QDateTime::currentDateTime();
        dialog.executionClock.restart();
        dialog.executionDuration=-1;
        if (strict) executionTimer->start();
        dialog.launchedRecipe=disk.recipe.identity;
        dialog.exitCode=-1;
        dialog.clock.restart();
        dialog.startedAt=QDateTime::currentDateTime();
        if (t=="regress") {
            last.regression.requested=true;
            last.regression.transactions=count->text().simplified();
            if (strict) {
                if (!isolated) QSettings("SVUT","Studio").setValue(jobsKey,rawJobs->text());
                auto names=cases->text().simplified().split(' ',Qt::SkipEmptyParts);
                auto tokens=seeds->text().simplified().split(' ',Qt::SkipEmptyParts);
                names.removeDuplicates();
                tokens.removeDuplicates();
                last.regression.runId=runId;
                last.regression.sourceRevision=disk.revision.toString();
                last.regression.sourceMake=source.make;
                last.regression.sourceInputs=source.inputs;
                last.regression.total=int(names.size()*tokens.size());
                last.regression.requestedPairs.reserve(last.regression.total);
                last.regression.taskStates.reserve(last.regression.total);
                const int visibleCap=qMin(2000,last.regression.total);
                queueRows->reserve(visibleCap);
                QList<QTreeWidgetItem*> batch;
                batch.reserve(visibleCap);
                const QString pendingLabel=QStringLiteral("待分配");
                for (const auto& n:names) for (const auto& seed:tokens) {
                    const RunPair pair{n,seed};
                    last.regression.requestedPairs.append(pair);
                    last.regression.taskStates.insert(pair,pendingLabel);
                    if (batch.size()<2000) {
                        auto* row=new QTreeWidgetItem({n,seed,pendingLabel});
                        queueRows->insert(pair,row);
                        batch.append(row);
                    }
                }
                if (!batch.isEmpty()) {
                    queue->setUpdatesEnabled(false);
                    queue->addTopLevelItems(batch);
                    queue->setUpdatesEnabled(true);
                }
                queueTimer->start();
            }
        } else if (original.requested) {
            last.regression=std::move(original);
            last.replayDir=waveDir;
        }
        last.history=std::move(history);
        refreshQueue();
        if (attachesCase) {
            last.testcase=argument(args,"TC");
            last.seed=argument(args,"SEED");
            if (strict && last.seed.isEmpty()) {
                const auto supplied=env.value("SEED",QString("123456")).trimmed();
                if (digitsRe.match(supplied).hasMatch()) last.seed=supplied;
            }
        }
        if (strict) {
            RunRequest request;
            try {
                request.auditContext=dialog.hotGate?dialog.hotGate->child:judge::environment();
                request.auditContext.smoke=false;
                judge::bind_project(request.auditContext,sv::path_from_utf8(projectRoot.toStdString()));
            }
            catch(const std::exception&) {request.auditContext.qualification="UNSUPPORTED";}
            request.runId=runId;
            request.target=t;
            request.parentRun=parentEvidenceRun;
            request.testcase=last.testcase;
            request.seed=last.seed;
            request.transactions=argument(args,"TXN_NUM");
            if (attachesCount && request.transactions.isEmpty()) {
                const auto supplied=env.value("TXN_NUM",QString("100")).trimmed();
                if (posIntRe.match(supplied).hasMatch()) request.transactions=supplied;
            }
            if (t=="regress") {
                last.regression.transactions=request.transactions;
                request.kind=RunKind::Regression;
                request.regressionPolicy=selectedPolicy;
                request.pairs=last.regression.requestedPairs;
                request.authoritativeEvents=env.value("SVUT_RUN_EVENTS")==runId;
                request.requestedJobs=argument(args,"REGRESS_JOBS").toInt();
                request.effectiveJobs=qMin(request.requestedJobs,int(request.pairs.size()));
            } else if (t=="all" || t=="sim") {
                request.kind=RunKind::Single;
                if (!request.testcase.isEmpty() && request.testcase!="all") {
                    request.pairs={{request.testcase,request.seed}};
                    request.requestedJobs=request.effectiveJobs=1;
                }
            } else request.kind=RunKind::Tool;
            last.ledger.begin(std::move(request));
            // Only reset when this launch has passed all guards and has
            // frozen its own policy; the following run is strict again.
            regressionPolicy->setCurrentIndex(0);
        }
        links(false);
        if (setup) setup->setEnabled(false);
        start->setEnabled(false);
        highlightStatus(false);
        dialog.inFlight=true;
        if (dialog.updatePrimary) dialog.updatePrimary();
        if (onBusy) onBusy(true);
        if (strict) refreshQueue();
        if (t!="regress" && t!="all" && t!="sim" && t!="comp") {
            last.normalBuild=std::move(proof);
            return launch(args);
        }

        // Always execute the user's real top-level recipe. Stock comp
        // delegates to native cache under its own lock, yielding a verified
        // HIT without a real compiler invocation. A customized/legacy
        // recipe may compile conservatively; never bypass its side effects
        // or synthesize a cache manifest in Studio.
        const auto runRecipe=[=](const Build& preview) {
            auto command=args;
            if(t=="sim")command[0]="all";
            QString note=preview.cachePreview;
            if(t=="sim")note+=(note.isEmpty()?"":"\n")+QString("由 make all 执行原始编译规则并核对可执行产物。");
            launch(command,note);
        };
        if(strict) {
            checkStrict(env,selectedMode,requestWave,requestCov,runRecipe);
        } else if(t=="regress" || mode->currentText()!="normal") {
            runRecipe({});
        } else {
            check(runRecipe);
        }
    });
    dialog.refresh=[=,&dialog,&availableCases](const RunSnapshot& current) {
        if (!dialog.canLeave()) return;
        const bool changed=gateKey(current)!=gateKey(dialog.view);
        if (changed) {
            dialog.view=current;
            regressionPolicy->setCurrentIndex(0);
            // The list is presentation only. Confirm registration against disk at start.
            const auto next=configuredCases(current.document);
            if (next!=availableCases) {
                QSignalBlocker block(tc);
                const auto former=tc->currentText();
                tc->clear();
                auto names=next.values();
                names.sort(Qt::CaseInsensitive);
                tc->addItems(names);
                tc->setCurrentIndex(tc->findText(former));
                availableCases=next;
            }
            ack->setChecked(false);
            if (strict) *recipe=selectMake(projectRoot,current.document["dut"]["module"].toString());
        }
        ack->setVisible(isPending());
        preview->setVisible(isPending() && allowJump);
        if (dialog.updatePrimary) dialog.updatePrimary();
        updateNotice();
        updateStart();
        links(true);
    };
    if (strict) {
        auto updateWork=[=]{
            auto names=cases->text().simplified().split(' ',Qt::SkipEmptyParts);
            auto tokens=seeds->text().simplified().split(' ',Qt::SkipEmptyParts);
            names.removeDuplicates();
            tokens.removeDuplicates();
            const qint64 total=qint64(names.size())*qint64(tokens.size());
            bool ok=false;
            const auto jobs=rawJobs->text().toInt(&ok);
            workload->setText(QString("%1 项任务 · %2 并行")
                                  .arg(total).arg(ok && jobs>=1 && jobs<=64?qMin(total,qint64(jobs)):0));
        };
        QObject::connect(cases,&QLineEdit::textChanged,&dialog,updateWork);
        QObject::connect(seeds,&QLineEdit::textChanged,&dialog,updateWork);
        QObject::connect(rawJobs,&QLineEdit::textChanged,&dialog,updateWork);
        QObject::connect(allCases,&QPushButton::clicked,&dialog,[=,&dialog]{
            if (snapshot) dialog.refresh(snapshot());
            const auto disk=readDiskInputs(projectRoot);
            if (!disk.error.isEmpty() || disk.revision!=dialog.view.document["_revision"]) {
                state->setText("磁盘版本无法核对，请重新加载后重试");
                return;
            }
            auto names=disk.registered.values();
            names.sort(Qt::CaseInsensitive);
            cases->setText(names.join(' '));
        });
        updateWork();
    }
    dialog.dispatch=[=,&dialog](const QStringList& names,bool regression,bool launchNow) {
        if (!dialog.canLeave() || names.empty() || (!regression && names.size()!=1)) return;
        resetRetry();
        regressionPolicy->setCurrentIndex(0);
        if (snapshot) dialog.refresh(snapshot());
        if (regression) {
            target->setCurrentText("regress");
            cases->setText(names.join(' '));
        } else {
            target->setCurrentText("all");
            auto i=tc->findText(names.first());
            if (i<0) { tc->addItem(names.first()); i=tc->count()-1; }
            tc->setCurrentIndex(i);
        }
        if (dialog.configure) dialog.configure(!launchNow);
        if (launchNow && start->isEnabled()) start->click();
    };
    dialog.stage=[=,&dialog](const HistoryIntent& intent) {
        if (!strict || !dialog.canLeave() || intent.parent.isEmpty()) return;
        dialog.groupIntent={};
        dialog.intent=intent;
        seed->setText(intent.pair.second);
        if (!intent.transactions.isEmpty()) count->setText(intent.transactions);
        if (intent.exact||!intent.hotKey.isEmpty()) mode->setCurrentText(intent.original.profile.section('/',0,0));
        const auto profile=(intent.exact||!intent.hotKey.isEmpty())?intent.original.profile:
            runProfile(mode->currentText(),mode->currentText()=="debug",mode->currentText()=="coverage");
        const auto diff=intent.original.difference(captureSource(projectRoot,profile));
        retryText->setText((!intent.hotKey.isEmpty()?QStringLiteral("热复测"):intent.exact?QStringLiteral("原样复现"):QStringLiteral("当前工程重跑"))+
            "  ·  父运行 "+intent.parent+"  ·  "+(diff.isEmpty()?"输入已核对":diff));
        retryBanner->show();
    };
    dialog.hotLaunch=[=,&dialog,&last](const HistoryIntent& intent)->QString {
        if(!strict||!dialog.canLeave()||intent.hotKey.isEmpty()||intent.parent.isEmpty())return {};
        if(snapshot)dialog.refresh(snapshot());
        if(dialog.view.dirty||dialog.view.document.value("gui")["draft"].toBool())return {};
        if(dialog.dispatch)dialog.dispatch({intent.pair.first},false,false);
        if(dialog.stage)dialog.stage(intent);
        if(dialog.intent.hotKey!=intent.hotKey||tc->currentText()!=intent.pair.first)return {};
        // The explicit E08 action consents to exactly the stable current
        // disk snapshot. It never accepts GUI draft, stale reviewed edits,
        // unregistered tasks, or skips readDiskInputs/revision validation.
        if(isPending())ack->setChecked(true);
        const auto previous=last.runId;
        if(!start->isEnabled())return {};
        start->click();
        return dialog.inFlight&&last.runId!=previous?last.runId:QString{};
    };
    dialog.stageGroup=[=,&dialog](const HistoryGroupIntent& group) {
        if(!strict || !dialog.canLeave() || group.parent.isEmpty() || group.pairs.isEmpty() || !group.original.usable()) return;
        dialog.intent={};dialog.groupIntent=group;
        target->setCurrentText("all");
        mode->setCurrentText(group.original.profile.section('/',0,0));
        tc->setCurrentText(group.pairs.first().first);
        seed->setText(group.pairs.first().second);
        count->setText(group.transactions);
        retryText->setText(QString("原样分组重跑（%1 项 · %2 批） · 父运行 %3 · 保留原始配对及参数")
            .arg(group.pairs.size()).arg((group.pairs.size()+1999)/2000).arg(group.parent));
        retryBanner->show();
        if(dialog.configure)dialog.configure(true);
        updateStart();
    };
    dialog.failures=[=](bool only){output->restoreSelection(only);};
    output->restoreSelection(false);
    return session;
}
}

QString runSurfaceStyle(bool dark) {
    const auto card=QString(dark?"#1E293B":"#FFFFFF"), canvas=QString(dark?"#0F172A":"#F8FAFC");
    const auto border=QString(dark?"#334155":"#E2E8F0"), head=QString(dark?"#273549":"#F1F5F9");
    const auto muted=QString(dark?"#94A3B8":"#475569"), ink=QString(dark?"#F1F5F9":"#0F172A");
    const auto lightInk=QString(dark?"#5EEAD4":"#0F766E"), lightBg=QString(dark?"#134E4A":"#F0FDFA");
    const auto accent=QString(dark?"#14B8A6":"#0F766E"), accentHover=QString(dark?"#0D9488":"#115E59");
    const auto codeBg=QString(dark?"#0F172A":"#F8FAFC");
    return QString(R"css(
        #runLinks { background:transparent; }
        #runPage, #runHistory, #runScroll, #runOutputCanvas,
        #runPresentationCanvas, #runTraceCanvas, #runResultsCanvas,
        #runLeftColumn, #runRightColumn, #runSingleScroll, #runRegressionScroll { background:%1; }
        #runPage QLabel, #runHistory QLabel { background:transparent; }
        #runPage #runDivider { background:%3; }
        #runCard, #runSingleCard, #runRegressionCard, #runConsoleCard {
            background:%2; border:1px solid %3; border-radius:8px;
        }
        #runCard QLabel, #runCard QCheckBox,
        #runSingleCard QLabel, #runSingleCard QCheckBox,
        #runRegressionCard QLabel, #runRegressionCard QCheckBox,
        #runConsoleCard QLabel, #runConsoleCard QCheckBox { background:transparent; }
        #runSingleScroll QWidget, #runRegressionScroll QWidget, #runIssueScroll, #runIssueScroll QWidget { background:transparent; }
        #runCardFooter {
            background:%4;
            border-top:1px solid %3;
            border-bottom-left-radius:7px;
            border-bottom-right-radius:7px;
        }
        #runPage #runStatus { color:%5; font-weight:normal; }
        #runPage #runStatus[problem="true"] { color:%9; font-weight:bold; }
        #runPage #runField { color:%6; font-weight:600; font-size:12px; }
        #runPage #runRisk { background:%10; color:%11; border-radius:4px; padding:4px 8px; }
        #runPage #runWarning { background:%10; color:%11; border-radius:6px; padding:8px 12px; }
        #runPage #runWarning[stopped="true"], #runPage #runVerified[verified="true"] {
            background:%12; color:%13; border-radius:4px; padding:4px 8px;
        }
        #runPage #runVerified { color:%5; }
        #runPage #runInfoTag {
            background:%7; color:%8; border-radius:6px; padding:7px 11px;
        }
        #runPage QLineEdit, #runPage QComboBox { min-height:24px; padding:4px 8px; border-radius:6px; }
        #runPage QPushButton[runPrimary="true"]:enabled, #runPage #start:enabled, #runPage #debugSelected:enabled {
            background:%14; color:#FFFFFF; border:1px solid %14; border-radius:6px; font-weight:600; }
        #runPage QPushButton[runPrimary="true"]:hover:enabled, #runPage #start:hover:enabled, #runPage #debugSelected:hover:enabled {
            background:%15; border-color:%15; color:#FFFFFF; }
        #runPage #runMetricColumn { background:%2; border-right:1px solid %3; }
        #runPage #runMetricValue { font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas"; font-size:22px; font-weight:700; color:%6; }
        #runPage #runMetricValue[verdict="pass"] { color:%13; }
        #runPage #runMetricValue[verdict="fail"] { color:%9; }
        #runPage #runProgress { background:%3; border:none; border-radius:3px; }
        #runPage #runProgress::chunk { background:%14; border-radius:3px; }
        #runPage QTreeWidget, #runHistory QTreeWidget { background:%2; border:none; }
        #runHistory QTabWidget::pane { border:none; border-top:1px solid %3; }
        #runHistory QTabBar::tab {
            background:%2; color:%5; border-bottom:2px solid transparent; padding:5px 13px; }
        #runHistory QTabBar::tab:hover { color:%6; background:%4; }
        #runHistory QTabBar::tab:selected { color:%8; border-bottom-color:%14; font-weight:bold; }
        #runHistory #runHistoryNextFailure { background:%7; color:%8; border-color:%7; font-weight:bold; }
        #runHistory #runHistoryNextFailure:hover { border-color:%14; }
        #runHistory QTreeView::item:selected { background:%7; color:%8; }
        #runHistory #runHistoryEvidence {
            background:%16; color:%6; padding:6px 8px; font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas",monospace; }
        #runPage QTreeView::item, #runHistory QTreeView::item { min-height:30px; border-bottom:1px solid %3; }
        #runPage QHeaderView::section, #runHistory QHeaderView::section {
            background:%4; color:%5; padding:7px 8px; border:0; border-bottom:1px solid %3; font-size:12px; font-weight:600; }
        #runPage #console, #runPage #evidence, #runPage #runExcerpt, #runHistory #runHistoryLog {
            background:%16; color:%6; border:1px solid %3; border-radius:6px;
            padding:8px 10px; selection-background-color:%7; selection-color:%8; }
    )css").arg(canvas,card,border,head,muted,ink,lightBg,lightInk)
        .arg(dark?"#F87171":"#B91C1C",dark?"#451A03":"#FEF3C7",dark?"#FBBF24":"#B45309",
             dark?"#14532D":"#DCFCE7",dark?"#4ADE80":"#15803D",accent,accentHover,codeBg);
}

QWidget* createRunPage(QWidget* owner,const QString& root,std::shared_ptr<RunRecord> record,
                       std::function<RunSnapshot()> snapshot,std::function<void(Jump)> onJump,
                       std::function<void(bool)> onBusy,bool isolated) {
    if (!snapshot) return nullptr;
    const auto initial=snapshot();
    return makeSession(owner,root,initial,std::move(record),std::move(snapshot),std::move(onJump),
                       std::move(onBusy),true,!isolated,isolated);
}

void refreshRunPage(QWidget* page,const RunSnapshot& snapshot) {
    if (auto p=dynamic_cast<Session*>(page)) p->refresh(snapshot);
}
void setRunQuickMode(QWidget* page,bool quick){
    if(auto* p=dynamic_cast<Session*>(page)){
        p->quickMode=quick;
        if(p->updatePrimary)p->updatePrimary();
    }
}
void setRunResponsive(QWidget* page,bool compact){
    if(auto* p=dynamic_cast<Session*>(page)){
        if(auto* split=p->findChild<QSplitter*>("runUpperConsoleSplit"))split->setMinimumHeight(compact?640:0);
        const bool changed=p->property("runResponsiveCompact").toBool()!=compact;
        p->setProperty("runResponsiveCompact",compact);
        if(changed&&p->updatePrimary)p->updatePrimary();
    }
}
void selectRunFailures(QWidget* page,bool failedOnly) {
    if (auto p=dynamic_cast<Session*>(page); p && p->canLeave()) p->failures(failedOnly);
}
void stageHistoryRun(QWidget* page,const HistoryIntent& intent) {
    if (auto p=dynamic_cast<Session*>(page); p && p->stage) p->stage(intent);
}
QString launchHotHistoryRun(QWidget* page,const HistoryIntent& intent) {
    if(auto p=dynamic_cast<Session*>(page);p&&p->hotLaunch)return p->hotLaunch(intent);
    return {};
}
void stageHistoryGroup(QWidget* page,const HistoryGroupIntent& intent) {
    if(auto p=dynamic_cast<Session*>(page);p && p->stageGroup) p->stageGroup(intent);
}
void dispatchRunPage(QWidget* page,const QStringList& names,bool regression,bool launch) {
    if (auto p=dynamic_cast<Session*>(page)) p->dispatch(names,regression,launch);
}

Jump simulate(QWidget* owner,const QString& root,const QJsonObject& document,bool dirty,
              std::shared_ptr<RunRecord> previous,bool stale,bool failuresOnly) {
    struct Dialog : QDialog {
        using QDialog::QDialog;
        Session* content=nullptr;
        void reject() override {
            if (!content || content->canLeave()) QDialog::reject();
        }
        void closeEvent(QCloseEvent* e) override {
            if (content && !content->canLeave()) e->ignore();
            else QDialog::closeEvent(e);
        }
    } dialog(owner);
    dialog.setObjectName("activity");
    dialog.setWindowTitle("仿真与回归  ·  "+document["dut"]["module"].toString());
    sizeForScreen(dialog,1120,738);
    auto layout=new QVBoxLayout(&dialog);
    layout->setContentsMargins(0,0,0,0);
    Jump result;
    dialog.content=makeSession(&dialog,root,{document,dirty,stale},std::move(previous),{},
        [&](Jump jump){ result=std::move(jump); dialog.reject(); },{},false,owner!=nullptr);
    layout->addWidget(dialog.content);
    if (!owner) {
        QListWidget nav;
        styleStudio(&dialog,&nav,false,14);
    }
    dialog.content->failures(failuresOnly);
    dialog.exec();
    dialog.content->diagnostics->rememberSelection();
    return result;
}
} // namespace svut::desktop
