#include "gui/check_mask.hpp"
#include "gui/table_receipt.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include "sim/judge.hpp"
#include "sim/table_check.hpp"
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QUuid>
#include <stdexcept>

namespace svut::desktop {
namespace {
using Json=nlohmann::json;
using std::string;
constexpr qint64 MiB=1024*1024;
const QRegularExpression receiptId(R"(\Atable-([0-9]{13})-([0-9a-f]{64})\z)");

QString str(const string& value) {return QString::fromStdString(value);}
void require(bool ok,const QString& why) {
    if(!ok)throw std::runtime_error(why.toStdString());
}
QString canonical(const QString& root) {
    const QFileInfo project(root);
    require(!root.isEmpty()&&project.isDir()&&!project.canonicalFilePath().isEmpty(),"无法核对表格工程位置");
    return project.canonicalFilePath();
}
QString store(const QString& project) {
    const auto app=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    require(!app.isEmpty(),"无法确定本地历史目录");
    return QDir::cleanPath(app)+"/table-runs/"+str(sha256(project.toStdString()));
}
QString pending(const QString& project) {
    const auto dir=store(project);
    require(!dir.startsWith(project+"/")&&QDir().mkpath(dir)&&QFileInfo(dir).canonicalFilePath()==dir,
            "无法在工程外创建独立表格历史，请检查本地数据目录与写入权限");
    return dir+"/.pending-XXXXXX";
}
void writeNew(const QString& path,const QByteArray& data) {
    QFile file(path);
    require(file.open(QIODevice::NewOnly|QIODevice::WriteOnly)&&file.write(data)==data.size()&&file.flush(),
            "无法新建表格回执 · "+QFileInfo(path).fileName());
}
string readExact(const QString& path,qint64 limit) {
    const QFileInfo info(path);
    const auto why="原始证据丢失、损坏或路径不可信 · "+info.fileName();
    require(info.isFile()&&!info.isSymLink()&&info.canonicalFilePath()==path&&info.size()<=limit,why);
    QFile file(path);
    require(file.open(QIODevice::ReadOnly),why);
    const auto data=file.read(limit+1);
    const QFileInfo after(path);
    require(file.error()==QFile::NoError&&data.size()==info.size()&&after.canonicalFilePath()==path&&
            after.size()==info.size()&&after.lastModified()==info.lastModified(),why);
    return data.toStdString();
}
string checked(const QString& path,const Json& digest,qint64 limit) {
    const auto bytes=readExact(path,limit);
    require(digest==sha256(bytes),"原始证据摘要不符 · "+QFileInfo(path).fileName());
    return bytes;
}
// Audit samples are raw hex, including X/Z. Small signed values are easier
// to compare in the same decimal notation used to enter their expectations.
QString displaySample(const Json& issue,const char* key,const table_check::Layout& spec) {
    const auto hex=str(issue.at(key).get<std::string>());
    for(const auto& c:spec.columns) if(c.name==issue.at("field").get<std::string>() && c.bits<64){
        bool ok=false;
        auto n=hex.toULongLong(&ok,16);
        if(!ok) break;
        if(c.is_signed && (n & (1ULL<<(c.bits-1))))
            return "-"+QString::number((1ULL<<c.bits)-n);
        return QString::number(n);
    }
    return hex=="-" ? hex : "0x"+hex;
}

void summarize(TableReceipt& r,const table_check::Layout& spec,const table_check::Plan& plan) {
    const auto& j=r.result.at("judgment");
    r.execution=str(j.at("execution"));
    r.audit=str(j.at("audit"));
    r.qualification=str(j.at("qualification"));
    r.status=str(j.at("status"));
    for(const auto& reason:j.at("staleness").at("reasons"))r.staleReasons<<str(reason);
    const auto& audit=r.result.at("audit");
    auto missing=plan.masks;
    qint64 required=0,checked=0,missed=0,diff=0,unknown=0;
    for(const auto& field:audit.at("obligations")){
        const auto name=field.at("field").get<string>();
        const auto it=missing.find(name);
        require(it!=missing.end()&&field.at("required")==plan.required&&field.at("mask")==it->second&&
                field.at("channel")=="quick"&&field.at("beat")==0&&field.at("unreached")==0&&
                field.at("waived")==0,"实测字段与输入表不符 · "+str(name));
        missing.erase(it);
        required+=plan.required;
        checked+=field.at("checked").get<qint64>();
        missed+=field.at("missed").get<qint64>();
        diff+=field.at("diff").get<qint64>();
        unknown+=field.at("unknown").get<qint64>();
        if(field.at("missed")!=0)r.uncheckedFields<<str(name)+"（漏检）";
        if(field.at("unknown")!=0)r.uncheckedFields<<str(name)+"（X/Z）";
    }
    for(const auto& col:spec.columns){
        if(missing.contains(col.name))r.uncheckedFields<<str(col.name)+"（未采集）";
        else if(plan.masks.contains(col.name))r.uncheckedFields<<missingCheckBits(str(col.name),int(col.bits),plan.masks.at(col.name));
    }
    const bool passed=j.at("smoke_pass").get<bool>();
    require(!passed||(missing.empty()&&required>0&&required==checked&&!missed&&!diff&&!unknown),
            "未完成有效检查");
    if(missing.empty()){
        r.required=required;r.checked=checked;r.missed=missed;r.different=diff;r.unknown=unknown;
        r.summary=QString("%1 · 应检 %2，已检 %3 · 差异 %4，漏检 %5，未知 %6")
            .arg(passed?"表格冒烟通过":"未通过").arg(required).arg(checked).arg(diff).arg(missed).arg(unknown);
    }else r.summary="表格检查未完成 · 应检、已检、漏检未知";
    const auto& issue=audit.at("first_issue");
    if(!issue.is_null())
        r.firstIssue=QString("首错 · 事务 %1 · 拍 %2 · %3 · %4 · 期望 %5，实测 %6")
            .arg(str(issue.at("txn")),str(issue.at("cycle")),str(issue.at("field")),
                 str(issue.at("kind")),displaySample(issue,"expected",spec),displaySample(issue,"actual",spec));
    else if(!passed)r.summary+=" · "+str(j.at("reason"));
}

// Re-read the actual --evidence products. The shared audit reader and E01
// engine own all verdicts. A backend may further *reject* raw evidence when
// its own inventory, waveform or dependency checks fail.
void verifyRun(TableReceipt& r,const Json& receipt,const Json& doc,
               const table_check::Plan& plan,const QString& dir) {
    const auto& data=r.result;
    const auto& j=data.at("judgment");
    const auto passed=j.at("smoke_pass").get<bool>();
    require(data.at("schema")=="svut.backend.quick.v1"&&data.at("profile")=="table"&&
            j.at("formal_pass")==false&&receipt.at("exit_code")==int(!passed),
            "轻跑来源、退出码或验证资格不符");
    const auto original=judge::outcome_from_json(j);
    if(data.contains("error")){
        // Failed probes and compilation errors predate the simulation log.
        // They must be visible as such, with no comparison totals or pass.
        require(!passed&&j.at("qualification")=="UNSUPPORTED"&&j.at("audit")=="UNVERIFIED"&&
                data.at("actual_level").is_null()&&data.at("audit").at("obligations").empty()&&
                data.at("audit").at("first_issue").is_null()&&data.at("error")==j.at("reason"),
                "工具错误与原始回执不符");
        return;
    }
    const auto& t=data.at("table");
    const auto& project=data.at("project");
    require(t.at("schema")=="svut.table.receipt.v1"&&t.at("sha256")==receipt.at("table_sha256")&&
            t.at("binding")==r.table.at("binding")&&t.at("latency")==r.table.at("latency")&&
            t.at("rows")==r.table.at("rows").size()&&t.at("required_per_field")==plan.required&&
            t.at("masks")==Json(plan.masks)&&project.at("ir_sha256")==receipt.at("ir_sha256")&&
            project.at("id")==doc.at("project_id")&&project.at("parameter_set_id")==doc.at("dut").at("parameter_set_id")&&
            project.at("compile_identity")==doc.at("dut").at("compile_identity")&&
            data.at("backend").at("verified_executable")==true&&j.at("qualification")=="LIMITED",
            "原始表格、工程或轻跑资格不符");

    const auto& exported=data.at("exported_evidence");
    const auto log=checked(dir+"/simulation.log",exported.at("simulation.log"),4*MiB);
    require(data.at("log")==log&&exported.at("simulation.log")==data.at("log_sha256"),
            "原始日志与回执不符");
    const auto provenance=checked(dir+"/simulation.log.provenance.json",exported.at("simulation.log.provenance.json"),MiB);
    const auto& proof=data.at("provenance");
    require(ir::parse(provenance,"provenance")==proof&&proof.at("backend")==data.at("backend")&&
            proof.at("log_sha256")==data.at("log_sha256")&&proof.at("profile")=="table"&&
            proof.at("qualification")=="LIMITED"&&proof.at("actual_level")==data.at("actual_level"),
            "工具旁证与日志不符");
    checked(dir+"/golden-light.sv",exported.at("golden-light.sv"),16*MiB);
    require(exported.at("golden-light.sv")==data.at("generated_harness_sha256"),"实际检查台与回执不符");
    if(data.at("waveform_observed").get<bool>())checked(dir+"/quick.vcd",exported.at("quick.vcd"),32*MiB);

    audit::Reader reader;
    reader.feed(log);
    const auto raw=reader.finish();
    const auto evidence=audit::as_json(raw);
    const auto& audit=data.at("audit");
    require(evidence.at("obligations")==audit.at("obligations")&&
            evidence.at("first_issue")==audit.at("first_issue"),"原始日志与字段或首错不符");
    judge::Context context;
    context.qualification="LIMITED";
    context.smoke=true;
    context.execution=original.context.execution;
    context.reasons=original.context.reasons;
    if(t.contains("seed")){
        const auto& identity=data.at("event_identity");
        context.expected_event_run=identity.at("run_id");
        context.expected_event_task=identity.at("task_id");
        const auto seed="\n[SVUT_TABLE_V1] SEED=1 RUN="+context.expected_event_run+"\n";
        const auto pos=log.find(seed);
        const bool observed=pos!=string::npos&&log.find(seed,pos+1)==string::npos;
        const bool bound=observed&&raw.events.complete()&&raw.events.run==context.expected_event_run&&
                         raw.events.task==context.expected_event_task;
        require(t.at("seed")=="1"&&t.at("seed_observed")==observed&&
                context.expected_event_task=="table_1"&&(bound||j.at("audit")=="INVALID"),
                "表格 seed、采样或运行身份不符");
        if(bound)r.seed="1";
    }else require(!t.contains("seed_observed")&&!data.contains("event_identity")&&
                  log.find("[SVUT_TABLE_V1]")==string::npos,"表格运行身份不完整");
    if(j.at("audit")!="INVALID")
        require(audit==evidence&&Json::parse(judge::evaluate(raw,context).json())==j,
                "原始日志与独立审计不符");
    require(!passed||(data.at("actual_level")=="L1"&&data.at("waveform_observed")==true&&
            data.at("run_exit_code")==0&&data.at("compile_exit_code")==0&&
            raw.lightweight_backend&&j.at("audit")=="COMPLETE"),"缺少实际 L1 检查证据");
}

QString driftReason(const QString& detail,const Json& doc) {
    for(const auto& source:doc.at("sources")){
        const auto path=str(source.at("path"));
        if(!detail.contains("/sources/"+str(source.at("id"))+":")&&!detail.endsWith(path))continue;
        QString category="工程模板";
        if(source.at("kind")=="header")category="头文件";
        else if(source.at("kind")=="rtl")category="RTL";
        else if(path.endsWith(".f"))category="文件列表或编译宏";
        else if(path.endsWith("dut_rm.sv"))category="参考模型 RM";
        else if(path.contains("scenario")||path.startsWith("tb/tests/"))category="场景";
        else if(path.endsWith(".svh")||path.endsWith(".vh"))category="头文件";
        for(const auto& model:doc.at("models"))
            if(source.at("path")==model.value("path",string{}))category="参考模型 RM";
        return category+" 已变化或缺失 · "+path;
    }
    return "工程输入无法核对 · "+detail;
}
void applicability(TableReceipt& r,const QString& root,const Json& old,const Json& receipt) {
    r.observedPaths<<root<<root+"/svut.project.json"<<root+"/svut.table.json";
    for(const auto& source:old.at("sources")){
        const auto path=str(source.at("path"));
        if(path!="ut_gui_config.json")r.observedPaths<<QDir::cleanPath(QDir(root).absoluteFilePath(path));
    }
    try {
        ProjectTree tree(sv::path_from_utf8(root.toStdString()));
        const auto& inputs=tree.bytes("svut.table.json");
        if(!inputs||receipt.at("table_sha256")!=sha256(*inputs))
            r.staleReasons<<"输入场景已变化或未保存 · svut.table.json";
        const auto& irBytes=tree.bytes(ir::filename);
        const auto& expected=receipt.contains("retest")?receipt.at("retest").at("base_ir_sha256"):receipt.at("ir_sha256");
        if(!irBytes||expected!=sha256(*irBytes)){
            r.staleReasons<<"工程 IR 已变化或缺失 · svut.project.json";
            if(irBytes){
                const auto doc=ir::parse(*irBytes,ir::filename);
                if(doc.at("parameters")!=old.at("parameters")||doc.at("parameter_sets")!=old.at("parameter_sets")||
                   doc.at("dut").at("parameter_set_id")!=old.at("dut").at("parameter_set_id"))
                    r.staleReasons<<"参数组已变化";
                if(doc.at("models")!=old.at("models"))r.staleReasons<<"参考模型 RM 已变化";
                if(doc.at("scenarios")!=old.at("scenarios"))r.staleReasons<<"场景已变化";
                if(doc.at("ports")!=old.at("ports"))r.staleReasons<<"端口或位宽已变化";
                if(doc.at("dut").value("defines",Json::array())!=old.at("dut").value("defines",Json::array()))
                    r.staleReasons<<"编译宏已变化";
            }
        }
        // Same physical source fingerprint and ownership guard as quick().
        // A stale disk changes applicability only, never the original facts.
        ir::check_editor_sources(tree,old,false);
        tree.verify();
    }catch(const std::exception& e){r.staleReasons<<driftReason(QString::fromUtf8(e.what()),old);}
    const auto& backend=r.result.at("backend");
    for(const auto* key:{"compiler","runtime"})if(backend.contains(key)){
        const auto& tool=backend.at(key);
        const auto path=str(tool.at("path"));
        r.observedPaths<<path;
        try{
            const QFileInfo info(path);
            if(info.isFile()&&info.isExecutable()&&info.canonicalFilePath()==path&&
               tool.at("sha256")==sha256_file(sv::path_from_utf8(path.toStdString())))continue;
        }catch(const std::exception&){}
        r.staleReasons<<"后端工具已变化或缺失 · "+QFileInfo(path).fileName();
    }
    r.observedPaths.removeDuplicates();
    r.staleReasons.removeDuplicates();
}
}

Json tableRetestChanges(const Json& parent,const Json& child) {
    auto expected=parent;
    auto& sources=expected.at("sources");
    const auto& observed=child.at("sources");
    require(sources.size()==observed.size(),"复测源文件清单已变化");
    auto changes=Json::array();
    for(size_t i=0;i<sources.size();++i){
        auto& source=sources.at(i);
        const auto& replacement=observed.at(i);
        const auto& digest=replacement.at("sha256");
        if(source.at("sha256")==digest)continue;
        require((source.at("kind")=="rtl"||source.at("kind")=="header")&&
                expected.at("ownership").at(source.at("id").get<string>()).at("kind")=="external",
                "复测包含未经授权的源文件修改");
        changes.push_back({{"path",source.at("path")},{"kind",source.at("kind")},
                           {"from",source.at("sha256")},{"to",digest}});
        source["sha256"]=digest;
    }
    expected["dut"]["compile_identity"]=ir::compile_fingerprint(expected);
    require(expected==child,"复测接口、参数、编译选项或源文件声明已变化");
    return changes;
}

QStringList tableReceiptIds(const QString& root,int limit) try {
    if(limit<=0)return {};
    const auto path=store(canonical(root));
    if(QFileInfo(path).canonicalFilePath()!=path)return {};
    QStringList ids;
    // List even a damaged latest record. Never silently fall back to an
    // older pass merely because its replacement failed integrity checks.
    for(const auto& entry:QDir(path).entryList({"table-*"},QDir::AllEntries|QDir::System,QDir::Name|QDir::Reversed)){
        if(receiptId.match(entry).hasMatch())ids<<entry;
        if(ids.size()>=limit)break;
    }
    return ids;
}catch(const std::exception&){return {};}

TableReceipt readTableReceipt(const QString& root,const QString& id) {
    TableInputs ignored;
    return inspectTableReceipt(root,id,ignored);
}

namespace {
struct RetestChain {
    QSet<QString> ids,runs;
    bool tooDeep=false;
};

// Older Studio archives can be deeper than today's launch limit. Keep
// reads bounded independently, without mislabelling an intact parent as
// missing when only the verification budget was exceeded.
constexpr int historyDepthLimit=64;

TableReceipt inspectReceipt(const QString& root,const QString& id,TableInputs& inputs,RetestChain& chain,int depth) {
    inputs={};
    TableReceipt r;
    r.id=id;
    try{
        if(depth>historyDepthLimit)chain.tooDeep=true;
        require(!chain.tooDeep&&!chain.ids.contains(id),"复测父链过长或循环");
        chain.ids.insert(id);
        const auto match=receiptId.match(id);
        require(match.hasMatch(),"表格历史标识无效");
        const auto project=canonical(root);
        const auto dir=store(project)+"/"+id;
        require(QFileInfo(dir).canonicalFilePath()==dir,"表格历史目录缺失或路径不可信");
        r.path=dir+"/result.json";
        r.finished=QDateTime::fromMSecsSinceEpoch(match.captured(1).toLongLong()).toUTC();
        r.observedPaths<<dir<<r.path;
        for(const auto* name:{"receipt.json","inputs.json","project.json","golden-light.sv",
                              "simulation.log","simulation.log.provenance.json","quick.vcd"})
            r.observedPaths<<dir+"/"+name;
        const auto receipt=ir::parse(checked(dir+"/receipt.json",match.captured(2).toStdString(),MiB),"receipt.json");
        require(receipt.at("schema")=="svut.studio.table.v1"&&
                receipt.at("project_key")==sha256(project.toStdString())&&
                receipt.at("finished_ms")==r.finished.toMSecsSinceEpoch(),"工程或历史身份不符");
        const auto claimedParent=str(receipt.at("parent_id"));
        require(claimedParent.isEmpty()||receiptId.match(claimedParent).hasMatch(),"父记录标识无效");
        // Walk small manifests first. Load and validate large JSON, tables
        // and VCD only on the way back, holding at most one direct parent's
        // snapshots in memory even for a long sequence of failed retests.
        TableInputs snapshot,original;
        TableReceipt old;
        if(receipt.contains("retest")){
            const auto& retest=receipt.at("retest");
            snapshot.baseIrSha=retest.at("base_ir_sha256");
            require(!claimedParent.isEmpty()&&claimedParent!=id&&snapshot.baseIrSha.size()==64&&
                    (retest.at("mode")=="exact"||retest.at("mode")=="current")&&
                    retest.at("changes").is_array()&&retest.at("seed")=="1",
                    "复测记录身份不完整");
            snapshot.retest=retest;
            r.observedPaths<<store(project)+"/"+claimedParent;
            old=inspectReceipt(project,claimedParent,original,chain,depth+1);
            r.observedPaths<<old.observedPaths;
        }
        // Keep only the selected record's own digest-checked original on a
        // broken chain. No parent claims, summaries or links survive below.
        if(depth==0||snapshot.retest.is_null()||old.verified())
            r.result=ir::parse(checked(r.path,receipt.at("result_sha256"),32*MiB),"result.json");
        if(!snapshot.retest.is_null()){
            require(!chain.tooDeep,"复测历史超过只读核验上限，请保留完整父链并单独核对原件");
            require(old.verified()&&old.audit=="FAIL"&&!old.firstIssue.isEmpty()&&old.seed=="1"&&
                    old.result.at("actual_level")=="L1"&&old.result.at("judgment").at("staleness").at("reasons").empty(),
                    "复测父失败缺失或无法核对");
        }
        snapshot.tableBytes=checked(dir+"/inputs.json",receipt.at("table_sha256"),4*MiB);
        snapshot.irBytes=checked(dir+"/project.json",receipt.at("ir_sha256"),16*MiB);
        if(snapshot.retest.is_null())snapshot.baseIrSha=receipt.at("ir_sha256");
        r.table=ir::parse(snapshot.tableBytes,"inputs.json");
        const auto doc=ir::parse(snapshot.irBytes,"project.json");
        ir::validate(doc,"project.json");
        const auto plan=table_check::compile(doc,r.table);
        verifyRun(r,receipt,doc,plan,dir);
        summarize(r,table_check::layout(doc),plan);
        if(r.result.at("waveform_observed")==true)r.wavePath=dir+"/quick.vcd";
        if(r.result.contains("event_identity")){
            const auto run=str(r.result.at("event_identity").at("run_id"));
            require(!chain.runs.contains(run),"复测重复使用父链的实测运行身份");
            chain.runs.insert(run);
        }
        if(!snapshot.retest.is_null()){
            const auto& retry=snapshot.retest;
            require(r.seed=="1"||r.audit=="INVALID"||r.audit=="UNVERIFIED","复测缺少实际固定 seed");
            require(snapshot.tableBytes==original.tableBytes&&snapshot.baseIrSha==original.baseIrSha,
                    "复测父子表格或原始工程身份不一致");
            const auto oldDoc=ir::parse(original.irBytes,ir::filename);
            const auto changes=tableRetestChanges(oldDoc,doc);
            require(retry.at("changes")==changes&&
                    retry.at("reason")== (changes.empty()?"unchanged":"implementation_changed")&&
                    (retry.at("mode")!="exact"||(changes.empty()&&snapshot.irBytes==original.irBytes)),
                    "复测类型或实现差异与父失败不符");
            const auto& oldTools=old.result.at("backend");
            const auto& tools=r.result.at("backend");
            for(const auto* name:{"compiler","runtime"})
                require(tools.contains(name)?tools.at(name)==oldTools.at(name):r.result.contains("error"),
                        "复测后端与父失败的工具身份不一致");
            snapshot.retestDepth=original.retestDepth+1;
            r.parentId=claimedParent;
            r.summary+=QString(" · %1 · 父失败 %2").arg(retry.at("mode")=="exact"?"原样重放":"当前复测",r.parentId);
            r.summary+=retry.at("changes").empty()?"\n输入及实现与父记录一致":"\n实现内容变化，输入期望、接口和参数不变";
            for(const auto& change:retry.at("changes"))
                r.summary+="\n"+str(change.at("path"))+"  "+str(change.at("from")).left(10)+" → "+str(change.at("to")).left(10);
        }
        if(depth==0)applicability(r,project,doc,receipt);
        inputs=std::move(snapshot);
    }catch(const std::exception& e){
        // Keep a digest-checked original for read-only inspection. Never
        // expose findings or counts from a partially verified history.
        TableReceipt damaged;
        damaged.id=id;damaged.path=r.path;damaged.finished=r.finished;
        damaged.observedPaths=r.observedPaths;
        damaged.result=std::move(r.result);
        damaged.problem="表格原始证据未核验 · "+QString::fromUtf8(e.what());
        return damaged;
    }
    return r;
}
}

TableReceipt inspectTableReceipt(const QString& root,const QString& id,TableInputs& inputs) {
    RetestChain chain;
    return inspectReceipt(root,id,inputs,chain,0);
}

TableRecording::TableRecording(const QString& root,const std::string& irBytes,QByteArray inputs,QString parentId)
    :project(canonical(root)),parent(std::move(parentId)),irRaw(irBytes),tableRaw(std::move(inputs)),staging(pending(project)) {
    require(staging.isValid()&&QFileInfo(staging.path()).canonicalFilePath()==staging.path(),
            "无法创建独立的表格证据目录");
}

TableReceipt TableRecording::finish(const QByteArray& output,int exitCode) {
    return finish(output,exitCode,nullptr);
}

TableReceipt TableRecording::finish(const QByteArray& output,int exitCode,const Json& retest) {
    const auto dir=staging.path();
    require(QFileInfo(dir).canonicalFilePath()==dir&&QFileInfo(dir).absolutePath()==store(project),
            "表格证据暂存目录已改变");
    const auto ms=QDateTime::currentMSecsSinceEpoch();
    Json manifest={{"schema","svut.studio.table.v1"},{"finished_ms",ms},{"exit_code",exitCode},
        {"nonce",QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString()},{"parent_id",parent.toStdString()},
        {"project_key",sha256(project.toStdString())},{"ir_sha256",sha256(irRaw)},
        {"table_sha256",sha256(tableRaw.toStdString())},{"result_sha256",sha256(output.toStdString())}};
    if(!retest.is_null())manifest["retest"]=retest;
    const auto bytes=manifest.dump(2)+"\n";
    const auto id="table-"+QString::number(ms)+"-"+str(sha256(bytes));
    writeNew(dir+"/inputs.json",tableRaw);
    writeNew(dir+"/project.json",QByteArray::fromStdString(irRaw));
    writeNew(dir+"/result.json",output);
    writeNew(dir+"/receipt.json",QByteArray::fromStdString(bytes));
    require(QDir().rename(dir,store(project)+"/"+id),"无法发布新的表格历史，原记录保留");
    staging.setAutoRemove(false);
    return readTableReceipt(project,id);
}
}
