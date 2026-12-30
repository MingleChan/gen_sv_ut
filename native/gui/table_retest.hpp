#pragma once
#include "gui/table_first_error.hpp"
#include <QWidget>
#include <memory>

class QDialog;
namespace svut::desktop {
class TableRetest final: public QWidget {
public:
    TableRetest(QDialog* dialog,QString root,const TableReceipt& parent,bool focus,TableFailureActions actions);
    ~TableRetest() override;
    bool running() const;
private:
    struct State;
    std::unique_ptr<State> s;
    void invalidate();
    void check();
    void launch(bool exact);
    void finish(int code);
    void enable();
};
}
