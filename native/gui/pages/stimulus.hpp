#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QWidget>
#include <QSet>
#include <optional>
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
    std::function<bool(int,const QJsonObject&,const QJsonObject&)> apply;
    std::function<void()> enteredNew;
    bool sync(const QString& project,const QJsonObject& doc,int configuredRow);
    void requestTransition(std::function<void()> action,std::function<void()> onStay={});
    void focusEditor();
    QString sourceSignal() const {return original.value("sig").toString();}
    QString sourceProject() const {return root;}
    QJsonValue sourceRevision() const {return originalRevision;}
    void advanceRevision(const QJsonValue& from,const QJsonValue& to) {
        if (revision==from) revision=to;
        if (originalRevision==from) originalRevision=to;
    }
    void addSignal();
    bool configureSignal(const QString& signal);
    bool editing() const {return !root.isEmpty() && dirty;}
private:
    enum Mode { Manual, Pattern, Range, Probability };
    void load(int row);
    void update();
    void showRange(bool reset=true);
    void refreshChoices(bool resetQuery=false);
    bool commitCurrent();
    void discardCurrent();
    void clearTransition();
    void updateDecision();
    int sourcePosition(const QJsonArray& candidates) const;
    void showProbability();
    void setPattern(const QString& type,const QString& value);
    QString signal() const;
    int width() const;
    struct Refresh {QString project;QJsonObject document;int row;};
    QString root;
    QJsonValue revision,originalRevision;
    std::optional<Refresh> deferredSync, latestConflict;
    std::function<void()> transition,transitionStay;
    bool submitting=false,ownerChanged=false;
    int presetWidth=0;
    QJsonObject dut, original;
    QJsonArray rows;
    QStringList protectedNames,inputOrder;
    QSet<QString> inputNames,configuredElsewhere;
    int current=-1, selected=-1;
    Mode mode=Manual;
    bool syncing=false, dirty=false, touched=false;
    QComboBox *pin,*type,*writeMode;
    QLineEdit *value,*lower,*upper,*percentage;
    QWidget *rangeBox,*probBox,*manualBox,*decision;
    QHBoxLayout* ranges;
    QPushButton *applyButton,*rangeButton,*probButton,*boundary,*pattern,*cancel,*appendButton,*replaceButton,*applyTransition;
    QLabel *problem,*editorTitle,*pinDetails,*pinBadge,*pending,*weightText,*writeInfo;
    QPlainTextEdit* preview;
    QJsonObject staged;
};
}
