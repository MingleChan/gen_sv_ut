#pragma once
#include "gui/simulation.hpp"
#include "gui/run_summary.hpp"
#include <QtWidgets>
#include <deque>
#include <optional>

namespace svut::desktop {
struct Issue {
    QStringList cells;
    QString raw;
    int line=0;
    bool mismatch=false;
};
struct FailurePoint {
    QString channel, epoch, sample, outputSequence;
    int line=0;
};
// Accept only one explicit, complete and pair-matched sample marker in its
// own mismatch block. Legacy txn_id, out_seq and timestamps are not samples.
std::optional<FailurePoint> sampledFailure(QStringView fullLog,const RunPair& pair);
struct RegressionRecord {
    QString transactions;
    QList<QStringList> outcomes;
    // Preserve the first 2,000 failures even if the main view filled up with passes.
    QList<QStringList> laterFailures;
    // The view is capped at 2,000 rows. Keep all distinct non-PASS pairs
    // in arrival order so display truncation cannot drop a retry.
    QList<RunPair> retries;
    QSet<RunPair> seen;
    QHash<RunPair,QString> debugDirs;
    QList<RunPair> requestedPairs;
    QHash<RunPair,QString> taskStates;
    QSet<RunPair> completedPairs;
    // Projection of the authoritative RunLedger for legacy evidence widgets.
    QHash<RunPair,int> primaryResultRows, extraResultRows;
    quint64 outputVersion=0;
    QString runId;
    // Frozen before the producing run. Later UI reads and auxiliary tools
    // must never replace the source proof with today's disk identity.
    QString sourceRevision, sourceMake, sourceInputs;
    bool stopped=false;
    bool eventStream=false;
    int total=0, completed=0, passed=0;
    bool requested=false;
    int unpassed() const { return completed-passed; }
    int selectedRow=-1;
    QString selectedIssue;
    bool debugLog=false;
};
struct RunRecord {
    QString command, state, tail, testcase, seed;
    QStringList history;
    std::string normalBuild; // Valid only for this project's last verified normal build.
    RegressionRecord regression;
    RunLedger ledger;
    QString replayDir;
    QString runId, evidenceDir, revision, parentEvidenceRun, evidenceRevision;
    QHash<QString,QByteArray> logDigests;
    QList<Issue> issues;
    QString channel, inputs;
    bool failed=false, limited=false;
    void parse(QStringView line,int number=0);
    void parse(const QString& line,int number=0) { parse(QStringView(line),number); }
    void syncSummary();
    void finishSummary(ProcessDisposition disposition, QString reason, qint64 elapsedMs);

};

class Diagnostics final : public QWidget {
    QString root;
    RunRecord& record;
    RunRecord disk;
    std::optional<FailurePoint> failurePoint;
    QPushButton* sampledTrace=nullptr;
    QTreeWidget *results, *issues;
    QLabel *summary, *file;
    QPushButton *source, *live;
    QCheckBox *failures, *onlyDiff, *followOutput;
    QStackedWidget* stack;
    QPlainTextEdit *console,*evidence;
    QWidget* liveOutput=nullptr;
    QString pending, partial, rawTail;
    QTimer timer;
    bool clipped=false, displayLimited=false, droppedLine=false;
    quint64 renderedResultsVersion=0;
    QLabel* replayNote;
    QPushButton* replayLog;
    bool idle=false, liveSelected=true;
    bool styledRun=false, queueView=false, readingTrace=false, externalTerminal=false;
    QWidget *regularRun=nullptr,*resultsCard=nullptr,*issueCard=nullptr,*tracePane=nullptr,*terminalCard=nullptr;
    QBoxLayout* liveTerminal=nullptr;
    QBoxLayout *resultTerminal=nullptr,*traceTerminal=nullptr,
               *resultLinks=nullptr,*processLinks=nullptr,*traceLinks=nullptr;
    QWidget* runLinks=nullptr;
    QLabel *selectionTitle=nullptr,*selectionMeta=nullptr,*traceMeta=nullptr;
    QTreeWidget* traceGrid=nullptr;
    QPushButton *consoleFilterAll=nullptr,*consoleFilterErr=nullptr,*consoleFilterWarn=nullptr,*jumpFirstErr=nullptr;
    QLineEdit* consoleSearch=nullptr;
    std::deque<QString> consoleHistoryLines;
    bool consoleHistoryEndsWithNewline=true;
    int consoleFilterMode=0; // 0=all, 1=err, 2=warn
    void applyConsoleFilter();
    void jumpToFirstConsoleError();
    bool showingLive() const;
    void selectOutput(bool live);
    void scrollToBottom();
    void clearDisplay();
    bool eventFilter(QObject*,QEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void openEvidence();
    void updatePresentation();
    void updateReplay();
    const Issue* selected() const;
    void displayIssues();
    void selectLog(bool debug=false);
    void viewSource();
    void flush();
public:
    QPushButton *debugSelected, *retryFailed;
    void allowReplay(bool enabled);
    bool hasSelection() const;
    Diagnostics(const QString& dir,RunRecord& last,bool styled=false);
    QWidget* takeTerminalCard();
    void setRunPresentation(bool queue);
    void mountRunLinks(QBoxLayout* links);
    std::function<void()> onEvidenceMode;
    void leaveEvidence();
    bool evidenceMode() const { return readingTrace; }
    void begin();
    void feed(QString text);
    void finish();
    void refreshSummary() { flush(); }
    void restoreSelection(bool failuresOnly);
    void rememberSelection();
    QString selectedLogPath() const;
    void openSelectedLogFile();
    QString failureContext() const;
    QString testcase() const;
    QString seed() const;
};
}
