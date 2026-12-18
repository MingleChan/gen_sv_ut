#pragma once
#include <QMainWindow>
#include <QJsonObject>

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSortFilterProxyModel;
class QTableView;

namespace svut::desktop {
class Rows;
class Window final : public QMainWindow {
public:
    Window();
    void openProject(const QString& folder);
    bool loading() const { return busy; }
    QString project() const { return root; }
private:
    void showPage(int page);
    void refreshDetails();
    QString root;
    bool busy=false;
    QJsonObject document;
    QStringList warnings;
    QListWidget* nav;
    QLabel *module, *path, *heading, *summary, *count, *status;
    QPushButton *open, *reload;
    QLineEdit* filter;
    QTableView* table;
    QPlainTextEdit* details;
    Rows* rows;
    QSortFilterProxyModel* proxy;
};
}
