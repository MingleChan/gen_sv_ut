#pragma once
#include <QWidget>
class QTabWidget;

namespace svut::desktop {
class AiAssistPanel final : public QWidget {
public:
    explicit AiAssistPanel(QWidget* parent=nullptr);
    QTabWidget* tabs() const { return localTabs; }
private:
    QTabWidget* localTabs;
};
}
