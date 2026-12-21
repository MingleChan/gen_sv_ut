#pragma once

#include <QHash>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringView>

namespace svut::desktop {

using RunPair=QPair<QString,QString>;

enum class RunKind { Single, Regression, Replay, Tool };
enum class TaskState { Queued, Started, Passed, Failed, Error, Timeout, Unchecked,
                       Stopped, Cancelled, Unknown, Conflict };
enum class ProcessDisposition { Pending, Success, Nonzero, Crashed, LaunchFailed, Stopped, CompileFailed };

struct RunRequest {
    QString runId,parentRun,target,testcase,seed,transactions;
    RunKind kind=RunKind::Tool;
    int requestedJobs=0,effectiveJobs=0;
    QList<RunPair> pairs;
    bool authoritativeEvents=false;
};
struct RunTask {
    RunPair pair;
    TaskState state=TaskState::Queued;
    bool started=false;
    quint8 evidenceSources=0;
};
struct RunCounts {
    int tasks=0,completed=0,passed=0,unpassed=0,stopped=0,cancelled=0,unknown=0,running=0,queued=0;
    bool collected=false, applicable=true;
};
struct RunSummary {
    RunRequest request;
    QList<RunTask> tasks;
    RunCounts counts;
    ProcessDisposition process=ProcessDisposition::Pending;
    QString reason;
    qint64 elapsedMs=0;
};

QString runKindKey(RunKind kind);
QString processDispositionKey(ProcessDisposition disposition);
QString taskStateKey(TaskState state);
QString taskStateLabel(TaskState state);
bool isCountedVerdict(TaskState state);
bool isRetryableVerdict(TaskState state);

class RunLedger final {
public:
    void begin(RunRequest request);
    bool active() const { return !value.request.runId.isEmpty(); }
    // For Single and Replay, false during explicit compiler/checker subprocesses.
    // Regression is one native process, and matches only frozen pair evidence.
    void beginSegment(bool collectsSimulation,bool combinedCompile=false);
    void observeLine(QStringView line);
    void incompleteLine() { protocolDefect=true; }
    void finish(ProcessDisposition disposition, QString reason, qint64 elapsedMs);
    const RunSummary& summary() const { return value; }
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
    void change(int id,TaskState state);
    void terminal(int id,TaskState state,quint8 source);
};
}
