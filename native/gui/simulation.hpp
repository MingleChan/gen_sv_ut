#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <memory>
#include <functional>
#include <QStringList>
class QWidget;
namespace svut::desktop {
struct RunRecord;
struct HistoryIntent;
struct HistoryGroupIntent;
void stageHistoryRun(QWidget* page,const HistoryIntent& intent);
QString launchHotHistoryRun(QWidget* page,const HistoryIntent& intent);
void stageHistoryGroup(QWidget* page,const HistoryGroupIntent& intent);
QString runSurfaceStyle(bool dark);
struct Jump {
    enum Target { None, Case, Timing, Preview, RunHistory, CaseList, TrialRun } target=None;
    QString testcase, context;
};
struct RunSnapshot {
    QJsonObject document;
    bool dirty=false, stale=false;
};
QWidget* createRunPage(QWidget* owner,const QString& root,std::shared_ptr<RunRecord> record,
                       std::function<RunSnapshot()> snapshot,std::function<void(Jump)> onJump,
                       std::function<void(bool)> onBusy,bool isolated=false);
QString showDraftTrial(QWidget* owner,const QString& root,const QJsonObject& document,
                       const RunRecord* previous);
void refreshRunPage(QWidget* page,const RunSnapshot& snapshot);
void setRunQuickMode(QWidget* page,bool quick);
void setRunResponsive(QWidget* page,bool compact);
void selectRunFailures(QWidget* page,bool failedOnly);
void dispatchRunPage(QWidget* page,const QStringList& names,bool regression,bool launch=true);
Jump simulate(QWidget* owner,const QString& root,const QJsonObject& document,bool dirty,
              std::shared_ptr<RunRecord> previous={},bool stale=false,bool failuresOnly=false);
}
