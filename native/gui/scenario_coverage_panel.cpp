#include "gui/scenario_coverage_panel.hpp"
#include "gui/trust_hud.hpp"
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSet>
#include <QTableWidget>
#include <QTemporaryFile>
#include <QTextCursor>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <array>
#include <memory>
#include <optional>
#include <stdexcept>
#include <set>
namespace svut::desktop {
namespace {
using J=nlohmann::json;
QString q(const std::string& s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
std::string s(const QString& t){return t.toUtf8().toStdString();}
QString txt(const J& j,const char* field,const QString& fallback={}){auto it=j.find(field);return it!=j.end()&&it->is_string()?q(it->get<std::string>()):fallback;}
QString number(const J& j){return j.is_number_unsigned()?QString::number(j.get<qulonglong>()):QString("未采集");}
QString shortText(QString x,qsizetype max=1800){if(x.size()>max)x=x.left(max)+"…";return x;}
bool digest(const QString& d){return d.size()==64&&QRegularExpression("^[0-9a-f]{64}$").match(d).hasMatch();}
QLabel* label(const QString& text={},const char* id=nullptr){auto l=new QLabel(text);l->setTextFormat(Qt::PlainText);l->setWordWrap(true);l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Maximum);l->setTextInteractionFlags(Qt::TextSelectableByMouse);if(id)l->setObjectName(id);return l;}
QPushButton* button(const QString& text,const char* id){auto b=new QPushButton(text);b->setObjectName(id);return b;}
QTableWidgetItem* item(const QString& text,const QString& tip={},const QString& id={}){auto i=new QTableWidgetItem(text);i->setToolTip(tip.isEmpty()?text:tip);if(!id.isEmpty())i->setData(Qt::UserRole,id);return i;}
QTableWidgetItem* numeric(const QString& text,const QString& tip={}){
    auto* i=item(text,tip);i->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));i->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);return i;
}
void style(QTableWidget* t,const char* id,const QStringList& columns){
    t->setObjectName(id);t->setColumnCount(columns.size());t->setHorizontalHeaderLabels(columns);
    t->verticalHeader()->hide();t->setEditTriggers(QAbstractItemView::NoEditTriggers);t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);t->setAlternatingRowColors(true);t->setWordWrap(false);
    t->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);t->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    t->verticalHeader()->setDefaultSectionSize(26);t->horizontalHeader()->setStretchLastSection(true);t->setMinimumHeight(95);
}
struct CountRow{const char* name,*label,*unit,*rate;};
constexpr std::array rows{
    CountRow{"generated","生成 / 定制","input_transaction",nullptr},
    CountRow{"driven","物理驱动","input_transaction",nullptr},
    CountRow{"accepted","物理接受","input_transaction","accepted_per_driven"},
    CountRow{"offer_aborted","未接受撤销","input_transaction",nullptr},
    CountRow{"accepted_cancelled","接受后取消","input_transaction",nullptr},
    CountRow{"compared_transactions","完整比较","input_transaction","compared_per_accepted"},
    CountRow{"matched_transactions","完整比较且全匹配","input_transaction",nullptr},
    CountRow{"planned_outputs","计划输出","output_beat",nullptr},
    CountRow{"completed_outputs","实际输出完成","output_beat","completed_per_planned"},
    CountRow{"required","REQUIRED 应查","field_obligation",nullptr},
    CountRow{"checked","CHECKED 已查","field_obligation","checked_per_required"},
    CountRow{"missed","MISSED 漏查","field_obligation",nullptr},
    CountRow{"unknown","UNKNOWN 未知位","field_obligation",nullptr},
    CountRow{"diff","DIFF 不匹配","field_obligation",nullptr},
    CountRow{"waived","WAIVED 豁免","field_obligation",nullptr},
    CountRow{"unreached","UNREACHED 未触达","field_obligation",nullptr},
};
QString unit(const QString& key){if(key=="input_transaction")return "输入事务";if(key=="output_beat")return "输出拍";if(key=="field_obligation")return "字段义务";return key.isEmpty()?"未声明单位":key;}
QString disposition(const QString& key){if(key=="ignore")return "忽略";if(key=="illegal")return "非法";if(key=="waiver"||key=="waived")return "豁免";if(key=="normal"||key=="required"||key=="cover")return "常规";return key.isEmpty()?"未声明":key;}
QString hitText(const J& j,const QString& policy){
    if(!j.is_object()||!j.contains("hits")||!j.at("hits").is_number_unsigned())return "未采集";
    auto count=number(j.at("hits"));
    if(policy=="illegal")return count+(j.at("hits")==0?" · 非法未命中":" · 非法命中");
    if(policy=="ignore")return count+" · 已忽略";
    if(policy=="waiver"||policy=="waived")return count+" · 已豁免";
    auto covered=j.value("covered",J{});return count+(covered.is_boolean()?(covered.get<bool>()?" · 达标":" · 未达标"):" · 未判定");
}
QString qualification(const QString& key){
    if(key=="diagnostic_only")return "仅诊断（非正式签核）";
    if(key=="original_task_digest_verified")return "原任务摘要已核验（派生统计非签核）";
    if(key=="scenario_receipt_limited")return "场景回执已核验（受限验证）";
    return key.isEmpty()?"资格未核验":key;
}
QString stateLabel(const QString& key){if(key=="complete")return "采集完整";if(key=="invalid")return "证据无效";if(key=="unavailable")return "未采集";if(key=="partial")return "部分证据";return "状态未声明";}
QString rateText(const J& r,const QString& expectedUnit){
    const auto state=txt(r,"state"),actual=txt(r,"unit");
    if(actual!=expectedUnit)return "未采集 · 单位不一致";
    if(state=="not_reached")return "未触达（0 分母）";
    if(state!="available"||!r.contains("value")||!r.at("value").is_number()||!r.contains("numerator")||!r.contains("denominator")||!r.at("numerator").is_number_unsigned()||!r.at("denominator").is_number_unsigned()||r.at("denominator")==0)return "未采集";
    return number(r.at("numerator"))+" / "+number(r.at("denominator"))+" · "+QString::number(r.at("value").get<double>()*100,'f',1)+"%";
}
QString sourceLabel(const J& j){
    if(!j.is_object())return "无首次命中";
    QStringList f;for(auto key:{"run_id","task_id","domain","channel","epoch","input_seq","event_seq","tick"}){
        const auto it=j.find(key);if(it==j.end()||it->is_null())continue;
        f<<QString::fromLatin1(key)+"="+(it->is_string()?q(it->get<std::string>()):number(*it));
    }
    return f.isEmpty()?"原始索引未采集":f.join(" · ");
}
bool proofFlags(const QStringList& a){
    if(a.isEmpty())return true;
    if(a.size()==2)return a[0]=="--receipt"&&!a[1].isEmpty();
    if(a.size()!=6)return false;
    QSet<QString> seen;
    for(int i=0;i<a.size();i+=2){if(!QStringList{"--proof-dir","--case","--seed"}.contains(a[i])||a[i+1].isEmpty()||seen.contains(a[i]))return false;seen.insert(a[i]);}
    return true;
}
}
class ScenarioCoveragePanel::Impl {
public:
    using Callback=std::function<void(const J&)>;
    enum class Action {Analysis,Preview,Apply};
    struct Scope{QString log,run,task,sha,seed;QStringList proof;bool operator==(const Scope&)const=default;};
    ScenarioCoveragePanel* owner;
    QWidget *funnelPane,*pointPane,*planPane,*pointResults;
    QLabel *identity=label({},"coverageIdentity"),*pointIdentity=label({},"coveragePointIdentity"),*status=label({},"coverageStatus"),*pointStatus=label({},"coveragePointStatus"),*detail=label({},"coveragePointDetail"),*reason=label({},"coverageCountDetail"),*weightStatus=label({},"coverageWeightStatus"),*planStatus=label({},"coveragePlanStatus");
    QTableWidget* funnel=new QTableWidget,*bins=new QTableWidget;
    QPlainTextEdit *weights=new QPlainTextEdit,*plan=new QPlainTextEdit,*review=new QPlainTextEdit;
    QToolButton *weightToggle=new QToolButton,*planToggle=new QToolButton;
    QPushButton *analyze=button("分析选中任务","coverageAnalyze"),*analyzePoints=button("分析选中任务","coverageAnalyzePoints"),
        *jumpStim=button("定位首次激励","coverageJumpStimulated"),*jumpVerify=button("定位首次验证","coverageJumpVerified"),
        *importPlan=button("载入 JSON","coveragePlanImport"),*loadCurrent=button("读取当前定义","coveragePlanCurrent"),*addPoint=button("插入模板","coveragePlanAdd"),*preview=button("预览源文件差异","coveragePlanPreview"),*apply=button("确认应用已审阅差异","coveragePlanApply");
    QLineEdit* planPath=new QLineEdit;
    QComboBox *kind=new QComboBox,*port=new QComboBox;
    QString project,cli;
    std::optional<Scope> scope;
    bool externalBusy=false,dirty=false,stale=false;
    Callback locator;
    std::function<bool()> readyHandler;
    std::function<void(bool)> busyHandler;
    std::function<void()> reloadHandler;
    J result,selectedStim,selectedVerify;
    QString reviewDigest;
    QByteArray reviewInput;
    std::shared_ptr<QTemporaryFile> reviewedFile;
    QProcess* process=nullptr;
    Action action=Action::Analysis;
    QByteArray out,err;
    quint64 generation=0;
    bool writing=false;
    static constexpr qsizetype outputLimit=16*1024*1024,planLimit=1024*1024;
    explicit Impl(ScenarioCoveragePanel* p,QWidget* parent):owner(p),funnelPane(new QWidget(parent)),pointPane(new QWidget(parent)),planPane(new QWidget(pointPane)),pointResults(new QWidget(pointPane)){
        auto f=new QVBoxLayout(funnelPane);f->setContentsMargins(5,5,5,5);f->setSpacing(5);
        auto row=new QHBoxLayout;row->addWidget(identity,1);row->addWidget(analyze);f->addLayout(row);
        f->addWidget(status);
        f->addWidget(label("输入事务、输出拍和字段义务分别统计。比较不等于匹配；配置权重不等于真实频率。"));
        style(funnel,"coverageFunnel",{"阶段","实测计数","统计单位","同单位转化率"});
        funnel->verticalHeader()->setDefaultSectionSize(22);funnel->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);funnel->setColumnWidth(1,86);funnel->setColumnWidth(2,100);f->addWidget(funnel,1);
        f->addWidget(reason);
        weightToggle->setText("配置权重（独立于实测）");weightToggle->setCheckable(true);weightToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);weightToggle->setArrowType(Qt::RightArrow);
        row=new QHBoxLayout;row->addWidget(weightToggle);row->addWidget(weightStatus,1);f->addLayout(row);
        weights->setObjectName("coverageWeights");weights->setReadOnly(true);weights->setMaximumHeight(102);weights->hide();f->addWidget(weights);
        QObject::connect(weightToggle,&QToolButton::toggled,owner,[this](bool b){weights->setVisible(b);weightToggle->setArrowType(b?Qt::DownArrow:Qt::RightArrow);});
        auto g=new QVBoxLayout(pointPane);g->setContentsMargins(5,5,5,5);g->setSpacing(5);
        row=new QHBoxLayout;row->addWidget(pointIdentity,1);row->addWidget(analyzePoints);g->addLayout(row);g->addWidget(pointStatus);
        g->addWidget(label("已激励与已验证分开计；非法命中、忽略与豁免不当作正常覆盖。"));
        planToggle->setText("定义与审阅覆盖点");planToggle->setObjectName("coveragePlanToggle");planToggle->setCheckable(true);planToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);planToggle->setArrowType(Qt::RightArrow);g->addWidget(planToggle,0,Qt::AlignLeft);
        auto resultsLayout=new QVBoxLayout(pointResults);resultsLayout->setContentsMargins(0,0,0,0);resultsLayout->setSpacing(5);
        style(bins,"coveragePoints",{"覆盖点","采样阶段","策略 / 分母","最小命中","已激励","已验证"});
        bins->setColumnWidth(0,135);bins->setColumnWidth(1,83);bins->setColumnWidth(2,106);bins->setColumnWidth(3,72);bins->setColumnWidth(4,108);resultsLayout->addWidget(bins,1);
        resultsLayout->addWidget(detail);
        row=new QHBoxLayout;row->addWidget(jumpStim);row->addWidget(jumpVerify);row->addStretch();resultsLayout->addLayout(row);g->addWidget(pointResults,1);
        auto pg=new QVBoxLayout(planPane);pg->setContentsMargins(0,0,0,0);pg->setSpacing(3);
        planPath->setObjectName("coveragePlanPath");planPath->setPlaceholderText("本地覆盖点计划 JSON 文件路径（可选）");row=new QHBoxLayout;row->addWidget(planPath,1);row->addWidget(importPlan);row->addWidget(loadCurrent);pg->addLayout(row);
        kind->setObjectName("coveragePlanKind");port->setObjectName("coveragePlanPort");
        kind->addItem("单值","value");kind->addItem("范围","range");kind->addItem("边界","boundary");kind->addItem("复位","reset");kind->addItem("停顿","stall");kind->addItem("序列","sequence");kind->addItem("交叉","cross");
        port->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);port->setMinimumContentsLength(12);row=new QHBoxLayout;row->addWidget(kind);row->addWidget(port,1);row->addWidget(addPoint);pg->addLayout(row);
        plan->setObjectName("coveragePlanEditor");plan->setPlaceholderText("输入覆盖点定义 JSON：单值、范围、边界、复位、停顿、序列或交叉；明确采样阶段、最小命中及策略。");plan->setMinimumHeight(65);pg->addWidget(plan,1);
        row=new QHBoxLayout;row->addWidget(preview);row->addWidget(apply);pg->addLayout(row);pg->addWidget(planStatus);
        review->setObjectName("coveragePlanDiff");review->setReadOnly(true);review->setMinimumHeight(65);review->setPlaceholderText("审阅摘要、变更文件与完整实际 Diff");pg->addWidget(review,1);g->addWidget(planPane,1);planPane->hide();
        QObject::connect(planToggle,&QToolButton::toggled,owner,[this](bool b){planPane->setVisible(b);pointResults->setVisible(!b);planToggle->setText(b?"返回覆盖结果":"定义与审阅覆盖点");planToggle->setArrowType(b?Qt::DownArrow:Qt::RightArrow);if(b)readPorts();sync();});
        QObject::connect(kind,&QComboBox::currentIndexChanged,owner,[this]{sync();});
        QObject::connect(port,&QComboBox::currentIndexChanged,owner,[this]{sync();});
        QObject::connect(loadCurrent,&QPushButton::clicked,owner,[this]{loadPlan();});
        QObject::connect(addPoint,&QPushButton::clicked,owner,[this]{insertPoint();});
        QObject::connect(analyze,&QPushButton::clicked,owner,[this]{startAnalysis();});QObject::connect(analyzePoints,&QPushButton::clicked,owner,[this]{startAnalysis();});
        QObject::connect(funnel,&QTableWidget::itemSelectionChanged,owner,[this]{auto i=funnel->item(funnel->currentRow(),0);reason->setText(i?shortText(i->toolTip(),300):"请选择指标查看来源与不可用原因。");});
        QObject::connect(bins,&QTableWidget::itemSelectionChanged,owner,[this]{selectPoint();});
        QObject::connect(jumpStim,&QPushButton::clicked,owner,[this]{jump(selectedStim);});QObject::connect(jumpVerify,&QPushButton::clicked,owner,[this]{jump(selectedVerify);});
        QObject::connect(plan,&QPlainTextEdit::textChanged,owner,[this]{invalidatePlan("定义已变化，请重新预览");sync();});
        QObject::connect(importPlan,&QPushButton::clicked,owner,[this]{
            invalidatePlan("正在载入新定义，旧审阅无效");sync();
            auto info=QFileInfo(planPath->text().trimmed());QFile file(info.canonicalFilePath());
            if(!info.isAbsolute()||!info.isFile()||info.size()<0||info.size()>planLimit||!file.open(QIODevice::ReadOnly)){planStatus->setText("请选择不超过 1 MiB 的本地 JSON 文件。");return;}
            auto bytes=file.read(planLimit+1);if(bytes.size()>planLimit){planStatus->setText("定义超过上限。");return;}
            try{if(!J::parse(bytes.toStdString()).is_object())throw std::runtime_error("not object");auto text=QString::fromUtf8(bytes);if(text.toUtf8()!=bytes)throw std::runtime_error("invalid utf8");plan->setPlainText(text);}catch(...){planStatus->setText("JSON 格式无效；未读取新定义。");}
        });
        QObject::connect(preview,&QPushButton::clicked,owner,[this]{startPreview();});QObject::connect(apply,&QPushButton::clicked,owner,[this]{startApply();});
        clearEvidence();invalidatePlan("在干净工程中明确审阅并应用；不会自动运行仿真。");sync();
    }
    ~Impl(){if(process){QObject::disconnect(process,nullptr,owner,nullptr);process->kill();process->waitForFinished(200);}}
    bool configReady()const{return !project.isEmpty()&&!cli.isEmpty()&&!externalBusy&&!dirty&&!stale&&(!readyHandler||readyHandler());}
    bool analysisReady()const{return scope.has_value()&&!project.isEmpty()&&!cli.isEmpty()&&!externalBusy;}
    void setStatus(const QString& t){status->setText(t);pointStatus->setText(t);}
    void sync(){
        const bool idle=!process;
        analyze->setEnabled(idle&&analysisReady());analyzePoints->setEnabled(analyze->isEnabled());
        jumpStim->setEnabled(idle&&canJump(selectedStim));jumpVerify->setEnabled(idle&&canJump(selectedVerify));
        const bool writable=idle&&configReady();plan->setEnabled(writable);planPath->setEnabled(writable);importPlan->setEnabled(writable);
        loadCurrent->setEnabled(writable);kind->setEnabled(writable);const auto k=kind->currentData().toString();const bool needsPort=k!="reset"&&k!="stall";port->setEnabled(writable&&needsPort);addPoint->setEnabled(writable&&(!needsPort||port->currentIndex()>0));
        preview->setEnabled(writable&&!plan->toPlainText().trimmed().isEmpty());apply->setEnabled(writable&&reviewedFile&&digest(reviewDigest)&&plan->toPlainText().toUtf8()==reviewInput);
    }
    void invalidatePlan(const QString& why){reviewDigest.clear();reviewInput.clear();reviewedFile.reset();review->clear();planStatus->setText(why);}
    void blankFunnel(){
        const QSignalBlocker block(funnel);funnel->setRowCount(rows.size());int n=0;
        for(auto& row:rows){funnel->setItem(n,0,item(QString::fromUtf8(row.label),"未采集实际数据",row.name));funnel->setItem(n,1,numeric("未采集"));funnel->setItem(n,2,item(unit(row.unit),{},row.unit));funnel->setItem(n,3,numeric(row.rate?"未采集":"—"));++n;}
        funnel->clearSelection();reason->setText("选择一项查看不可用或计数来源。");weights->clear();weightStatus->setText("未采集权重");
    }
    void clearEvidence(){
        result=nullptr;selectedStim=nullptr;selectedVerify=nullptr;status->setToolTip({});pointStatus->setToolTip({});detail->setToolTip({});blankFunnel();{const QSignalBlocker block(bins);bins->setRowCount(0);}detail->setText("未选择覆盖点；没有可定位的原始命中。");
        const auto text=scope?"运行 "+scope->run+" · 任务 "+scope->task+(scope->seed.isEmpty()?QString{}:" · Seed "+scope->seed):"请选择明确的运行 / 历史任务";
        identity->setText(text);pointIdentity->setText(text);setStatus(scope?"等待手动分析（只读，不运行仿真）。":"未选择原始证据；不从最新文件猜测。可先定义覆盖点。");sync();
    }
    void cancelRead(){
        ++generation;if(!process||writing)return;
        auto* old=process;process=nullptr;QObject::disconnect(old,nullptr,owner,nullptr);QObject::connect(old,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),old,&QObject::deleteLater);old->kill();if(old->state()==QProcess::NotRunning)old->deleteLater();
    }
    void bindProject(const QString& p,const QString& c,bool b,bool d,bool st){
        const bool replacement=project!=p||cli!=c;
        if(replacement){cancelRead();scope.reset();project=p;cli=c;planPath->clear();{const QSignalBlocker block(plan);plan->clear();}invalidatePlan("工程已切换，旧审阅无效");}
        const bool changed=dirty!=d||stale!=st;
        externalBusy=b;dirty=d;stale=st;
        if(changed&&(dirty||stale)&&!writing){if(process&&(action==Action::Preview||action==Action::Analysis))cancelRead();invalidatePlan("工程草稿或源文件状态已变化；需重新预览");clearEvidence();}
        if(replacement){clearEvidence();if(planToggle->isChecked())readPorts();}sync();
    }
    void setScope(Scope wanted){
        if(wanted.log.isEmpty()||wanted.run.isEmpty()||wanted.task.isEmpty()||(!wanted.sha.isEmpty()&&!digest(wanted.sha))||!proofFlags(wanted.proof)){
            clearSelection();setStatus("原始任务路径、身份、摘要或证明参数无效；禁止猜测绑定。");return;
        }
        if(scope&&*scope==wanted)return;
        // A selection change invalidates only analysis, not an independently
        // reviewed project plan or a running atomic source transaction.
        if(process&&action==Action::Analysis)cancelRead();scope=std::move(wanted);clearEvidence();
    }
    void clearSelection(){if(process&&action==Action::Analysis)cancelRead();scope.reset();clearEvidence();}
    bool canJump(const J& j)const{
        if(!scope||!locator||!result.is_object()||!result.contains("evidence")||!j.is_object()||!digest(scope->sha))return false;
        auto e=result.at("evidence");const auto state=txt(e,"state");
        return (state=="complete"||state=="partial")&&txt(e,"raw_sha256")==scope->sha&&txt(e,"run_id")==scope->run&&txt(e,"task_id")==scope->task&&
            txt(j,"raw_sha256")==scope->sha&&txt(j,"run_id")==scope->run&&txt(j,"task_id")==scope->task&&j.contains("event_seq")&&j.at("event_seq").is_number_unsigned();
    }
    void jump(const J& j){if(!process&&canJump(j)){auto exact=j;locator(exact);}}
    void selectPoint(){
        selectedStim=nullptr;selectedVerify=nullptr;int index=bins->currentRow();
        if(index<0||!result.is_object()||!result.contains("points")||index>=int(result.at("points").size())){detail->setText("未选择覆盖点；没有可定位的原始命中。");detail->setToolTip({});}
        else{
            const auto& row=result.at("points")[index];auto a=row.value("stimulated",J::object()),v=row.value("verified",J::object());
            selectedStim=a.value("first",J{});selectedVerify=v.value("first",J{});
            const auto explanation=txt(row,"reason");
            detail->setText(shortText((explanation.isEmpty()?QString{}:explanation+"\n")+"首次激励："+sourceLabel(selectedStim)+"\n首次验证："+sourceLabel(selectedVerify),700));
            detail->setToolTip(q(row.dump(2)));
        }sync();
    }
    void startAnalysis(){
        if(process||!analysisReady())return;clearEvidence();
        auto args=QStringList{"coverage","analyze",project,scope->log,"--run",scope->run,"--task",scope->task};if(!scope->sha.isEmpty())args<<"--log-sha256"<<scope->sha;args<<scope->proof;
        setStatus("正在只读分析原始任务证据（不运行仿真）…");launch(Action::Analysis,args);
    }
    void display(const J& j){
        if(!j.is_object()||txt(j,"schema")!="svut.coverage.result.v1"||!j.at("evidence").is_object()||!j.at("funnel").is_object()||!j.at("points").is_array())throw std::runtime_error("unexpected coverage result");
        result=j;const auto& evidence=j.at("evidence");const auto state=txt(evidence,"state"),actualSha=txt(evidence,"raw_sha256");
        QString summary=stateLabel(state)+" · "+qualification(txt(evidence,"qualification"))+" · 原始判定："+txt(evidence,"original_audit","未核验")+"（保持）";
        if(state!="complete")if(auto why=txt(evidence,"reason");!why.isEmpty())summary+=" · "+shortText(why,280);
        if(digest(actualSha))summary+=" · 日志 SHA "+actualSha.left(12)+"…";
        const bool scopeMatch=scope&&txt(evidence,"run_id")==scope->run&&txt(evidence,"task_id")==scope->task&&(scope->sha.isEmpty()||actualSha==scope->sha);
        if(!scopeMatch){setStatus(summary+" · 原始身份或摘要不一致；禁止显示旧计数与定位");return;}
        if(!digest(scope->sha))summary+=" · 未绑定原始摘要，定位禁用";
        setStatus(summary);status->setToolTip(q(evidence.dump(2)));pointStatus->setToolTip(status->toolTip());
        if(state=="invalid")return;
        const auto& f=j.at("funnel"),c=f.value("counts",J::object()),rates=f.value("rates",J::object());
        {const QSignalBlocker block(funnel);int n=0;for(auto& row:rows){
            const auto data=c.value(row.name,J::object());const auto actualUnit=txt(data,"unit",row.unit),why=txt(data,"reason");
            const auto value=data.value("count",J{});auto note=why.isEmpty()?"来自当前采集；无额外说明。":why;
            funnel->setItem(n,0,item(QString::fromUtf8(row.label),note,row.name));funnel->setItem(n,1,numeric(actualUnit==row.unit?number(value):"未采集",note));
            funnel->setItem(n,2,item(unit(actualUnit),note,actualUnit));
            if(row.rate){auto rt=rates.value(row.rate,J::object());funnel->setItem(n,3,numeric(rateText(rt,row.unit),txt(rt,"reason",rateText(rt,row.unit))));}
            ++n;
        }}
        const auto configured=f.value("configured_weights",J::object());const auto ws=txt(configured,"state");weightStatus->setText(ws=="configured"||ws=="available"?"已读取配置（非实测）":"未采集结构化配置权重");weightStatus->setToolTip(q(configured.dump(2)));
        weights->setPlainText(q(configured.dump(2)));
        {const QSignalBlocker block(bins);bins->setRowCount(0);for(auto& b:j.at("points")){
            const int row=bins->rowCount();bins->insertRow(row);const auto id=txt(b,"id"),phase=txt(b,"phase","未采集"),policy=txt(b,"disposition");auto note=txt(b,"reason",q(b.dump()));
            const auto denominator=b.value("in_denominator",J{});auto policyText=disposition(policy)+(denominator.is_boolean()?(denominator.get<bool>()?" · 入分母":" · 不入分母"):" · 未知");
            bins->setItem(row,0,item(id,note,id));bins->setItem(row,1,item(phase,note));bins->setItem(row,2,item(policyText,note));bins->setItem(row,3,numeric(number(b.value("min_hits",J{})),note));
            bins->setItem(row,4,numeric(hitText(b.value("stimulated",J{}),policy),note));bins->setItem(row,5,numeric(hitText(b.value("verified",J{}),policy),note));
        }}selectPoint();
    }
    J currentDoc()const{
        QFile file(QDir(project).filePath("svut.project.json"));
        if(!file.open(QIODevice::ReadOnly)||file.size()>planLimit)throw std::runtime_error("missing bounded canonical IR");
        auto bytes=file.read(planLimit+1);if(bytes.size()>planLimit)throw std::runtime_error("IR too large");auto j=J::parse(bytes.toStdString());
        if(!j.is_object()||!j.at("ports").is_array())throw std::runtime_error("invalid IR");return j;
    }
    void readPorts(){
        const auto previous=port->currentData().toString();const QSignalBlocker block(port);port->clear();port->addItem("选择实际 DUT 端口",QString{});
        try{
            auto doc=currentDoc();std::set<std::string> controls;
            for(auto group:{"clock_domains","resets"})for(auto& c:doc.at(group))controls.insert(c.at("port_id").get<std::string>());
            for(auto& p:doc.at("ports")){
                const auto direction=txt(p,"direction"),name=txt(p,"name");auto width=p.at("width").at("bits");
                if(name.isEmpty()||(direction!="input"&&direction!="output")||!width.is_number_unsigned()||width==0||width>1024||controls.contains(p.at("id").get<std::string>()))continue;
                const auto n=port->count();port->addItem(name+" · "+number(width)+" 位 · "+(direction=="input"?"输入":"输出"),name);
                port->setItemData(n,width.get<unsigned>(),Qt::UserRole+1);port->setItemData(n,direction,Qt::UserRole+2);
            }
        }catch(...){/* No guessed signals; only reset/stall templates available. */}
        const auto index=port->findData(previous);port->setCurrentIndex(index>0?index:0);
    }
    static void authoredPredicate(J& pred){
        if(pred.contains("terms"))for(auto& p:pred.at("terms"))authoredPredicate(p);
        for(auto key:{"port_id","width","physical_signed"})pred.erase(key);
    }
    void loadPlan(){
        if(!configReady()||process)return;invalidatePlan("读取当前权威定义；旧审阅已失效。");
        try{
            auto doc=currentDoc();J raw={{"schema","svut.coverage.plan.v1"},{"points",J::array()}};
            const auto& ext=doc.at("extensions");if(ext.contains("scenario_coverage")){
                raw["points"]=ext.at("scenario_coverage").at("points");for(auto& b:raw["points"])authoredPredicate(b.at("predicate"));
            }
            plan->setPlainText(q(raw.dump(2)));readPorts();planStatus->setText("当前定义已载入（只读）；修改后须重新审阅。");
        }catch(...){planStatus->setText("未读取到可解析的当前 canonical IR；未修改工程。");}sync();
    }
    void insertPoint(){
        if(!configReady()||process||!addPoint->isEnabled())return;
        try{
            auto text=plan->toPlainText().trimmed();J out=text.isEmpty()?J{{"schema","svut.coverage.plan.v1"},{"points",J::array()}}:J::parse(text.toStdString());
            if(!out.is_object()||out.at("schema")!="svut.coverage.plan.v1"||!out.at("points").is_array()||out.at("points").size()>=256)throw std::runtime_error("invalid/full plan");
            const auto k=s(kind->currentData().toString()),name=s(port->currentData().toString());const auto w=port->currentData(Qt::UserRole+1).toUInt();
            const bool needsPort=k!="reset"&&k!="stall";if(needsPort&&(name.empty()||!w||w>1024))throw std::runtime_error("select physical port");
            J pred={{"kind",k}};std::string phase="accept";
            if(needsPort){
                if(port->currentData(Qt::UserRole+2)=="output")phase="complete";
                const std::string zero(w,'0'),ones(w,'1');
                if(k=="value")pred.update(J{{"port",name},{"bits",zero}});
                else if(k=="range")pred.update(J{{"port",name},{"low_bits",zero},{"high_bits",ones},{"signed",false}});
                else if(k=="boundary")pred.update(J{{"port",name},{"edge","zero"}});
                else if(k=="sequence"||k=="cross"){
                    auto term=J{{"kind","value"},{"port",name},{"bits",zero}};auto other=term;
                    if(k=="sequence")other["bits"]=ones; // explicit editable example, not a claimed observed pattern
                    pred["terms"]=J::array({term,other});
                }
            }else if(k=="stall")pred.update(J{{"min_cycles",1},{"max_cycles",3}});
            std::set<std::string> names;for(auto& b:out["points"])names.insert(b.at("id").get<std::string>());
            std::string id;for(unsigned i=1;;++i){id="bin_"+k+"_"+std::to_string(i);if(!names.contains(id))break;}
            out["points"].push_back({{"id",id},{"phase",phase},{"disposition","normal"},{"min_hits",1},{"reason",""},{"predicate",std::move(pred)}});
            plan->setPlainText(q(out.dump(2)));plan->moveCursor(QTextCursor::End);planStatus->setText("模板已加入本地编辑区。请调整值、组合、采样阶段与策略，再审阅；没有改动工程。");
        }catch(...){planStatus->setText("请先修正 JSON 定义、选择实际端口或确认覆盖点数量不超过256。");}sync();
    }
    void startPreview(){
        if(process||!configReady())return;invalidatePlan("正在计算真实受管源文件差异（只读）…");
        try{
            const auto input=plan->toPlainText().toUtf8();if(input.isEmpty()||input.size()>planLimit||!J::parse(input.toStdString()).is_object())throw std::runtime_error("invalid plan");
            auto file=std::make_shared<QTemporaryFile>();file->setAutoRemove(true);if(!file->open()||file->write(input)!=input.size()||!file->flush())throw std::runtime_error("temporary plan write failed");file->close();
            reviewedFile=std::move(file);reviewInput=input;launch(Action::Preview,{"project-ir","scenario-coverage",project,reviewedFile->fileName()});
        }catch(...){invalidatePlan("覆盖点定义无效（需要不超过 1 MiB 的 JSON 对象）；未写工程。");sync();}
    }
    void startApply(){
        if(process||!configReady()||!reviewedFile||!digest(reviewDigest)||reviewInput!=plan->toPlainText().toUtf8())return;
        QFile file(reviewedFile->fileName());if(!file.open(QIODevice::ReadOnly)||file.read(planLimit+1)!=reviewInput){invalidatePlan("已审阅定义已变化，拒绝应用；重新预览。");sync();return;}
        planStatus->setText("正在提交已明确审阅的原始摘要；后端再次核对工程、定义与差异…");
        launch(Action::Apply,{"project-ir","scenario-coverage",project,reviewedFile->fileName(),"--accept",reviewDigest});
    }
    void launch(Action a,const QStringList& argv){
        const auto token=++generation;action=a;out.clear();err.clear();writing=a==Action::Apply;
        // Keep approved bytes alive even if an external project switch
        // invalidates the currently displayed review during the transaction.
        const auto pin=a==Action::Analysis?std::shared_ptr<QTemporaryFile>{}:reviewedFile;
        auto* p=new QProcess(owner);process=p;p->setProcessEnvironment(studioRunEnvironment());p->setWorkingDirectory(project);
        auto* timeout=new QTimer(p);timeout->setSingleShot(true);QObject::connect(timeout,&QTimer::timeout,owner,[this,p,token]{if(p==process&&token==generation){err="analysis/transaction timeout";p->kill();}});
        const auto collect=[this,p,token]{
            if(process!=p||generation!=token)return;
            auto bytes=p->readAllStandardOutput();if(bytes.size()>outputLimit||out.size()>outputLimit-bytes.size()){err="coverage result exceeds 16 MiB";p->kill();return;}out+=bytes;
            auto errors=p->readAllStandardError();if(err.size()<32768)err+=errors.left(32768-err.size());
        };
        QObject::connect(p,&QProcess::readyReadStandardOutput,owner,collect);QObject::connect(p,&QProcess::readyReadStandardError,owner,collect);
        auto finish=[this,p,token,a,collect,timeout,pin](int code,QProcess::ExitStatus exit){
            (void)pin;
            if(process!=p)return;
            collect();timeout->stop();process=nullptr;p->deleteLater();const bool wasWriting=writing;writing=false;
            // If the owner switched projects despite an in-flight, approved
            // atomic transaction, do not publish its result onto the new one.
            if(token!=generation){if(wasWriting&&busyHandler)busyHandler(false);sync();return;}
            try{
                if(exit!=QProcess::NormalExit)throw std::runtime_error("coverage process interrupted");
                auto j=J::parse(out.toStdString());
                if(a==Action::Analysis){if(code!=0&&txt(j.value("evidence",J::object()),"state")=="complete")throw std::runtime_error("inconsistent coverage exit status");display(j);}
                else{
                    const auto d=txt(j,"review_digest");if(code||!digest(d)||!j.at("files").is_array()||!j.at("diff").is_string()||!j.at("document").is_object()||!j.at("committed").is_boolean())throw std::runtime_error("invalid review response");
                    const auto diff=txt(j,"diff");if(diff.size()>planLimit)throw std::runtime_error("review diff too large");
                    const auto committed=j.at("committed").get<bool>();
                    if(a==Action::Preview){if(committed||!configReady())throw std::runtime_error("stale review");reviewDigest=d;planStatus->setText("只读预览 · 原工程未写入 / 未实仿 · 审阅摘要 "+d);}
                    else{if(!committed||d!=reviewDigest)throw std::runtime_error("transaction not committed");reviewDigest.clear();reviewInput.clear();reviewedFile.reset();planStatus->setText("已应用经审阅的覆盖点配置；旧任务不因配置变化升级，仍待新实仿。");}
                    QString report="审阅摘要 "+d+"\n变更文件（完整摘要）：\n";
                    for(const auto& file:j.at("files"))report+="· "+txt(file,"path")+"\n  原："+txt(file,"before","未采集")+"\n  新："+txt(file,"after","未采集")+"\n";
                    report+="\n实际 Diff：\n"+diff;review->setPlainText(report);review->moveCursor(QTextCursor::Start);
                }
            }catch(...){
                if(a==Action::Analysis){clearEvidence();setStatus("分析未完成：证据不可用、身份不符或收集被中断。"+(err.isEmpty()?QString{}:" "+shortText(QString::fromUtf8(err),280)));}
                else{invalidatePlan("审阅/应用未完成，需重新检查当前工程与定义。"+(err.isEmpty()?QString{}:" "+shortText(QString::fromUtf8(err),280)));}
            }
            const bool applied=a==Action::Apply&&planStatus->text().startsWith("已应用经审阅");
            if(applied)clearEvidence();if(wasWriting&&busyHandler)busyHandler(false);if(applied&&reloadHandler)reloadHandler();sync();
        };
        QObject::connect(p,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),owner,finish);
        QObject::connect(p,&QProcess::errorOccurred,owner,[finish](QProcess::ProcessError e){if(e==QProcess::FailedToStart)finish(-1,QProcess::CrashExit);});
        sync();if(writing&&busyHandler)busyHandler(true);p->start(cli,argv);timeout->start(120000);
    }
};
ScenarioCoveragePanel::ScenarioCoveragePanel(QWidget* parent):QObject(parent),d(new Impl(this,parent)){}
ScenarioCoveragePanel::~ScenarioCoveragePanel(){delete d;}
QWidget* ScenarioCoveragePanel::funnelPage()const{return d->funnelPane;}
QWidget* ScenarioCoveragePanel::pointsPage()const{return d->pointPane;}
void ScenarioCoveragePanel::setProject(const QString& project,const QString& cli,bool busy,bool dirty,bool stale){d->bindProject(project,cli,busy,dirty,stale);}
void ScenarioCoveragePanel::setContext(const QString& project,const QString& cli,const QString& log,const QString& run,const QString& task,const QString& sha,const QStringList& proof,const QString& seed){
    if(d->project!=project||d->cli!=cli)d->bindProject(project,cli,false,false,false);d->setScope({log,run,task,sha,seed,proof});
}
void ScenarioCoveragePanel::clearContext(){d->clearSelection();}
void ScenarioCoveragePanel::setLocatorHandler(std::function<void(const J&)> cb){d->locator=std::move(cb);d->sync();}
void ScenarioCoveragePanel::setReadyHandler(std::function<bool()> cb){d->readyHandler=std::move(cb);d->sync();}
void ScenarioCoveragePanel::setBusyHandler(std::function<void(bool)> cb){d->busyHandler=std::move(cb);}
void ScenarioCoveragePanel::setReloadHandler(std::function<void()> cb){d->reloadHandler=std::move(cb);}
const J& ScenarioCoveragePanel::lastResult()const{return d->result;}
}
