#pragma once
#include <QWidget>
#include <QByteArray>
#include <QStringList>
#include <functional>
#include "third_party/json.hpp"
class QLineEdit;
class QLabel;
class QPushButton;
class QCheckBox;
class QTableWidget;
class QTabWidget;
class QPlainTextEdit;
class QProcess;
namespace svut::desktop {
class AiDraftPanel : public QWidget {
public:
    explicit AiDraftPanel(QWidget* parent=nullptr);
    ~AiDraftPanel() override;
    void setProject(QString project);
    void setCli(QString cli);
    void setBusy(bool busy);
    void setReadyHandler(std::function<bool()> handler);
    void setBusyHandler(std::function<void(bool)> handler);
    void setAppliedHandler(std::function<void()> handler);
private:
    QString project,cli;
    QLabel *projectLabel=nullptr,*status=nullptr;
    QLineEdit *spec=nullptr,*session=nullptr,*python=nullptr,*pyslang=nullptr,*iverilog=nullptr,*vvp=nullptr,*destination=nullptr;
    QPushButton *planButton=nullptr,*prepareButton=nullptr,*applyButton=nullptr,*exportButton=nullptr,*clearButton=nullptr;
    QCheckBox *confirmSpec=nullptr,*confirmReview=nullptr;
    QPlainTextEdit *specification=nullptr,*boundary=nullptr,*difference=nullptr;
    QTableWidget* trajectories=nullptr;QTabWidget* tabs=nullptr;
    QProcess* process=nullptr;QByteArray output,error;
    bool rootBusy=false,ownedBusy=false,oversize=false,updating=false,exportConsumed=false;
    quint64 generation=0;
    nlohmann::json plan=nullptr,review=nullptr;
    std::function<bool()> ready;
    std::function<void(bool)> busyHandler;
    std::function<void()> applied;
    void actions();
    void invalidate(const QString& why);
    void launch(QString op,QStringList args);
    void finish(QProcess* job,quint64 token,QString op,int exitCode,bool normal);
    void renderPlan();
    void renderReview();
};
}
