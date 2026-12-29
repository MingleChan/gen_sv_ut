#pragma once
#include <QWidget>
#include <QString>
#include <functional>
class QComboBox;
class QLineEdit;
class QPushButton;
class QLabel;
class QPlainTextEdit;
class QProcess;
namespace svut::desktop {
// Standalone empty-Overview entry; never switches an existing project during
// the three actions. The optional open callback is explicit and post-run.
class BlueprintPanel final:public QWidget {
public:
    explicit BlueprintPanel(QWidget* parent=nullptr,std::function<void(const QString&)> openProject={});
    ~BlueprintPanel()override;
    void setTools(const QString& iverilog,const QString& vvp);
private:
    QComboBox *choice=nullptr,*variant=nullptr;
    QLineEdit* destination=nullptr;
    QLabel* status=nullptr;
    QPlainTextEdit* result=nullptr;
    QPushButton *generate=nullptr,*preview=nullptr,*run=nullptr,*open=nullptr;
    QProcess* process=nullptr;
    std::function<void(const QString&)> openProject;
    QString phase="idle",action,boundDestination,boundId,boundVariant,compiler="iverilog",runtime="vvp";
    bool changing=false;
    void resetSelection();
    void sync();
    void start(const QString& operation);
    void finish(int exitCode,bool normal);
};
}
