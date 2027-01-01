#pragma once
#include "third_party/json.hpp"
#include <QWidget>
#include <QString>
#include <QByteArray>
#include <QStringList>
#include <functional>
#include <memory>
#include <vector>
class QTabWidget;
class QLineEdit;
class QPushButton;
class QLabel;
class QPlainTextEdit;
class QTableWidget;
class QComboBox;
class QCheckBox;
class QProcess;
class QTemporaryFile;
class QTimer;
namespace svut::desktop {
class Ev02RulesPanel;
// Inline, closed by default by the owner. All calculation/validation/
// generation uses the adjacent production CLI, not a second model.
class ValidationToolsPanel final:public QWidget {
public:
    explicit ValidationToolsPanel(QWidget* parent=nullptr);
    ~ValidationToolsPanel() override;
    void setContext(const QString& projectRoot,const QString& cliPath,bool busy,bool dirty,bool stale);
    void setReadyHandler(std::function<bool()> ready){readyHandler=std::move(ready);}
    void setBusyHandler(std::function<void(bool)> busy){busyHandler=std::move(busy);}
    void setReloadHandler(std::function<void()> reload){reloadHandler=std::move(reload);}
    void reset();
    void refreshRuleBindings();
private:
    using J=nlohmann::json;
    enum class Action {Evaluate,Compare,EmitSv,FixedGolden,Binding,Validate,CompareCapture,OfflineRun,EventRun,
                       Preview,Recheck,Apply,ScriptPlanInput,ScriptGenerate,ScriptCapture,ScriptPlanCompare,ScriptCompare,ScriptVerify};
    struct FilePin {QString path;QByteArray sha;bool operator==(const FilePin&)const=default;};
    struct Export {QByteArray bytes;QString root;std::vector<FilePin> pins;QString name;bool projectBound=false;};
    struct Request {
        Action action;
        QString root,cli;
        QStringList argv;
        std::vector<FilePin> pins;
        quint64 epoch=0;
        QString digest,destination;
        QString scriptPython,scriptFile,scriptSeed;
        QStringList scriptArgs;
        std::uint64_t scriptSeconds=0,scriptLimit=0;
        std::shared_ptr<QTemporaryFile> config;
    };
    struct ScriptApproval {
        Action action;
        QString root,session,digest;
        std::vector<FilePin> pins;
        QByteArray report;
    };
    QString project,cli;
    bool externalBusy=false,dirty=false,stale=false,ownBusy=false,obsolete=false,overflow=false,changing=false;
    quint64 epoch=0;
    std::function<bool()> readyHandler;
    std::function<void(bool)> busyHandler;
    std::function<void()> reloadHandler;
    Ev02RulesPanel* ev02=nullptr;
    QTabWidget* tabs=nullptr;
    QLineEdit *decl=nullptr,*inputs=nullptr,*expectValue=nullptr,*actualValue=nullptr,*fixedBundle=nullptr,*mapping=nullptr,*fixedExportDestination=nullptr;
    QPushButton *evaluate=nullptr,*compare=nullptr,*emitSv=nullptr,*golden=nullptr,*fixedExport=nullptr;
    QLabel* fixedStatus=nullptr;
    QPlainTextEdit* fixedOutput=nullptr;
    QLineEdit *offlineBundle=nullptr,*vectors=nullptr,*capture=nullptr,*captureRun=nullptr,*captureTask=nullptr,*runDestination=nullptr,*runCase=nullptr,*runSimulator=nullptr,*offlineExportDestination=nullptr;
    QPushButton *binding=nullptr,*validate=nullptr,*compareCapture=nullptr,*offlineRun=nullptr,*offlineEventRun=nullptr,*offlineExport=nullptr;
    QLabel *offlineStatus=nullptr,*rawStatus=nullptr,*finalStatus=nullptr;
    QPlainTextEdit* offlineOutput=nullptr;
    QLineEdit* configPath=nullptr;
    QTableWidget* ruleTable=nullptr;
    QComboBox* addKind=nullptr;
    QPushButton *importConfig=nullptr,*loadCurrent=nullptr,*addRule=nullptr,*removeRule=nullptr,*preview=nullptr,*apply=nullptr,*cancel=nullptr;
    QLabel *assertStatus=nullptr,*assertProof=nullptr;
    QPlainTextEdit* assertOutput=nullptr;
    QLineEdit *scriptSession=nullptr,*scriptInPython=nullptr,*scriptInFile=nullptr,*scriptInArgs=nullptr,
        *scriptInSeed=nullptr,*scriptInTimeout=nullptr,*scriptInLimit=nullptr,*scriptCase=nullptr,*scriptSimulator=nullptr,
        *scriptCmpPython=nullptr,*scriptCmpFile=nullptr,*scriptCmpArgs=nullptr,*scriptCmpTimeout=nullptr,*scriptCmpLimit=nullptr;
    QPushButton *scriptPlanInput=nullptr,*scriptGenerate=nullptr,*scriptCapture=nullptr,*scriptPlanCompare=nullptr,
        *scriptCompare=nullptr,*scriptVerify=nullptr;
    QCheckBox *scriptInputApprove=nullptr,*scriptCompareApprove=nullptr;
    QLabel *scriptStatus=nullptr,*scriptRawStatus=nullptr,*scriptFinalStatus=nullptr,*scriptProof=nullptr;
    QPlainTextEdit *scriptPlanOutput=nullptr,*scriptOutput=nullptr;
    QString scriptStage="idle",scriptBoundSession;
    std::shared_ptr<ScriptApproval> scriptApproval;
    QStringList outputPorts;
    QString tableRoot,tableBase;
    QString previewDigest;
    std::shared_ptr<QTemporaryFile> previewConfig;
    Export fixedArtifact,offlineArtifact;
    QProcess* process=nullptr;
    QTimer* timeout=nullptr;
    std::shared_ptr<Request> running;
    QByteArray out,err;
    void constructFixed();
    void constructOffline();
    void constructAssertions();
    void constructScript();
    void resetScript();
    void invalidateScriptApproval(const QString& reason={});
    void scriptSessionChanged();
    void startScript(Action);
    void finishScript(const std::shared_ptr<Request>&,const J&,int);
    bool scriptAction(Action) const;
    static QString scriptPath(QLineEdit*,bool executable=false);
    void invalidateFixed();
    void invalidateOffline();
    void invalidateAssertions(const QString& reason={});
    void loadAssertions();
    void loadAssertionFile();
    void fillRules(const J&,bool markOrigin);
    void appendRule(const QString& kind,const J& row={});
    J config() const;
    void preparePreview();
    void startApply();
    void start(Action);
    void launch(std::shared_ptr<Request>);
    void drain();
    void finish(int code,bool normal,const QString& processError={});
    void updateEnabled();
    bool ready()const;
    bool projectAction(Action)const;
    bool exclusive(Action)const;
    QLabel* statusFor(Action)const;
    QPlainTextEdit* outputFor(Action)const;
    void fail(Action,const QString&);
    void saveArtifact(const Export&);
    static std::vector<FilePin> pin(const QStringList& paths);
    static QString checkedPath(QLineEdit*,bool folder=false);
    QStringList scenePins(const QString&)const;
    QStringList projectPins()const;
    static QString digestFile(const QString&);
};
}
