#include "gui/ai_draft_panel.hpp"
#include <QtWidgets>
#include <QProcess>
#include <algorithm>
namespace svut::desktop {
namespace {
using J=nlohmann::json;
constexpr qsizetype max_output=32*1024*1024,max_error=128*1024;
QString q(const std::string& value){return QString::fromStdString(value);}
QString val(const J& j,const char* k){
    if(!j.is_object()||!j.contains(k))return {};
    auto& x=j.at(k);if(x.is_string())return q(x.get<std::string>());
    if(x.is_number_unsigned())return QString::number(qulonglong(x.get<std::uint64_t>()));
    return q(x.dump());
}
bool digest(const QString& s){return s.size()==64&&std::all_of(s.begin(),s.end(),[](const QChar& c){return (c>=QChar('0')&&c<=QChar('9'))||(c>=QChar('a')&&c<=QChar('f'));});}
QString json(const J& j){return q(j.dump(2));}
QPlainTextEdit* plain(const char* id){
    auto* edit=new QPlainTextEdit;edit->setObjectName(id);edit->setReadOnly(true);edit->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    edit->setPlaceholderText("尚未取得本次审阅证据");edit->setMinimumHeight(100);return edit;
}
QTableWidgetItem* cell(const QString& text){auto* item=new QTableWidgetItem(text);item->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);item->setToolTip(text);return item;}
}
AiDraftPanel::AiDraftPanel(QWidget* parent):QWidget(parent){
    setObjectName("aiDraftPanel");
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(14,12,14,12);layout->setSpacing(7);
    auto* title=new QLabel("独立规格 → 测试与断言草稿");QFont f=title->font();f.setBold(true);title->setFont(f);layout->addWidget(title);
    auto* intro=new QLabel("只使用明确确认的独立规格。黄金值不取自 DUT；本地语法及真实正反轨迹通过后才提供差异。禁止自动写工程、运行 DUT 或发送模型请求。");
    intro->setWordWrap(true);layout->addWidget(intro);
    projectLabel=new QLabel("未选择工程");projectLabel->setObjectName("aiDraftProject");projectLabel->setWordWrap(true);layout->addWidget(projectLabel);
    auto* toggle=new QToolButton;toggle->setObjectName("aiDraftInputsToggle");toggle->setText("输入 · 独立规格、会话与本地工具");
    toggle->setCheckable(true);toggle->setChecked(true);toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);toggle->setArrowType(Qt::DownArrow);layout->addWidget(toggle);
    auto* panel=new QWidget;auto* form=new QFormLayout(panel);form->setContentsMargins(0,0,0,0);
    auto field=[&](const QString& label,const char* id,const QString& hint){
        auto* edit=new QLineEdit;edit->setObjectName(id);edit->setPlaceholderText(hint);form->addRow(label,edit);return edit;
    };
    spec=field("独立规格 JSON","aiDraftSpec","svut.ai.spec.v1 · 明确物理端口及独立语义");
    session=field("新审阅目录","aiDraftSession","工程之外的新本地目录，不会覆盖已有目录");
    python=field("Python 解释器","aiDraftPython","已安装 Python 解释器的规范绝对路径");
    pyslang=field("pyslang 模块目录","aiDraftPyslang","独立安装的 pyslang 目录（完整指纹，不使用环境导入）");
    iverilog=field("Icarus 编译器","aiDraftIverilog","已安装 iverilog 的规范绝对路径");
    vvp=field("Icarus 运行器","aiDraftVvp","已安装 vvp 的规范绝对路径");
    // Tool selection is local only; merely showing an available path does
    // not execute it. Paths can be replaced before explicit confirmation.
    auto defaultTool=[](const QString& name){auto p=QStandardPaths::findExecutable(name);return p.isEmpty()?QString():QFileInfo(p).canonicalFilePath();};
    python->setText(defaultTool("python3"));iverilog->setText(defaultTool("iverilog"));vvp->setText(defaultTool("vvp"));
    layout->addWidget(panel);connect(toggle,&QToolButton::toggled,this,[toggle,panel](bool on){panel->setVisible(on);toggle->setArrowType(on?Qt::DownArrow:Qt::RightArrow);});
    auto* planRow=new QHBoxLayout;
    planButton=new QPushButton("1 预览独立规格");planButton->setObjectName("aiDraftPlan");
    confirmSpec=new QCheckBox("确认独立规格");confirmSpec->setObjectName("aiDraftConfirmSpec");
    prepareButton=new QPushButton("2 本地检查草稿");prepareButton->setObjectName("aiDraftPrepare");
    clearButton=new QPushButton("清除审阅");clearButton->setObjectName("aiDraftClear");
    planRow->addWidget(planButton);planRow->addWidget(confirmSpec);planRow->addWidget(prepareButton);planRow->addStretch();planRow->addWidget(clearButton);
    layout->addLayout(planRow);
    status=new QLabel("尚未预览；不改工程");status->setObjectName("aiDraftState");status->setWordWrap(true);layout->addWidget(status);

    tabs=new QTabWidget;tabs->setObjectName("aiDraftResults");
    specification=plain("aiDraftSpecification");tabs->addTab(specification,"规格 · 摘要");
    boundary=plain("aiDraftBoundary");tabs->addTab(boundary,"独立边界向量");
    trajectories=new QTableWidget(0,6);trajectories->setObjectName("aiDraftTrajectories");
    trajectories->setHorizontalHeaderLabels({"轨迹","规则","方向/检查","独立预期","真实适用拍","真实违规拍"});
    trajectories->setEditTriggers(QAbstractItemView::NoEditTriggers);trajectories->setSelectionBehavior(QAbstractItemView::SelectRows);
    trajectories->verticalHeader()->hide();trajectories->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
    for(int i=1;i<6;++i)trajectories->horizontalHeader()->setSectionResizeMode(i,QHeaderView::ResizeToContents);
    tabs->addTab(trajectories,"实际正反轨迹");
    difference=plain("aiDraftDiff");tabs->addTab(difference,"实际差异 · 审阅");
    layout->addWidget(tabs,1);
    confirmReview=new QCheckBox("已审阅实际边界、正反轨迹及差异；允许所选下一项动作");
    confirmReview->setObjectName("aiDraftConfirmReview");layout->addWidget(confirmReview);
    auto* exportRow=new QHBoxLayout;
    destination=new QLineEdit;destination->setObjectName("aiDraftDestination");destination->setPlaceholderText("导出独立 S13 包的新目录（工程之外）");
    exportButton=new QPushButton("3a 导出向量");exportButton->setObjectName("aiDraftExport");exportRow->addWidget(destination,1);exportRow->addWidget(exportButton);layout->addLayout(exportRow);
    auto* applyRow=new QHBoxLayout;auto* note=new QLabel("应用仅修改受管 F10，不覆盖黄金；应用后旧向量审阅失效。");note->setWordWrap(true);
    applyButton=new QPushButton("3b 应用断言");applyButton->setObjectName("aiDraftApply");applyRow->addWidget(note,1);applyRow->addWidget(applyButton);layout->addLayout(applyRow);
    for(auto* edit:{spec,session,python,pyslang,iverilog,vvp})connect(edit,&QLineEdit::textChanged,this,[this]{if(!updating)invalidate("输入已改变，原确认及审阅失效；请重新预览。");});
    connect(destination,&QLineEdit::textChanged,this,[this]{confirmReview->setChecked(false);exportButton->setToolTip("只导出到 "+destination->text()+"，本审阅仅可导出一次。");actions();});
    connect(confirmSpec,&QCheckBox::toggled,this,[this]{actions();});connect(confirmReview,&QCheckBox::toggled,this,[this]{actions();});
    connect(clearButton,&QPushButton::clicked,this,[this]{invalidate("已清除当前审阅许可；原本地证据目录保留。");});
    connect(planButton,&QPushButton::clicked,this,[this]{launch("plan",{project,"--spec",spec->text(),"--session",session->text(),"--python",python->text(),"--pyslang-dir",pyslang->text(),"--iverilog",iverilog->text(),"--vvp",vvp->text()});});
    connect(prepareButton,&QPushButton::clicked,this,[this]{
        if(!confirmSpec->isChecked()||!plan.is_object())return;
        launch("prepare",{session->text(),"--confirm-spec",val(plan,"plan_sha256"),"--python",python->text(),"--pyslang-dir",pyslang->text(),"--iverilog",iverilog->text(),"--vvp",vvp->text()});
    });
    connect(exportButton,&QPushButton::clicked,this,[this]{
        if(!confirmReview->isChecked()||!review.is_object())return;
        launch("export-vectors",{session->text(),"--approve",val(review,"review_sha256"),"--destination",destination->text()});
    });
    connect(applyButton,&QPushButton::clicked,this,[this]{
        if(!confirmReview->isChecked()||!review.is_object())return;
        launch("apply-assertions",{session->text(),"--approve",val(review,"review_sha256")});
    });
    actions();
}
AiDraftPanel::~AiDraftPanel(){
    if(process){
        process->disconnect(this);
        // Root exclusive busy owner normally disallows closing/switching
        // during local checks/commit. Never terminate an active I05 commit.
        if(process->state()!=QProcess::NotRunning)process->waitForFinished(-1);
    }
    if(ownedBusy&&busyHandler)busyHandler(false);
}
void AiDraftPanel::setProject(QString p){
    if(project==p)return;project=std::move(p);projectLabel->setText(project.isEmpty()?"未选择工程":QDir(project).dirName());
    projectLabel->setToolTip(project);invalidate("工程已改变，必须重新预览规格。");
}
void AiDraftPanel::setCli(QString c){if(cli==c)return;cli=std::move(c);invalidate("本地工具已改变，必须重新预览。");}
void AiDraftPanel::setBusy(bool b){rootBusy=b;actions();}
void AiDraftPanel::setReadyHandler(std::function<bool()> h){ready=std::move(h);actions();}
void AiDraftPanel::setBusyHandler(std::function<void(bool)> h){busyHandler=std::move(h);}
void AiDraftPanel::setAppliedHandler(std::function<void()> h){applied=std::move(h);}
void AiDraftPanel::actions(){
    const bool idle=!process&&!rootBusy&&!project.isEmpty()&&!cli.isEmpty();
    const bool hasPlan=plan.is_object()&&plan.value("state","")=="WAIT_SPEC_CONFIRMATION"&&digest(val(plan,"plan_sha256"));
    const bool hasReview=review.is_object()&&review.value("state","")=="READY_FOR_REVIEW"&&digest(val(review,"review_sha256"));
    for(auto* e:{spec,session,python,pyslang,iverilog,vvp,destination})e->setEnabled(!process&&!rootBusy);
    planButton->setEnabled(idle&&!spec->text().isEmpty()&&!session->text().isEmpty()&&!python->text().isEmpty()&&!pyslang->text().isEmpty()&&!iverilog->text().isEmpty()&&!vvp->text().isEmpty());
    confirmSpec->setEnabled(idle&&hasPlan&&!hasReview);
    prepareButton->setEnabled(idle&&hasPlan&&!hasReview&&confirmSpec->isChecked()&&!python->text().isEmpty()&&!pyslang->text().isEmpty()&&!iverilog->text().isEmpty()&&!vvp->text().isEmpty());
    confirmReview->setEnabled(idle&&hasReview);exportButton->setEnabled(idle&&hasReview&&!exportConsumed&&confirmReview->isChecked()&&!destination->text().isEmpty());
    applyButton->setEnabled(idle&&hasReview&&confirmReview->isChecked());clearButton->setEnabled(!process&&!rootBusy&&(hasPlan||hasReview));
}
void AiDraftPanel::invalidate(const QString& why){
    ++generation;plan=nullptr;review=nullptr;exportConsumed=false;
    confirmSpec->setChecked(false);confirmReview->setChecked(false);
    specification->clear();boundary->clear();difference->clear();trajectories->setRowCount(0);
    status->setText(why);actions();
}
void AiDraftPanel::launch(QString op,QStringList args){
    if(process||rootBusy||project.isEmpty()||cli.isEmpty()||(ready&&!ready())){status->setText("当前工程尚未就绪，或有其他独占操作。");return;}
    if(op=="plan")invalidate("正在本地预览独立规格（不执行轨迹、不写工程）");
    if(op=="prepare")status->setText("正在运行实际本地语法及正反轨迹检查（不写工程）");
    if(op=="apply-assertions"||op=="export-vectors"){
        confirmReview->setChecked(false);
        status->setText("正在重新核验已批准候选及实际检查；只有一致才提交指定动作。");
    }
    const auto token=generation;
    auto* job=new QProcess(this);process=job;output.clear();error.clear();oversize=false;ownedBusy=true;actions();
    if(busyHandler)busyHandler(true);
    args.prepend(op);args.prepend("draft");args.prepend("ai");
    job->setProgram(cli);job->setArguments(args);
    connect(job,&QProcess::readyReadStandardOutput,this,[this,job]{
        auto bytes=job->readAllStandardOutput();
        if(output.size()+bytes.size()>max_output){oversize=true;return;}output+=bytes;
    });
    connect(job,&QProcess::readyReadStandardError,this,[this,job]{
        auto bytes=job->readAllStandardError();if(error.size()<max_error)error+=bytes.left(max_error-error.size());
    });
    connect(job,&QProcess::finished,this,[this,job,token,op](int code,QProcess::ExitStatus status){finish(job,token,op,code,status==QProcess::NormalExit);});
    connect(job,&QProcess::errorOccurred,this,[this,job,token,op](QProcess::ProcessError error){
        if(error==QProcess::FailedToStart)finish(job,token,op,-1,false);
    });job->start();
}
void AiDraftPanel::finish(QProcess* job,quint64 token,QString op,int code,bool normal){
    if(job!=process)return;
    auto tail=job->readAllStandardOutput();if(output.size()+tail.size()>max_output)oversize=true;else output+=tail;
    if(error.size()<max_error)error+=job->readAllStandardError().left(max_error-error.size());
    process=nullptr;job->deleteLater();
    if(ownedBusy){ownedBusy=false;if(busyHandler)busyHandler(false);}
    if(token!=generation){actions();return;}
    try{
        if(!normal||code||oversize)throw std::runtime_error("local draft check failed");
        auto j=J::parse(output.constData(),output.constData()+output.size());
        if(j.at("formal_signoff")!=false)throw std::runtime_error("invalid draft signoff state");
        if(op=="plan"){
            if(j.at("state")!="WAIT_SPEC_CONFIRMATION"||!digest(val(j,"plan_sha256")))throw std::runtime_error("invalid plan");
            plan=std::move(j);renderPlan();
        }else if(op=="prepare"){
            if(j.at("state")!="READY_FOR_REVIEW"||!digest(val(j,"review_sha256"))||
                j.at("plan_sha256")!=plan.at("plan_sha256")||j.at("validation").at("syntax").at("state")!="PASS")
                throw std::runtime_error("validation incomplete or stale");
            review=std::move(j);renderReview();
        }else{
            if(j.at("review_sha256")!=review.at("review_sha256")||!digest(val(j,"action_sha256")))throw std::runtime_error("stale approved action");
            if(op=="export-vectors"&&j.at("exported")==true){
                exportConsumed=true;status->setText("已导出独立 S13 包；未修改工程或黄金。若要应用断言，请单独重新确认审阅。");
            }else if(op=="apply-assertions"&&j.at("applied")==true){
                invalidate("已应用审核过的受管断言；独立黄金未修改。原向量审阅失效，请重新预览。");
                if(applied)applied();
            }else throw std::runtime_error("invalid approved action result");
        }
    }catch(const std::exception&){
        invalidate("未取得有效审阅/动作收据；不能继续应用。"+QString::fromUtf8(error.left(4096)));
    }
    actions();
}
void AiDraftPanel::renderPlan(){
    confirmSpec->setChecked(false);confirmReview->setChecked(false);
    status->setText("等待独立规格确认。SHA256: "+val(plan,"plan_sha256"));
    specification->setPlainText("原规格（非 DUT 推导）\nSHA256: "+val(plan,"spec_sha256")+"\n"+json(plan.at("specification"))+"\n\n实际绑定\n"+json(plan.at("binding"))+"\n\n明确选择的本地工具（确认后固定）\n"+json(plan.at("tools")));
    boundary->setPlainText(json(plan.at("boundary_cases")));tabs->setCurrentWidget(specification);
}
void AiDraftPanel::renderReview(){
    confirmReview->setChecked(false);
    status->setText("实际语法和指定正反轨迹已核验；等候人工差异审阅。非正式签核。SHA256: "+val(review,"review_sha256"));
    boundary->setPlainText(json(review.at("boundary_cases")));
    trajectories->setRowCount(0);
    for(const auto& trace:review.at("validation").at("trajectories"))for(const auto& check:trace.at("checks")){
        int row=trajectories->rowCount();trajectories->insertRow(row);
        const QStringList values={val(trace,"id"),val(check,"kind"),val(check,"check"),val(check,"expected"),val(check,"applicable"),val(check,"violations")};
        for(int i=0;i<values.size();++i)trajectories->setItem(row,i,cell(values[i]));
    }
    difference->setPlainText("精确审阅摘要 "+val(review,"review_sha256")+"\n本地工具\n"+json(review.at("tools"))+
        "\n\n实际 I05 文件摘要\n"+json(review.at("files"))+"\n\n实际差异\n"+val(review,"diff"));
    tabs->setCurrentWidget(trajectories);
}
}
