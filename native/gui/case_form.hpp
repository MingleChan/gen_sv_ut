#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QPlainTextEdit>
#include <QWidget>
#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QPaintEvent;
class QResizeEvent;
class QSyntaxHighlighter;

namespace svut::desktop {

// The same view renders case preview, instruction preview, and the editable
// instruction buffer; no rich-text conversion or reindentation is involved.
class RmCodeView final : public QPlainTextEdit {
public:
    explicit RmCodeView(QWidget* parent=nullptr);
    void loadText(const QString& value);
    void useEditor(bool allowEditing, const QJsonObject& dut={});
    void setCodeTheme(bool dark);
    void paintNumbers(QPaintEvent*);
    int numberWidth() const;
private:
    void resizeEvent(QResizeEvent*) override;
    void changeEvent(QEvent*) override;
    void updateNumberArea();
    QWidget* numberArea;
    QSyntaxHighlighter* syntax=nullptr;
    bool codeDark=false;
    QJsonObject completionDut;
};

class CaseForm final : public QWidget {
public:
    explicit CaseForm(QWidget* parent=nullptr);
    void begin(const QJsonObject& item,const QJsonObject& document,bool isNew);
    std::function<void(const QJsonObject&)> apply;
    // 0 previews an existing identity; 1 restores; 2 rebuilds.
    std::function<void(const QJsonObject&,int)> reuse;
    void showReuse(const QJsonObject& proposed,const QString& explanation,const QString& blocked,const QString& modelDiff);
    void setConflict(const QString& explanation);
    void resetReuse();
    std::function<void()> cancel;
    std::function<void()> onStateChanged;
    bool isDirty() const;
private:
    void refresh();
    void updateActionButtons();
    void updateRestoreButton();
    void setOverride(const QString& expression);
    void removeOverride(const QString& pin);
    void restore();
    void submit();
    void setStatus(const QString& message,const char* tone="warn");
    void selectSignal(const QString&);
    const QStringList existingSignals() const;
    QString effectiveSource(const QString& signal) const;

    QJsonObject original, snapshot, inherited;
    QJsonArray values;
    QStringList inputs, visibleSignals;
    bool creating=false, complex=false, external=false;
    QLabel *title, *explain, *error, *fileStrip, *formBadge;
    QWidget *identityRow, *overrideControls, *reuseChoices;
    QLabel *reuseImpact;
    QPushButton *reuseRestore, *reuseRebuild, *reuseDiffButton;
    QPlainTextEdit *reuseDiff;
    QJsonObject reuseProposal;
    QLineEdit *name, *value;
    QComboBox *instruction, *signal;
    QTableWidget* overrides;
    QPushButton *confirm, *cancelButton, *restoreButton, *setValue;
};

struct CaseModelView {
    QString text, source, reason;
    QList<int> affected;
    bool editable=false;
};

// V4 never treats matching kinds or text as a proof of shared ownership.
CaseModelView instructionModel(const QJsonArray& cases,const QJsonObject& identities,const QString& kind);
QString caseRegistration(const QJsonObject& item);
QString normalizedCaseName(const QString& text);
}
