#pragma once
#include <QWidget>
#include <QJsonObject>
#include <QJsonArray>
#include <functional>

class QPushButton;
class QComboBox;
class QLabel;
class QTableWidget;
class QPlainTextEdit;
class QTabWidget;

namespace svut::desktop {

// A run is a directory of immutable CLI artifacts. Studio owns only the
// navigation receipt and a reference to a saved regression, never a verdict.
class ProtocolRuns final : public QWidget {
public:
    enum class Action { View, Retest, Fill, Replay, Reduce };
    explicit ProtocolRuns(QWidget* parent=nullptr);
    std::function<void(Action,const QString&,const QJsonObject&)> onAction;
    void showCurrent(){request(Action::View);}
    bool record(const QString& root,const QString& dir,const QString& parent,const QString& kind,const QJsonObject& timing={});
    void load(const QString& root,const QString& dir={});
    QString root() const {return project;}
    QString current() const;
    QString next(const QString& dest) const;
    QString summary() const;
    QStringList uncovered() const;
    QJsonArray proposedSteps() const;
    void inputsChanged();
    bool exportDiagnostic(const QString& path);
    static QString checkDiagnostic(const QString& path);
    void relocate(const QString& entry,const QString& checker);
    bool valid() const {return verified;}
    static QString digest(const QString& file);
    static QStringList recent();
private:
    void display();
    void request(Action action);
    void samples(const QString& log);
    void coverage(const QJsonObject& report);
    QString project;
    QJsonObject config;
    QStringList gaps;
    bool verified=false;
    QComboBox *history,*target,*sourceFile;
    QTabWidget* tabs;
    QLabel *identity,*verdict;
    QPlainTextEdit *details,*source,*rawLog;
    QTableWidget *wave,*metrics,*audit;
    QPushButton *fill,*retry,*save,*replay,*reduce,*share,*moveInputs,*openWave=nullptr,*openCoverage=nullptr;
};
}
