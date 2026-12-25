#pragma once
#include <QMainWindow>
#include <memory>
#include <functional>
#include <QJsonObject>
#include <QPointer>
#include <QModelIndex>
#include <QHash>
#include <QStringList>
#include <QSet>

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTableView;
class QUndoStack;
class QFileSystemWatcher;
class QTimer;
class QVBoxLayout;
class QHBoxLayout;
class QBoxLayout;
class QScrollArea;
class QMenu;
class QSplitter;
class QAction;
class QComboBox;
class QToolBar;
class QStackedWidget;
class QFrame;

namespace svut::desktop {
class Rows;
class OverviewPane;
class ViewStateStore;
class PortDetails;
class CaseForm;
class ConditionsPage;
class StimulusPage;
class ReviewPane;
class TimingView;
class Search;
class Delegate;
struct Pending;
struct Recovery;
struct RunRecord;
struct Jump;
struct CaseModelView;
enum class Operation { Open, Poll, Draft, Discard, Preview, Restore, Resolve, Apply };
class Window final : public QMainWindow {
public:
    Window();
    void openProject(const QString& folder);
    int currentPage() const;
    void selectPage(int page);
    void selectPageKey(const QString& key);
    bool loading() const { return busy; }
    QString project() const { return root; }
    // A copy for read-only UI verification, never for writing registrations.
    QJsonObject observedCaseIdentities() const { return caseIdentities; }
private:
    void closeEvent(QCloseEvent* event) override;
    bool discardChanges(std::function<void()> saved);
    void perform(Operation operation,const QString& dir,std::shared_ptr<Pending> pending={},
                 std::function<void()> completed={});
    void scheduleAutoDraft();
    void runAutoDraft();
    void flushAutoDraftSync();
    QTimer* autoDraftTimer=nullptr;
    bool autoDraftInFlight=false, autoDraftDirty=false;
    std::function<void()> afterAutoDraft;
    enum class ReviewState { Idle, Preparing, Ready, Empty, Stale, Applying, Done, Error, Cancelled };
    struct ReviewSession {
        quint64 id=0, editEpoch=0;
        QString sourceRoot,targetRoot;
        Operation request=Operation::Preview;
        QJsonValue revision;
        QByteArray inputDigest;
        std::shared_ptr<Pending> prepared;
        ReviewState state=ReviewState::Idle;
    } reviewSession;
    quint64 nextReviewId=0, editEpoch=0, verifyingReviewId=0;
    bool installingProjectSnapshot=false;
    ReviewPane* reviewPane=nullptr;
    void initReviewPane(QVBoxLayout*);
    void requestReview();
    void beginReview(Operation, const QString&);
    void finishReview(std::shared_ptr<Pending>);
    void applyReview();
    void cancelReview(bool pageMessage);
    void invalidateReview(const QString&);
    void refreshReviewActions();
    void verifyReview();
    void jumpToReviewInput();
    QByteArray reviewInputDigest() const;
    QString reviewPendingReason() const;
    bool reviewInputCurrent() const;
    std::shared_ptr<Recovery> recovery;
    std::shared_ptr<RunRecord> lastRun;
    bool stale=false;
    quint64 generation=0;
    void monitor();
    void report(const QString& text);
    void showPage(int page);
    void refreshDetails();
    void initEditing(QVBoxLayout* body);
    void updateActions();
    void updateValidation();
    void change(int page,const QString& key,const QJsonValue& next,int changedRow=-1,const QString& restoredCase={});
    void editCell(int row,int col,const QString& value);
    void alterRows(bool remove,bool paste);
    QString deleteBlocker(const QModelIndexList& selected) const;
    void requestDelete();
    void clearDeletion();
    QAction* deleteSelection=nullptr;
    QPushButton* deleteShortcut=nullptr;
    QFrame* deleteImpact=nullptr;
    QLabel* deleteTargets=nullptr;
    std::function<void()> confirmDeletion;

    void copyRows();
    void caseEditor();
    void initCaseControls();
    void initCaseModelPane(QVBoxLayout*);
    void refreshCasePane();
    void beginCaseForm(bool creating,const QJsonObject& copied={});
    void jumpToInstructionRm();
    void returnToCase();
    void applyInstructionRm();
    void runCaseRows(const QModelIndexList&,bool regression);
    void updateCaseControls();
    bool pendingCaseInput() const;
    bool caseFormBlocking() const;
    int caseRowNumber(const QModelIndex&) const;
    QString caseKey(const QModelIndex&) const;
    bool caseRowRegistered(const QModelIndex&) const;
    QModelIndexList visibleCaseChecks() const;
    QSet<QString> checkedCases;
    void fitCasePane();
    struct CaseReturn {
        QString root, key, filter;
        QStringList selection;
        int scroll=0;
    } caseReturn;
    bool caseFormOpen=false, caseFormCreating=false;
    bool rmOpen=false;
    int formIndex=-1;
    QString paneRoot, formRoot, activeRmKey;
    QJsonValue formRevision;
    QJsonObject formBefore;
    struct RmDraftBase {
        QString project, text, source;
        QJsonValue revision;
        QStringList affected;
        bool operator==(const RmDraftBase&) const = default;
    };
    RmDraftBase instructionRmBaseline(const QJsonArray&,const CaseModelView&) const;
    QHash<QString,QString> rmDrafts;
    QHash<QString,RmDraftBase> rmDraftBases;
    QStackedWidget* caseStack=nullptr;
    CaseForm* caseForm=nullptr;
    QLabel *caseRmSource=nullptr, *caseRmOrigin=nullptr, *caseRmHint=nullptr, *caseRmFormat=nullptr, *caseRmTitle=nullptr;
    QLabel *caseListLabel=nullptr, *caseListCount=nullptr;
    QWidget *caseListFrame=nullptr, *caseListHead=nullptr, *caseHeadingTools=nullptr;
    QPushButton *caseTabValues=nullptr, *caseTabPreview=nullptr, *caseSearch=nullptr;
    QPushButton *caseAddShortcut=nullptr;
    int caseSurface=-1;
    bool caseVisualDark=false, caseSearchExpanded=false;
    int caseColumnPresentation=-1;
    QSet<int> caseAutoHiddenColumns;
    QPushButton *rmApply=nullptr,
                *rmDiscard=nullptr, *rmTemplate=nullptr, *rmBack=nullptr, *rmJump=nullptr,
                *caseRun=nullptr, *caseRegression=nullptr, *clearHiddenCases=nullptr;
    std::function<void(const QStringList&,bool)> caseRunHandler;
    int offset() const;
    void resizeEvent(QResizeEvent*) override;
    void updateLayout();
    void refreshPortDetails();
    void showPortPurposeMenu(const QString&,const QPoint&);
    PortDetails* portDetails=nullptr;
    QLabel *railProject=nullptr,*overviewCrumb=nullptr,*footerPath=nullptr,*footerNote=nullptr;
    QPushButton *foldNav=nullptr,*cmdTrigger=nullptr,*topUndo=nullptr,*topRedo=nullptr,*railDensity=nullptr,*shortcutsBtn=nullptr;
    QWidget* quickFilesDock=nullptr;
    QPushButton *editRtlfBtn=nullptr,*editMakefileBtn=nullptr;
    void openCommandPalette();
    void showShortcutsDialog();
    void editProjectFileDirect(const QString& relPath);
    void appearance();
    void updateVersion();
    void updateOverview();
    void activateOverviewPrimary();
    void initProjectMenu(QMenu* fileMenu,QMenu* projectMenu,QMenu* editMenu);
    void showDutSource();
    void rememberView(bool saveLayout=false);
    void restoreView(int page);
    void updateViewLayout();
    void updateFilter();
    void showTableMenu(const QPoint& pos);
    void appendCaseActions(QMenu&,const QModelIndex&);
    void resetCurrentView();
    QMenu* columnsMenu=nullptr;
    QMenu* editMenu=nullptr;
    QAction *copyViewAction=nullptr,*copyConfigAction=nullptr;
    QSplitter *tableSplit=nullptr,*contentSplit=nullptr;
    QComboBox *portDirection=nullptr,*portPurpose=nullptr;
    QWidget *portFilters=nullptr;
    QTimer* viewSaveTimer=nullptr;
    ViewStateStore* viewState=nullptr;
    int viewPage=-1;
    bool viewNarrow=false, restoringView=false;
    QString viewRoot;
    QWidget* brand=nullptr;
    OverviewPane* overview=nullptr;
    bool narrowNavOpen=false;
    int overviewTarget=-1;
    void signalsMenu(bool firstBeat=false,const QStringList& fromPorts={});
    void initConditionPanel(QVBoxLayout* body);
    void syncConditionPanel();
    ConditionsPage* conditionPanel=nullptr;
    StimulusPage* stimulusPanel=nullptr;
    void initStimulusPanel(QVBoxLayout*);
    void syncStimulusPanel();
    void focusStimulusEditor();
    bool resolveStimulusEdit(std::function<void()> continuation);
    QString stimulusSelectionPin,stimulusSelectionRoot,stimulusFilterApplied;
    bool restoringStimulusSelection=false;

    void configurePortStimulus(const QString& pin);
    bool configPanelEditing() const;
    void initConfigSurface(QVBoxLayout*,QHBoxLayout*);
    void swapConfigSurface(int page);
    void updateConfigSurface();
    void updateConfigContext();
    void updateConfigColumns();
    void openConfigRm(const QModelIndex&,bool focusEditor);
    void switchInstructionMode(bool model);
    void ensureInstructionVisible(QWidget*);
    QScrollArea *configSurface=nullptr,*instructionConditionScroll=nullptr;
    QWidget *configLeft=nullptr,*stimListCard=nullptr,*instructionPage=nullptr,*instructionListCard=nullptr;
    QLabel *configContext=nullptr,*stimCount=nullptr,*instrCount=nullptr;
    QSplitter *configColumns=nullptr,*instructionSplit=nullptr;
    QVBoxLayout* configLeftLayout=nullptr;
    QWidget *instructionWork=nullptr,*instructionConditions=nullptr;
    QStackedWidget* instructionModes=nullptr;
    QPushButton *instructionConditionsMode=nullptr,*instructionRmMode=nullptr;
    QPushButton *configAdd=nullptr,*configAux=nullptr;
    bool configTimingOpen=false;
    void sampleSelection();
    void followSelection();
    QVBoxLayout* pageLayout;
    QWidget *sidebar, *inspector=nullptr, *sampleBox, *codeBox;
    QLabel *objectNameLabel, *context, *version, *info;
    QPushButton *follow, *themeButton;
    void showRunSurface(int page);
    void restoreRunSurface();
    void jumpFromRun(const Jump& jump);
    void dispatchRun(const QStringList& registeredNames,bool regression,bool launch=true);
    QWidget* runPage=nullptr;
    QWidget* runHistory=nullptr;
    QString runRoot;
    QList<QPointer<QWidget>> hiddenForRun;
    TimingView* timing;
    QPlainTextEdit* code;
    int theme=0, fontSize=14;
    bool compact=false, collapsed=false, hideInfo=false;
    QString root;
    bool filtering=false;
    bool busy=false, polling=false;
    QJsonObject document, caseIdentities;
    struct PendingCaseRemoval { QString project; QJsonValue revision; QJsonObject identity, original; int ordinal=-1; };
    QHash<QString,PendingCaseRemoval> caseRemovals;
    QSet<QString> absentDiskCasesAtLoad;
    QStringList warnings;
    QListWidget* nav;
    QLabel *module, *heading, *summary, *count, *status, *validation;
    QPushButton *open, *reload, *preview, *add, *remove, *edit, *paste;
    QLineEdit *filter, *sample;
    QTableView* table;
    QPlainTextEdit* details;
    Rows* rows;
    Delegate* delegate;
    Search* proxy;
    QUndoStack* history;
    QFileSystemWatcher* watcher;
    QTimer* debounce;
};
}
