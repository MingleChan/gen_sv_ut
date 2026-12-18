#pragma once
#include <QJsonObject>
class QWidget;
namespace svut::desktop {
void simulate(QWidget* owner,const QString& root,const QJsonObject& document,bool dirty);
}
