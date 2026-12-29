#pragma once
#include <QString>
#include <functional>
class QWidget;
namespace svut::desktop {
// Non-modal read-only authored-plan review and explicit bounded actual CLI
// run. The owner can guard current project/draft state and run exclusivity.
void showSequenceShrink(QWidget* owner,const QString& project,const QString& cli,
    std::function<bool()> ready={},std::function<void(bool)> busy={});
}
