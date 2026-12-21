#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <memory>
#include <functional>
#include <QStringList>
class QWidget;
namespace svut::desktop {
struct RunRecord;
QString runSurfaceStyle(bool dark);
struct Jump {
    enum Target { None, Case, Timing, Preview, RunHistory, CaseList } target=None;
    QString testcase, context;
};
struct RunSnapshot {
    QJsonObject document;
    bool dirty=false, stale=false;
};
QWidget* createRunPage(QWidget* owner,const QString& root,std::shared_ptr<RunRecord> record,
                       std::function<RunSnapshot()> snapshot,std::function<void(Jump)> onJump,
                       std::function<void(bool)> onBusy);
void refreshRunPage(QWidget* page,const RunSnapshot& snapshot);
void selectRunFailures(QWidget* page,bool failedOnly);
void dispatchRunPage(QWidget* page,const QStringList& names,bool regression,bool launch=true);
struct RunHistoryEntry {
    QString uid, at, state, target, text;
    int total=0, completed=0, passed=0;
    QJsonArray pairs;
};
QList<RunHistoryEntry> loadRunHistory(const QString& root);
Jump simulate(QWidget* owner,const QString& root,const QJsonObject& document,bool dirty,
              std::shared_ptr<RunRecord> previous={},bool stale=false,bool failuresOnly=false);
}
