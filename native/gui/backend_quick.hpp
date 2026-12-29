#pragma once
#include <functional>
class QWidget;
namespace svut::desktop {
class Window;
// Independent inline card, not a formal RunLedger or a modal simulator setup.
QWidget* backendQuickPanel(Window* owner,std::function<bool()> ready={},std::function<void(bool)> busy={});
}
