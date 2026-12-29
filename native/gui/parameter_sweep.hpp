#pragma once
#include <QWidget>
#include <QString>
#include <QStringList>
#include "third_party/json.hpp"
#include <memory>
class QLineEdit;
class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QListWidget;
class QPlainTextEdit;
class QProcess;
class QTemporaryFile;
class QTimer;
namespace svut::desktop {
// Nonmodal, independent matrix session. Production CLI is the only authority
// for elaboration, review digest, actual execution and persisted evidence.
class ParameterSweepPanel final:public QWidget {
public:
    explicit ParameterSweepPanel(const QString& project,const QString& executable,QWidget* parent=nullptr);
    ~ParameterSweepPanel()override;
    bool busy()const;
private:
    using J=nlohmann::json;
    QString project,cli,approvedSession,approval,phase="idle",action;
    QLineEdit *source=nullptr,*session=nullptr,*seeds=nullptr;
    QLabel *summary=nullptr,*profile=nullptr,*digestLabel=nullptr;
    QPushButton *load=nullptr,*openSession=nullptr,*add=nullptr,*remove=nullptr,*forecast=nullptr,*run=nullptr,*cancel=nullptr,*resume=nullptr,*refresh=nullptr;
    QTableWidget *groups=nullptr,*matrix=nullptr;
    QListWidget* cases=nullptr;
    QSpinBox *jobs=nullptr,*license=nullptr,*memory=nullptr,*perMemory=nullptr,*disk=nullptr,*perDisk=nullptr,*timeout=nullptr;
    QPlainTextEdit* detail=nullptr;
    QProcess *process=nullptr,*query=nullptr,*canceller=nullptr;
    QTimer* timer=nullptr;
    std::unique_ptr<QTemporaryFile> temporary;
    J imported,displayed,openingPlan;
    bool populating=false,started=false,externalRunning=false,overflow=false;
    QStringList parameters;
    void sync();
    void resetApproval();
    void importSpec();
    void populateSpec(const J&);
    void openExisting();
    J makeSpec()const;
    void launch(const QString&);
    void queryStatus();
    void render(const J&);
    void finish(int,bool);
    void showError(const QString&);
};
void showParameterSweep(QWidget* owner,const QString& project,const QString& executable);
}
