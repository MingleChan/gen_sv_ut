#pragma once
#include "sim/events.hpp"
#include <QWidget>
#include <QPointer>
#include <QHash>
#include <QVariantMap>
#include <array>
#include <functional>
#include <optional>
class QLabel;
class QPlainTextEdit;
class QPushButton;
namespace svut::desktop {
class EventEvidencePanel;
class TaskWorkspace final:public QWidget {
public:
    explicit TaskWorkspace(QWidget* parent=nullptr);
    static int stageForPage(int page);
    static QString stageName(int stage);
    // The six historical Ctrl+1...6 routes remain distinct logical caches.
    // The actual sidebar owns one hierarchy of four user task zones.
    static int zoneForRoute(int stage,int page);
    static QString zoneName(int zone);
    int stage() const{return currentStage;}
    int zone() const{return currentZone;}
    int route(int stage) const;
    void setStage(int stage,int page);
    void resetProject(const QString& root);
    void setParameterGroup(const QString& id,const QString& name,const QString& revision);
    void selectParameter(const QString& name,const QString& value);
    void selectCase(const QString& registeredName,bool registered);
    void selectRunForm(const QString& registeredName,const QString& seed);
    void selectTask(const QString& owner,const QString& run,const QString& task,
                    const QString& tc,const QString& seed);
    void bindEvidence(const QString& owner,EventEvidencePanel* panel,const QString& root);
    void activateSource(const QString& owner);
    QVariantMap selection() const{return shared;}
    bool canStageCase()const{return focus=="case"&&shared.value("registered").toBool()&&!shared.value("case").toString().isEmpty();}
    void setCoverageEnabled(bool enabled);
    void mountAccessory(QWidget* compact,QWidget* expanded);
    void mountTaskControl(QWidget* control);
    // Esc closes only the expanded read-only identity details and restores
    // the button that opened them. No selection or task is changed.
    bool dismissDetails();
    // Legacy logical route callback remains available to the Window; no
    // stage buttons are created in this shared identity strip.
    std::function<void(int)> onStage;
    std::function<void()> onCoverage;
protected:
    bool eventFilter(QObject* watched,QEvent* event)override;
    void resizeEvent(QResizeEvent*)override;
private:
    struct Source {
        QPointer<QWidget> panel,wave;
        QString run,task,tc,seed;
        std::optional<events::Event> event;
        std::optional<std::pair<std::uint64_t,std::uint64_t>> window;
    };
    std::array<int,6> lastPages{};
    int currentStage=0,currentZone=0;
    QPointer<QWidget> taskControl;
    QString project,paramId,paramGroup,paramRevision,parameter,paramValue,focus;
    QVariantMap shared;
    QHash<QString,Source> sources;
    quint64 generation=0;
    QLabel *summary=nullptr;
    QPlainTextEdit* details=nullptr;
    QPushButton *expand=nullptr,*coverage=nullptr;
    QString fullText;
    void acceptEvent(const QString& owner,const events::Event* e);
    void updateWindow(const QString& owner);
    void publish(const QString& owner);
    bool activeOwner(const QString& owner)const;
    void clearTask();
    void refresh();
    void elide();
};
}
