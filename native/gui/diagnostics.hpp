#pragma once
#include "gui/simulation.hpp"
#include <QtWidgets>

namespace svut::desktop {
struct Issue {
    QStringList cells;
    QString raw;
    int line=0;
    bool mismatch=false;
};
using RunPair=QPair<QString,QString>;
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
    QString replayDir;
    QList<Issue> issues;
    QString channel, inputs;
    bool failed=false, limited=false;
    void parse(const QString& line,int number=0);
};

class Diagnostics final : public QWidget {
    QString root;
    RunRecord& record;
    RunRecord disk;
    QTreeWidget *results, *issues;
    QLabel *summary, *file;
    QPushButton *source, *live;
    QCheckBox *failures, *onlyDiff;
    QStackedWidget* stack;
    QPlainTextEdit *console,*evidence;
    QString pending, partial;
    QTimer timer;
    bool clipped=false;
    QLabel* replayNote;
    QPushButton* replayLog;
    bool idle=false;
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
    Diagnostics(const QString& dir,RunRecord& last);
    void begin();
    void feed(QString text);
    void finish();
    void restoreSelection(bool failuresOnly);
    void rememberSelection();
    QString failureContext() const;
    QString testcase() const;
    QString seed() const;
};
}
