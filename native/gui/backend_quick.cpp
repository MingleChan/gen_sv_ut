#include "gui/backend_quick.hpp"
#include "gui/quick_archive.hpp"
#include "gui/icarus_tools.hpp"
#include "gui/trust_hud.hpp"
#include "gui/window.hpp"
#include "sim/backend.hpp"
#include <QApplication>
#include <QComboBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <utility>

namespace svut::desktop {
QWidget* backendQuickPanel(Window* owner,std::function<bool()> ready,std::function<void(bool)> busy) {
    auto* panel=new QWidget;
    panel->setObjectName("backendQuickPanel");
    auto* outer=new QVBoxLayout(panel);outer->setContentsMargins(0,0,0,0);outer->setSpacing(4);
    auto* row=new QHBoxLayout;row->setSpacing(8);
    auto* profile=new QComboBox;profile->setObjectName("backendQuickProfile");
    profile->addItem("ALU · ADD/XOR",QString("alu"));
    profile->addItem("RV · 有序回显",QString("rv-echo"));
    profile->setToolTip("选择显式轻量预期模型和物理协议，非正式 RM；不支持未配置的其他功能。");
    auto* run=new QPushButton("开源轻跑 · L1");
    run->setObjectName("backendQuickRun");run->setAutoDefault(false);
    auto* toggle=new QToolButton;toggle->setObjectName("backendQuickDetailsToggle");
    toggle->setText("能力与证据");toggle->setCheckable(true);toggle->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto* status=new QLabel("Icarus 12 · 未运行 · L1 轻量功能冒烟，不作正式签核");
    status->setObjectName("backendQuickStatus");status->setWordWrap(true);
    status->setAccessibleName("开源轻跑执行、审计与资格状态");status->setTextFormat(Qt::PlainText);
    status->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    row->addWidget(profile);row->addWidget(run);row->addWidget(status,1);row->addWidget(toggle);
    outer->addLayout(row,0);
    auto* detailPanel=new QWidget;
    auto* detailLayout=new QVBoxLayout(detailPanel);detailLayout->setContentsMargins(0,0,0,0);detailLayout->setSpacing(4);
    auto* mode=new QComboBox;mode->setObjectName("backendQuickEvidenceMode");
    mode->addItem("本次轻跑结果 / 原始日志","result");
    mode->addItem("五后端能力矩阵（参考，非当前工具验收）","matrix");
    detailLayout->addWidget(mode);
    auto* details=new QPlainTextEdit;details->setObjectName("backendQuickResult");
    details->setReadOnly(true);details->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    details->setMinimumHeight(125);
    details->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    const QString initialText="仅运行独立轻量预期模型；原工程未修改，不执行完整类台、正式 RM、声明的 SVA 或覆盖率。商业 UVS/VCS/Xcelium 未验证，既有 UVS 路径不视为 E04 签核认证。";
    panel->setProperty("backendQuickRaw",initialText);
    const auto matrix=QString::fromStdString(svut::backend::catalog().dump(2));
    auto render=[=]{
        details->setPlainText(mode->currentData().toString()=="matrix"?matrix:panel->property("backendQuickRaw").toString());
    };
    auto updateDetails=[=](const QString& text){panel->setProperty("backendQuickRaw",text);render();};
    render();detailLayout->addWidget(details,1);detailPanel->hide();
    outer->addWidget(detailPanel,0);outer->addStretch(1);
    auto* toolsPane=new IcarusToolsPane("backendQuick");
    toolsPane->hide();outer->insertWidget(1,toolsPane);
    panel->setProperty("backendToolRepair",false);
    auto needsRepair=[=]{return panel->property("backendToolRepair").toBool();};
    auto repair=[=](bool need){panel->setProperty("backendToolRepair",need);toolsPane->setVisible(need);};
    auto changed=[=]{if(needsRepair())status->setText("工具路径已变更 · 重新核对后才能运行，不沿用旧结果。");};
    QObject::connect(toolsPane->compiler,&QLineEdit::textChanged,panel,[=](const QString&){changed();});
    QObject::connect(toolsPane->runtime,&QLineEdit::textChanged,panel,[=](const QString&){changed();});
    // A compact, top-aligned row when details are closed; on expansion use
    // the available height for the real JSON/log, not anonymous empty gaps.
    QObject::connect(toggle,&QToolButton::toggled,panel,[=](bool open){
        detailPanel->setVisible(open);
        outer->setStretch(2,open?1:0);
        outer->setStretch(3,open?0:1);
    });
    QObject::connect(mode,&QComboBox::currentIndexChanged,panel,[=](int){render();});
    auto* proc=new QProcess(panel);
    proc->setProcessChannelMode(QProcess::SeparateChannels);
    const QPointer<Window> window(owner);
    const auto projectValid=[window,ready] {
        return window&&!window->project().isEmpty()&&!window->loading()&&(!ready||ready());
    };
    auto* timer=new QTimer(panel);timer->setInterval(200);
    QObject::connect(timer,&QTimer::timeout,panel,[=] {
        const bool idle=proc->state()==QProcess::NotRunning;
        run->setEnabled(idle&&projectValid()&&!needsRepair());
        profile->setEnabled(idle);toolsPane->setEnabled(idle);
        if(!idle)return;
        const auto bound=panel->property("backendResultProject").toString();
        if(!bound.isEmpty() && (!window||window->project()!=bound)){
            // Never present an old project result as the new open project.
            panel->setProperty("backendResultProject",QVariant{});
            status->setText("工程已切换 · 旧轻跑结果不适用 · 请重新运行");
            updateDetails({});
        }
    });
    timer->start();
    QObject::connect(run,&QPushButton::clicked,panel,[=]{
        if(!projectValid()||needsRepair()||proc->state()!=QProcess::NotRunning)return;
        QString executable=QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
        ".exe"
#endif
        ;
        if(!QFileInfo(executable).isExecutable()){
            status->setText("工具错误 · 找不到同目录原生 svut · 未运行、未签核");return;
        }
        panel->setProperty("backendResultProject",window->project());
        mode->setCurrentIndex(0);updateDetails({});status->setText("执行检查中 · 审计未完成 · L1 限制资格，不作正式签核");
        run->setEnabled(false);profile->setEnabled(false);
        if(busy&&window)busy(true);
        proc->setProperty("backendPreflight",false);
        proc->setProcessEnvironment(studioRunEnvironment());
        proc->start(executable,QStringList{"backend","quick",window->project(),"--profile",profile->currentData().toString()}+toolsPane->arguments());
    });
    QObject::connect(toolsPane->recheck,&QPushButton::clicked,panel,[=]{
        if(!projectValid()||!needsRepair()||proc->state()!=QProcess::NotRunning)return;
        QString executable=QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
            ".exe"
#endif
        ;
        if(!QFileInfo(executable).isExecutable()){status->setText("找不到同目录原生 svut，未核对。");return;}
        panel->setProperty("backendResultProject",window->project());
        proc->setProperty("backendPreflight",true);
        status->setText("正在实际核对 Icarus / vvp；未启动 DUT。");toolsPane->setEnabled(false);
        if(busy&&window)busy(true);
        proc->setProcessEnvironment(studioRunEnvironment());
        proc->start(executable,QStringList{"backend","probe"}+toolsPane->arguments());
    });
    QObject::connect(proc,&QProcess::errorOccurred,panel,[=](QProcess::ProcessError error){
        if(error==QProcess::FailedToStart){
            if(busy&&window)busy(false);
            status->setText("工具错误 · 原生轻跑未启动 · 未签核");
            updateDetails(proc->errorString());run->setEnabled(projectValid()&&!needsRepair());profile->setEnabled(true);toolsPane->setEnabled(true);
        }
    });
    QObject::connect(proc,&QProcess::finished,panel,[=](int code,QProcess::ExitStatus exit){
        if(busy&&window)busy(false);
        auto bytes=proc->readAllStandardOutput();
        const auto err=proc->readAllStandardError();
        if(!window||panel->property("backendResultProject").toString()!=window->project()){
            status->setText("工程已切换 · 旧轻跑结果不适用 · 请重新运行");
            updateDetails({});return;
        }
        QJsonParseError parseError;
        const auto json=QJsonDocument::fromJson(bytes,&parseError);
        const auto entry=json.object();
        if(proc->property("backendPreflight").toBool()){
            const bool valid=parseError.error==QJsonParseError::NoError&&exit==QProcess::NormalExit&&
                entry.value("schema").toString()=="svut.backend.probe.v1"&&entry.contains("formal_signoff")&&
                !entry.value("formal_signoff").toBool()&&entry.value("execution").toString()=="NOT_STARTED";
            const bool ready=valid&&code==0&&entry.value("ready").toBool()&&
                entry.value("backend").toObject().value("qualification").toString()=="LIMITED";
            repair(!ready);updateDetails(QString::fromUtf8(bytes+err));toolsPane->setEnabled(true);
            status->setText(ready?"实际工具已核对 · 尚未运行 DUT · L1 不作正式签核":
                "工具未就绪 · 尚未启动 DUT · "+(valid?entry.value("reason").toString():QString("核对证据异常")));
            run->setEnabled(projectValid()&&!needsRepair());profile->setEnabled(true);return;
        }
        const auto judgment=entry.value("judgment").toObject();
        if(parseError.error!=QJsonParseError::NoError || entry.value("schema").toString()!="svut.backend.quick.v1"||
           judgment.isEmpty() || judgment.value("formal_pass").toBool() || exit!=QProcess::NormalExit ||
           (code==0)!=judgment.value("smoke_pass").toBool()){
            status->setText("工具或证据错误 · 未核验 · 不作正式签核");
            updateDetails(QString::fromUtf8(bytes+err));return;
        }
        updateDetails(QString::fromUtf8(json.toJson(QJsonDocument::Indented)));
        QString problem;
        archiveQuickRun(window->project(),bytes,code,problem);
        const auto warning=problem.isEmpty()?QString{}:" · 未保存至历史："+problem;
        if(judgment.value("execution").toString()=="NOT_STARTED"&&
           !entry.value("backend").toObject().value("verified_executable").toBool()){
            repair(true);
            status->setText("开源工具未就绪 · 尚未启动 DUT；选择当前工具路径并重新核对。"+warning);
            status->setToolTip(judgment.value("reason").toString());run->setEnabled(false);profile->setEnabled(true);return;
        }
        const auto state=judgment.value("status").toString();
        QString explanation=judgment.value("smoke_pass").toBool()?"功能冒烟通过":
            state=="FAIL"?"功能检查失败":state=="TIMEOUT"?"超时":judgment.value("execution").toString()=="NOT_STARTED"?"未启动 · 后端或资格不满足":"未通过或证据不足";
        status->setText(QString("%1 · 执行 %2 · 审计 %3 · 资格 %4 · 不作正式签核")
            .arg(explanation,judgment.value("execution").toString(),judgment.value("audit").toString(),judgment.value("qualification").toString())+warning);
        status->setToolTip(judgment.value("reason").toString());
        run->setEnabled(projectValid()&&!needsRepair());profile->setEnabled(true);
    });
    run->setEnabled(projectValid()&&!needsRepair());
    return panel;
}
}
