#pragma once
#include "third_party/json.hpp"
#include <QWidget>
#include <QByteArray>
#include <QString>
#include <functional>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QWidget;
namespace svut::desktop {
class EventEvidencePanel;
struct DiagnosisSelection {
    QString project,log,proofDir,receipt,run,task,expectedDigest,caseName,seed;
    nlohmann::json selector=nullptr; // exact E03 identity, unsigned values as decimal strings
};
class AiDiagnosisPanel final:public QWidget {
public:
    explicit AiDiagnosisPanel(QWidget* parent=nullptr);
    ~AiDiagnosisPanel() override;
    void setProject(QString project);
    void setCli(QString cli);
    void setBusy(bool busy);
    void setReadyHandler(std::function<bool()> handler);
    void setBusyHandler(std::function<void(bool)> handler);
    void setEvidence(const DiagnosisSelection& selection);
    void clearEvidence(QString reason={});
    void setNavigateHandler(std::function<bool(const nlohmann::json&)> handler);
    void setProjectionHandler(std::function<void(const nlohmann::json&)> handler);
private:
    QString project,cli;
    bool rootBusy=false,ownedBusy=false,updating=false,overflow=false;
    quint64 generation=0;
    QProcess* process=nullptr;
    QByteArray output,error;
    nlohmann::json selector=nullptr,report=nullptr,localLocator=nullptr;
    bool localDeep=false;
    std::function<bool()> ready;
    std::function<void(bool)> busyHandler;
    std::function<bool(const nlohmann::json&)> navigate;
    std::function<void(const nlohmann::json&)> projectProjection;
    QLabel *projectLabel=nullptr,*status=nullptr;
    QLineEdit *log=nullptr,*run=nullptr,*task=nullptr,*digest=nullptr,*seq=nullptr,
              *proof=nullptr,*caseName=nullptr,*seed=nullptr;
    QComboBox* proofMode=nullptr;
    QWidget *manual=nullptr,*taskFields=nullptr;
    QPushButton *analyzeButton=nullptr,*cancel=nullptr,*locate=nullptr,*stageProjection=nullptr;
    QTableWidget* facts=nullptr;
    QTabWidget* resultTabs=nullptr;
    EventEvidencePanel* localEvidence=nullptr;
    QPlainTextEdit *detail=nullptr,*hypotheses=nullptr,*suggestions=nullptr;
    void actions();
    void invalidate(const QString& reason);
    void launch();
    void finish(QProcess* job,quint64 token,int exitCode,bool normal);
    void render();
    void selectedFact();
    void locateLocal(const nlohmann::json& citation,const nlohmann::json& event);
    void localEvidenceChanged();
};
}
