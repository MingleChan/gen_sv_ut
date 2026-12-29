#pragma once
#include "third_party/json.hpp"
#include <QWidget>
#include <QString>
#include <functional>
namespace svut::desktop {
class CoverageSuggestionsPanel final:public QWidget {
public:
    explicit CoverageSuggestionsPanel(QWidget* parent=nullptr);
    ~CoverageSuggestionsPanel() override;
    void setProject(const QString& project,const QString& cli);
    void setReadyHandler(std::function<bool()> handler);
    void setBusyHandler(std::function<void(bool)> handler);
    void setHandoffHandler(std::function<bool(const nlohmann::json& draft)> handler);
    const nlohmann::json& lastResult() const;
private:
    class Impl;
    Impl* d;
};
}
