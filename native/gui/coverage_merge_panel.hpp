#pragma once
#include "third_party/json.hpp"
#include <QWidget>
#include <QString>
#include <functional>

namespace svut::desktop {
// Same-level historical coverage workspace. Explicit capture/import only;
// opening or selecting never launches a simulator or changes project source.
class CoverageMergePanel final : public QWidget {
public:
    explicit CoverageMergePanel(QWidget* parent=nullptr);
    ~CoverageMergePanel()override;
    void setProject(const QString& project,const QString& cli);
    void setHistoryContext(const QString& historyFile);
    void setLocatorHandler(std::function<void(const nlohmann::json&)> handler);
    const nlohmann::json& lastResult()const;
private:
    class Impl;
    Impl* d;
};
}
