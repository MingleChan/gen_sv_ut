#include "gui/quick_archive.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include "sim/blueprint.hpp"
#include "sim/judge.hpp"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace svut::desktop {
namespace {
using J = nlohmann::json;
const QRegularExpression idPattern(R"(\A(quick|example)-(\d{13})-([0-9a-f]{64})\z)");
const QRegularExpression reportName(R"(\Areports/run-[1-9]\d*/result\.json\z)");
constexpr qint64 MiB=1024*1024;

void require(bool ok,const QString& reason) {
    if(!ok)throw std::runtime_error(reason.toStdString());
}
QString string(const J& v) {return QString::fromStdString(v.get<std::string>());}
QString hash(const QByteArray& v) {
    return QString::fromStdString(sha256({v.constData(),size_t(v.size())}));
}

QString directory(const QString& project) {
    const auto data=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    require(!data.isEmpty()&&!project.isEmpty()&&QFileInfo(project).isDir(),"找不到工作台数据目录或当前工程");
    auto path=QDir::cleanPath(data)+"/quick-runs/"+hash(project.toUtf8());
    require(!path.startsWith(project+"/"),"本机历史目录必须位于工程之外");
    return path;
}

QByteArray read(const QString& path,qint64 limit) {
    const QFileInfo before(path);
    QFile in(path);
    auto error="缺失、损坏或不可读取的证据 · "+before.fileName();
    require(!before.isSymLink()&&before.isFile()&&before.canonicalFilePath()==path&&before.size()<=limit&&
            in.open(QIODevice::ReadOnly),error);
    auto bytes=in.read(limit+1);
    const QFileInfo after(path);
    require(in.error()==QFile::NoError&&bytes.size()==before.size()&&after.size()==before.size()&&
            after.lastModified()==before.lastModified()&&after.canonicalFilePath()==path,error);
    return bytes;
}

void checkBlueprint(TableReceipt& out,const QString& project,const J& raw) {
    const auto report=string(out.result.at("report"));
    require(QFileInfo(project).fileName()=="project"&&reportName.match(report).hasMatch(),
            "示例报告未绑定到当前工程");
    const auto base=QFileInfo(project).absolutePath();
    const auto file=base+"/"+report;
    const auto location=QFileInfo(file).absolutePath();
    out.observedPaths<<file;
    // Keep these exact paths armed even if the preview temporarily fails
    // (e.g. a replaced scenario or golden file that is later restored).
    for(const auto* path:{"blueprint.json","HANDOFF.md","scenario/scenario.stim","scenario/scenario.memh",
                          "scenario/scenario.layout.json","scenario/plan.json","reference/formal-assertions.sv",
                          "reference/obligations.json","reference/golden-light.sv","source/dut.sv",
                          "source/elastic.json","source/csr.json","source/responders.json"})
        out.observedPaths<<base+"/"+path;
    require(ir::parse(read(file,32*MiB).toStdString(),"result.json")==out.result,
            "磁盘上的示例结果与原判不一致");
    require(out.result.at("formal_signoff")==false,"示例运行不能签核");
    if(raw.contains("error")){
        require(out.result.at("status")=="error"&&out.result.at("verification_pass")==false,
                "工具故障与示例判定不一致");
        return;
    }
    const auto& evidence=raw.at("exported_evidence");
    for(const auto* name:{"simulation.log","simulation.log.provenance.json","golden-light.sv","quick.vcd"}) {
        if(std::string_view(name)=="quick.vcd"&&raw.at("waveform_observed")==false&&
           out.result.at("status")=="error"&&!evidence.contains(name))continue;
        const auto path=location+"/"+name;
        out.observedPaths<<path;
        require(hash(read(path,32*MiB))==string(evidence.at(name)),QString("原始附件已损坏 · ")+name);
    }
    require(evidence.at("simulation.log")==raw.at("log_sha256")&&
            evidence.at("golden-light.sv")==raw.at("generated_harness_sha256")&&
            out.result.at("source_verified")==true&&out.result.at("formal_signoff")==false,
            "实测日志、独立检查台或来源不符");
    if(raw.at("waveform_observed")==true)out.wavePath=location+"/quick.vcd";
    // Reread only the exact known Blueprint with the existing read-only
    // inspector. Never scan a project's siblings looking for reports.
    try {
        const auto now=blueprint::preview(sv::path_from_utf8(base.toStdString()));
        if(now.at("scenario")!=raw.at("scenario")||now.at("id")!=out.result.at("id")||
           now.at("variant")!=out.result.at("variant")||
           now.at("generated_harness_sha256")!=raw.at("generated_harness_sha256"))
            out.staleReasons<<"示例场景或独立模型已改变";
    }catch(const std::exception&){out.staleReasons<<"示例源码、场景或模型已改变，需重新预览";}
}

void inspect(TableReceipt& out,const QString& project,int exitCode) {
    const bool example=out.id.startsWith("example-");
    const auto& raw=example?out.result.at("backend_result"):out.result;
    const auto& judgment=raw.at("judgment");
    const bool smoke=judgment.at("smoke_pass").get<bool>();
    require(raw.at("schema")=="svut.backend.quick.v1"&&judgment.at("formal_pass")==false&&
            (exitCode==0)==smoke&&(!example||out.result.at("verification_pass")==smoke),
            "轻跑记录的运行身份、退出码或资格不符");
    const auto claimed=judge::outcome_from_json(judgment);
    if(example)checkBlueprint(out,project,raw);
    if(raw.contains("error")) {
        require(!smoke&&judgment.at("qualification")=="UNSUPPORTED"&&judgment.at("audit")=="UNVERIFIED"&&
                raw.at("audit").at("obligations").empty()&&raw.at("actual_level").is_null()&&
                raw.at("error")==judgment.at("reason"),
                "工具错误不应产生有效检查结论");
    } else {
        const auto& log=raw.at("log").get_ref<const std::string&>();
        require(raw.at("log_sha256")==sha256(log)&&raw.at("backend").at("verified_executable")==true&&
                raw.at("provenance").at("log_sha256")==raw.at("log_sha256")&&
                raw.at("provenance").at("backend")==raw.at("backend")&&judgment.at("qualification")=="LIMITED",
                "原始日志、旁证或后端资格不符");
        audit::Reader reader;
        reader.feed(log);
        const auto observed=reader.finish();
        judge::Context context;
        context.smoke=true;
        context.qualification="LIMITED";
        context.execution=claimed.context.execution;
        context.reasons=claimed.context.reasons;
        if(raw.contains("auxiliary_scope"))judge::read_auxiliary_scope(context,raw.at("auxiliary_scope"));
        if(raw.contains("event_identity")) {
            context.expected_event_run=raw.at("event_identity").at("run_id");
            context.expected_event_task=raw.at("event_identity").at("task_id");
        }
        const auto effective=judge::evaluate(observed,context);
        auto recorded=raw.at("audit");
        if(!observed.lightweight_backend){
            // A failed runtime may never enter the harness. The detached
            // reader sees no terminal result, while quick rejects the
            // missing L1 proof as INVALID. Keep that stricter original
            // rejection only for an evidenced failure/timeout, never a pass.
            const auto& rc=raw.at("run_exit_code");
            require(!smoke&&exitCode==1&&raw.at("compile_exit_code")==0&&
                    raw.at("actual_level").is_null()&&raw.at("waveform_observed")==false&&
                    rc.is_number_integer()&&((rc>0&&judgment.at("execution")=="FAILED")||
                                              (rc==-1&&judgment.at("execution")=="TIMEOUT"))&&
                    observed.verdict=="UNVERIFIED"&&!observed.saw_terminal&&!observed.first&&
                    observed.fields.empty()&&observed.obligations.empty()&&
                    judgment.at("audit")=="INVALID"&&recorded.at("verdict")=="INVALID"&&
                    recorded.at("reason")==judgment.at("reason"),
                    "缺少后端标记，无法确认运行器退出或超时");
            // Compare all underlying observations without changing the
            // published report or assigning eligibility to an unmarked log.
            recorded["verdict"]=observed.verdict;
            recorded["reason"]=observed.reason;
        }else require(judgment.at("audit")==effective.audit,"原始审计与判定不一致");
        require(audit::as_json(observed)==recorded&&effective.smoke_pass()==smoke&&
                judgment.at("status")==effective.status()&&!effective.formal_pass(),
                "原始日志与记录的审计结论不一致");
        for(const auto* toolName:{"compiler","runtime"}){
            const auto& tool=raw.at("backend").at(toolName);
            const auto path=string(tool.at("path"));
            out.observedPaths<<path;
            try {
                const QFileInfo info(path);
                if(info.isExecutable()&&info.isFile()&&info.canonicalFilePath()==path&&
                   tool.at("sha256")==sha256_file(sv::path_from_utf8(path.toStdString())))continue;
            }catch(const std::exception&){}
            out.staleReasons<<"后端工具已变化或缺失 · "+QFileInfo(path).fileName();
        }
        auto add=[](qint64& value,quint64 increment){
            require(increment<=quint64(std::numeric_limits<qint64>::max()-value),"比较次数超出记录范围");
            value+=qint64(increment);
        };
        for(const auto& row:observed.obligations) {
            if(out.required<0)out.required=out.checked=out.missed=out.different=out.unknown=0;
            add(out.required,row.required);add(out.checked,row.checked);add(out.missed,row.missed);
            add(out.different,row.diff);add(out.unknown,row.unknown);
            if(row.missed||row.unreached||row.waived)out.uncheckedFields<<QString::fromStdString(row.name);
        }
        require(!smoke||(raw.at("actual_level")=="L1"&&out.required>0&&out.required==out.checked&&
                out.missed==0&&out.different==0&&out.unknown==0),"没有完成非零功能检查");
        for(const auto& name:raw.at("project").at("ignored_ports"))out.uncheckedFields<<string(name);
        const auto path=project+"/"+ir::filename;
        out.observedPaths<<path;
        try {
            auto bytes=read(path,32*MiB);
            auto doc=ir::parse(bytes.toStdString(),ir::filename);
            ir::validate(doc,ir::filename);
            if(raw.at("project").at("ir_sha256")!=hash(bytes).toStdString()||
               raw.at("project").at("id")!=doc.at("project_id"))
                out.staleReasons<<"工程、场景或参数组已改变";
            for(const auto& source:doc.at("sources"))
                out.observedPaths<<QDir::cleanPath(QDir(project).absoluteFilePath(string(source.at("path"))));
            ProjectTree tree(sv::path_from_utf8(project.toStdString()));
            ir::check_editor_sources(tree,doc,false);
            tree.verify();
        }catch(const std::exception&){out.staleReasons<<"RTL、头文件、模型或绑定已改变，需重新核对";}
        if(observed.first) {
            const auto& x=*observed.first;
            out.firstIssue=QString::fromStdString("首错 · 事务 "+x.txn+" · 拍 "+x.cycle+" · "+x.field+
                " · "+x.kind+" · 期望 "+x.expected+"，实测 "+x.actual+"（十六进制）");
        }
    }
    for(const auto& reason:judgment.at("staleness").at("reasons"))out.staleReasons<<string(reason);
    out.staleReasons.removeDuplicates();
    out.observedPaths.removeDuplicates();
    out.execution=string(judgment.at("execution"));
    out.audit=string(judgment.at("audit"));
    out.qualification=string(judgment.at("qualification"));
    out.status=string(judgment.at("status"));
}
} // namespace

QString archiveQuickRun(const QString& project,const QByteArray& output,int code,QString& problem) try {
    const auto home=QFileInfo(project).canonicalFilePath();
    const auto dir=directory(home);
    const auto original=ir::parse(output.toStdString(),"quick stdout");
    const bool example=original.at("schema")=="svut.blueprint.run.v1";
    auto when=QDateTime::currentMSecsSinceEpoch();
    J receipt={{"schema","svut.studio.quick.v1"},{"project",hash(home.toUtf8()).toStdString()},
        {"nonce",QUuid::createUuid().toString().toStdString()},{"at",when},{"exit_code",code},{"result",original}};
    auto bytes=QByteArray::fromStdString(receipt.dump()+"\n");
    const auto id=QString(example?"example-":"quick-")+QString::number(when)+"-"+hash(bytes);
    require(QDir().mkpath(dir)&&QFileInfo(dir).canonicalFilePath()==dir,"无法创建独立的快跑历史目录");
    QFile file(dir+"/"+id+".json");
    require(file.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&file.write(bytes)==bytes.size()&&file.flush(),
            "未能保存本次运行，请检查工作台数据目录");
    return id;
}catch(const std::exception& e){problem=QString::fromUtf8(e.what());return {};}

QStringList quickRunIds(const QString& project,int limit) try {
    const auto home=QFileInfo(project).canonicalFilePath();
    const auto folder=directory(home);
    QStringList ids=tableReceiptIds(home,limit);
    if(QFileInfo(folder).canonicalFilePath()==folder) {
        // Keep damaged IDs visible, including links and dangling links. The
        // exact reader rejects them before opening anything. Hiding a bad
        // latest record would select a potentially successful older one.
        for(const auto& name:QDir(folder).entryList({"*.json"},QDir::AllEntries|QDir::System)) {
            auto id=name.chopped(5);
            if(idPattern.match(id).hasMatch())ids<<id;
        }
    }
    std::sort(ids.begin(),ids.end(),[](const QString& a,const QString& b){
        return a.section('-',1,1)>b.section('-',1,1);
    });
    return ids.mid(0,limit);
}catch(const std::exception&){return {};}

TableReceipt readQuickRun(const QString& root,const QString& id) {
    if(id.startsWith("table-"))return readTableReceipt(root,id);
    TableReceipt out;
    out.id=id;
    try {
        const auto match=idPattern.match(id);
        require(match.hasMatch(),"不能识别的快跑记录");
        const auto home=QFileInfo(root).canonicalFilePath();
        out.path=directory(home)+"/"+id+".json";
        out.observedPaths<<out.path;
        const auto bytes=read(out.path,32*MiB);
        require(hash(bytes)==match.captured(3),"本地快跑记录已损坏");
        const auto receipt=ir::parse(bytes.toStdString(),"quick history");
        require(receipt.at("schema")=="svut.studio.quick.v1"&&receipt.at("project")==hash(home.toUtf8()).toStdString()&&
                receipt.at("at")==match.captured(2).toLongLong(),"工程或快跑记录身份不符");
        out.finished=QDateTime::fromMSecsSinceEpoch(match.captured(2).toLongLong());
        out.result=receipt.at("result");
        inspect(out,home,receipt.at("exit_code").get<int>());
    }catch(const std::exception& e){
        out.problem=QString::fromUtf8(e.what());
        out.wavePath.clear();
    }
    return out;
}
} // namespace svut::desktop
