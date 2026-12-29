#pragma once
// Read-only observations for the state-guided first screen. This is not a
// substitute for the independent execution/audit/qualification engine.
#include "gui/run_history.hpp"
#include "gui/trust_hud.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include "sim/table_check.hpp"
#include <QtCore>
#include <algorithm>
#include <optional>

namespace svut::desktop {
struct OverviewFacts {
    QString project,key;
    QString bindingReason,checkReason,tableReason,resultReason,firstSourceLine;
    QStringList bindingCandidates,observedPaths;
    bool tableAvailable=false,tableReady=false,checksDeclared=false;
    bool failed=false,error=false,complete=false;
    int required=0,firstLogLine=-1;
    std::optional<RunHistoryEntry> archive;
    RunPair selectedPair;
    TrustHudEvidence hud;
};

inline QString overviewReadText(const QString& path,qint64 limit){
    QFileInfo info(path);
    if(!info.isFile()||info.size()<0||info.size()>limit)return {};
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly))return {};
    const auto raw=file.read(limit+1);
    return file.error()==QFile::NoError&&raw.size()<=limit?QString::fromUtf8(raw):QString{};
}
inline QString overviewSvCode(QString source){
    // Keep the scan conservative: a source comment/quoted example is
    // never evidence that a check or physical edge has been configured.
    static const QRegularExpression inactive(R"re(//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*")re");
    source.replace(inactive," ");
    return source;
}
inline bool overviewRmCheck(const QString& source,const QStringList& outputs){
    const auto code=overviewSvCode(source);
    for(const auto& output:outputs){
        const QRegularExpression check("\\bcheck_"+QRegularExpression::escape(output)+
            "\\s*(?:<=|=)\\s*(?:1|'1|1'[bB]1|1'[dD]1)\\s*;");
        if(check.match(code).hasMatch())return true;
    }
    return false;
}
inline OverviewFacts readOverviewFacts(const QString& root,const QString& key,const QJsonObject& doc,
                                        const QString& requestedRun){
    OverviewFacts f;f.project=root;f.key=key;
    const auto dut=doc.value("dut").toObject(),gui=doc.value("gui").toObject();
    f.observedPaths<<root<<root+"/svut.project.json"<<root+"/svut.table.json"<<root+"/tb/env/dut_rm.sv";
    const auto rtl=dut.value("dut_file").toString();
    if(!rtl.isEmpty())f.observedPaths<<rtl;
    QStringList inputs,outputs;
    for(const QJsonValue pin:dut.value("ports").toArray()){
        if(pin["direction"]=="input")inputs<<pin["name"].toString();
        else if(pin["direction"]=="output")outputs<<pin["name"].toString();
    }
    const bool clock=dut.value("has_clk_port").toBool(),reset=dut.value("has_rst_port").toBool();
    if(dut.value("module").toString().isEmpty()||dut.value("ports").toArray().isEmpty()||
       rtl.isEmpty()||!QFileInfo(rtl).isFile()){
        f.bindingReason="未能读取工程顶层、端口或 RTL 源文件；需要确认原始绑定。";
    }else if(!clock||!reset){
        // TB-only clock/reset is valid for a genuinely combinational DUT.
        // For a physical edge-sensitive input the actual RTL, not its
        // spelling or a virtual clock name, is the basis for review.
        static const QRegularExpression edges(R"(\b(?:posedge|negedge)\s+([a-zA-Z_][a-zA-Z0-9_$]*)\b)");
        auto matches=edges.globalMatch(overviewSvCode(overviewReadText(rtl,4*1024*1024)));
        while(matches.hasNext()){
            const auto name=matches.next().captured(1);
            if(inputs.contains(name)&&(!clock||name!=dut.value("clk_name").toString())&&
               (!reset||name!=dut.value("rst_name").toString())&&!f.bindingCandidates.contains(name))
                f.bindingCandidates<<name;
        }
        if(!f.bindingCandidates.isEmpty())
            f.bindingReason=QString("当前%1采用 TB 虚拟绑定；RTL 实际边沿输入候选：%2。请核对时钟、复位、极性和边沿，勿把推断当确认。")
                .arg(!clock&&!reset?"时钟与复位":!clock?"时钟":"复位",f.bindingCandidates.join("、"));
    }
    const auto project=sv::path_from_utf8(root.toStdString());
    const auto tablePath=root+"/svut.table.json";
    try{
        if(QFileInfo::exists(root+"/svut.project.json")){
            const auto irDoc=ir::load(project);
            try{
                const auto layout=table_check::layout(irDoc);
                const auto inputValid=std::any_of(layout.columns.cbegin(),layout.columns.cend(),
                    [](const auto& col){return col.input&&col.bits==1;});
                const auto outputValid=std::any_of(layout.columns.cbegin(),layout.columns.cend(),
                    [](const auto& col){return !col.input&&col.bits==1;});
                const auto outputCount=std::count_if(layout.columns.cbegin(),layout.columns.cend(),
                    [](const auto& col){return !col.input;});
                f.tableAvailable=inputValid&&outputValid&&outputCount>=2;
                if(!f.tableAvailable)f.tableReason="该接口缺少独立表格需要的一位请求有效、一位应答有效或数据输出；可使用现有指令/RM 检查。";
                if(QFileInfo::exists(tablePath)){
                    const auto raw=overviewReadText(tablePath,4*1024*1024);
                    if(raw.isEmpty()||QFileInfo(tablePath).isSymLink())throw std::runtime_error("无法核对独立期望文件");
                    const auto table=table_check::Json::parse(raw.toUtf8().toStdString());
                    const auto plan=table_check::compile(irDoc,table);
                    f.tableReady=plan.required>0;
                    f.required=int(plan.required);
                }
            }catch(const std::exception& e){f.tableReason=QString::fromUtf8(e.what());}
            // Canonical independent declaration is a configured check, not
            // an actual pass. Merely having a testcase/model/port is not.
            for(const auto& obligation:irDoc.at("obligations")){
                if(!obligation.value("opaque",true)&&obligation.contains("independent_obligations")&&
                   obligation.at("independent_obligations").is_boolean()&&obligation.at("independent_obligations").get<bool>()){
                    f.checksDeclared=true;
                    f.checkReason="统一 IR 已声明独立协议/数据应检义务；实际比较、漏检和资格仍需运行核验。";
                    break;
                }
            }
            const auto aux=doc.value("auxiliary_config").toObject();
            if(!aux.value("control_plane").toObject().value("phases").toArray().isEmpty()){
                f.checksDeclared=true;
                f.checkReason="已声明 CSR/数据控制阶段；检查范围与独立执行证据须在运行后核验。";
            }
        }
    }catch(const std::exception& e){
        f.bindingReason="统一工程绑定或源声明不能核对："+QString::fromUtf8(e.what());
    }
    if(!f.checksDeclared){
        bool model=overviewRmCheck(overviewReadText(root+"/tb/env/dut_rm.sv",4*1024*1024),outputs);
        for(const QJsonValue c:gui.value("cases").toArray())model|=overviewRmCheck(c["rm_code"].toString(),outputs);
        if(model){
            f.checksDeclared=true;
            f.checkReason="原 RM 有实际输出字段的比较使能声明；尚需用独立期望及实际运行证明执行范围。";
        }
    }
    if(f.tableReady){
        f.checksDeclared=true;
        f.checkReason=QString("表格已由同一编译契约核对：%1 笔独立有效输入及期望；L1 不作正式签核。").arg(f.required);
    }
    auto hist=readRunHistory(root,32);
    if(!requestedRun.isEmpty()){
        const auto it=std::find_if(hist.entries.cbegin(),hist.entries.cend(),[&](const auto& e){return e.summary.request.runId==requestedRun;});
        if(it!=hist.entries.cend())f.archive=*it;
        else {f.error=true;f.resultReason="本次运行的原始记录尚未找到；请查看实际运行日志，不能判定成功。";}
    }else if(!hist.entries.isEmpty())f.archive=hist.entries.constFirst();
    else if(hist.skipped){f.error=true;f.resultReason="历史记录不可核对："+hist.skipReasons.join("；");}
    if(!f.archive)return f;
    const auto& e=*f.archive;const auto& s=e.summary;
    const auto record=historyRecordPath(root,s.request.runId);
    if(!record.isEmpty())f.observedPaths<<record<<QFileInfo(record).absolutePath();
    f.hud=trustHudEvidence(s,e.trustIdentity);
    auto verdict=[&](const RunTask& t)->const judge::Outcome*{
        if(t.judgment)return &*t.judgment;
        if(s.request.kind==RunKind::Single&&s.judgment)return &*s.judgment;
        return nullptr;
    };
    for(const auto& task:s.tasks){
        const auto* j=verdict(task);
        if(task.state==TaskState::Failed&&j&&j->audit=="FAIL"){
            f.failed=true;f.selectedPair=task.pair;break;
        }
    }
    if(f.selectedPair.first.isEmpty()){
        const auto bad=std::find_if(s.tasks.cbegin(),s.tasks.cend(),[](const auto& t){return t.state!=TaskState::Passed;});
        if(bad!=s.tasks.cend())f.selectedPair=bad->pair;
        else if(!s.tasks.isEmpty())f.selectedPair=s.tasks.constFirst().pair;
    }
    // Re-evaluate bounded original bytes with the canonical audit engine.
    // A raw marker alone or mutable count is not a comparison result.
    qint64 observedBytes=0;
    int checked=0;
    auto checkOriginal=[&](const RunTask& task,bool selected)->bool {
        const auto path=historyEventLogPath(root,e,task.pair);
        if(path.isEmpty()){f.resultReason="缺少对应原始任务日志。";return false;}
        const QFileInfo info(path);
        f.observedPaths<<path<<info.absolutePath();
        if(checked>=16||observedBytes+info.size()>32*1024*1024){
            f.resultReason=QString("首屏已核对 %1/%2 项原始任务；其余需在结果区逐项核对，不能替代完整审计。")
                .arg(checked).arg(s.tasks.size());
            return false;
        }
        const auto proof=verifyHistoryEvidence(root,e,task.pair,false);
        if(proof.logPath.isEmpty()||!proof.logProblem.isEmpty()){
            f.resultReason=proof.logProblem.isEmpty()?"原始任务日志未采集。":proof.logProblem;return false;
        }
        observedBytes+=proof.bytes.size();
        const auto* original=verdict(task);
        if(!original){f.resultReason="缺少原始任务独立审计记录。";return false;}
        auto context=original->context;
        context.expected_event_run=s.request.runId.toStdString();
        context.expected_event_task=(task.pair.first+"_"+task.pair.second).toStdString();
        audit::Reader reader;
        reader.feed({proof.bytes.constData(),size_t(proof.bytes.size())});
        const auto raw=reader.finish();
        try{
            const auto reevaluated=judge::evaluate(raw,context);
            if(reevaluated.audit!=original->audit||reevaluated.status()!=original->status()||
               reevaluated.context.execution!=original->context.execution||
               reevaluated.context.qualification!=original->context.qualification||
               reevaluated.context.smoke!=original->context.smoke){
                f.resultReason="原始日志与归档审计不一致；需重新采集或核验。";return false;
            }
            if(selected&&f.failed){
                // Use the actual canonical failure source line, not a
                // potentially benign earlier SKIP or string matching a
                // generic ERROR. The immutable original bytes were read.
                quint64 firstLine=0;
                for(const auto& c:reevaluated.sources)
                    if(c.line&&(!firstLine||c.line<firstLine))firstLine=c.line;
                qsizetype begin=0;
                for(quint64 line=1;line<firstLine&&begin<proof.bytes.size();++line){
                    const auto nl=proof.bytes.indexOf('\n',begin);
                    begin=nl<0?proof.bytes.size():nl+1;
                }
                if(firstLine&&firstLine<=quint64(proof.bytes.size())&&begin<proof.bytes.size()){
                    auto end=proof.bytes.indexOf('\n',begin);
                    if(end<0)end=proof.bytes.size();
                    if(end>begin&&proof.bytes.at(end-1)=='\r')--end;
                    f.firstLogLine=int(firstLine-1);
                    const auto issue=audit::parse_issue({proof.bytes.constData()+begin,size_t(end-begin)});
                    if(issue)f.firstSourceLine=QString("实际首错 %1 · %2 / %3 · EXP=%4 · ACT=%5")
                        .arg(QString::fromStdString(issue->kind),QString::fromStdString(issue->channel),
                            QString::fromStdString(issue->field),QString::fromStdString(issue->expected),QString::fromStdString(issue->actual));
                    else f.firstSourceLine=QString("原日志第 %1 行：%2").arg(firstLine).arg(QString::fromUtf8(proof.bytes.constData()+begin,qMin(qsizetype(1024),end-begin)));
                }
            }
        }catch(const std::exception&){f.resultReason="原始审计上下文无效；无法核对。";return false;}
        ++checked;
        return true;
    };
    const bool completedComparisons=!s.tasks.isEmpty()&&
        std::all_of(s.tasks.cbegin(),s.tasks.cend(),[&](const auto& t){
            const auto* j=verdict(t);
            return j&&j->audit=="COMPLETE"&&j->context.execution==judge::Execution::Success&&
                (t.state==TaskState::Passed||t.state==TaskState::Unchecked);
        });
    if(s.request.kind!=RunKind::Tool&&!f.selectedPair.first.isEmpty()){
        const auto selected=std::find_if(s.tasks.cbegin(),s.tasks.cend(),[&](const auto& task){return task.pair==f.selectedPair;});
        // Group completion requires every task checked within the bound;
        // otherwise direct to evidence review, not a green summary.
        if(selected==s.tasks.cend()||!checkOriginal(*selected,true)){f.error=true;f.failed=false;}
        else if(completedComparisons){
            for(const auto& task:s.tasks){
                if(task.pair==f.selectedPair)continue;
                if(!checkOriginal(task,false)){
                    f.selectedPair=task.pair;
                    f.resultReason=task.pair.first+" · seed "+task.pair.second+"： "+f.resultReason;
                    f.error=true;break;
                }
            }
        }
    }
    if(s.process==ProcessDisposition::LaunchFailed||s.process==ProcessDisposition::CompileFailed||
       s.process==ProcessDisposition::Crashed||s.process==ProcessDisposition::Stopped||
       (!f.failed&&!completedComparisons&&s.request.kind!=RunKind::Tool&&(!s.counts.collected||s.counts.unpassed||s.counts.unknown||
          s.counts.cancelled||s.counts.stopped||s.process==ProcessDisposition::Nonzero))){
        f.error=true;f.failed=false;
        if(f.resultReason.isEmpty())f.resultReason=s.reason.isEmpty()?e.state:s.reason;
    }
    f.complete=!f.error&&!f.failed&&s.request.kind!=RunKind::Tool&&
        (s.process==ProcessDisposition::Success||s.process==ProcessDisposition::Nonzero)&&
        s.counts.collected&&s.counts.tasks>0&&completedComparisons;
    if(f.error&&f.resultReason.isEmpty())f.resultReason="原始执行、审计或资格未采集完整，不能当作有效结果。";
    return f;
}
} // namespace svut::desktop
