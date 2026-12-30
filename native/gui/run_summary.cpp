#include "gui/run_summary.hpp"

#include <QRegularExpression>
#include <algorithm>
#include <utility>

namespace svut::desktop {
namespace {
struct TaskCounter {
    int RunCounts::*field;
    bool completed;
};
TaskCounter counter(TaskState state) {
    switch (state) {
    case TaskState::Queued: return {&RunCounts::queued,false};
    case TaskState::Started: return {&RunCounts::running,false};
    case TaskState::Passed: return {&RunCounts::passed,true};
    case TaskState::Failed:
    case TaskState::Error:
    case TaskState::Timeout:
    case TaskState::Unchecked:
    case TaskState::SmokePassed: return {&RunCounts::unpassed,true};
    case TaskState::Stopped: return {&RunCounts::stopped,false};
    case TaskState::Cancelled: return {&RunCounts::cancelled,false};
    case TaskState::Unknown:
    case TaskState::Conflict: return {&RunCounts::unknown,false};
    }
    return {&RunCounts::unknown,false};
}

judge::Execution executionFor(ProcessDisposition d) {
    switch(d) {
    case ProcessDisposition::Pending:return judge::Execution::Running;
    case ProcessDisposition::Success:return judge::Execution::Success;
    case ProcessDisposition::Nonzero:return judge::Execution::Failed;
    case ProcessDisposition::Stopped:return judge::Execution::Cancelled;
    default:return judge::Execution::ToolError;
    }
}
TaskState readVerdict(QStringView text) {
    if (text==u"PASS") return TaskState::Passed;
    if (text==u"FAIL") return TaskState::Failed;
    if (text==u"ERROR") return TaskState::Error;
    if (text==u"TIMEOUT") return TaskState::Timeout;
    if (text==u"UNCHECKED") return TaskState::Unchecked;
    if (text==u"SMOKE_PASS") return TaskState::SmokePassed;
    return TaskState::Unknown;
}
}
QString runKindKey(RunKind kind) {
    switch (kind) {
    case RunKind::Single: return "single";
    case RunKind::Regression: return "regression";
    case RunKind::Replay: return "replay";
    case RunKind::Tool: return "tool";
    }
    return {};
}
QString processDispositionKey(ProcessDisposition disposition) {
    switch (disposition) {
    case ProcessDisposition::Pending: return "pending";
    case ProcessDisposition::Success: return "success";
    case ProcessDisposition::Nonzero: return "nonzero";
    case ProcessDisposition::Crashed: return "crashed";
    case ProcessDisposition::LaunchFailed: return "launch-failed";
    case ProcessDisposition::Stopped: return "stopped";
    case ProcessDisposition::CompileFailed: return "compile-failed";
    }
    return {};
}
QString taskStateKey(TaskState state) {
    switch (state) {
    case TaskState::Queued: return "QUEUED";
    case TaskState::Started: return "STARTED";
    case TaskState::Passed: return "PASS";
    case TaskState::Failed: return "FAIL";
    case TaskState::Error: return "ERROR";
    case TaskState::Timeout: return "TIMEOUT";
    case TaskState::Unchecked: return "UNCHECKED";
    case TaskState::SmokePassed: return "SMOKE_PASS";
    case TaskState::Stopped: return "STOPPED";
    case TaskState::Cancelled: return "CANCELLED";
    case TaskState::Unknown: return "UNKNOWN";
    case TaskState::Conflict: return "CONFLICT";
    }
    return {};
}
QString taskStateLabel(TaskState state) {
    switch (state) {
    case TaskState::Queued: return "待分配";
    case TaskState::Started: return "运行中";
    case TaskState::Stopped: return "已停止";
    case TaskState::Cancelled: return "已取消";
    case TaskState::Unknown: return "未确认";
    case TaskState::Conflict: return "证据冲突";
    default: return taskStateKey(state);
    }
}
void adjustDetailedRunCounts(RunCounts& counts,TaskState state,int delta) {
    switch(state) {
    case TaskState::SmokePassed: counts.smokePassed+=delta;break;
    case TaskState::Failed:counts.failed+=delta;break;
    case TaskState::Error:counts.errored+=delta;break;
    case TaskState::Timeout:counts.timedOut+=delta;break;
    case TaskState::Unchecked:counts.unchecked+=delta;break;
    default:break;
    }
}
bool RunSummary::regressionAccepted() const {
    if(historical || request.kind!=RunKind::Regression || process!=ProcessDisposition::Success ||
       !request.regressionPolicy || !counts.collected || counts.tasks!=tasks.size() ||
       counts.completed!=counts.tasks || counts.tasks<=0)return false;
    // A stored count/transport never alone constitutes a verified row.
    int formal=0,smoke=0;
    for(const auto& task:tasks) {
        if(!task.judgment)return false;
        if(task.state==TaskState::Passed && task.judgment->formal_pass())++formal;
        else if(task.state==TaskState::SmokePassed && task.judgment->smoke_pass())++smoke;
        else return false;
    }
    return sim::regression_policy_accepts(*request.regressionPolicy,counts.tasks,formal,smoke);
}
bool isCountedVerdict(TaskState state) { return counter(state).completed; }
bool isRetryableVerdict(TaskState state) {
    return counter(state).completed && state!=TaskState::Passed;
}

void RunLedger::begin(RunRequest request) {
    *this={};
    value.request=std::move(request);
    auto& frozen=value.request;
    value.counts.applicable=frozen.kind!=RunKind::Tool;
    // "all" is a request selector, not a registered testcase. The caller may
    // pass an explicitly verified list separately for the regression path.
    if (frozen.kind!=RunKind::Regression) {
        frozen.pairs.clear();
        if (frozen.kind!=RunKind::Tool && !frozen.testcase.isEmpty() && frozen.testcase!="all")
            frozen.pairs.append({frozen.testcase,frozen.seed});
    }
    if ((frozen.kind==RunKind::Single || frozen.kind==RunKind::Replay) &&
        !frozen.runId.isEmpty() && !frozen.testcase.isEmpty()) {
        frozen.auditContext.expected_event_run=frozen.runId.toStdString();
        frozen.auditContext.expected_event_task=(frozen.testcase+"_"+(frozen.seed.isEmpty()?QString("rand"):frozen.seed)).toStdString();
    }
    const auto pairs=std::exchange(frozen.pairs,{});
    for (const auto& pair:pairs) {
        if (index.contains(pair)) continue;
        const int i=int(value.tasks.size());
        frozen.pairs.append(pair);
        index.insert(pair,i);
        value.tasks.append({pair,TaskState::Queued,false,0,{}});
    }
    value.counts.tasks=value.counts.queued=int(value.tasks.size());
    value.counts.collected=frozen.kind==RunKind::Regression && value.counts.tasks>0;
}

void RunLedger::beginSegment(bool collectsSimulation,bool combinedCompile) {
    if (finished || !active()) return;
    collects=collectsSimulation;
    if (!collects || (value.request.kind!=RunKind::Single && value.request.kind!=RunKind::Replay)) return;
    combined=combinedCompile;
    simulationObserved=!combined;
    earlyPhaseError=false;
    if (simulationObserved && value.tasks.size()==1) {
        value.tasks[0].started=true;
        change(0,TaskState::Started);
    }
    // The standard compile subprocess is always a separate false segment.
    // A new actual simulation segment supersedes any earlier partial attempt.
    reader={};
    passMarkers=0;
    singleError=singleFailed=singleTimeout=singleUnchecked=false;
}

void RunLedger::change(int id,TaskState state) {
    auto& task=value.tasks[id];
    if (state==task.state) return;
    auto& counts=value.counts;
    const auto before=counter(task.state), after=counter(state);
    --(counts.*before.field);
    ++(counts.*after.field);
    counts.completed+=int(after.completed)-int(before.completed);
    adjustDetailedRunCounts(counts,task.state,-1);
    adjustDetailedRunCounts(counts,state,1);
    task.state=state;
    changed.insert(id);
}
void RunLedger::terminal(int id,TaskState state,quint8 source) {
    if (!isCountedVerdict(state)) return;
    auto& task=value.tasks[id];
    const auto bit=quint8(1u<<(static_cast<int>(state)-static_cast<int>(TaskState::Passed)));
    auto& evidence=terminals[id];
    evidence|=bit;
    task.evidenceSources|=source;
    // Transport PASS is provisional in production until the individual
    // raw audit + stored execution context has been checked.
    const auto visible=value.request.requireAudit && value.request.kind==RunKind::Regression &&
        (state==TaskState::Passed || state==TaskState::SmokePassed) ? TaskState::Unchecked:state;
    change(id,evidence==bit?visible:TaskState::Conflict);
}

void RunLedger::observeLine(QStringView line,QStringView rawAudit) {
    auto reMatchView=[](const QRegularExpression& re,QStringView view){
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        return re.matchView(view);
#else
        return re.match(view);
#endif
    };
    if (!active() || !collects || finished) return;
    if (line.isEmpty()) {
        if(value.request.requireAudit && (value.request.kind==RunKind::Single || value.request.kind==RunKind::Replay))
            reader.line(rawAudit.toString().toUtf8().toStdString());
        return;
    }
    if (line.back()==u'\r') line.chop(1); // Windows line endings, not interior whitespace
    constexpr auto eventPrefix=u"[SVUT_RUN_V1] ";
    if (value.request.kind==RunKind::Regression) {
        static const QRegularExpression event(R"(\A\[SVUT_RUN_V1\] ([0-9a-f-]{36}) (START|END) ([A-Za-z_][A-Za-z0-9_]*) ([0-9]+)(?: (PASS|FAIL|ERROR|TIMEOUT|UNCHECKED|SMOKE_PASS))?\z)");
        static const QRegularExpression result(R"(\A\s*([A-Za-z_][A-Za-z0-9_]*)\s+SEED=(\d+)\s*:\s*(PASS|FAIL|ERROR|TIMEOUT|UNCHECKED|SMOKE_PASS)\s*\z)");
        if (line.startsWith(eventPrefix)) {
            if (line.mid(14,36)!=value.request.runId) return;
            const auto match=reMatchView(event,line);
            const bool start=match.capturedView(2)==u"START";
            if (!match.hasMatch() || start!=match.capturedView(5).isEmpty()) {
                protocolDefect=true;
                return;
            }
            const RunPair pair{match.captured(3),match.captured(4)};
            const auto i=index.constFind(pair);
            if (i==index.cend()) return;
            sawEvent=true;
            if (start) {
                auto& task=value.tasks[*i];
                task.started=true;
                if (task.state==TaskState::Queued) change(*i,TaskState::Started);
            } else {
                terminal(*i,readVerdict(match.captured(5)),1);
            }
            return;
        }
        if (!line.contains(u"SEED=")) return;
        const auto match=reMatchView(result,line);
        if (!match.hasMatch()) return;
        const RunPair pair{match.captured(1),match.captured(2)};
        const auto i=index.constFind(pair);
        if (i!=index.cend()) terminal(*i,readVerdict(match.captured(3)),2);
        return;
    }
    if (value.request.kind==RunKind::Tool) return;
    if (value.request.requireAudit) {
        reader.line((rawAudit.isEmpty()?line:rawAudit).toString().toUtf8().toStdString());
        // In a combined Make invocation an open E03 stream can establish
        // dispatch before the first legacy marker. Keep this independent
        // of error attribution, completion and the eventual audit verdict.
        const auto& context=value.request.auditContext;
        if (combined && !protocolDefect && value.tasks.size()==1 && !value.tasks.first().started &&
            reader.observed_event(context.expected_event_run,context.expected_event_task)) {
            value.tasks[0].started=true;
            change(0,TaskState::Started);
        }
    }

    static const QRegularExpression pass(R"(\A\s*\[TB_TOP\] SIMULATION PASS +\|)");
    constexpr QStringView passToken=u"[TB_TOP] SIMULATION PASS";
    const auto trimmed=line.trimmed();
    const bool startsTbTop=trimmed.startsWith(u"[TB_TOP]");
    bool passSignal=false;
    if (startsTbTop) {
        if (const auto marker=line.indexOf(passToken);marker>=0 && reMatchView(pass,line).hasMatch()) {
            passSignal=true;
            passMarkers=qMin(2,passMarkers+1+int(line.indexOf(passToken,marker+passToken.size())>=0));
        }
    }
    const bool scb=trimmed.startsWith(u"[SCB MISMATCH]");
    const bool watchdog=startsTbTop && (trimmed.startsWith(u"[TB_TOP][WATCHDOG]") ||
                         trimmed.startsWith(u"[TB_TOP] SIMULATION FAIL (WATCHDOG TIMEOUT)"));
    const bool unchecked=startsTbTop && trimmed.startsWith(u"[TB_TOP] SIMULATION PASS (BYPASS_SCB UNCHECKED)");
    const bool failSignal=startsTbTop && trimmed.startsWith(u"[TB_TOP] SIMULATION FAIL");
    if (combined && !simulationObserved && (passSignal || scb || watchdog || failSignal || unchecked ||
                                              (startsTbTop && trimmed.startsWith(u"[TB_TOP] Runtime override")))) {
        simulationObserved=true;
        if (value.tasks.size()==1) { value.tasks[0].started=true; change(0,TaskState::Started); }
    }
    if (watchdog || (simulationObserved && (line.contains(u"WATCHDOG TIMEOUT") || line.contains(u"DRAIN TIMEOUT"))))
        singleTimeout=true;
    if (unchecked || (simulationObserved && line.contains(u"BYPASS_SCB UNCHECKED"))) singleUnchecked=true;
    if (scb || failSignal || (simulationObserved && line.contains(u"SIMULATION FAIL"))) singleFailed=true;
    // Explicit UVM/EDA failure records veto a PASS. A report's summary or
    // arbitrary comments containing the words "error"/"fatal" do not.
    static const QRegularExpression error(
        R"rx(\A\s*(?:UVM_(?:ERROR|FATAL)\s+@|(?:\[[^\]
]{1,32}\])?\[(?:ERROR|FATAL)\](?:\s|\[|$)|(?:"[^"
]+\.(?:svh?|vh?)"[,:]\s*\d+\s*:\s*)?%?(?:ERROR|FATAL)\s*(?::|-\[|\[)|"(?:ERROR|FATAL)"(?:\s|:|$)))rx",
        QRegularExpression::CaseInsensitiveOption);
    if ((line.contains(u"ERROR",Qt::CaseInsensitive) || line.contains(u"FATAL",Qt::CaseInsensitive)) &&
        reMatchView(error,line).hasMatch()) {
        if (simulationObserved) singleError=true;
        else earlyPhaseError=true;
    }
}

bool RunLedger::singleConfirmedPass() const {
    if(value.request.requireAudit) {
        auto copy=reader;
        auto ctx=value.request.auditContext;
        ctx.execution=judge::Execution::Success;
        const auto out=judge::evaluate(copy.finish(),ctx);
        return value.request.testcase!="all" && !protocolDefect && !earlyPhaseError && !singleError &&
               !singleFailed && !singleTimeout &&
               (out.formal_pass() || (value.request.auditContext.smoke && out.smoke_pass()));
    }
    return (value.request.kind==RunKind::Single || value.request.kind==RunKind::Replay) &&
        passMarkers==1 && !singleError && !earlyPhaseError && !singleFailed && !singleTimeout && !singleUnchecked;
}

bool RunLedger::hasTerminalFailure() const {
    if(value.request.requireAudit && value.request.kind!=RunKind::Regression) {
        auto copy=reader;
        auto out=copy.finish();
        if(out.verdict=="FAIL" || out.verdict=="INVALID") return true;
    }
    return (value.request.requireAudit && value.request.kind==RunKind::Regression?false:value.counts.unpassed>0) || value.counts.unknown>0 ||
        singleError || singleFailed || singleTimeout || singleUnchecked;
}

void RunLedger::finish(ProcessDisposition disposition,QString reason,qint64 elapsedMs) {
    if (!active() || finished) return;
    finished=true;
    value.process=disposition;
    value.reason=std::move(reason);
    value.elapsedMs=qMax<qint64>(0,elapsedMs);
    if (value.request.kind==RunKind::Tool) return;
    if (value.request.kind==RunKind::Regression) {
        // The standard bundled helper emits and flushes each matching START
        // before invoking a task. No events or detectable protocol damage
        // cannot establish which queued tasks were actually dispatched.
        const bool completeStarts=std::none_of(value.tasks.cbegin(),value.tasks.cend(),[](const RunTask& task){
            return task.evidenceSources!=0 && !task.started;
        });
        const bool canProveUndispatched=value.request.authoritativeEvents && sawEvent && !protocolDefect && completeStarts;
        for (int i=0;i<value.tasks.size();++i) {
            const auto state=value.tasks.at(i).state;
            if (state!=TaskState::Queued && state!=TaskState::Started) continue;
            change(i,disposition!=ProcessDisposition::Stopped?TaskState::Unknown:
                state==TaskState::Started?TaskState::Stopped:
                canProveUndispatched?TaskState::Cancelled:TaskState::Unknown);
        }
        return;
    }
    if (value.request.requireAudit) {
        auto ctx=value.request.auditContext;
        ctx.execution=executionFor(disposition);
        if(protocolDefect) reader.defect();
        auto evidence=reader.finish();
        if(value.request.testcase=="all" && evidence.verdict=="COMPLETE") {
            evidence.verdict="UNVERIFIED";evidence.reason="unattributed multi-testcase evidence";
        }
        if (disposition==ProcessDisposition::CompileFailed || disposition==ProcessDisposition::LaunchFailed ||
            earlyPhaseError) ctx.execution=judge::Execution::ToolError;
        else if (singleError && evidence.verdict!="FAIL" && evidence.verdict!="INVALID")
            ctx.execution=judge::Execution::ToolError;
        auto out=judge::evaluate(evidence,ctx);
        value.judgment=out;
        if(value.tasks.size()==1) setJudgment(0,std::move(out));
        return;
    }
    if (value.tasks.size()!=1) return;
    auto result=TaskState::Unknown;
    if (disposition==ProcessDisposition::Stopped)
        result=value.tasks.first().started?TaskState::Stopped:TaskState::Unknown;
    else if (disposition!=ProcessDisposition::CompileFailed && disposition!=ProcessDisposition::LaunchFailed) {
        if (singleTimeout) result=TaskState::Timeout;
        else if (singleFailed) result=TaskState::Failed;
        else if (singleError || (simulationObserved &&
                (disposition==ProcessDisposition::Nonzero || disposition==ProcessDisposition::Crashed)))
            result=TaskState::Error;
        else if (singleUnchecked) result=TaskState::Unchecked;
        else if (disposition==ProcessDisposition::Success && singleConfirmedPass()) result=TaskState::Passed;
    }
    if (isCountedVerdict(result)) terminal(0,result,4);
    else change(0,result);
    value.counts.collected=result!=TaskState::Unknown;
    if (result==TaskState::Unknown) {
        const auto note=passMarkers>1?"发现多个标准通过标记，未确认":disposition==ProcessDisposition::CompileFailed?
            "编译失败，未执行用例":disposition==ProcessDisposition::LaunchFailed?
            "执行进程未启动":combined && !simulationObserved?
            "未核实仿真阶段是否启动":earlyPhaseError?"编译／仿真阶段的错误来源未核实":"无可核实的用例结论";
        if (!value.reason.isEmpty()) value.reason+=" · ";
        value.reason+=note;
    }
}

void RunLedger::setJudgment(int id,judge::Outcome out) {
    auto& task=value.tasks[id];
    auto state=readVerdict(QString::fromStdString(out.status()));
    if(out.context.execution==judge::Execution::Cancelled)
        state=task.started?TaskState::Stopped:TaskState::Unknown;
    else if(value.process==ProcessDisposition::CompileFailed || value.process==ProcessDisposition::LaunchFailed)
        state=TaskState::Unknown;
    task.judgment=std::move(out);
    change(id,state);
    changed.insert(id);
    value.counts.collected=state!=TaskState::Unknown;
}
void RunLedger::applySingleAudit(const audit::Result& raw,bool stale) {
    if(!value.request.requireAudit || !value.judgment || value.request.kind==RunKind::Regression) return;
    auto previous=*value.judgment;
    auto out=judge::evaluate(raw,previous.context);
    // Same-task contradictory evidence must never turn negative into a PASS.
    if(previous.audit=="INVALID" || previous.audit=="FAIL" ||
       previous.context.execution!=judge::Execution::Success) {
        if(out.audit!="INVALID" || previous.audit=="INVALID") out=previous;
    } else if(raw.verdict=="UNVERIFIED" && raw.reason=="cannot read simulation log") {
        out=previous; // The complete observed stream is also primary evidence.
    } else if(previous.audit=="INCOMPLETE" && out.audit=="COMPLETE") out=previous;
    if(stale) out.context.reasons.push_back("inputs changed during execution");
    value.judgment=out;
    if(value.tasks.size()==1) setJudgment(0,std::move(out));
}
void RunLedger::applyTaskAudit(const RunPair& pair,judge::Outcome out,bool stale) {
    if(!value.request.requireAudit || value.request.kind!=RunKind::Regression) return;
    const auto at=index.constFind(pair);if(at==index.cend()) return;
    auto& task=value.tasks[*at];
    const auto incoming=terminals.value(*at);
    const auto positive=out.formal_pass()?TaskState::Passed:TaskState::SmokePassed;
    const auto expectedBit=quint8(1u<<(static_cast<int>(positive)-static_cast<int>(TaskState::Passed)));
    if((out.formal_pass()||out.smoke_pass()) && (protocolDefect || task.state==TaskState::Conflict || (incoming && incoming!=expectedBit) ||
        task.state==TaskState::Stopped || task.state==TaskState::Cancelled)) {
        out.audit="INVALID";out.reason="conflicting task transport and raw evidence";
    }
    const auto& frozen=value.request.auditContext;
    if(!judge::same_auxiliary_scope(frozen,out.context)){
        out.audit="INVALID";out.reason="regression worker auxiliary scope differs from frozen Studio request";
        out.sources.push_back({"AUX","AUX_SCOPE_MISMATCH",0,1});
        out.context.expected_auxiliaries=frozen.expected_auxiliaries;
        out.context.expected_csr_counts=frozen.expected_csr_counts;
        out.context.expected_extension_evidence=frozen.expected_extension_evidence;
    }
    if(stale) out.context.reasons.push_back("inputs changed during execution");
    if((task.state==TaskState::Cancelled || task.state==TaskState::Stopped || task.state==TaskState::Unknown) &&
        out.context.execution==judge::Execution::NotStarted) {
        task.judgment=std::move(out);changed.insert(*at);return;
    }
    setJudgment(*at,std::move(out));
}

QList<int> RunLedger::takeChangedTasks() {
    auto ids=changed.values();
    std::sort(ids.begin(),ids.end());
    changed.clear();
    return ids;
}
}
