#pragma once
#include "sim/trust_identity.hpp"
#include "gui/run_summary.hpp"
#include <QProcessEnvironment>
#include <QWidget>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QTimer>
#include <QLabel>

namespace svut::desktop {
QProcessEnvironment studioRunEnvironment();
trust::Request trustRunRequest(const QString& root,const QString& profile,
                               const RunRequest&,const QProcessEnvironment&);
struct TrustHudEvidence {
    QString run,execution,audit,qualification,verdict,originalReason;
    nlohmann::json proof;
    bool formal=false;
};
TrustHudEvidence trustHudEvidence(const RunSummary&,const nlohmann::json& proof,const RunPair& pair={});
class TrustHud final : public QWidget {
public:
    explicit TrustHud(QWidget* parent=nullptr);
    void setContext(const QString& root,bool draft,bool historical,bool busy,const TrustHudEvidence&);
    void invalidate();
private:
    void schedule(int delay=80);
    void check();
    void render();
    void setText(QLabel*,const QString&);
    QString root,contextKey;
    TrustHudEvidence evidence;
    bool draft=false,historical=false,busy=false,checking=false,working=false,refreshPending=false;
    quint64 epoch=0;
    QTimer debounce,periodic;
    QFileSystemWatcher files;
    nlohmann::json current,currentBuild;
    QLabel *projectLabel=nullptr,*parameterLabel=nullptr,*sourceLabel=nullptr,*backendLabel=nullptr;
    QLabel *executionLabel=nullptr,*auditLabel=nullptr,*qualificationLabel=nullptr,*versionLabel=nullptr,*applicableLabel=nullptr;
};
}
