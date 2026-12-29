#include "gui/coverage_gap_panel.hpp"
#include "gui/trust_hud.hpp"
#include "third_party/json.hpp"
#include <QComboBox>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTemporaryFile>
#include <QVBoxLayout>
#include <memory>
#include <stdexcept>
namespace svut::desktop {
namespace {
using J=nlohmann::json;
QString qstr(const std::string& value){return QString::fromUtf8(value.data(),qsizetype(value.size()));}
QString field(const J& j,const char* name){
    if(!j.contains(name)||j.at(name).is_null())return "—";
    if(j.at(name).is_string())return qstr(j.at(name).get<std::string>());
    return qstr(j.at(name).dump());
}
QLineEdit* line(const char* name,const QString& placeholder={}){
    auto* w=new QLineEdit;w->setObjectName(QString::fromLatin1(name));w->setPlaceholderText(placeholder);return w;
}
QPushButton* button(const QString& text,const char* name){
    auto* b=new QPushButton(text);b->setObjectName(QString::fromLatin1(name));b->setAutoDefault(false);return b;
}
}
class CoverageGapPanel::Impl {
public:
    CoverageGapPanel* owner;
    QString project,cli,log,run,task,rawSeed,bundle;
    QByteArray digest;
    QStringList proof;
    std::function<bool()> ready;
    std::function<void(bool)> busyHandler;
    QComboBox *mode,*bin,*column,*metric;
    QLineEdit *seed,*constraint,*snapshot,*source,*instance,*point,*anchor,*hypothesis,*destination,*actualReceipt,*simulator;
    QGroupBox *functionalGroup,*codeGroup;
    QLabel *scope,*status,*applied;
    QPlainTextEdit* review;
    QPushButton *preview,*apply,*verify,*execute;
    QProcess* process=nullptr;
    std::shared_ptr<QTemporaryFile> staged;
    QByteArray stdoutData,stderrData;
    J draft;
    quint64 generation=0;
    bool changing=false;
    enum class Action { Preview,Apply,Verify,Run };
    explicit Impl(CoverageGapPanel* w):owner(w){
       auto outer=new QVBoxLayout(w);outer->setContentsMargins(0,0,0,0);
       auto scroll=new QScrollArea;scroll->setObjectName("coverageGapScroll");scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
       auto content=new QWidget;auto layout=new QVBoxLayout(content);layout->setContentsMargins(8,8,8,8);
       auto title=new QLabel("覆盖缺口 → 定向草稿 → 实际命中");title->setObjectName("coverageGapTitle");layout->addWidget(title);
       scope=new QLabel("先选定原始运行或代码覆盖点。草稿不是覆盖结果。");scope->setWordWrap(true);scope->setObjectName("coverageGapScope");layout->addWidget(scope);
       auto mainForm=new QFormLayout;
       mode=new QComboBox;mode->setObjectName("coverageGapMode");mode->addItems({"功能覆盖缺口","RTL 代码缺口"});mainForm->addRow("来源",mode);
       seed=line("coverageGapSeed","目标场景 seed（原整数文本）");mainForm->addRow("目标 seed",seed);
       layout->addLayout(mainForm);
       functionalGroup=new QGroupBox("原始功能覆盖目标");auto f=new QFormLayout(functionalGroup);
       bin=new QComboBox;bin->setObjectName("coverageGapBin");f->addRow("覆盖点",bin);
       column=new QComboBox;column->setObjectName("coverageGapColumn");column->addItem("已验证","verified");column->addItem("已激励","stimulated");f->addRow("目标列",column);
       constraint=line("coverageGapConstraints","可选：附加精确输入约束 JSON");f->addRow("约束",choose(constraint,false));
       layout->addWidget(functionalGroup);
       codeGroup=new QGroupBox("原始实际代码覆盖点和输入假设");auto c=new QFormLayout(codeGroup);
       snapshot=line("coverageGapCodeSnapshot","原 C05 snapshot.json");source=line("coverageGapCodeSource","source ID");
       instance=line("coverageGapCodeInstance","精确实例");point=line("coverageGapCodePoint","point ID");anchor=line("coverageGapCodeLine","实际 anchor 行号");
       metric=new QComboBox;metric->setObjectName("coverageGapCodeMetric");metric->addItems({"line","branch","toggle","fsm"});
       hypothesis=line("coverageGapHypothesis","明确审阅的输入假设 JSON");
       c->addRow("覆盖快照",choose(snapshot,false));c->addRow("源 ID",source);c->addRow("实例",instance);c->addRow("指标",metric);c->addRow("点 ID",point);c->addRow("原始行",anchor);
       c->addRow("输入假设",choose(hypothesis,false));layout->addWidget(codeGroup);codeGroup->hide();
       auto actions=new QHBoxLayout;
       preview=button("预览定向草稿","coverageGapPreview");actions->addWidget(preview);actions->addStretch();layout->addLayout(actions);
       status=new QLabel("没有已审阅草稿");status->setWordWrap(true);status->setObjectName("coverageGapStatus");layout->addWidget(status);
       review=new QPlainTextEdit;review->setReadOnly(true);review->setObjectName("coverageGapReview");review->setMinimumHeight(180);layout->addWidget(review,1);
       auto pub=new QFormLayout;destination=line("coverageGapDestination","新场景目录，不能覆盖原工程");pub->addRow("草稿保存位置",choose(destination,true));
       apply=button("确认应用当前草稿（新目录）","coverageGapApply");pub->addRow(apply);
       applied=new QLabel;applied->setWordWrap(true);applied->setObjectName("coverageGapApplied");pub->addRow("已应用",applied);
       simulator=line("coverageGapSimulator","可选：实际外部仿真器（默认使用工程已验证构建）");
       pub->addRow("实际运行工具",choose(simulator,false));
       execute=button("执行实际定向场景","coverageGapRun");pub->addRow(execute);
       actualReceipt=line("coverageGapActualReceipt","实际运行 receipt.json 或新 C05 snapshot.json");pub->addRow("实际证据",choose(actualReceipt,false));
       verify=button("核验实际命中（不改变历史）","coverageGapVerify");pub->addRow(verify);
       layout->addLayout(pub);auto note=new QLabel("不满足条件、未运行、未验证或未达最小命中时保持缺口打开。代码缺口只认同一 companion 的实际 C05 捕获。");
       note->setWordWrap(true);layout->addWidget(note);
       layout->addStretch();scroll->setWidget(content);outer->addWidget(scroll);
       QObject::connect(mode,&QComboBox::currentIndexChanged,owner,[this]{functionalGroup->setVisible(mode->currentIndex()==0);codeGroup->setVisible(mode->currentIndex()!=0);invalidate();});
       for(auto* a:{bin,column,metric})QObject::connect(a,&QComboBox::currentIndexChanged,owner,[this]{invalidate();});
       for(auto* a:{seed,constraint,snapshot,source,instance,point,anchor,hypothesis})QObject::connect(a,&QLineEdit::textChanged,owner,[this]{invalidate();});
       for(auto* a:{destination,actualReceipt,simulator})QObject::connect(a,&QLineEdit::textChanged,owner,[this]{update();});
       QObject::connect(preview,&QPushButton::clicked,owner,[this]{doPreview();});
       QObject::connect(apply,&QPushButton::clicked,owner,[this]{doApply();});
       QObject::connect(verify,&QPushButton::clicked,owner,[this]{doVerify();});
       QObject::connect(execute,&QPushButton::clicked,owner,[this]{doRun();});update();
    }
    ~Impl(){if(process){process->disconnect(owner);if(process->state()!=QProcess::NotRunning)process->kill();process->deleteLater();}}
    QWidget* choose(QLineEdit* target,bool directory){
       auto w=new QWidget;auto l=new QHBoxLayout(w);l->setContentsMargins(0,0,0,0);l->addWidget(target,1);
       auto b=button("浏览…","coverageGapBrowse");l->addWidget(b);
       QObject::connect(b,&QPushButton::clicked,owner,[this,target,directory]{
          QString path;
          if(directory){
             const auto parent=QFileDialog::getExistingDirectory(owner,"选择新目录的上级目录",project);
             if(!parent.isEmpty())path=QDir(parent).filePath("coverage-gap");
          }else path=QFileDialog::getOpenFileName(owner,"选择文件",project);
          if(!path.isEmpty())target->setText(path);
       });return w;
    }
    bool ownerReady()const{return !ready||ready();}
    bool idle()const{return !process&&!project.isEmpty()&&!cli.isEmpty()&&ownerReady();}
    void update(){
       auto can=idle();bool functional=mode->currentIndex()==0;
       preview->setEnabled(can&&!seed->text().isEmpty()&&(functional?(!log.isEmpty()&&!run.isEmpty()&&!task.isEmpty()&&!digest.isEmpty()&&!proof.isEmpty()&&bin->currentIndex()>=0&&column->currentIndex()>=0):
         (!snapshot->text().isEmpty()&&!source->text().isEmpty()&&!instance->text().isEmpty()&&!point->text().isEmpty()&&!anchor->text().isEmpty())));
       apply->setEnabled(can&&draft.is_object()&&draft.value("status",std::string{})=="READY"&&!destination->text().isEmpty());
       execute->setEnabled(can&&!bundle.isEmpty()&&functional);
       verify->setEnabled(can&&!bundle.isEmpty()&&!actualReceipt->text().isEmpty());
    }
    void invalidate(){
       if(changing)return;++generation;draft=nullptr;bundle.clear();applied->clear();review->clear();
       status->setText("输入已变化；需重新预览，不计为覆盖命中。");update();
    }
    void bindProject(QString p,QString executable){
       if(project==p&&cli==executable){update();return;}
       changing=true;project=std::move(p);cli=std::move(executable);log.clear();run.clear();task.clear();digest.clear();proof.clear();
       bin->clear();
       try{
          QFile file(QDir(project).filePath("svut.project.json"));if(file.open(QIODevice::ReadOnly)&&file.size()<8*1024*1024){
             auto d=J::parse(file.readAll().toStdString());auto ext=d.at("extensions");
             if(ext.contains("scenario_coverage"))for(const auto& p:ext.at("scenario_coverage").at("points"))
               if(p.at("disposition")=="normal")bin->addItem(field(p,"id"),field(p,"id"));
          }
       }catch(...){}
       seed->clear();actualReceipt->clear();simulator->clear();destination->clear();scope->setText("当前工程："+project);
       changing=false;invalidate();
    }
    void setContext(QString p,QString executable,QString raw,QString r,QString t,QByteArray sha,QStringList args,QString s){
       bindProject(p,executable);
       if(log==raw&&run==r&&task==t&&digest==sha&&proof==args&&rawSeed==s){update();return;}
       changing=true;log=std::move(raw);run=std::move(r);task=std::move(t);digest=std::move(sha);proof=std::move(args);rawSeed=std::move(s);
       seed->setText(rawSeed);scope->setText("原任务："+task+"  ·  "+run+"\n原 SHA256："+QString::fromLatin1(digest));
       changing=false;invalidate();
    }
    void showResult(const J& j){
       QString s="状态："+field(j,"status");
       if(j.contains("gap_state"))s+="  ·  缺口："+field(j,"gap_state");
       if(j.contains("reason"))s+="\n"+field(j,"reason");
       if(j.contains("actual_hits"))s+="\n实际命中："+field(j,"actual_hits")+"（不改变原终判）";
       status->setText(s);
       QString text;
       if(j.contains("source_ref")&&!j.at("source_ref").is_null())text+="来源 / 精确身份\n"+qstr(j.at("source_ref").dump(2, ' ',false))+"\n\n";
       if(j.contains("conflicts")&&!j.at("conflicts").empty())text+="冲突 / 限制\n"+qstr(j.at("conflicts").dump(2, ' ',false))+"\n\n";
       if(j.contains("source")&&!j.at("source").is_null()&&!j.at("source").get<std::string>().empty())text+="候选 S13\n"+field(j,"source")+"\n\n";
       if(j.contains("diff")&&!j.at("diff").is_null())text+="差异（待确认）\n"+field(j,"diff")+"\n\n";
       if(j.contains("first")&&!j.at("first").is_null())text+="首个真实命中\n"+qstr(j.at("first").dump(2,' ',false));
       if(text.isEmpty())text=qstr(j.dump(2,' ',false));review->setPlainText(text);
    }
    void start(Action action,QStringList args,std::shared_ptr<QTemporaryFile> file={}){
       if(!idle()){status->setText("工程忙或不可操作，未执行。");return;}
       staged=std::move(file);stdoutData.clear();stderrData.clear();auto* proc=new QProcess(owner);process=proc;
       proc->setProcessEnvironment(studioRunEnvironment());proc->setWorkingDirectory(project);proc->setProgram(cli);proc->setArguments(args);
       const auto token=generation;
       status->setText(action==Action::Run?"实际定向场景正在运行…":"读取比较证据…");if(busyHandler)busyHandler(true);update();
       QObject::connect(proc,&QProcess::readyReadStandardOutput,owner,[this,proc]{stdoutData+=proc->readAllStandardOutput();if(stdoutData.size()>64*1024*1024)proc->kill();});
       QObject::connect(proc,&QProcess::readyReadStandardError,owner,[this,proc]{stderrData+=proc->readAllStandardError();if(stderrData.size()>8*1024*1024)proc->kill();});
       auto finish=[this,proc,action,token](int code){
          if(process!=proc)return;
          stdoutData+=proc->readAllStandardOutput();stderrData+=proc->readAllStandardError();process=nullptr;proc->deleteLater();staged.reset();
          if(busyHandler)busyHandler(false);
          if(token!=generation){update();return;}
          try{
             auto j=J::parse(stdoutData.toStdString());
             if(action==Action::Preview){draft=code==0&&j.value("status",std::string{})=="READY"?j:J{};showResult(j);}
             else if(action==Action::Apply&&code==0&&j.at("status")=="APPLIED"){
                bundle=field(j,"bundle");applied->setText(bundle+"（未运行/未关闭）");showResult(j);
             }else if(action==Action::Run){
                // A failed real run can still carry useful actual receipt.
                showResult(j);status->setText("实际运行已结束；原始判定 "+(j.contains("raw_audit")?field(j.at("raw_audit"),"verdict"):QString("未核验"))+"。请独立核验目标是否命中。");
             }else showResult(j);
          }catch(...){status->setText("未获得有效证据："+QString::fromUtf8(stderrData.left(2000)));if(action==Action::Preview)draft=nullptr;}
          update();
       };
       QObject::connect(proc,&QProcess::finished,owner,[finish](int code,QProcess::ExitStatus){finish(code);});
       QObject::connect(proc,&QProcess::errorOccurred,owner,[finish](QProcess::ProcessError err){if(err==QProcess::FailedToStart)finish(-1);});
       proc->start();
    }
    void doPreview(){
       draft=nullptr;bundle.clear();applied->clear();
       QStringList a={"coverage","gap",mode->currentIndex()==0?"preview":"code-preview",project};
       if(mode->currentIndex()==0){
          a<< "--log"<<log<<"--run"<<run<<"--task"<<task<<"--log-sha256"<<QString::fromLatin1(digest);
          for(int i=0;i<proof.size();++i)a<<(proof[i]=="--seed"?QString("--original-seed"):proof[i]);
          a<<"--bin"<<bin->currentData().toString()<<"--column"<<column->currentData().toString();
          if(!constraint->text().isEmpty())a<<"--constraints"<<constraint->text();
       }else{
          a<<"--snapshot"<<snapshot->text()<<"--source"<<source->text()<<"--instance"<<instance->text()<<"--metric"<<metric->currentText()<<"--point"<<point->text()<<"--line"<<anchor->text();
          if(!hypothesis->text().isEmpty())a<<"--hypothesis"<<hypothesis->text();
       }
       a<<"--seed"<<seed->text();start(Action::Preview,a);
    }
    void doApply(){
       if(!draft.is_object()||draft.value("status",std::string{})!="READY")return;
       if(QFileInfo::exists(destination->text())){status->setText("目的目录已存在；不会覆盖");return;}
       auto t=std::make_shared<QTemporaryFile>();auto bytes=QByteArray::fromStdString(draft.dump(2)+"\n");
       if(!t->open()||t->write(bytes)!=bytes.size()||!t->flush()){status->setText("无法保存本次审阅副本");return;}
       t->close();start(Action::Apply,{"coverage","gap","apply",project,t->fileName(),"--accept",field(draft,"review_digest"),"--output",destination->text()},t);
    }
    void doRun(){
       const auto receipt=QDir(bundle).filePath("actual-gap-run.json");
       if(QFileInfo::exists(receipt)){status->setText("已有实际运行记录，不覆盖。可直接核验。");actualReceipt->setText(receipt);return;}
       actualReceipt->setText(receipt);
       QStringList a={"scenario","run",project,bundle,"--audit",receipt};
       if(!simulator->text().isEmpty())a<<"--sim"<<simulator->text();
       start(Action::Run,a);
    }
    void doVerify(){start(Action::Verify,{"coverage","gap","verify",project,bundle,mode->currentIndex()==0?"--receipt":"--code-snapshot",actualReceipt->text()});}
};
CoverageGapPanel::CoverageGapPanel(QWidget* parent):QWidget(parent),d(new Impl(this)){setObjectName("coverageGapPanel");}
CoverageGapPanel::~CoverageGapPanel(){delete d;}
void CoverageGapPanel::setProject(const QString& project,const QString& cli){d->bindProject(project,cli);}
void CoverageGapPanel::setContext(const QString& project,const QString& cli,const QString& raw,const QString& run,const QString& task,const QByteArray& sha,const QStringList& proof,const QString& seed){d->setContext(project,cli,raw,run,task,sha,proof,seed);}
void CoverageGapPanel::setSelectedBin(const QString& id,const QString& column){
    d->mode->setCurrentIndex(0);auto a=d->bin->findData(id),b=d->column->findData(column);
    // Do not silently fall back to a different normal bin or column
    // when the source C02 row is excluded, missing or no longer valid.
    d->bin->setCurrentIndex(a);d->column->setCurrentIndex(b);
    if(a<0||b<0){d->invalidate();d->status->setText("选中的覆盖目标不适用或已不存在；请选择正常、明确的覆盖点及目标列。");}
}
void CoverageGapPanel::setCodeContext(const QString& snapshot,const QString& source,const QString& instance,const QString& metric,const QString& point,unsigned line){
    d->changing=true;d->mode->setCurrentIndex(1);d->snapshot->setText(snapshot);d->source->setText(source);d->instance->setText(instance);
    d->metric->setCurrentText(metric);d->point->setText(point);d->anchor->setText(QString::number(line));d->changing=false;d->invalidate();
}
bool CoverageGapPanel::adoptReviewedDraft(const J& reviewed){
    // A failed or stale handoff must not retain an unrelated previous
    // ready draft. C03 apply also re-runs the original exact verification.
    if(!d->idle())return false;
    d->invalidate();
    try {
        if(reviewed.at("schema")!="svut.coverage.gap.draft.v1"||reviewed.at("status")!="READY"||
           reviewed.at("gap_state")!="OPEN"||reviewed.at("formal_signoff")!=false||
           QFileInfo(field(reviewed,"project")).canonicalFilePath()!=QFileInfo(d->project).canonicalFilePath())
            throw std::runtime_error("当前工程的 READY 原始 C03 草案无效");
        auto material=reviewed;material.erase("review_digest");
        const auto digest=QCryptographicHash::hash(QByteArray::fromStdString(material.dump()),QCryptographicHash::Sha256).toHex();
        if(QString::fromLatin1(digest)!=field(reviewed,"review_digest"))throw std::runtime_error("草案审阅摘要不匹配");
        QFile source(QDir(d->project).filePath("svut.project.json"));
        if(!source.open(QIODevice::ReadOnly)||source.size()>16*1024*1024)throw std::runtime_error("当前工程 IR 不可读");
        const auto raw=source.readAll();auto doc=J::parse(raw.toStdString());
        if(QString::fromLatin1(QCryptographicHash::hash(raw,QCryptographicHash::Sha256).toHex())!=field(reviewed,"ir_sha256")||
           doc.at("project_id")!=reviewed.at("project_id")||doc.at("dut").at("compile_identity")!=reviewed.at("compile_identity"))
            throw std::runtime_error("当前 IR 已变化，需要重新核验");
        const auto& request=reviewed.at("request");const auto& ref=reviewed.at("source_ref");
        const bool functional=request.at("kind")=="functional";
        if(request.at("kind")!=ref.at("kind")||request.at("seed")!=reviewed.at("seed")||
            (!functional&&request.at("kind")!="code"))throw std::runtime_error("草案目标或原始种子不同");
        d->changing=true;
        d->destination->clear();d->actualReceipt->clear();d->simulator->clear();d->applied->clear();d->bundle.clear();
        d->rawSeed=field(request,"seed");d->seed->setText(d->rawSeed);d->constraint->clear();d->hypothesis->clear();
        d->mode->setCurrentIndex(functional?0:1);
        if(functional){
            if(request.at("bin")!=ref.at("bin_id")||request.at("column")!=ref.at("column")||
               request.at("run")!=ref.at("run_id")||request.at("task")!=ref.at("task_id")||
               request.at("log_sha256")!=ref.at("raw_sha256"))throw std::runtime_error("C03 原始功能覆盖引用不同");
            int a=d->bin->findData(field(request,"bin")),b=d->column->findData(field(request,"column"));
            if(a<0||b<0)throw std::runtime_error("当前覆盖点或目标列不适用");
            d->bin->setCurrentIndex(a);d->column->setCurrentIndex(b);
            d->log=field(request,"log");d->run=field(request,"run");d->task=field(request,"task");
            d->digest=field(request,"log_sha256").toLatin1();d->proof.clear();
            if(request.contains("receipt"))d->proof=QStringList{"--receipt",field(request,"receipt")};
            else if(request.contains("proof_dir"))d->proof=QStringList{"--proof-dir",field(request,"proof_dir"),
                "--case",field(request,"case"),"--original-seed",field(request,"original_seed")};
            else throw std::runtime_error("缺少原始运行证明");
            if(request.contains("constraints"))d->constraint->setText(field(request,"constraints"));
            d->scope->setText("M04 明确移交 · 原任务："+d->task+" · "+d->run+"\n原 SHA256："+QString::fromLatin1(d->digest));
        }else{
            for(auto k:{"source_id","instance","metric","point_id","line"})if(request.at(k)!=ref.at(k))
                throw std::runtime_error("C03 原始代码覆盖点身份不同");
            int m=d->metric->findText(field(request,"metric"));if(m<0)throw std::runtime_error("无效当前代码覆盖指标");
            d->snapshot->setText(field(request,"snapshot"));d->source->setText(field(request,"source_id"));
            d->instance->setText(field(request,"instance"));d->metric->setCurrentIndex(m);d->point->setText(field(request,"point_id"));
            d->anchor->setText(field(request,"line"));if(request.contains("hypothesis"))d->hypothesis->setText(field(request,"hypothesis"));
            d->scope->setText("M04 明确移交 · 当前物理点："+field(request,"point_id")+" · "+field(request,"instance"));
        }
        d->changing=false;++d->generation;d->draft=reviewed;
        d->showResult(reviewed);d->review->appendPlainText("\n审阅摘要："+field(reviewed,"review_digest")+"\n仅移交，未应用或执行。");
        d->status->setText(d->status->text()+"\n下一步：向下滚动查看草稿保存位置，明确选择新目录后确认应用。");
        d->update();return true;
    }catch(const std::exception& e){
        d->changing=false;d->invalidate();d->status->setText("移交拒绝："+QString::fromUtf8(e.what()));return false;
    }
}
void CoverageGapPanel::setReady(std::function<bool()> callback){d->ready=std::move(callback);d->update();}
void CoverageGapPanel::setBusyHandler(std::function<void(bool)> callback){d->busyHandler=std::move(callback);}
}
