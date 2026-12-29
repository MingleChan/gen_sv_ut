#pragma once
#include <QWidget>
#include <QString>
#include <functional>
#include "third_party/json.hpp"
class QTabWidget;
namespace svut::desktop {
class AiAssistPanel final:public QWidget {
public:
    explicit AiAssistPanel(QWidget* parent=nullptr);
    ~AiAssistPanel() override;
    void setContext(const QString& root,const QString& cli,bool busy,bool dirty,bool stale);
    void setReadyHandler(std::function<bool()> ready);
    void setBusyHandler(std::function<void(bool)> busy);
    void reset();
    QTabWidget* tabs()const;
    void stageProjection(const nlohmann::json& projection,const QString& purpose);
private:
    class Impl;Impl* d;
};
}
