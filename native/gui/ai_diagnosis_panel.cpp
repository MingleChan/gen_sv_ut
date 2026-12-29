#include "gui/ai_diagnosis_panel.hpp"
#include "gui/event_evidence.hpp"
#include <charconv>
#include <stdexcept>
#include <QtWidgets>
#include <QProcess>
#include <QTemporaryFile>
#include <QProcessEnvironment>
#include <algorithm>

namespace svut::desktop {
namespace {
using J=nlohmann::json;
constexpr int max_output=16*1024*1024,max_error=128*1024;
QString q(const std::string& value){return QString::fromStdString(value);}
QString value(const J& row,const char* key,const QString& fallback={}){
    if(!row.is_object())return fallback;
    auto it=row.find(key);
    if(it==row.end()||it->is_null())return fallback;
    if(it->is_string())return q(it->get<std::string>());
    if(it->is_number_unsigned())return QString::number(it->get<std::uint64_t>());
    return fallback;
}
QString time(const J& row,const char* key){return value(row,key,"未采集");}
void flag(QWidget* widget,const QString& name){widget->setObjectName(name);}
QPlainTextEdit* plain(const char* id){
    auto* edit=new QPlainTextEdit;
    edit->setObjectName(id);edit->setReadOnly(true);edit->setMinimumHeight(92);
    edit->setPlaceholderText("未取得已验证证据");
    return edit;
}
QTableWidgetItem* item(const QString& text){
    auto* it=new QTableWidgetItem(text);it->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);
    it->setToolTip(text);return it;
}
QString path_key(const QString& path){return QDir::cleanPath(QFileInfo(path).absoluteFilePath());}
}
AiDiagnosisPanel::AiDiagnosisPanel(QWidget* parent):QWidget(parent){
    setObjectName("aiDiagnosisPanel");
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(14,12,14,12);layout->setSpacing(8);
    auto* title=new QLabel("引用式诊断 · 原始证据");
    QFont heading=title->font();heading.setBold(true);title->setFont(heading);layout->addWidget(title);
    auto* subtitle=new QLabel("事实来自原始运行；假设和验证建议不等于根因确认。默认只在本地分析，不修改判定、工程或黄金值。");
    subtitle->setWordWrap(true);layout->addWidget(subtitle);
    projectLabel=new QLabel("未选择工程");projectLabel->setObjectName("aiDiagProject");projectLabel->setWordWrap(true);layout->addWidget(projectLabel);
    auto* formToggle=new QToolButton;flag(formToggle,"aiDiagEvidenceToggle");formToggle->setText("原始证据选择（无默认最近日志）");
    formToggle->setCheckable(true);formToggle->setChecked(true);formToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    formToggle->setArrowType(Qt::DownArrow);layout->addWidget(formToggle);
    manual=new QWidget;auto* form=new QFormLayout(manual);form->setContentsMargins(0,0,0,0);
    auto field=[&](QFormLayout* target,const QString& label,const char* id,const QString& hint){
        auto* edit=new QLineEdit;flag(edit,id);edit->setPlaceholderText(hint);target->addRow(label,edit);return edit;
    };
    log=field(form,"原始日志","aiDiagLog","本地原始日志文件路径");
    run=field(form,"原始运行","aiDiagRun","run_id");
    task=field(form,"原始任务","aiDiagTask","task_id（原始Seed拼写）");
    digest=field(form,"日志 SHA256","aiDiagDigest","原始已捕获的64字符十六进制摘要");
    seq=field(form,"事件序号","aiDiagEventSeq","精确 event_seq 十进制");
    proofMode=new QComboBox;flag(proofMode,"aiDiagProofMode");proofMode->addItem("原场景收据 JSON","receipt");proofMode->addItem("原任务判定目录","task");
    form->addRow("原证据类型",proofMode);proof=field(form,"原始证明","aiDiagProof","原场景收据 JSON 文件");
    taskFields=new QWidget;auto* taskForm=new QFormLayout(taskFields);taskForm->setContentsMargins(0,0,0,0);
    caseName=field(taskForm,"原始用例","aiDiagCase","TC 名称");seed=field(taskForm,"原始 Seed","aiDiagSeed","保留前导零");
    form->addRow(taskFields);taskFields->hide();
    auto* actionsRow=new QHBoxLayout;
    analyzeButton=new QPushButton("分析选中证据");flag(analyzeButton,"aiDiagAnalyze");
    cancel=new QPushButton("取消本地分析");flag(cancel,"aiDiagCancel");
    actionsRow->addWidget(analyzeButton);actionsRow->addWidget(cancel);actionsRow->addStretch();form->addRow(actionsRow);
    layout->addWidget(manual);
    connect(formToggle,&QToolButton::toggled,this,[this,formToggle](bool on){manual->setVisible(on);formToggle->setArrowType(on?Qt::DownArrow:Qt::RightArrow);});
    connect(proofMode,&QComboBox::currentIndexChanged,this,[this]{
        const bool t=proofMode->currentData().toString()=="task";taskFields->setVisible(t);
        proof->setPlaceholderText(t?"原项目 sim/log 中的原任务目录":"原场景收据 JSON 文件");
        if(!updating){selector=nullptr;invalidate("证据选择改变，尚未重新核验。");}
    });
    for(auto* e:{log,run,task,digest,seq,proof,caseName,seed})connect(e,&QLineEdit::textChanged,this,[this]{
        if(!updating){selector=nullptr;invalidate("证据输入已改变，尚未重新核验。");}
    });
    connect(analyzeButton,&QPushButton::clicked,this,[this]{launch();});
    connect(cancel,&QPushButton::clicked,this,[this]{invalidate("已取消本次只读分析。");});
    status=new QLabel("尚未选择或核验原始事件");flag(status,"aiDiagState");status->setWordWrap(true);layout->addWidget(status);
    auto* tabs=resultTabs=new QTabWidget;flag(tabs,"aiDiagResultTabs");
    auto* factual=new QWidget;auto* box=new QVBoxLayout(factual);box->setContentsMargins(8,8,8,8);
    auto* desc=new QLabel("已验证事实 · 每条绑定原日志行与实际事件序号");desc->setWordWrap(true);box->addWidget(desc);
    facts=new QTableWidget(0,4);flag(facts,"aiDiagFacts");
    facts->setHorizontalHeaderLabels({"原事件","真实结果","采样拍 / 时间","原日志引用"});
    facts->setSelectionBehavior(QAbstractItemView::SelectRows);facts->setSelectionMode(QAbstractItemView::SingleSelection);
    facts->setEditTriggers(QAbstractItemView::NoEditTriggers);facts->verticalHeader()->hide();
    facts->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
    facts->horizontalHeader()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
    facts->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Stretch);
    facts->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Stretch);
    facts->setMinimumHeight(120);box->addWidget(facts,2);
    detail=plain("aiDiagFactDetail");detail->setLineWrapMode(QPlainTextEdit::WidgetWidth);box->addWidget(detail,1);
    auto* buttons=new QHBoxLayout;
    locate=new QPushButton("定位所选原事件");flag(locate,"aiDiagLocate");
    stageProjection=new QPushButton("准备隐私审阅请求");flag(stageProjection,"aiDiagStageProjection");
    buttons->addWidget(locate);buttons->addWidget(stageProjection);buttons->addStretch();box->addLayout(buttons);
    tabs->addTab(factual,"已验证事实");
    hypotheses=plain("aiDiagHypotheses");tabs->addTab(hypotheses,"假设 · 未确认");
    suggestions=plain("aiDiagSuggestions");tabs->addTab(suggestions,"验证建议 · 未执行");
    // Explicit fallback for a manually selected original receipt outside
    // the History index. The same existing bounded D04 widget verifies the
    // exact original digest again before permitting any event selection.
    auto* rawPage=new QWidget;auto* rawLayout=new QVBoxLayout(rawPage);
    auto* rawIntro=new QLabel("仅定位已验证引用，加载同一个原始日志。若超出有界明细，不使用其他事件替代。");
    rawIntro->setWordWrap(true);rawLayout->addWidget(rawIntro);
    auto* rawScroll=new QScrollArea;rawScroll->setWidgetResizable(true);rawScroll->setFrameShape(QFrame::NoFrame);
    localEvidence=new EventEvidencePanel;flag(localEvidence,"aiDiagLocalEvidence");localEvidence->setStateHandler([this]{localEvidenceChanged();});
    rawScroll->setWidget(localEvidence);rawLayout->addWidget(rawScroll,1);
    tabs->addTab(rawPage,"原始事件");
    layout->addWidget(tabs,1);connect(facts,&QTableWidget::itemSelectionChanged,this,[this]{selectedFact();});
    connect(locate,&QPushButton::clicked,this,[this]{
        if(!report.is_object()||report.value("state","")!="verified")return;
        const auto row=facts->currentRow();if(row<0||std::size_t(row)>=report.at("facts").size())return;
        const auto fact=report.at("facts").at(std::size_t(row));const auto previous=generation;
        if(navigate&&navigate(fact.at("citation"))){
            if(previous==generation)status->setText("已返回精确原事件。");return;
        }
        if(previous==generation)locateLocal(fact.at("citation"),fact.at("event"));
    });
    connect(stageProjection,&QPushButton::clicked,this,[this]{
        if(projectProjection&&report.is_object()&&report.value("state","")=="verified"){
            projectProjection(report.at("model_projection"));
            status->setText("已准备匿名字段供隐私预览；没有发送任何请求。");
        }
    });
    actions();
}
AiDiagnosisPanel::~AiDiagnosisPanel(){
    if(localEvidence){localEvidence->setStateHandler({});localEvidence->reset();}
    if(process){
        // Read-only CLI has no model or simulator child. Do not post a late
        // callback or leave this panel's root busy ownership after removal.
        process->disconnect(this);process->kill();process->waitForFinished(1000);
    }
    if(ownedBusy&&busyHandler)busyHandler(false);
}
void AiDiagnosisPanel::setProject(QString p){
    if(project==p)return;project=std::move(p);
    projectLabel->setText(project.isEmpty()?"未选择工程":QDir(project).dirName());
    projectLabel->setToolTip(project);projectLabel->setAccessibleDescription(project);
    clearEvidence("工程改变，必须重新选择已捕获的原始证据。");
}
void AiDiagnosisPanel::setCli(QString c){if(cli!=c){cli=std::move(c);invalidate("本地执行工具改变，证据需重新核验。");}}
void AiDiagnosisPanel::setBusy(bool b){rootBusy=b;actions();}
void AiDiagnosisPanel::setReadyHandler(std::function<bool()> h){ready=std::move(h);actions();}
void AiDiagnosisPanel::setBusyHandler(std::function<void(bool)> h){busyHandler=std::move(h);}
void AiDiagnosisPanel::setNavigateHandler(std::function<bool(const J&)> h){navigate=std::move(h);actions();}
void AiDiagnosisPanel::setProjectionHandler(std::function<void(const J&)> h){projectProjection=std::move(h);actions();}
void AiDiagnosisPanel::setEvidence(const DiagnosisSelection& s){
    if(project.isEmpty()||s.project.isEmpty()||path_key(project)!=path_key(s.project)){clearEvidence("原事件所属工程不匹配。");return;}
    invalidate("已选择原始事件，等待本地核验。");
    updating=true;selector=s.selector;
    log->setText(s.log);run->setText(s.run);task->setText(s.task);digest->setText(s.expectedDigest);
    seq->setText(value(selector,"event_seq"));
    proofMode->setCurrentIndex(s.receipt.isEmpty()?1:0);
    proof->setText(s.receipt.isEmpty()?s.proofDir:s.receipt);
    caseName->setText(s.caseName);seed->setText(s.seed);updating=false;actions();
}
void AiDiagnosisPanel::clearEvidence(QString reason){
    invalidate(reason.isEmpty()?"没有可用的原始证据选择。":reason);
    updating=true;for(auto* edit:{log,run,task,digest,seq,proof,caseName,seed})edit->clear();
    selector=nullptr;updating=false;actions();
}
void AiDiagnosisPanel::invalidate(const QString& reason){
    ++generation;
    if(process)process->kill();
    localLocator=nullptr;localDeep=false;
    if(localEvidence)localEvidence->reset();
    if(resultTabs)resultTabs->setCurrentIndex(0);
    report=nullptr;facts->setRowCount(0);detail->clear();hypotheses->clear();suggestions->clear();
    status->setText(reason);actions();
}
void AiDiagnosisPanel::actions(){
    const bool free=!process&&!rootBusy;
    const bool valid=!project.isEmpty()&&QFileInfo(cli).isAbsolute()&&QFileInfo(cli).isFile()&&QFileInfo(cli).isExecutable()&&
        !log->text().trimmed().isEmpty()&&!run->text().trimmed().isEmpty()&&!task->text().trimmed().isEmpty()&&
        !digest->text().trimmed().isEmpty()&&!seq->text().trimmed().isEmpty()&&!proof->text().trimmed().isEmpty()&&
        (proofMode->currentIndex()==0||(!caseName->text().trimmed().isEmpty()&&!seed->text().trimmed().isEmpty()));
    analyzeButton->setEnabled(free&&valid&&(!ready||ready()));cancel->setEnabled(process!=nullptr);
    for(auto* edit:{log,run,task,digest,seq,proof,caseName,seed})edit->setEnabled(free);
    proofMode->setEnabled(free);
    const bool current=free&&report.is_object()&&report.value("state","")=="verified"&&(!ready||ready());
    locate->setEnabled(current&&facts->currentRow()>=0);
    stageProjection->setEnabled(current&&projectProjection);
}
void AiDiagnosisPanel::launch(){
    if(process||rootBusy||project.isEmpty()||(ready&&!ready()))return;
    localLocator=nullptr;localDeep=false;localEvidence->reset();resultTabs->setCurrentIndex(0);
    report=nullptr;facts->setRowCount(0);detail->clear();hypotheses->clear();suggestions->clear();
    const auto token=++generation;
    auto* job=new QProcess(this);process=job;
    QStringList args={"ai","diagnose",project,"--log",log->text().trimmed(),"--run",run->text().trimmed(),
                      "--task",task->text().trimmed(),"--log-sha256",digest->text().trimmed(),"--event-seq",seq->text().trimmed()};
    if(proofMode->currentIndex()==0)args<< "--receipt"<<proof->text().trimmed();
    else args<<"--proof-dir"<<proof->text().trimmed()<<"--case"<<caseName->text().trimmed()<<"--seed"<<seed->text().trimmed();
    if(selector.is_object()){
        auto* temp=new QTemporaryFile(job);
        auto raw=QByteArray::fromStdString(selector.dump());
        if(!temp->open()||temp->write(raw)!=raw.size()||!temp->flush()){
            process=nullptr;job->deleteLater();status->setText("无法保存精确事件选择以供只读核验。");actions();return;
        }
        const auto p=temp->fileName();temp->close();args<<"--selector"<<p;
    }
    output.clear();error.clear();overflow=false;
    const auto pull=[this,job]{
        if(process!=job)return;
        auto bytes=job->readAllStandardOutput();
        if(bytes.size()>max_output-output.size()){overflow=true;job->kill();}
        else output.append(bytes);
        auto err=job->readAllStandardError();if(error.size()<max_error)error.append(err.left(max_error-error.size()));
    };
    connect(job,&QProcess::readyReadStandardOutput,this,pull);
    connect(job,&QProcess::readyReadStandardError,this,pull);
    connect(job,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this,job,token,pull](int code,QProcess::ExitStatus e){
        pull();finish(job,token,code,e==QProcess::NormalExit);
    });
    connect(job,&QProcess::errorOccurred,this,[this,job,token](QProcess::ProcessError e){
        if(e==QProcess::FailedToStart)finish(job,token,-1,false);
    });
    job->setWorkingDirectory(project);job->setProgram(cli);job->setArguments(args);
    ownedBusy=true;if(busyHandler)busyHandler(true);
    status->setText("正在本地核验原始日志、原运行收据及选中事件…");actions();job->start();
}
void AiDiagnosisPanel::finish(QProcess* job,quint64 token,int code,bool normal){
    if(process!=job)return;
    process=nullptr;job->deleteLater();
    if(ownedBusy){ownedBusy=false;if(busyHandler)busyHandler(false);}
    if(token!=generation){actions();return;}
    if(!normal||overflow){
        status->setText(overflow?"分析结果超过有界限制；不显示任何未经核验事实。":"本地只读分析未完成；没有确认事实。");
        actions();return;
    }
    try{
        auto j=J::parse(output.constBegin(),output.constEnd());
        if(j.at("schema")!="svut.ai.diagnosis.v1"||j.at("formal_signoff")!=false||j.at("read_only")!=true||
           j.at("scope").at("run_id")!=run->text().trimmed().toStdString()||j.at("scope").at("task_id")!=task->text().trimmed().toStdString()||
           j.at("scope").at("raw_sha256")!=digest->text().trimmed().toStdString()||
           (code==0)!=(j.at("state")=="verified"))throw std::invalid_argument("diagnosis context");
        if(j.at("state")!="verified"&&(!j.at("facts").is_array()||!j.at("facts").empty()))throw std::invalid_argument("unverified facts");
        report=std::move(j);render();
    }catch(const std::exception&){report=nullptr;facts->setRowCount(0);detail->clear();hypotheses->clear();suggestions->clear();
        status->setText("本地返回的诊断证据与原选择不一致；不显示确认事实。");}
    actions();
}
void AiDiagnosisPanel::render(){
    if(report.at("state")!="verified"){status->setText("原始证据不可确认："+value(report,"reason","未采集"));return;}
    const auto& scope=report.at("scope");
    status->setText(QString("原始判定：%1 · %2；仅解释已验证事实，不确认根因。").arg(value(scope,"original_audit"),value(scope,"qualification")));
    const auto& rows=report.at("facts");
    if(!rows.is_array()||rows.empty()||rows.size()>64)throw std::invalid_argument("invalid fact list");
    facts->setRowCount(int(rows.size()));
    int current=0;
    for(std::size_t i=0;i<rows.size();i++){
        const auto& f=rows[i],&e=f.at("event"),&c=f.at("citation");
        if(f.at("classification")!="fact")throw std::invalid_argument("unverified fact");
        facts->setItem(int(i),0,item(value(c,"event_seq")+" · "+value(e,"kind")));
        facts->setItem(int(i),1,item(value(e,"result")));
        facts->setItem(int(i),2,item(time(e,"tick")+" / "+time(e,"sim_time_fs")+" fs"));
        facts->setItem(int(i),3,item(value(c,"relative_file")+":"+value(c,"line")));
        if(f.at("id")==report.at("selected_fact_id"))current=int(i);
    }
    auto show=[&](QPlainTextEdit* view,const char* field,const char* classification,const char* state){
        QStringList lines;
        for(const auto& row:report.at(field)){
            if(row.at("classification")!=classification||row.at("status")!=state)throw std::invalid_argument("bad explanation classification");
            lines<<value(row,"text");
            QStringList ids;for(const auto& id:row.at("citation_ids"))ids<<q(id.get<std::string>().substr(0,12));
            lines<<"引用事实："+ids.join("、")<<QString{};
        }
        view->setPlainText(lines.isEmpty()?"没有此类已生成解释。":lines.join("\n"));
    };
    show(hypotheses,"hypotheses","hypothesis","unverified");show(suggestions,"suggestions","suggestion","recommended");
    facts->selectRow(current);selectedFact();
}
void AiDiagnosisPanel::locateLocal(const J& citation,const J& event){
    try{
        localLocator=citation;localDeep=false;
        localLocator["tick"]=event.at("tick");
        // D04 accepts JSON unsigned integers, not Qt's lossy double. Keep
        // decimal strings until this exact uint64 conversion.
        for(const auto key:{"event_seq","epoch","input_seq","beat","tick"}){
            auto& x=localLocator.at(key);
            if(x.is_null())continue;
            const auto raw=x.get<std::string>();
            std::uint64_t n=0;auto r=std::from_chars(raw.data(),raw.data()+raw.size(),n);
            if(raw.empty()||r.ec!=std::errc{}||r.ptr!=raw.data()+raw.size())throw std::invalid_argument("invalid original event key");
            x=n;
        }
        for(const auto key:{"domain","channel"})if(localLocator.at(key).is_null())localLocator[key]="";
        const auto p=QFileInfo(QDir(project).absoluteFilePath(log->text().trimmed())).canonicalFilePath();
        const auto digest=QByteArray::fromHex(value(citation,"raw_sha256").toLatin1());
        if(p.isEmpty()||digest.size()!=32)throw std::invalid_argument("original path/SHA unavailable");
        resultTabs->setCurrentIndex(3);
        status->setText("正在重新绑定同一原始日志的精确事件…");
        // Existing D04 resets its previous state synchronously before it
        // starts a background load. Install the pending locator only after
        // that reset so an old state cannot clear the new request.
        auto pending=std::move(localLocator);localLocator=nullptr;
        localEvidence->load(p,value(citation,"run_id"),value(citation,"task_id"),digest);
        localLocator=std::move(pending);localEvidenceChanged();
    }catch(...){localLocator=nullptr;status->setText("原始引用路径或身份不可定位；没有替代事件。");}
}
void AiDiagnosisPanel::localEvidenceChanged(){
    if(!localLocator.is_object()||!localEvidence)return;
    const auto state=localEvidence->property("eventState").toString();
    if(state=="loading")return;
    if(state!="ready"||!localEvidence->property("eventOriginalVerified").toBool()){
        localLocator=nullptr;status->setText("原始事件快照不可用或未核验；不定位其他事件。");return;
    }
    auto locator=std::move(localLocator);localLocator=nullptr;
    if(localEvidence->selectExactCoverageEvent(locator)){status->setText("已在原始事件页定位精确原记录。");return;}
    // D04's window may centre another first error. Explicitly request only
    // the same verified deep window as the user's locate action, once.
    auto* deep=localEvidence->findChild<QPushButton*>("eventTimelineDeep");
    if(!localDeep&&deep&&deep->isEnabled()){
        localDeep=true;localLocator=std::move(locator);const auto token=generation;
        QTimer::singleShot(0,this,[this,deep,token]{
            if(token==generation&&localLocator.is_object()&&deep->isEnabled()){
                auto pending=std::move(localLocator);localLocator=nullptr;
                deep->click();localLocator=std::move(pending);localEvidenceChanged();
            }
        });
        return;
    }
    status->setText("精确原事件不在同一日志的有界明细中；不以其它事件或最新日志代替。");
}
void AiDiagnosisPanel::selectedFact(){
    const auto row=facts->currentRow();
    if(!report.is_object()||report.value("state","")!="verified"||row<0||std::size_t(row)>=report.at("facts").size()){detail->clear();actions();return;}
    const auto& f=report.at("facts").at(std::size_t(row));
    if(!f.contains("citation")||!f.contains("event"))return;
    const auto& c=f.at("citation");const auto& e=f.at("event");
    QStringList text;
    text<<"事实ID "+value(f,"id")<<"运行 "+value(c,"run_id")<<"任务 "+value(c,"task_id")
        <<"域 "+time(c,"domain")+" / epoch "+time(c,"epoch")+" / 通道 "+time(c,"channel")
        <<"输入序号 "+time(c,"input_seq")+" / beat "+time(c,"beat")+" / 字段 "+time(c,"field")
        <<"原始期望 "+time(e,"expected")<<"原始实际 "+time(e,"actual")<<"原始掩码 "+time(e,"mask")
        <<"原日志 "+value(c,"relative_file")+":"+value(c,"line")
        <<"原日志 SHA256 "+value(c,"raw_sha256")
        <<"原始证明 SHA256 "+value(report.at("scope"),"proof_sha256")
        <<"原始 Seed "+time(report.at("scope"),"seed_raw")
        <<"备注：只解释历史已采集事实，当前 RTL 对应关系不可由本事件确认。";
    detail->setPlainText(text.join("\n"));actions();
}
}
