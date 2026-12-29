#pragma once
#include "third_party/json.hpp"
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>
class QWidget;
namespace svut::desktop {
// Two sibling pages, one immutable evidence selection. No background run or
// source write is initiated by mounting, selecting, or loading the workspace.
class ScenarioCoveragePanel final : public QObject {
public:
    explicit ScenarioCoveragePanel(QWidget* parent);
    ~ScenarioCoveragePanel() override;
    QWidget* funnelPage() const;
    QWidget* pointsPage() const;
    void setProject(const QString& project,const QString& cli,bool busy=false,bool dirty=false,bool stale=false);
    void setContext(const QString& project,const QString& cli,const QString& log,const QString& run,const QString& task,
                    const QString& logSha256,const QStringList& proofArgs={},const QString& rawSeed={});
    void clearContext();
    // Receives exactly the analyzer locator; owner MUST recheck the original
    // scope and digest and not substitute a similar or latest retained event.
    void setLocatorHandler(std::function<void(const nlohmann::json&)>);
    void setReadyHandler(std::function<bool()>);
    void setBusyHandler(std::function<void(bool)>);
    void setReloadHandler(std::function<void()>);
    const nlohmann::json& lastResult() const;
private:
    class Impl;
    Impl* d;
};
}
