#pragma once
#include <functional>
class QWidget;
class QString;
namespace svut::desktop {
using TableRecorded = std::function<void(const QString& id)>;
void showTableCheck(QWidget* owner,const QString& project,TableRecorded onRecorded={});
}
