#pragma once
#include <QJsonObject>
#include <QCache>
#include <QStaticText>
#include <QStyledItemDelegate>

class QPlainTextEdit;

namespace svut::desktop {
enum Page { Ports, Instructions, Stimulus, Cases, Regression, Overview, Issues, Parameters };
QString fieldKey(int page);
QStringList fields(int page);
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
public:
    explicit Delegate(QObject* owner): QStyledItemDelegate(owner) {}
    void paint(QPainter*,const QStyleOptionViewItem&,const QModelIndex&) const override;
    int page=Ports;
    QStringList inputs, kinds;
    QWidget* createEditor(QWidget* parent,const QStyleOptionViewItem& opt,
                          const QModelIndex& index) const override;
};
}
