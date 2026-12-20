#pragma once
#include <QMainWindow>
#include <memory>
#include <functional>
#include <QJsonObject>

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

namespace svut::desktop {
class Rows;
class TimingView;
class Search;
class Delegate;
struct Pending;
struct Recovery;
struct RunRecord;
enum class Operation { Open, Poll, Draft, Preview, Restore, Apply };
class Window final : public QMainWindow {
public:
    Window();
    void openProject(const QString& folder);
    int currentPage() const;
    void selectPage(int page);
    bool loading() const { return busy; }
    QString project() const { return root; }
private:
    void closeEvent(QCloseEvent* event) override;
    bool discardChanges(std::function<void()> saved);
    void perform(Operation operation,const QString& dir,std::shared_ptr<Pending> pending={},
                 std::function<void()> completed={});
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
    void change(int page,const QString& key,const QJsonValue& next,int changedRow=-1);
    void editCell(int row,int col,const QString& value);
    void alterRows(bool remove,bool paste);
    void copyRows();
    void caseEditor();
    int offset() const;
    void resizeEvent(QResizeEvent*) override;
    void updateLayout();
    void appearance();
    void updateVersion();
    void initProjectMenu(QPushButton* button);
    void signalsMenu(bool firstBeat=false,const QStringList& fromPorts={});
    void sampleSelection();
    void followSelection();
    QVBoxLayout* pageLayout;
    QWidget *sidebar, *inspector, *sampleBox, *codeBox;
    QLabel *objectNameLabel, *context, *version, *info, *caption;
    QPushButton *follow, *themeButton, *failureLink;
    void updateFailureLink();
    TimingView* timing;
    QPlainTextEdit* code;
    int theme=0, fontSize=14;
    bool compact=false, collapsed=false, hideInfo=false;
    QString root;
    bool filtering=false;
    bool busy=false, polling=false;
    QJsonObject document, caseIdentities;
    QStringList warnings;
    QListWidget* nav;
    QLabel *module, *path, *heading, *summary, *count, *status, *validation;
    QPushButton *open, *reload, *save, *preview, *add, *remove, *edit, *paste;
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
