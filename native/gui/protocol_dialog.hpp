#pragma once
#include <QDialog>
namespace svut::desktop {
class ProtocolDialog final : public QDialog {
public:
    explicit ProtocolDialog(QWidget* parent=nullptr,const QString& rtl={},const QString& project={});
    void reject() override;
protected:
    void closeEvent(QCloseEvent*) override;
private:
    bool running=false;
};
}
