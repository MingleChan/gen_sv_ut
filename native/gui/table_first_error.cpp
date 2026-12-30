#include "gui/table_first_error.hpp"
#include <QtWidgets>

namespace svut::desktop {
namespace {
QString str(const std::string& value){return QString::fromStdString(value);}
QString inputs(const TableReceipt& receipt,int cycle) {
    const auto& table=receipt.table;
    const auto& rows=table.at("rows");
    const auto index=cycle-table.at("latency").get<int>();
    if(index<0||index>=int(rows.size()))return "空拍或排空期间 · 无对应输入";
    QStringList signalsIn;
    for(const auto& [name,value]:rows.at(index).items())
        if(!table.at("masks").contains(name))signalsIn<<str(name)+"="+str(value);
    return QString("输入拍 %1   ·   ").arg(index)+signalsIn.join("   ");
}
QLabel* label(QLayout* layout,const QString& id,const QString& text) {
    auto* view=new QLabel;
    view->setObjectName(id);
    view->setTextFormat(Qt::PlainText);
    view->setWordWrap(true);
    view->setTextInteractionFlags(Qt::TextSelectableByMouse);
    view->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
    view->setText(text);
    layout->addWidget(view);
    return view;
}
}

bool isTableFailure(const TableReceipt& receipt) {
    return receipt.id.startsWith("table-")&&receipt.verified()&&receipt.audit=="FAIL"&&
           !receipt.firstIssue.isEmpty()&&receipt.result.contains("table");
}

void showTableFailure(QWidget* parent,const QString& root,const QString& id,
                      bool,TableFailureActions) {
    const auto original=readTableReceipt(root,id);
    if(!isTableFailure(original)){
        QMessageBox::warning(parent,"表格首错","原判已无法核验，请恢复原始证据后刷新。");
        return;
    }
    auto* dialog=new QDialog(parent);
    dialog->setObjectName("on05TableDialog");
    dialog->setWindowTitle("表格首错与波形");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* layout=new QVBoxLayout(dialog);
    label(layout,"on05TableParent",QFileInfo(root).fileName()+" · "+original.id);
    label(layout,"on05TableIssue",original.firstIssue);
    bool ok=false;
    const auto cycle=str(original.result.at("audit").at("first_issue").at("cycle")).toInt(&ok);
    label(layout,"on05TableInputs",ok?inputs(original,cycle):QString("输入拍未采集"));
    auto* close=new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(close,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    layout->addWidget(close);
    dialog->resize(850,240);
    dialog->open();
}
}
