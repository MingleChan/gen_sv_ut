#include "gui/frozen_interface.hpp"
#include "gui/hot_reverify.hpp"
#include "gui/trust_hud.hpp"
#include "core/impact.hpp"
#include "core/project.hpp"
#include "core/project_ir_sources.hpp"
#include "core/sv_text.hpp"
#include "sim/cache_explain.hpp"
#include <QtConcurrent>
#include <QtWidgets>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QElapsedTimer>
#include <QTimer>
#include <algorithm>
#include <set>
#include <sstream>
namespace svut::desktop {
namespace {
using J=nlohmann::json;
using std::string;
QString qt(const string& s){return QString::fromStdString(s);}
string utf(const QString& s){return s.toUtf8().toStdString();}
std::filesystem::path fs(const QString& s){return sv::path_from_utf8(utf(s));}
bool digest(const QString& s){return QRegularExpression("\\A[0-9a-f]{64}\\z").match(s).hasMatch();}
bool badPair(const RunPair& p){return p.first.isEmpty()||p.second.isEmpty()||p.first=="all";}
}
QString hotFailureQualification(const RunHistoryEntry& e,const RunPair& p) {
    if(badPair(p)||!e.source.usable()||e.summary.request.transactions.isEmpty()||
       e.summary.request.runId.isEmpty()||!trust::valid_run(e.trustIdentity,utf(e.summary.request.runId)))return {};
    const auto task=std::find_if(e.summary.tasks.cbegin(),e.summary.tasks.cend(),[&](const auto& t){return t.pair==p;});
    if(task==e.summary.tasks.cend()||task->state!=TaskState::Failed||!task->judgment)return {};
    const auto& j=*task->judgment;
    // LIMITED with a physically captured functional FAIL remains a useful
    // diagnostic parent. Never admit smoke, unknown/error, stale, or a
    // record without actual successful execution. The launcher separately
    // verifies exact raw evidence and caps the child qualification.
    if(j.audit!="FAIL"||j.context.execution!=judge::Execution::Success||j.context.smoke||
       !j.context.reasons.empty()||(j.context.qualification!="FULL"&&j.context.qualification!="LIMITED"))return {};
    return qt(j.context.qualification);
}
HotInputs captureHotInputs(const QString& root,const QString& profile) {
    HotInputs out;
    out.watched={root+"/rtl/rtl.f",root+"/tb/tb.f",root+"/.ut-state.json",root+"/svut.project.json",
                 root+"/sim/Makefile",root+"/sim/GNUmakefile"};
    try {
        const auto project=fs(root),simDir=project/"sim";
        const auto env=studioRunEnvironment();
        auto request=trustRunRequest(root,profile,{},env);
        // Exact stock compile options in the Studio parent context. This
        // observation guards a stable save. It is never a native HIT claim.
        sim::Args args={"uvs","-sv","-top","tb_top","-timescale","1ns/1ps","-filelist","../rtl/rtl.f","-filelist","../tb/tb.f"};
        ParseOptions opt;
        std::istringstream defs(utf(env.value("DEFINES")));
        for(string define;defs>>define;){
            if(define.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_+=.,:-")!=string::npos)
                throw std::runtime_error("复杂宏展开未核验");
            opt.defines.push_back(define);args.insert(args.end(),{"-define",define});
        }
        args.insert(args.end(),{"-logfile","log/comp.log"});
        if(profile.section('/',1,1)=="1")args.insert(args.end(),{"-ddb","-usdbon"});
        if(profile.section('/',2,2)=="1")args.insert(args.end(),{"-cov","stmt,cond,tgl,fsm,assert,group","-covdir","cov/uvs.cdb"});
        const auto material=sim::cache_inputs(simDir,args,request.environment);
        if(const auto& m=material.at("inputs");m.is_object()){
            for(auto category:{"filelists","sources"})
                if(m.contains(category))for(const auto& [p,v]:m.at(category).items())out.watched<<qt(p);
        }
        // File lists and headers can be rewritten in place or replaced;
        // discover the actual new top declaration using the current inputs,
        // never the frozen GUI port table. No file writes or IR migration.
        const auto irDoc=ir::load(project);
        const auto irSha=sha256_file(project/ir::filename);
        out.irIdentity=qt(sha256(J{{"document",irSha}}.dump()));
        const auto config=project/"ut_gui_config.json";
        const auto configSha=std::filesystem::is_regular_file(config)?sha256_file(config):string{};
        std::set<std::filesystem::path> concrete;
        for(auto category:{"filelists","sources"})
            for(const auto& [path,_]:material.at("inputs").at(category).items())
                concrete.insert(std::filesystem::weakly_canonical(sv::path_from_utf8(path)));
        for(const auto& source:irDoc.at("sources")){
            const auto id=source.at("id").get<string>(),path=source.at("path").get<string>();
            const auto& ownership=irDoc.at("ownership").at(id).at("kind");
            const auto physical=std::filesystem::weakly_canonical(project/sv::path_from_utf8(path));
            const bool external=ownership=="external"&&(source.at("kind")=="rtl"||source.at("kind")=="header"||source.at("kind")=="filelist");
            const bool model=path=="tb/env/dut_rm.sv"||std::any_of(irDoc.at("models").begin(),irDoc.at("models").end(),[&](const auto& m){
                return m.value("path",string{})==path;
            });
            if((external||model||path=="rtl/rtl.f")&&concrete.contains(physical)&&std::filesystem::is_regular_file(physical)){
                const auto bytes=sha256_file(physical);
                if(bytes!=source.at("sha256").get<string>())out.observedDrift[id]=bytes;
            }
        }
        opt.top_module=irDoc.at("dut").at("module").get<string>();
        const auto& clock=irDoc.at("clock_domains").at(0);const auto& reset=irDoc.at("resets").at(0);
        opt.clk_override=clock.at("port_id").is_null()?string{}:clock.at("name").get<string>();
        opt.rst_override=reset.at("port_id").is_null()?string{}:reset.at("name").get<string>();
        opt.rst_pol_override=reset.at("polarity").get<string>();
        std::map<string,string> params;
        for(const auto& group:irDoc.at("parameter_sets"))
            if(group.at("id")==irDoc.at("dut").at("parameter_set_id"))
                for(const auto& [name,value]:group.at("values").items())params[name]=value.is_string()?value.get<string>():value.dump();
        const auto graph=ir::discover(project/"rtl/rtl.f",opt,simDir);
        for(const auto& [p,h]:graph.fingerprints)out.watched<<qt(sv::utf8(p));
        const auto top=ir::elaborate(graph,clock.at("edge").get<string>(),params);
        out.impact=impact_current(project,top);
        out.interfaceChanged=out.impact.at("interface_changed").get<bool>();
        if(!out.interfaceChanged&&!matchesFrozenInterface(irDoc,top)){
            // I04 refers to the legacy edit state, which can have been
            // regenerated independently of the reviewed run declaration.
            out.interfaceChanged=true;
            out.impact["interface_changed"]=true;
            out.impact["reviewed_ir_mismatch"]=true;
            out.problem="接口与工程冻结声明不符，请核对导入版本";
            graph.verify();
            return out;
        }
        graph.verify();
        out.source=captureSource(root,profile);
        if(!material.at("complete").get<bool>())
            out.problem="E02 输入闭包未核验："+qt(material.at("unproven").dump());
        else if(!out.source.usable())out.problem=out.source.problem;
        else {
            const auto key=qt(material.at("key").get<string>());
            // Compare exact canonical observation before/after parsing the
            // port contract. A torn save is never a stable input candidate.
            const auto again=sim::cache_inputs(simDir,args,request.environment);
            if(!digest(key)||again.at("key")!=material.at("key")||!again.at("complete").get<bool>())
                out.problem="保存仍在进行，输入尚未稳定";
            else if(sha256_file(project/ir::filename)!=irSha||
                    (std::filesystem::is_regular_file(config)?sha256_file(config):string{})!=configSha)
                out.problem="工程配置仍在变化，尚未稳定";
            else out.key=qt(sha256(J{{"input",utf(key)},{"ir",irSha},{"config",configSha},{"drift",out.observedDrift}}.dump()));
        }
    }catch(const std::exception& ex){
        out.problem="当前接口或输入未核验："+QString::fromUtf8(ex.what());
        // Missing/renamed clocks, reset, top or malformed declaration must
        // be directed to the interface/review flow, not simulated blindly.
        out.interfaceChanged=true;
    }
    out.watched.removeDuplicates();
    return out;
}

bool compatibleHotFailure(const RunHistoryEntry& entry,const HotInputs& current) try {
    // Only implementation/dependency or explicitly observed model bytes
    // may change. Keep the original parameter group/IR, recipe, runtime
    // options and frozen mode; this is not an arbitrary current rerun.
    const auto& old=entry.source;
    return current.ready()&&old.usable()&&
        old.state==current.source.state&&old.make==current.source.make&&
        old.options==current.source.options&&old.profile==current.source.profile&&
        trust::valid_run(entry.trustIdentity,utf(entry.summary.request.runId))&&
        entry.trustIdentity.at("origin").at("categories").at("ir").get<string>()==utf(current.irIdentity);
}catch(const std::exception&){return false;}
HotEvidence inspectHotEvidence(const QString& root,const RunHistoryEntry& entry,const RunPair& pair) {
    HotEvidence out;
    try{
        const auto it=std::find_if(entry.summary.tasks.begin(),entry.summary.tasks.end(),[&](const RunTask& t){return t.pair==pair;});
        if(it==entry.summary.tasks.end()||!it->judgment||!trust::valid_run(entry.trustIdentity,utf(entry.summary.request.runId)))
            throw std::runtime_error("原始 E01/U04 证据未采集");
        const auto& j=*it->judgment;
        const auto path=historyEventLogPath(root,entry,pair);
        const auto key=entry.proof.directory+"/sim_"+pair.first+"_"+pair.second+".log";
        const auto expected=entry.proof.logs.value(key);
        if(path.isEmpty()||expected.size()!=32)throw std::runtime_error("原始隔离日志未核验");
        const auto decoded=judge::read_log(fs(path));
        if(QByteArray::fromHex(QByteArray::fromStdString(decoded.digest))!=expected)
            throw std::runtime_error("原始日志已变化");
        auto context=j.context;
        context.expected_event_run=utf(entry.summary.request.runId);
        context.expected_event_task=utf(pair.first+"_"+pair.second);
        auto fromLog=judge::evaluate(decoded.audit,context);
        if(entry.summary.request.kind==RunKind::Regression){
            std::string verifiedDigest;
            fromLog=judge::read_task(fs(path).parent_path(),utf(pair.first),utf(pair.second),
                utf(entry.summary.request.runId),&verifiedDigest);
            if(verifiedDigest!=decoded.digest)throw std::runtime_error("原始回归任务侧车凭据未核验");
        }
        if(fromLog.audit!=j.audit||fromLog.status()!=j.status()||
           fromLog.context.execution!=j.context.execution||fromLog.context.qualification!=j.context.qualification||
           fromLog.context.smoke!=j.context.smoke||fromLog.context.reasons!=j.context.reasons)
            throw std::runtime_error("原始日志与归档判定不一致");
        if(j.audit=="FAIL"&&j.context.qualification=="LIMITED"){
            const auto measured=[](const auto& f){return f.required>0&&f.checked>0;};
            if(!std::any_of(decoded.audit.fields.cbegin(),decoded.audit.fields.cend(),measured)&&
               !std::any_of(decoded.audit.obligations.cbegin(),decoded.audit.obligations.cend(),measured))
                throw std::runtime_error("LIMITED 诊断失败没有实际执行的独立比较；不可作为热复测父，请普通重跑。");
        }
        out.valid=true;out.failed=j.audit=="FAIL";out.complete=j.audit=="COMPLETE";
        out.summary=qt(j.audit)+" · "+qt(judge::execution_key(j.context.execution))+" · "+qt(j.context.qualification);
        if(!j.context.reasons.empty())out.summary+=" · STALE";
        if(decoded.audit.first){
            const auto& issue=*decoded.audit.first;
            out.first=qt(issue.kind)+" · "+qt(issue.channel)+" / "+qt(issue.field)+
                "\n事务 "+qt(issue.txn)+" · 采样拍 "+qt(issue.cycle)+"\nEXP "+qt(issue.expected)+"  ACT "+qt(issue.actual);
        }else if(!fromLog.sources.empty()){
            const auto& c=fromLog.sources.front();
            out.first=qt(c.source)+": "+qt(c.kind)+" · 日志行 "+QString::number(c.line);
        }else out.first=out.complete?"完整检查结束，未发现审计失败":"首错未采集";
        if(!entry.trustIdentity.value("verified",false))out.summary+=" · U04 版本未核验";
    }catch(const std::exception& ex){out.error=QString::fromUtf8(ex.what());}
    return out;
}

struct HotReverify::Data {
    QPointer<QWidget> compact;
    QPushButton *toggle=nullptr,*run=nullptr,*impact=nullptr,*copyImpact=nullptr;
    QLabel *badge=nullptr,*status=nullptr,*before=nullptr,*after=nullptr,*context=nullptr;
    Launch launch;std::function<void()> review;
    QString root,pinnedId,childRun,firstSeenKey,stableKey,candidateKey,launchKey,completedText,selectedId;
    RunPair pair;
    std::optional<RunHistoryEntry> anchor,requested;
    RunPair requestedPair;
    HotInputs stable;
    HotEvidence original,child;
    QFileSystemWatcher files;
    QTimer timer;
    QElapsedTimer candidateSince,scanSince,evidenceSince;
    quint64 epoch=0;
    bool blocked=false,busy=false,checking=false,dirty=true,launching=false,changedDuring=false,initializing=true;
    bool regionVisible=true;
};
HotReverify::HotReverify(QWidget* owner,Launch launch,std::function<void()> review)
    : QWidget(owner),d(std::make_unique<Data>()) {
    setObjectName("hotReverify");
    d->launch=std::move(launch);d->review=std::move(review);
    d->compact=new QWidget(owner);
    d->compact->setObjectName("hotCompact");
    auto* shortLayout=new QHBoxLayout(d->compact);shortLayout->setContentsMargins(0,0,0,0);shortLayout->setSpacing(4);
    d->toggle=new QPushButton("热复测",d->compact);d->toggle->setObjectName("hotReverifyToggle");
    d->toggle->setCheckable(true);d->toggle->setAutoDefault(false);
    d->toggle->setMaximumHeight(27);
    d->badge=new QLabel("未打开工程",d->compact);d->badge->setObjectName("hotBadge");
    d->badge->setTextFormat(Qt::PlainText);
    // Reserve the longest notice even while checking. This prevents
    // both clipping and a moving button under the user's pointer.
    d->badge->setMinimumWidth(d->badge->fontMetrics().horizontalAdvance(QStringLiteral("已检测保存"))+8);
    d->badge->setSizePolicy(QSizePolicy::Minimum,QSizePolicy::Preferred);
    shortLayout->addWidget(d->toggle);shortLayout->addWidget(d->badge,1);
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(6,4,6,4);layout->setSpacing(3);
    auto label=[&](const char* name){
        auto* l=new QLabel(this);l->setObjectName(name);l->setTextFormat(Qt::PlainText);l->setWordWrap(true);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);return l;
    };
    d->context=label("hotIdentity");layout->addWidget(d->context);
    d->status=label("hotStatus");layout->addWidget(d->status);
    auto* columns=new QHBoxLayout;
    d->before=label("hotBefore");d->after=label("hotAfter");
    for(auto* l:{d->before,d->after}){l->setAlignment(Qt::AlignLeft|Qt::AlignTop);columns->addWidget(l,1);}
    layout->addLayout(columns);
    auto* buttons=new QHBoxLayout;
    d->run=new QPushButton("使用当前磁盘热复测",this);d->run->setObjectName("hotReverifyRun");
    d->run->setToolTip("明确使用当前磁盘输入，保留原失败的用例、Seed、事务数与运行模式；不写回配置，也不自动运行");
    d->impact=new QPushButton("查看变更审阅 (I04)",this);d->impact->setObjectName("hotImpact");
    d->copyImpact=new QPushButton("复制 I04 影响索引",this);d->copyImpact->setObjectName("hotImpactCopy");
    for(auto* b:{d->run,d->impact,d->copyImpact}){b->setAutoDefault(false);buttons->addWidget(b);}
    buttons->addStretch();layout->addLayout(buttons);
    connect(d->toggle,&QPushButton::toggled,this,[this](bool open){setVisible(d->regionVisible&&open&&!d->root.isEmpty());});
    connect(d->run,&QPushButton::clicked,this,[this]{begin();});
    connect(d->impact,&QPushButton::clicked,this,[this]{if(d->review)d->review();});
    connect(d->copyImpact,&QPushButton::clicked,this,[this]{
        if(d->stable.impact.is_object())QApplication::clipboard()->setText(qt(d->stable.impact.dump(2)));
    });
    connect(&d->files,&QFileSystemWatcher::fileChanged,this,[this]{if(d->busy||d->launching)d->changedDuring=true;invalidate();});
    connect(&d->files,&QFileSystemWatcher::directoryChanged,this,[this]{invalidate();});
    d->timer.setTimerType(Qt::PreciseTimer);
    d->timer.setSingleShot(true);connect(&d->timer,&QTimer::timeout,this,[this]{scan();});
    hide();render();
}
HotReverify::~HotReverify(){delete d->compact.data();}
QWidget* HotReverify::compactControl() const{return d->compact.data();}
void HotReverify::setTaskRegionVisible(bool visible){
    if(d->regionVisible==visible)return;
    d->regionVisible=visible;
    if(d->compact)d->compact->setVisible(visible&&!d->root.isEmpty());
    setVisible(visible&&!d->root.isEmpty()&&d->toggle->isChecked());
}
void HotReverify::setContext(const QString& root,bool blocked,bool busy,const std::optional<RunHistoryEntry>& selected,const RunPair& pair) {
    const bool projectChanged=root!=d->root, activityChanged=busy!=d->busy, blockChanged=blocked!=d->blocked;
    if(projectChanged){
        ++d->epoch;d->root=root;d->anchor.reset();d->requested.reset();d->requestedPair={};d->pinnedId.clear();d->selectedId.clear();
        d->childRun.clear();d->stableKey.clear();d->candidateKey.clear();d->firstSeenKey.clear();d->launchKey.clear();d->pair={};
        d->stable={};d->original={};d->child={};d->completedText.clear();d->evidenceSince.invalidate();d->initializing=true;d->changedDuring=false;
        const auto paths=d->files.files()+d->files.directories();if(!paths.empty())d->files.removePaths(paths);
        d->timer.stop();d->toggle->setChecked(false);hide();
    }
    // A scan begun before a launch or during the worker cannot establish
    // whether a completed child exists. Discard that snapshot and perform
    // the first read of the child's receipt after finalization.
    if(activityChanged&&(d->launching||!d->childRun.isEmpty()))++d->epoch;
    d->blocked=blocked;d->busy=busy;
    if(selected&&!d->launching&&!busy&&!hotFailureQualification(*selected,pair).isEmpty()) {
        const auto id=selected->summary.request.runId+"\n"+pair.first+"\n"+pair.second;
        if(id!=d->selectedId && (!d->anchor||d->anchor->summary.request.runId!=selected->summary.request.runId||d->pair!=pair)){
            d->selectedId=id;d->requested=selected;d->requestedPair=pair;
            d->anchor.reset();d->original={};d->child={};d->childRun.clear();d->launchKey.clear();d->stableKey.clear();
            d->firstSeenKey.clear();d->candidateKey.clear();d->completedText.clear();d->evidenceSince.invalidate();d->initializing=true;
            ++d->epoch;d->dirty=true;d->timer.start(0);
        }
    }
    if(projectChanged||activityChanged||blockChanged){
        if(!root.isEmpty())d->timer.start(0);
        render();
    }
}
void HotReverify::invalidate() {
    if(d->root.isEmpty())return;
    d->dirty=true;d->candidateKey.clear();
    ++d->epoch;
    render();
    // Coalesce a single atomic save, then measure the entire stability
    // interval between two independent, fully validated content scans.
    d->timer.start(20);
}
void HotReverify::scan() {
    if(d->root.isEmpty()||d->checking)return;
    d->checking=true;d->scanSince.restart();
    const auto epoch=d->epoch;const auto root=d->root;
    const auto anchor=d->anchor?d->anchor:d->requested;
    const auto selectedPair=d->anchor?d->pair:d->requestedPair;
    const auto childRun=d->busy||d->launching?QString{}:d->childRun;
    const bool verifyOriginal=d->dirty||!anchor||!d->evidenceSince.isValid()||d->evidenceSince.elapsed()>=2000;
    const auto priorEvidence=d->original;
    struct Result {
        std::optional<RunHistoryEntry> anchor;
        RunPair pair;
        HotInputs inputs;
        HotEvidence original,child;
        QString interrupted, difference;
        bool hasChild=false,childChanged=false,verifiedOriginal=false;
    };
    auto* worker=new QFutureWatcher<Result>(this);
    connect(worker,&QFutureWatcher<Result>::finished,this,[this,worker,epoch,root,childRun]{
        auto r=worker->result();worker->deleteLater();d->checking=false;
        if(root!=d->root||epoch!=d->epoch){if(!d->root.isEmpty())d->timer.start(0);return;}
        if(r.anchor){
            const bool newAnchor=!d->anchor||r.anchor->summary.request.runId!=d->anchor->summary.request.runId||r.pair!=d->pair;
            if(newAnchor){d->firstSeenKey.clear();d->candidateKey.clear();d->stableKey.clear();d->initializing=true;}
            d->anchor=std::move(r.anchor);d->pair=r.pair;d->requested.reset();
            d->original=r.original;if(r.verifiedOriginal)d->evidenceSince.restart();
        }
        if((d->busy||!d->childRun.isEmpty())&&!d->launchKey.isEmpty()&&r.inputs.ready()&&r.inputs.key!=d->launchKey)d->changedDuring=true;
        if(r.hasChild){
            d->child=r.child;
            if(!r.interrupted.isEmpty()){
                // The archived process disposition is useful even if a
                // partial log cannot prove a complete diagnostic result.
                // Never let termination qualify the child as a new anchor.
                d->child={};
                d->completedText=r.interrupted+" · 原始失败保留，可重新复测";
                d->launchKey.clear();
            }else if(d->changedDuring||r.childChanged||!r.child.valid){
                d->completedText=(d->changedDuring||r.childChanged)?
                    "运行期间保存/输入或编译证据变化，子记录保留，需使用最新稳定版本复测":
                    "子记录未核验。请检查原始日志后重新复测";
                d->launchKey.clear();
            }else d->completedText="已保存独立子记录";
            if(!r.difference.isEmpty())d->completedText+="\n输入对比 · "+r.difference;
            d->childRun.clear();d->launching=false;
        }else if(!d->busy&&!d->launching&&!childRun.isEmpty()&&childRun==d->childRun){
            d->completedText="未取得本次子记录，未确认复测结果";d->childRun.clear();d->launchKey.clear();
        }
        // Re-arm exact files after atomic editor saves. Watch parent dirs
        // for remove/add, not arbitrary project trees or output files.
        QStringList names;
        for(const auto& name:r.inputs.watched){
            QFileInfo info(name);
            if(info.isFile())names<<info.absoluteFilePath();
            if(info.absoluteDir().exists())names<<info.absolutePath();
        }
        names.removeDuplicates();
        const auto existing=d->files.files()+d->files.directories();
        QStringList remove,add;
        for(const auto& p:existing)if(!names.contains(p))remove<<p;
        for(const auto& p:names)if(!existing.contains(p))add<<p;
        if(!remove.isEmpty())d->files.removePaths(remove);
        if(!add.isEmpty())d->files.addPaths(add);
        // Parent directory can also receive unrelated/temporary file
        // notifications. Content identity, not mtime, decides the state.
        auto signature=r.inputs.key;
        if(!r.inputs.ready())signature="blocked:"+r.inputs.problem+qt(r.inputs.impact.dump());
        if(signature!=d->candidateKey){
            d->candidateKey=signature;d->candidateSince.restart();d->dirty=true;
        }else if(d->candidateSince.isValid()&&d->candidateSince.elapsed()>=120){
            d->stable=std::move(r.inputs);d->stableKey=signature;d->dirty=false;
            if(d->firstSeenKey.isEmpty()&&d->stable.ready())d->firstSeenKey=d->stable.key;
            if(d->initializing)d->initializing=false;
        }
        render();
        const int cadence=qBound(250,int(d->scanSince.elapsed())*3,3000);
        d->timer.start(d->dirty?120:cadence);
    });
    worker->setFuture(QtConcurrent::run([root,anchor,selectedPair,childRun,verifyOriginal,priorEvidence]{
        Result r;r.anchor=anchor;r.pair=selectedPair;
        if(!r.anchor||!childRun.isEmpty()){
            const auto history=readRunHistory(root);
            if(!r.anchor)for(const auto& e:history.entries){
                for(const auto& t:e.summary.tasks)if(!hotFailureQualification(e,t.pair).isEmpty()){r.anchor=e;r.pair=t.pair;break;}
                if(r.anchor)break;
            }
            if(!childRun.isEmpty()&&r.anchor)for(const auto& e:history.entries)
                if(e.summary.request.runId==childRun&&e.summary.request.parentRun==r.anchor->summary.request.runId&&
                    e.summary.request.testcase==r.pair.first&&e.summary.request.seed==r.pair.second&&
                    e.summary.request.transactions==r.anchor->summary.request.transactions&&e.retryMode=="热复测"){
                    r.hasChild=true;r.child=inspectHotEvidence(root,e,r.pair);
                    r.difference=e.retryDifference;
                    if(e.summary.process==ProcessDisposition::Stopped)
                        r.interrupted="已取消 CANCELLED";
                    else if(e.summary.judgment&&e.summary.judgment->context.execution==judge::Execution::Timeout)
                        r.interrupted="运行超时 TIMEOUT";
                    r.childChanged=e.source.problem.contains("运行期间输入变化")||
                        (trust::valid_run(e.trustIdentity,utf(childRun))&&!e.trustIdentity.at("finish_reasons").empty());
                    break;
                }
        }
        if(r.anchor){
            r.verifiedOriginal=verifyOriginal;
            r.original=verifyOriginal?inspectHotEvidence(root,*r.anchor,r.pair):priorEvidence;
        }
        const auto profile=r.anchor?r.anchor->source.profile:QString("normal/0/0");
        r.inputs=captureHotInputs(root,profile);
        if(r.anchor){const auto log=historyEventLogPath(root,*r.anchor,r.pair);if(!log.isEmpty())r.inputs.watched<<log;}
        return r;
    }));
}
void HotReverify::render() {
    QString state="NO_PROJECT",message="打开工程后监测 RTL / 头文件 / 文件列表 / 模型";
    const bool haveAnchor=d->anchor.has_value()&&d->original.valid&&d->original.failed;
    if(!d->compact)return;
    d->compact->setVisible(d->regionVisible&&!d->root.isEmpty());
    if(d->root.isEmpty()||!d->regionVisible)hide();
    if(d->root.isEmpty()){}
    else if(d->busy||d->launching){state="RUNNING";message="本次运行尚未完成，连续保存不会启动新任务";}
    else if(!d->childRun.isEmpty()){state="CHECKING";message="复测已结束，正在核对子记录与原始日志…";}
    else if(d->dirty||d->initializing){state="CHECKING";message="正在核对实际文件内容与稳定保存…";}
    else if(d->stable.interfaceChanged){state="INTERFACE";message="接口已变化或无法核验；转到 I04 变更影响，禁止热复测。"+d->stable.problem;}
    else if(!d->stable.ready()){state="UNVERIFIED";message=d->stable.problem;}
    else if(d->blocked){state="BLOCKED";message="存在草稿、未应用配置或其他操作；先解决后再使用磁盘复测";}
    else if(!haveAnchor){state="NO_FAILURE";message=d->anchor?"未能核对原始失败证据："+d->original.error:"没有已核验的历史 FAIL；只监测保存，不自动运行";}
    else if(!compatibleHotFailure(*d->anchor,d->stable)){state="UNVERIFIED";message="原失败参数、IR、构建规则或运行选项已变化；需要普通当前工程重跑或审阅，不属于热复测";}
    else if(!d->anchor->source.difference(d->stable.source).isEmpty()||d->firstSeenKey!=d->stable.key){
        state="READY";message="稳定保存已核对，允许使用当前磁盘复测；编译复用由 E02 实际判定";
    } else {state="UNCHANGED";message="当前输入与原失败一致，等待保存修改";}
    if(state=="READY"){
        try{
            const auto ctx=judge::environment();
            if(ctx.smoke||!ctx.reasons.empty()||(ctx.qualification!="FULL"&&ctx.qualification!="LIMITED")){
                state="UNVERIFIED";message="当前后端资格不支持此诊断复测，或为冒烟/过期输入；不启动。";
            }else if(d->anchor&&hotFailureQualification(*d->anchor,d->pair)=="LIMITED")
                message+="；原失败资格 LIMITED，仅诊断复测，不提高签核资格。";
        }catch(const std::exception&){state="UNVERIFIED";message="当前后端资格不能核对，不启动。";}
    }
    if(state=="READY"&&!d->launchKey.isEmpty()&&d->launchKey==d->stable.key&&!d->completedText.isEmpty()){
        state="DONE";message=d->changedDuring||!d->child.valid?
            "子记录未核验；重新保存修改可复测":"已复测当前稳定版本；再保存变更后可热复测";
    }
    setProperty("hotState",state);
    setProperty("hotStableKey",d->dirty?QString{}:d->stable.key);
    d->badge->setText(state=="READY"?"已检测保存":state=="INTERFACE"?"接口变化":state=="RUNNING"?"运行中":state=="DONE"?"已复测":state=="CHECKING"?"核对中":"监测");
    d->badge->setToolTip(message.toHtmlEscaped());d->toggle->setToolTip(message.toHtmlEscaped());
    d->status->setText(message);
    d->context->setText(d->anchor?QString("父运行 %1  ·  %2  ·  Seed %3  ·  事务 %4  ·  %5").arg(
        d->anchor->summary.request.runId,d->pair.first,d->pair.second,d->anchor->summary.request.transactions,d->anchor->source.profile):QString("监测当前磁盘（未选择历史失败）"));
    d->before->setText("原始失败\n"+(d->original.valid?d->original.summary+"\n"+d->original.first:d->original.error));
    d->after->setText("热复测子记录\n"+(d->child.valid?d->child.summary+"\n"+d->child.first+"\n":
        d->child.error.isEmpty()?QString{}:d->child.error+"\n")+d->completedText);
    d->run->setEnabled(state=="READY");
    d->impact->setVisible(state=="INTERFACE");d->impact->setEnabled(state=="INTERFACE"&&!d->busy);
    d->copyImpact->setVisible(state=="INTERFACE");d->copyImpact->setEnabled(state=="INTERFACE"&&d->stable.impact.is_object());
}
void HotReverify::begin() {
    if(!d->run->isEnabled()||!d->anchor||d->busy||d->blocked||!d->launch||!d->stable.ready())return;
    // Actual launch code performs its own native readDiskInputs/revision
    // checks and revalidates the exact observed stable inputs immediately
    // before the worker process starts. The UI alone never authorizes it.
    HistoryIntent intent{d->anchor->summary.request.runId,d->anchor->summary.request.transactions,d->pair,d->anchor->source,false,{}, {}};
    intent.hotExpected=d->stable.source;intent.hotKey=d->stable.key;
    d->launchKey=d->stable.key;d->launching=true;d->changedDuring=false;d->completedText.clear();d->child={};
    render();const auto id=d->launch(intent);
    d->launching=false;
    if(id.isEmpty()){d->launchKey.clear();d->completedText="未启动：磁盘版本或安全检查已变化，请核对后重试";}
    else d->childRun=id;
    d->timer.start(0);render();
}
} // namespace svut::desktop
