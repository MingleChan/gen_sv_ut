#pragma once
#include <QJsonObject>
#include <memory>
class QWidget;
namespace svut::desktop {
struct RunRecord;
struct Jump {
    enum Target { None, Case, Timing, Preview } target=None;
    QString testcase, context;
};
Jump simulate(QWidget* owner,const QString& root,const QJsonObject& document,bool dirty,
              std::shared_ptr<RunRecord> previous={},bool stale=false,bool failuresOnly=false);
}
