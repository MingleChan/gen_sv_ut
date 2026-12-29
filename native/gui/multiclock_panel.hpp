#pragma once
#include "third_party/json.hpp"
#include <QWidget>
#include <QString>
#include <QByteArray>
#include <functional>
namespace svut::desktop {
class MulticlockPanel final : public QWidget {
public:
    explicit MulticlockPanel(QWidget* parent=nullptr);
    ~MulticlockPanel() override;
    void setProject(const QString& project,const QString& cli);
    void setRunContext(const QString& raw,const QString& run,const QString& task,const QByteArray& sha);
    void setAppliedHandler(std::function<void()> handler);
    void setReadyHandler(std::function<bool()> handler);
    void setBusyHandler(std::function<void(bool)> handler);
    const nlohmann::json& lastResult() const;
private:
    class Impl;
    Impl* d;
};
}
