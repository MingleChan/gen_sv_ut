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
class IcarusToolsPane;
// A single example flow, which never switches an existing project during
// the three actions. The optional open callback is explicit and post-run.
class BlueprintPanel final:public QWidget {
public:
    explicit BlueprintPanel(QWidget* parent=nullptr,std::function<void(const QString&)> openProject={});
    ~BlueprintPanel()override;
    bool isWorking() const {return phase=="working";}
    void setBusyHandler(std::function<void(bool)> handler){busyHandler=std::move(handler);}
    void protectProject(const QString& root);
    void setTools(const QString& iverilog,const QString& vvp);
private:
    QComboBox *choice=nullptr,*variant=nullptr;
    QLineEdit* destination=nullptr;
    QLabel* status=nullptr;
    QPlainTextEdit* result=nullptr;
    QPushButton *generate=nullptr,*preview=nullptr,*run=nullptr,*open=nullptr,*cancel=nullptr,*quickRun=nullptr;
    QProcess* process=nullptr;
    IcarusToolsPane* toolsPane=nullptr;
    bool previewVerified=false,toolVerified=false,autoChain=false;
    std::function<void(const QString&)> openProject;
    QString phase="idle",action,boundDestination,boundId,boundVariant,protectedProject;
    std::function<void(bool)> busyHandler;
    bool changing=false,advertisedBusy=false,discard=false;
    void resetSelection();
    void sync();
    void start(const QString& operation);
    void finish(int exitCode,bool normal);
};
}
