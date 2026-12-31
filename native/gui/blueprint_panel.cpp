#include "gui/blueprint_panel.hpp"
#include "gui/quick_archive.hpp"
#include "gui/icarus_tools.hpp"
#include "gui/trust_hud.hpp"
#include "sim/blueprint.hpp"
#include <QCoreApplication>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QDateTime>
#include <QVBoxLayout>
#include <QStyle>
namespace svut::desktop {
namespace {
QString qtext(const std::string& s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
}
BlueprintPanel::BlueprintPanel(QWidget* parent,std::function<void(const QString&)> callback):QWidget(parent),openProject(std::move(callback)){
    setObjectName("blueprintPanel");
    setStyleSheet("QPushButton[blueprintPrimary=\"true\"]:enabled { background:#0F766E; color:white; border:1px solid #0F766E; font-weight:600; }");
    auto outer=new QVBoxLayout(this);outer->setContentsMargins(22,16,22,18);outer->setSpacing(8);
    auto title=new QLabel("从经典模块开始 · Blueprint");title->setObjectName("cardTitle");outer->addWidget(title);
    auto subtitle=new QLabel("五个自包含示例：流水 ALU、RV FIFO、CSR + Datapath、Round Robin 仲裁、外部 SRAM。可一键生成并首跑，也可分三步逐步核对，正常与故障均有独立黄金和义务。L1 开源冒烟，不作正式签核。");
    subtitle->setWordWrap(true);subtitle->setTextFormat(Qt::PlainText);outer->addWidget(subtitle);
    auto inputs=new QHBoxLayout;
    choice=new QComboBox;choice->setObjectName("blueprintChoice");
    const auto catalog=blueprint::catalog();
    for(const auto& entry:catalog.at("blueprints"))
        choice->addItem(qtext(entry.at("title").get<std::string>()),qtext(entry.at("id").get<std::string>()));
    variant=new QComboBox;variant->setObjectName("blueprintVariant");
    variant->addItem("正常 RTL",QStringLiteral("normal"));variant->addItem("内置故障 RTL",QStringLiteral("fault"));
    destination=new QLineEdit;destination->setObjectName("blueprintDestination");
    destination->setPlaceholderText("选择已有父目录下尚未创建的新示例目录");
    destination->setText(QDir::homePath()+"/svut-blueprint-"+QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss"));
    inputs->addWidget(choice,2);inputs->addWidget(variant,1);outer->addLayout(inputs);
    // Long UTF-8 build paths remain editable at the narrow landing width;
    // don't compress the destination into the two choice controls.
    auto pathRow=new QHBoxLayout;
    auto pathLabel=new QLabel("新目录");pathLabel->setBuddy(destination);
    pathRow->addWidget(pathLabel);pathRow->addWidget(destination,1);outer->addLayout(pathRow);
    auto steps=new QHBoxLayout;
    auto button=[&](const char* id,const QString& label){auto b=new QPushButton(label);b->setObjectName(id);b->setAutoDefault(false);steps->addWidget(b);return b;};
    quickRun=button("blueprintQuickRun","生成并首跑");
    quickRun->setToolTip("依次真实执行生成、预览核对、工具验证与 L1 首跑；任一步异常或取消立即停止");
    generate=button("blueprintGenerate","1 生成");
    preview=button("blueprintPreview","2 预览核对");
    run=button("blueprintRun","3 实际首跑");
    open=button("blueprintOpen","打开生成的 UT 工程");
    cancel=button("blueprintCancel","放弃本次结果");
    cancel->setToolTip("后台工具安全结束后才可返回；放弃的结果不作验收，原始文件会保留。");
    steps->addStretch();outer->addLayout(steps);
    status=new QLabel("选择示例、正常/故障版本及新目录，可一键生成并首跑或分步生成。");status->setObjectName("blueprintStatus");
    status->setWordWrap(true);status->setTextFormat(Qt::PlainText);outer->addWidget(status);
    toolsPane=new IcarusToolsPane("blueprint");
    toolsPane->hide();outer->addWidget(toolsPane);
    auto toolChanged=[this]{
        toolVerified=false;autoChain=false;
        if(previewVerified&&!isWorking()){
            phase="tool_error";status->setText("工具路径已变更 · 必须重新核对，旧工具结果不适用。");sync();
        }
    };
    connect(toolsPane->compiler,&QLineEdit::textChanged,this,[toolChanged](const QString&){toolChanged();});
    connect(toolsPane->runtime,&QLineEdit::textChanged,this,[toolChanged](const QString&){toolChanged();});
    connect(toolsPane->recheck,&QPushButton::clicked,this,[this]{autoChain=false;start("probe");});

    result=new QPlainTextEdit;result->setReadOnly(true);result->setObjectName("blueprintResult");
    result->setMinimumHeight(95);result->setMaximumHeight(225);
    result->setPlaceholderText("生成后的 IR、场景、真实独立黄金、验收结果和报告路径将显示于此。");outer->addWidget(result);
    process=new QProcess(this);process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(choice,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int){resetSelection();});
    connect(variant,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int){resetSelection();});
    connect(destination,&QLineEdit::textChanged,this,[this](const QString&){resetSelection();});
    connect(quickRun,&QPushButton::clicked,this,[this]{autoChain=true;start("generate");});
    connect(generate,&QPushButton::clicked,this,[this]{autoChain=false;start("generate");});
    connect(preview,&QPushButton::clicked,this,[this]{autoChain=false;start("preview");});
    connect(run,&QPushButton::clicked,this,[this]{autoChain=false;start("run");});
    connect(cancel,&QPushButton::clicked,this,[this]{
        if(!isWorking()||discard)return;
        autoChain=false;
        discard=true;status->setText("已请求放弃本次结果。等待后台工具安全结束后返回；不启动下一步，不采纳本次结论，已有文件和原始输出保留。");sync();
    });
    connect(open,&QPushButton::clicked,this,[this]{if(openProject)openProject(boundDestination+"/project");});
    connect(process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
        if(error==QProcess::FailedToStart){autoChain=false;if(action=="generate"){boundDestination.clear();boundId.clear();boundVariant.clear();}phase=action=="probe"?"tool_error":"error";toolVerified=false;status->setText("原生工具启动失败："+process->errorString());sync();}
    });
    connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus exit){finish(code,exit==QProcess::NormalExit);});
    sync();
}
BlueprintPanel::~BlueprintPanel()=default;
void BlueprintPanel::protectProject(const QString& root) {
    if(protectedProject==root||isWorking())return;
    protectedProject=root;
    // Never reuse the previous project's choice of destination or result.
    resetSelection();
    destination->setText(QDir::homePath()+"/svut-blueprint-"+QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz"));
}
void BlueprintPanel::setTools(const QString& cc,const QString& vvp){
    if(!cc.isEmpty())toolsPane->compiler->setText(cc);
    if(!vvp.isEmpty())toolsPane->runtime->setText(vvp);
}
void BlueprintPanel::resetSelection(){
    if(changing||process->state()!=QProcess::NotRunning)return;
    autoChain=false;
    boundDestination.clear();boundId.clear();boundVariant.clear();phase="idle";previewVerified=false;toolVerified=false;result->clear();
    status->setText("新示例 / 新目录 · 尚未生成。");sync();
}
void BlueprintPanel::sync(){
    const bool busy=isWorking();
    const bool bound=!boundDestination.isEmpty()&&boundDestination==QDir::cleanPath(QFileInfo(destination->text()).absoluteFilePath())&&
        boundId==choice->currentData().toString()&&boundVariant==variant->currentData().toString();
    choice->setEnabled(!busy);variant->setEnabled(!busy);destination->setEnabled(!busy);
    const bool completed=phase=="smoke_pass"||phase=="fault_reproduced";
    const bool allowGenerate=!busy&&!bound;
    const bool allowPreview=!busy&&bound&&(phase=="generated"||phase=="previewed"||completed||phase=="error"||phase=="cancelled");
    const bool allowRun=!busy&&bound&&toolVerified&&(phase=="previewed"||completed);
    const bool allowProbe=!busy&&bound&&previewVerified&&phase=="tool_error";
    const bool allowOpen=completed&&bound&&bool(openProject);
    auto* primary=allowOpen?open:allowRun?run:allowProbe?toolsPane->recheck:allowPreview?preview:allowGenerate?generate:nullptr;
    auto update=[&](QPushButton* button,bool visible,bool enabled){
        button->setVisible(visible);button->setEnabled(enabled);
        const bool main=button==primary&&enabled;
        if(button->property("blueprintPrimary").toBool()!=main){
            button->setProperty("blueprintPrimary",main);
            button->style()->unpolish(button);button->style()->polish(button);
        }
    };
    const bool destReady=!destination->text().trimmed().isEmpty();
    if(quickRun){quickRun->setVisible(allowGenerate);quickRun->setEnabled(allowGenerate&&destReady);}
    update(generate,allowGenerate,allowGenerate&&destReady);
    update(preview,allowPreview,allowPreview);
    update(run,allowRun,allowRun);update(open,allowOpen,allowOpen);
    update(cancel,busy,busy&&!discard);
    toolsPane->setVisible(allowProbe);
    toolsPane->setEnabled(!busy);
    update(toolsPane->recheck,allowProbe,allowProbe&&!toolsPane->compiler->text().trimmed().isEmpty()&&!toolsPane->runtime->text().trimmed().isEmpty());
    result->setVisible(!result->document()->isEmpty());
    setProperty("blueprintState",phase);setProperty("blueprintRoot",boundDestination);
    if(busy!=advertisedBusy){advertisedBusy=busy;if(busyHandler)busyHandler(busy);}

}
void BlueprintPanel::start(const QString& op){
    if(isWorking()||process->state()!=QProcess::NotRunning)return;
    if((op=="generate"&&!generate->isEnabled())||(op=="preview"&&!preview->isEnabled())||
       (op=="run"&&!run->isEnabled())||(op=="probe"&&!previewVerified))return;
    discard=false;
    QString executable=QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
        ".exe"
#endif
    ;
    if(!QFileInfo(executable).isExecutable()){autoChain=false;phase="error";status->setText("找不到同目录 svut，未运行。");sync();return;}
    const auto dir=QDir::cleanPath(QFileInfo(destination->text().trimmed()).absoluteFilePath());
    if(op=="generate"){
        previewVerified=false;toolVerified=false;
        if(!protectedProject.isEmpty()){
            const auto active=QFileInfo(protectedProject).canonicalFilePath();
            const auto parent=QFileInfo(QFileInfo(dir).absolutePath()).canonicalFilePath();
            if(active.isEmpty()||parent.isEmpty()||parent==active||parent.startsWith(active+"/")){
                autoChain=false;phase="error";status->setText("请在当前工程以外选择已有的父目录，示例不会写入当前工程。");
                sync();return;
            }
        }
        if(QFileInfo::exists(dir)){autoChain=false;phase="error";status->setText("示例目录必须尚未创建；不会覆盖现有项目。");sync();return;}
        boundDestination=dir;boundId=choice->currentData().toString();boundVariant=variant->currentData().toString();
        changing=true;destination->setText(dir);changing=false;
    }else if(boundDestination!=dir||boundId!=choice->currentData().toString()||boundVariant!=variant->currentData().toString()){
        autoChain=false;phase="error";status->setText("请先生成当前选中的独立示例。");sync();return;
    }
    QStringList args;
    if(op=="probe"){
        toolVerified=false;
        args=QStringList{"backend","probe"}+toolsPane->arguments();
    }else{
        args={"blueprint",op};
        if(op=="generate")args<<boundId<<boundDestination<<"--variant"<<boundVariant;
        else {args<<boundDestination;if(op=="run")args<<"--iverilog"<<toolsPane->compiler->text().trimmed()<<"--vvp"<<toolsPane->runtime->text().trimmed();}
    }
    action=op;phase="working";status->setText(op=="generate"?"正在生成独立 IR/场景/黄金…":op=="preview"?"正在实际核对原 IR、已审场景、辅助声明及黄金…":op=="probe"?"正在核对实际 Icarus / vvp 工具版本和资格…":"正在用真实 Icarus 12 执行 L1…");
    if(op!="probe")result->clear();sync();process->setProcessEnvironment(studioRunEnvironment());process->start(executable,args);
}
void BlueprintPanel::finish(int code,bool normal){
    const auto bytes=process->readAllStandardOutput();const auto err=process->readAllStandardError();
    if(action!="probe")result->setPlainText(QString::fromUtf8(bytes+err));
    if(discard){
        autoChain=false;
        // The CLI bounds its own simulator process groups; killing just its
        // parent would strand those children. Keep the project locked until
        // the real process exits, and never publish/open a discarded verdict.
        if(action=="generate"){boundDestination.clear();boundId.clear();boundVariant.clear();}
        phase="cancelled";
        status->setText("已取消（CANCELLED）· 工具已结束，结果未采纳、不可签核。磁盘上的原始产物保留。"+
            (action=="generate"?QString("如已创建目录，请指定其他新目录。"):QString("请重新预览后再运行。")));
        sync();return;
    }
    if(action=="probe"){
        try{
            if(!normal||bytes.size()>1024*1024)throw std::runtime_error("工具核对进程异常");
            const auto doc=blueprint::Json::parse(bytes.constBegin(),bytes.constEnd());
            if(doc.at("schema")!="svut.backend.probe.v1"||doc.at("formal_signoff")!=false||doc.at("execution")!="NOT_STARTED")
                throw std::runtime_error("工具核对证据身份不符");
            if(code!=0||doc.at("ready")!=true)throw std::runtime_error(doc.at("reason").get<std::string>());
            const auto& backend=doc.at("backend");
            if(backend.at("qualification")!="LIMITED"||backend.at("verified_executable")!=true)
                throw std::runtime_error("Icarus 工具能力未满足 L1");
            toolVerified=true;phase="previewed";
            status->setText("预览已精确核对 · Icarus / vvp 实际工具已核验。可首跑 L1；未执行正式 SVA / 商业仿真。");
            sync();
            if(autoChain&&!discard){autoChain=false;start("run");}
            return;
        }catch(const std::exception& e){
            autoChain=false;toolVerified=false;phase="tool_error";
            status->setText("工具未就绪 · 尚未启动 DUT · "+QString::fromUtf8(e.what())+"。选择本机工具路径并重新核对；不会自动安装或切换后端。");
        }
        sync();return;
    }
    try{
        if(!normal||bytes.size()>16*1024*1024)throw std::runtime_error("进程异常或证据超限");
        const auto doc=blueprint::Json::parse(bytes.constBegin(),bytes.constEnd());
        if(doc.at("id").get<std::string>()!=boundId.toStdString()||doc.at("variant").get<std::string>()!=boundVariant.toStdString()||
           doc.at("formal_signoff")!=false)throw std::runtime_error("证据身份或资格不匹配");
        if(action=="generate"&&code==0&&doc.at("schema")=="svut.blueprint.v1"){
            phase="generated";status->setText("已生成独立示例（包含已审场景、真实独立黄金和移交说明）。下一步预览核对。");
            sync();
            if(autoChain&&!discard){start("preview");}
            return;
        }else if(action=="preview"&&code==0&&doc.at("schema")=="svut.blueprint.preview.v1"){
            previewVerified=true;toolVerified=false;phase="previewed";
            // A normal user still performs three business clicks. The
            // read-only live tool check runs automatically after preview.
            start("probe");return;
        }else if(action=="run"&&doc.at("schema")=="svut.blueprint.run.v1"){
            autoChain=false;
            const auto label=doc.at("status").get<std::string>();
            const auto pass=doc.at("verification_pass").get<bool>();
            const auto& judgment=doc.at("backend_result").at("judgment");if(judgment.at("formal_pass")!=false)throw std::runtime_error("轻跑结果不得标为正式签核");
            if(label=="smoke_pass"&&code==0&&pass&&judgment.at("smoke_pass")==true&&boundVariant=="normal"){
                phase="smoke_pass";status->setText("实际 L1 冒烟通过（非正式签核）。报告："+qtext(doc.at("report").get<std::string>()));
            }else if(label=="fault_reproduced"&&code!=0&&!pass&&judgment.at("smoke_pass")==false&&judgment.at("audit")=="FAIL"&&boundVariant=="fault"){
                phase="fault_reproduced";status->setText("已复现内置 RTL 故障：真实验证失败，不算通过。报告："+qtext(doc.at("report").get<std::string>()));
            }else if(label=="error"&&!pass&&code!=0&&!judgment.at("smoke_pass").get<bool>()){
                if(judgment.at("execution")=="NOT_STARTED"){
                    toolVerified=false;phase="tool_error";
                    status->setText("本次实际启动被阻止，请重新核对工具及原始反馈。不会切换后端。");
                }else{
                    phase="error";
                    status->setText("首跑未通过，已保留原判。请核对报告和实际工具后重试。");
                }
            }else throw std::runtime_error("示例报告与退出状态不一致，不能采信");
            QString problem;
            if(archiveQuickRun(boundDestination+"/project",bytes,code,problem).isEmpty())
                status->setText(status->text()+" · 本机历史未保存："+problem);
        }else throw std::runtime_error("示例操作未完成，核对原始输出");
    }catch(const std::exception& e){
        autoChain=false;
        if(action=="generate"){boundDestination.clear();boundId.clear();boundVariant.clear();}
        phase="error";status->setText(QString("未达到本阶段验收：")+QString::fromUtf8(e.what()));
    }
    sync();
}
}
