#pragma once
#include "gui/table_receipt.hpp"

namespace svut::desktop {
// Only explicitly accepted local runs are indexed. A cancelled Blueprint
// keeps its files but can never appear as an accepted result by discovery.
QString archiveQuickRun(const QString& project,const QByteArray& output,int code,QString& problem);
QStringList quickRunIds(const QString& project,int limit=32);
TableReceipt readQuickRun(const QString& project,const QString& id);
}
