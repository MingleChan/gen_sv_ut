#pragma once

#include <QHash>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringView>
#include "sim/judge.hpp"
#include "sim/regression_policy.hpp"

namespace svut::desktop {

using RunPair=QPair<QString,QString>;

enum class RunKind { Single, Regression, Replay, Tool };
enum class TaskState { Queued, Started, Passed, Failed, Error, Timeout, Unchecked, SmokePassed,
                       Stopped, Cancelled, Unknown, Conflict };
enum class ProcessDisposition { Pending, Success, Nonzero, Crashed, LaunchFailed, Stopped, CompileFailed };

struct RunRequest {
    QString runId,parentRun,target,testcase,seed,transactions;
    RunKind kind=RunKind::Tool;
    int requestedJobs=0,effectiveJobs=0;
    QList<RunPair> pairs;
    bool authoritativeEvents=false;
    // Only frozen legacy transport tests may opt out. All production callers
    // require the shared judge including evidence availability.
    bool requireAudit=true;
    judge::Context auditContext;
    // Absent only for legacy/unrecorded requests. Studio always freezes one
    // explicit selection; accepting smoke doesn't change auditContext.
    std::optional<sim::RegressionPolicy> regressionPolicy;
};
struct RunTask {
    RunPair pair;
    TaskState state=TaskState::Queued;
    bool started=false;
    quint8 evidenceSources=0;
    std::optional<judge::Outcome> judgment;
    // Decoded history retains the original declaration independently of its
    // current evidence/authority availability. Never rewrite old claims.
    std::optional<TaskState> recordedState;
    std::optional<nlohmann::json> recordedJudgment;
};
struct RunCounts {
    int tasks=0,completed=0,passed=0,unpassed=0,stopped=0,cancelled=0,unknown=0,running=0,queued=0;
    // Preserve passed as formal-only and unpassed as ALL completed
    // non-formal outcomes for existing consumers. The six exact bins are
    // independently counted and never conflate smoke with unchecked/fail.
    int smokePassed=0,failed=0,errored=0,timedOut=0,unchecked=0;
    bool collected=false, applicable=true;
};
struct RunSummary {
    RunRequest request;
    QList<RunTask> tasks;
    RunCounts counts;
    ProcessDisposition process=ProcessDisposition::Pending;
    QString reason;
    qint64 elapsedMs=0;
    std::optional<judge::Outcome> judgment;
    bool historical=false;
    std::optional<RunCounts> recordedCounts;
    std::optional<nlohmann::json> recordedJudgment;
    bool regressionAccepted() const;
};

QString runKindKey(RunKind kind);
QString processDispositionKey(ProcessDisposition disposition);
QString taskStateKey(TaskState state);
QString taskStateLabel(TaskState state);
bool isCountedVerdict(TaskState state);
bool isRetryableVerdict(TaskState state);
void adjustDetailedRunCounts(RunCounts&,TaskState,int delta);

class RunLedger final {
public:
    void begin(RunRequest request);
    bool active() const { return !value.request.runId.isEmpty(); }
    // For Single and Replay, false during explicit compiler/checker subprocesses.
    // Regression is one native process, and matches only frozen pair evidence.
    void beginSegment(bool collectsSimulation,bool combinedCompile=false);
    void observeLine(QStringView line,QStringView rawAudit={});
    void incompleteLine() { protocolDefect=true; reader.defect(); reader.line({}); }
    void finish(ProcessDisposition disposition, QString reason, qint64 elapsedMs);
    const RunSummary& summary() const { return value; }
    void applySingleAudit(const audit::Result&,bool stale);
    void applyTaskAudit(const RunPair&,judge::Outcome,bool stale);
    QList<int> takeChangedTasks();
    bool hasTerminalFailure() const;
    bool singleConfirmedPass() const;
private:
    RunSummary value;
    QHash<RunPair,int> index;
    QHash<int,quint8> terminals;
    QSet<int> changed;
    bool collects=false, finished=false, sawEvent=false, protocolDefect=false;
    bool singleError=false,singleFailed=false,singleTimeout=false,singleUnchecked=false;
    bool combined=false, simulationObserved=false, earlyPhaseError=false;
    int passMarkers=0;
    audit::Reader reader;
    void setJudgment(int id,judge::Outcome);
    void change(int id,TaskState state);
    void terminal(int id,TaskState state,quint8 source);
};
}
