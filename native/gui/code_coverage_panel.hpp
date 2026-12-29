#pragma once
#include <QWidget>
#include <QString>
#include <QStringList>
#include "third_party/json.hpp"
#include <vector>
class QLineEdit;
class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;
class QPlainTextEdit;
class QProcess;
class QCheckBox;
class QSplitter;
class QResizeEvent;
namespace svut::desktop {
class CodeCoveragePanel final:public QWidget {
public:
    explicit CodeCoveragePanel(QWidget* parent=nullptr);
    ~CodeCoveragePanel()override;
    void setProject(const QString&);
    void setCli(const QString&);
    void clearSelection();
    // An explicit measured gap candidate; caller must independently review it.
    nlohmann::json selectedUncoveredPoint() const;
protected:
    void resizeEvent(QResizeEvent*)override;
private:
    using J=nlohmann::json;
    QString project,cli,operation;
    QStringList snapshots,pendingSnapshots;
    QString pendingSource,pendingSnapshot;
    unsigned pendingLine=0;
    quint64 epoch=0,pendingEpoch=0;
    J view;
    std::vector<size_t> visibleRows;
    bool updating=false,overflow=false;
    QLineEdit *path=nullptr,*rawPath=nullptr,*manifest=nullptr,*destination=nullptr;
    QComboBox *snapshotChoice=nullptr,*metric=nullptr,*instance=nullptr,*sourceChoice=nullptr,*state=nullptr,*format=nullptr;
    QLabel *projectLabel=nullptr,*status=nullptr,*summary=nullptr,*sourceTitle=nullptr,*detail=nullptr;
    QPushButton *load=nullptr,*compare=nullptr,*refresh=nullptr,*import=nullptr;
    QTableWidget* lines=nullptr;
    QPlainTextEdit* sourceCode=nullptr;
    QProcess* process=nullptr;
    QWidget* importBox=nullptr;
    QSplitter* split=nullptr;
    bool busy()const;
    void sync();
    void request(const QString&,const QStringList&);
    void loadSnapshots(bool append);
    void refreshView();
    void finish(int,bool);
    void rebuildFilters();
    void render();
    void selectLine(int);
    void showError(const QString&);
};
// Standalone route also uses the exact same embeddable component.
void showCodeCoverage(QWidget* owner,const QString& project,const QString& cli);
}
