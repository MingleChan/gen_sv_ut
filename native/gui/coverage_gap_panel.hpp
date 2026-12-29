#pragma once
#include "third_party/json.hpp"
#include <QWidget>
#include <QByteArray>
#include <QStringList>
#include <functional>
namespace svut::desktop {
class CoverageGapPanel final : public QWidget {
public:
    explicit CoverageGapPanel(QWidget* parent=nullptr);
    ~CoverageGapPanel() override;
    void setProject(const QString& project,const QString& cli);
    void setContext(const QString& project,const QString& cli,const QString& log,const QString& run,const QString& task,
                    const QByteArray& sha,const QStringList& proofArgs,const QString& rawSeed);
    void setSelectedBin(const QString& id,const QString& column);
    void setCodeContext(const QString& snapshot,const QString& source,const QString& instance,const QString& metric,const QString& point,unsigned line);
    // Explicit M04 handoff of an already replayed exact C03 draft. Never
    // applies or runs; the existing Apply remains user-visible and guarded.
    bool adoptReviewedDraft(const nlohmann::json& draft);
    void setReady(std::function<bool()> callback);
    void setBusyHandler(std::function<void(bool)> callback);
private:
    class Impl;
    Impl* d;
};
}
