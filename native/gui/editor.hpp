#pragma once
#include <QJsonObject>
#include <QCache>
#include <QStaticText>
#include <QStyledItemDelegate>
#include <functional>

class QPlainTextEdit;

namespace svut::desktop {
enum Page { Ports, Instructions, Stimulus, Cases, Regression, Overview, Parameters, History, Review };
QString fieldKey(int page);
QStringList fields(int page);
QString portRole(const QJsonObject& dut,const QJsonObject& port);
bool eligibleInput(const QJsonObject& dut,const QString& name);
QStringList storedInputNames(const QJsonObject& dut);
QStringList portNames(const QJsonObject& dut, bool inputsOnly);
bool validConstraint(const QJsonObject& row);
QString validate(const QJsonObject& gui, const QStringList& inputs);
QString caseSummary(const QJsonObject& item);
bool editCase(QWidget* owner, QJsonObject& item, const QJsonObject& document);
void completeExpression(QLineEdit* editor, const QStringList& names);
void completeRm(QPlainTextEdit* editor,const QJsonObject& dut);

class Delegate final : public QStyledItemDelegate {
    mutable QCache<QPair<QString,int>,QStaticText> labels{512};
    mutable QFont labelFont;
    bool committingLiveEditor=false;
protected:
    bool eventFilter(QObject*,QEvent*) override;
public:
    explicit Delegate(QObject* owner): QStyledItemDelegate(owner) {}
    void paint(QPainter*,const QStyleOptionViewItem&,const QModelIndex&) const override;
    int page=Ports;
    QStringList inputs, kinds;
    std::function<void(const QString&)> editProblem;
    // A live editor owns its original persistent proxy index, not whatever
    // row/page the view selects when Qt transfers focus.
    bool commitLiveEditor(QLineEdit*);
    QWidget* createEditor(QWidget* parent,const QStyleOptionViewItem& opt,
                          const QModelIndex& index) const override;
};
}
