#pragma once
#include <QWidget>
#include <QString>
#include <functional>
namespace svut::desktop {
// Inline reviewed external DPI model configuration. No dynamic model code
// executes in Studio, in preview or in the apply transaction.
class DpiModelPanel final:public QWidget {
public:
    explicit DpiModelPanel(QWidget* parent=nullptr);
    ~DpiModelPanel() override;
    void setContext(const QString& projectRoot,const QString& cliPath,bool busy,bool dirty,bool stale);
    void setReadyHandler(std::function<bool()> ready);
    void setBusyHandler(std::function<void(bool)> busy);
    void setReloadHandler(std::function<void()> reload);
    void reset();
private:
    class Impl;Impl* d;
};
}
