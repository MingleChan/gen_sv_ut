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
    QWidget* globalSamplingSection() const {return samplingSection;}
    // The callbacks are on the main thread, and all changes go through Window history.
    struct EditBase {
        QString project, instruction, original; // empty instruction denotes the project sample
        QJsonValue revision;
    };
    std::function<bool(const EditBase&,const QString&)> applyCondition;
    std::function<void()> undoEdit;
    std::function<QList<QPair<QString,QString>>()> selectedConditions;
    void sync(const QString& project,const QJsonObject& document,const QModelIndex& headRow);
    void focusEditor(bool firstBeat,const QStringList& selectedPins={});
    bool editing() const;
    QStringList pendingEntries() const;
    bool hasSamplingDraft() const;
    QString firstPendingInstruction() const;
    void clearNotice() {showMessage({});}
    void advanceRevision(const QJsonValue& from,const QJsonValue& to) {
        if (revision==from) revision=to;
        if (previewRevision==from) previewRevision=to;
        for (auto& perProject : drafts)
            for (auto& d : perProject)
                if (d.base.revision==from) d.base.revision=to;
    }
protected:
    void resizeEvent(QResizeEvent*) override;
private:
    void syncGenerationButtons();
    void closeGeneration();
    void showMessage(const QString&,bool success=false,bool withUndo=false);
    void updateButtons();
    void rebuildCandidates();
    void rebuildSamplingPinMenu();
    void focusChanged(QLineEdit* editor);
    void insert(const QString& value);
    void insertInto(QLineEdit* editor,const QString& value);
    void previewGeneration(bool reset);
    void previewBatch(int value);
    QString chosen() const;
    QJsonObject dut;
    QString root, loadedHead, loadedSample, loadedName;
    struct Draft {
        EditBase base;
        QString value;
        int cursor=0,selection=-1,length=0;
        bool orphaned=false;
    };
    QHash<QString,QHash<QString,Draft>> drafts;
    QHash<QString,int> owners;
    bool validHeadOwner() const;
    void resolveOrphan(bool discard);
    const Draft* draft(const QString& name) const;
    EditBase base(const QString& name) const;
    bool matches(const EditBase& basis,const QString& original) const;
    void storeDraft(QLineEdit* editor,bool changed);
    void displayDraft(QLineEdit* editor,const QString& name,const QString& original);
    void applyField(QLineEdit* editor,const QString& value);
    void cancelField(QLineEdit* editor);
    QJsonValue previewRevision;
    QString previewProject;
    QJsonValue revision;
    QStringList subset,inputOrder;
    QPersistentModelIndex targetRow;
    QPointer<QLineEdit> target;
    int cursorAt=0, selectionAt=-1, selectionLength=0;
    int batchValue=-1;
    bool synchronizing=false;
    QString previewValue;
    QList<QPair<QString,QString>> previewSources;
    QString previewOld;
    QLineEdit *head, *sample, *search, *customValue;
    QTableView* candidates;
    QLabel *headLabel, *message, *generationDetails,*generationNotice,*oldText,*sourceOrder,*sampleClock;
    QWidget *samplingSection, *generateBox, *batchBox,*editorBox,*notice,*orphanDrafts;
    QPlainTextEdit* generated;
    QComboBox *group, *method,*orphanChoice;
    QPushButton *generate, *acceptGeneration, *apply, *cancel, *sampleApply,*sampleCancel,*custom,*undoSampling,*sampleInsertBtn;
    QList<QPushButton*> pinActions;
};
}
