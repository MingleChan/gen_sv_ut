#pragma once
#include <QMainWindow>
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
enum class Operation { Open, Poll, Draft, Preview, Apply };
class Window final : public QMainWindow {
public:
    Window();
    void openProject(const QString& folder);
    bool loading() const { return busy; }
    QString project() const { return root; }
private:
    void closeEvent(QCloseEvent* event) override;
    bool discardChanges();
    void perform(Operation operation,const QString& dir);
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
    void signalsMenu();
    void followSelection();
    QWidget *sidebar, *inspector, *sampleBox, *codeBox;
    QLabel *objectNameLabel, *context, *version, *info, *caption;
    QPushButton *follow, *themeButton;
    TimingView* timing;
    QPlainTextEdit* code;
    int theme=0, fontSize=14;
    bool compact=false, collapsed=false, hideInfo=false;
    QString root;
    bool filtering=false;
    bool busy=false, polling=false;
    QJsonObject document;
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
