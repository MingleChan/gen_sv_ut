#pragma once

#include "gui/quick_archive.hpp"
#include "gui/run_history.hpp"
#include "gui/trust_hud.hpp"
#include <QComboBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <functional>

namespace svut::desktop {
// One view over the selected task, never an aggregate of different receipts.
// Both the header and the body consume the same immutable audit snapshot.
class ResultSummary final : public QWidget {
public:
    ResultSummary(const QString& project,QWidget* parent);
    void reload(const RunHistoryPage& history);
    bool local() const {return !selection->currentData().toString().isEmpty();}
    void selectRegression();
    void clearTask();
    void task(const RunHistoryEntry&,const RunTask&,const QString& problem,
              const judge::Outcome* outcome=nullptr,const audit::Result* observed=nullptr);
    const TrustHudEvidence* header() const {return hud.run.isEmpty()?nullptr:&hud;}
    void setVersionNotice(const QString& text);
    bool hasTableFailure() const;
    void openTableFailure(bool focusRetest=false);
    // Authorize the actual click against the live Window state. An absent
    // policy permits inspecting the original evidence only.
    std::function<QString()> tableExecutionBlock;
    std::function<void()> tableReview,tableRecorded;
    std::function<void()> changed;
    std::function<void()> selectTask;
private:
    void switchMode();
    void requestLocal();
    void publishLocal(TableReceipt);
    void observe(const QStringList& paths);
    void render(const TableReceipt& facts,const QString& title,const QString& declaration,
                const QString& scope,const QString& source);
    QString root,newest;
    bool populated=false;
    quint64 generation=0;
    TrustHudEvidence hud;
    TableReceipt receipt;
    QFileSystemWatcher files;
    QTimer debounce;
    QComboBox* selection;
    QLabel *identity,*execution,*auditState,*qualification,*counts,*unverified,*next,*applicability,*evidence;
    QWidget *body;
    QToolButton* more;
    QPushButton* tableFirst;
    QPlainTextEdit* original;
    nlohmann::json displayed;
};
}
