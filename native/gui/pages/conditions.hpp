#pragma once
#include <QWidget>
#include <QJsonObject>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QHash>
#include <QStringList>
#include <functional>

class QLineEdit;
class QPushButton;
class QTableView;
class QLabel;
class QComboBox;
class QPlainTextEdit;
class QDialogButtonBox;

namespace svut::desktop {
class ConditionsPage final : public QWidget {
public:
    explicit ConditionsPage(QWidget* parent=nullptr);
    QLineEdit* sampling() const {return sample;}
    // The callbacks are on the main thread, and all changes go through Window history.
    std::function<void(const QPersistentModelIndex&,const QString&,const QString&)> applyDraft;
    std::function<void(const QString&)> applySampling;
    std::function<void()> editRm,undoEdit;
    std::function<QList<QPair<QString,QString>>()> selectedConditions;
    void sync(const QString& project,const QJsonObject& document,const QModelIndex& headRow);
    void focusEditor(bool firstBeat,const QStringList& selectedPins={});
    bool editing() const;
    void clearNotice() {showMessage({});}
protected:
    void resizeEvent(QResizeEvent*) override;
private:
    void syncGenerationButtons();
    void closeGeneration();
    void showMessage(const QString&,bool success=false,bool withUndo=false);
    void updateButtons();
    void rebuildCandidates();
    void focusChanged(QLineEdit* editor);
    void insert(const QString& value);
    void previewGeneration(bool reset);
    void previewBatch(int value);
    QString chosen() const;
    QJsonObject dut;
    QString root, loadedHead, loadedSample, loadedName;
    QHash<QString,QPair<QString,QString>> headDrafts;
    QJsonValue revision;
    QStringList subset;
    QPersistentModelIndex targetRow;
    QPointer<QLineEdit> target;
    int cursorAt=0, selectionAt=-1, selectionLength=0;
    int batchValue=-1;
    bool headTouched=false,sampleTouched=false;
    QString previewValue;
    QList<QPair<QString,QString>> previewSources;
    QString previewOld;
    QLineEdit *head, *sample, *search, *customValue;
    QTableView* candidates;
    QLabel *headLabel, *message, *generationDetails,*generationNotice,*oldText,*sourceOrder,*sampleClock;
    QWidget *generateBox, *batchBox,*editorBox,*notice;
    QPlainTextEdit* generated;
    QComboBox *group, *method;
    QPushButton *generate, *acceptGeneration, *apply, *cancel, *custom,*undoSampling;
    QList<QPushButton*> pinActions;
};
}
