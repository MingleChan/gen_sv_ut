#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QWidget>
#include <functional>

class QComboBox;
class QLineEdit;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QHBoxLayout;

namespace svut::desktop {
class StimulusPage final : public QWidget {
public:
    explicit StimulusPage(QWidget* parent=nullptr);
    std::function<void(int,const QJsonObject&,const QJsonObject&)> apply;
    void sync(const QString& project,const QJsonObject& doc,int configuredRow);
    void addSignal();
    bool configureSignal(const QString& signal);
    bool editing() const {return !root.isEmpty() && dirty;}
private:
    enum Mode { Manual, Pattern, Range, Probability };
    void load(int row);
    void update();
    void showRange();
    void showProbability();
    void setPattern(const QString& type,const QString& value);
    QString signal() const;
    int width() const;
    QString root;
    QJsonObject dut, original;
    QJsonArray rows;
    QStringList protectedNames;
    int current=-1, selected=-1;
    Mode mode=Manual;
    bool syncing=false, dirty=false, touched=false;
    QComboBox *pin,*type,*writeMode;
    QLineEdit *value,*lower,*upper,*percentage;
    QWidget *rangeBox,*probBox,*manualBox;
    QHBoxLayout* ranges;
    QPushButton *applyButton,*rangeButton,*probButton,*boundary,*pattern,*cancel,*appendButton,*replaceButton;
    QLabel *problem,*editorTitle,*pinDetails,*pinBadge,*pending,*weightText,*writeInfo;
    QPlainTextEdit* preview;
    QJsonObject staged;
};
}
