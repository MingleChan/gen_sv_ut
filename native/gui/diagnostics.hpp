#pragma once
#include "gui/simulation.hpp"
#include "gui/run_summary.hpp"
#include "gui/reproduction.hpp"
#include "sim/trust_identity.hpp"
#include "gui/event_evidence.hpp"
#include <QtWidgets>
#include <deque>
#include <optional>

namespace svut::desktop {
struct Issue {
    QStringList cells;
    QString raw;
    int line=0;
    bool mismatch=false;
    QString kind={}; // Localized V1 issue type. Empty for legacy rows.
};
struct RegressionRecord {
    QString transactions;
    QList<QStringList> outcomes;
    // Preserve the first 2,000 failures even if the main view filled up with passes.
    QList<QStringList> laterFailures;
    // The view is capped at 2,000 rows. Keep all distinct non-PASS pairs
    // in arrival order so display truncation cannot drop a retry.
    QList<RunPair> retries;
    QSet<RunPair> seen;
    QHash<RunPair,QString> debugDirs, debugRunIds;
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
    int smokePassed=0,failed=0,errored=0,timedOut=0,unchecked=0;
    std::optional<sim::RegressionPolicy> policy;
    bool accepted(QStringView status) const {
        return status==u"PASS" || (status==u"SMOKE_PASS"&&policy==sim::RegressionPolicy::AllowSmoke);
    }
    bool requested=false;
    int unpassed() const { return completed-passed; }
    int selectedRow=-1;
    QString selectedIssue, selectedSource;
    int selectedIndex=-1;
    bool debugLog=false;
};
struct RunRecord {
    QString command, state, tail, testcase, seed;
    QString cacheDecisionId,cacheReceiptSummary,cacheReceiptJson;
    bool cacheMarkerAmbiguous=false;
    QStringList history;
    std::string normalBuild; // Valid only for this project's last verified normal build.
    RegressionRecord regression;
    RunLedger ledger;
    QString replayDir;
    QString runId, evidenceDir, revision, parentEvidenceRun, evidenceRevision;
    SourceSnapshot source;
    // U04 is additive: never replace the R03/D08 identity or original E01 verdict.
    std::optional<trust::Request> trustRequest;
    nlohmann::json trustOrigin,trustIdentity;
    // Bounded original per-run proofs for the current session's replay rows,
    // so selecting a parent after a child never assigns the child's identity.
    QHash<QString,nlohmann::json> trustByRun;
    QJsonArray diskStimulus;
    QString sampledCondition; // Disk condition at launch, independent of the editable GUI.
    QString retryMode,retryDifference;
    QHash<QString,QByteArray> logDigests, fullVcdDigests;
    QHash<QString,nlohmann::json> waveJumpSources;
    QList<Issue> issues;
    int mismatchCount=0, eventCount=0;
    QString issueProblem;
    void addMismatch(Issue issue);
    void invalidIssueLine();
    QString channel, inputs;
    bool failed=false, limited=false, issuesCompacted=false;
    void parse(QStringView line,int number=0);
    void parse(const QString& line,int number=0) { parse(QStringView(line),number); }
    void syncSummary();
    void finishSummary(ProcessDisposition disposition, QString reason, qint64 elapsedMs);

};

class Diagnostics final : public QWidget {
    QString root;
    RunRecord& record;
    RunRecord disk;
    QTreeWidget *results, *issues;
    QLabel *summary, *file, *bucketSummary;
    EventEvidencePanel* eventEvidence=nullptr;
    QPushButton *live;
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
    bool styledRun=false, queueView=false, externalTerminal=false;
    QWidget *regularRun=nullptr,*resultsCard=nullptr,*issueCard=nullptr,*terminalCard=nullptr;
    QBoxLayout* liveTerminal=nullptr;
    QBoxLayout *resultLinks=nullptr,*processLinks=nullptr;
    QWidget* runLinks=nullptr;
    QLabel *selectionTitle=nullptr,*selectionMeta=nullptr;
    QPushButton *consoleFilterAll=nullptr,*consoleFilterErr=nullptr,*consoleFilterWarn=nullptr,*jumpFirstErr=nullptr;
    QLineEdit* consoleSearch=nullptr;
    QLabel* cacheReceiptLabel=nullptr;
    QPushButton* cacheReceiptCopy=nullptr;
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
    void updatePresentation();
    void updateReplay();
    const Issue* selected() const;
    void displayIssues();
    void selectLog(bool debug=false);
    void loadSelectedEventEvidence();
    QString logSource() const;
    QString evidenceNote() const;
    void flush();
public:
    QPushButton *debugSelected, *retryFailed;
    void allowReplay(bool enabled);
    bool hasSelection() const;
    Diagnostics(const QString& dir,RunRecord& last,bool styled=false);
    QWidget* takeTerminalCard();
    void setRunPresentation(bool queue);
    void mountRunLinks(QBoxLayout* links);
    void begin();
    void feed(QString text);
    void finish();
    void indexCompletedRun();
    void showCacheReceipt();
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
