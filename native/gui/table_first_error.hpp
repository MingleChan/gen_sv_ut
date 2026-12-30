#pragma once
#include "gui/table_receipt.hpp"
#include <functional>

class QWidget;
namespace svut::desktop {
struct TableFailureActions {
    std::function<QString()> executionBlock;
    std::function<void()> review,recorded;
};
bool isTableFailure(const TableReceipt& receipt);
void showTableFailure(QWidget* parent,const QString& root,const QString& id,
                      bool focusRetest,TableFailureActions actions);
}
