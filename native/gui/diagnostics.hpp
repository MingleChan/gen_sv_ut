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
struct RunRecord {
    QString command, state, tail, testcase, seed;
    QStringList history;
    std::string normalBuild; // Valid only for this project's last verified normal build.
    QList<QStringList> outcomes;
    QList<Issue> issues;
    QString channel, inputs;
    int total=0, completed=0, passed=0;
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
    const Issue* selected() const;
    void displayIssues();
    void selectLog();
    void viewSource();
    void flush();
public:
    Diagnostics(const QString& dir,RunRecord& last);
    void begin();
    void feed(QString text);
    void finish();
    QString testcase() const;
    QString seed() const;
};
}
