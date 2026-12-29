#include "gui/multiclock_panel.hpp"
#include "gui/event_evidence.hpp"
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryFile>
#include <QTimer>
#include <QVBoxLayout>
#include <memory>
#include <map>

namespace svut::desktop {
namespace {
using J=nlohmann::json;
constexpr qsizetype maxReply=64ll*1024*1024;
constexpr int maxShown=10000;
QString q(const std::string& s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
QString txt(const J& j,const char* k){auto i=j.find(k);return i!=j.end()&&i->is_string()?q(i->get<std::string>()):QString();}
QString num(const J& j){return j.is_number_unsigned()?QString::number(j.get<qulonglong>()):"未采集";}
QLabel* label(const QString& s,const char* name=nullptr){
    auto* p=new QLabel(s);p->setTextFormat(Qt::PlainText);p->setWordWrap(true);p->setTextInteractionFlags(Qt::TextSelectableByMouse);
    p->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Maximum);if(name)p->setObjectName(name);return p;
}
QPushButton* button(const char* id,const QString& title){auto* b=new QPushButton(title);b->setObjectName(id);b->setAutoDefault(false);return b;}
void table(QTableWidget* t,const char* name,const QStringList& headers,bool editable=false){
    t->setObjectName(name);t->setColumnCount(headers.size());t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->hide();t->verticalHeader()->setDefaultSectionSize(27);t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setSelectionBehavior(editable?QAbstractItemView::SelectItems:QAbstractItemView::SelectRows);
    t->setEditTriggers(editable?QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed:QAbstractItemView::NoEditTriggers);
    t->setAlternatingRowColors(true);t->setWordWrap(false);t->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    t->horizontalHeader()->setStretchLastSection(true);t->setMinimumHeight(105);
}
void row(QTableWidget* t,const QStringList& cells,const J& payload=nullptr){
    int r=t->rowCount();if(r>=maxShown)return;t->insertRow(r);
    for(int i=0;i<cells.size();++i){auto* x=new QTableWidgetItem(cells[i]);x->setToolTip(cells[i]);t->setItem(r,i,x);}
    if(payload.is_object())t->item(r,0)->setData(Qt::UserRole,q(payload.dump()));
}
J chosen(QTableWidget* t){
    auto* item=t->item(t->currentRow(),0);if(!item)return nullptr;auto raw=item->data(Qt::UserRole).toString();
    try{return J::parse(raw.toUtf8().toStdString());}catch(...){return nullptr;}
}
QString reason(QString r){
    if(r=="UNKNOWN_TOKEN"||r=="UNKNOWN_GATE")return "原始四态未知";
    if(r=="UNKNOWN_SEGMENT")return "同复位区间存在未知观察 · 不关联";
    if(r=="AMBIGUOUS_REPEATED_TOKEN")return "同段 Token 重复 · 不关联";
    if(r=="RESET_BOUNDARY")return "跨复位边界 · 不关联";
    if(r=="NONCAUSAL_OR_SAME_TIME")return "同刻/逆序 · 不推断";
    if(r=="MISSING_SOURCE")return "未观察到来源";
    if(r=="MISSING_TARGET")return "未观察到目标";
    return r;
}
}
class MulticlockPanel::Impl {
public:
    explicit Impl(MulticlockPanel* owner):w(owner){
        w->setObjectName("multiclockPanel");
        auto* outer=new QVBoxLayout(w);outer->setContentsMargins(0,0,0,0);
        auto* scroll=new QScrollArea;scroll->setObjectName("multiclockScroll");scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
        auto* content=new QWidget;scroll->setWidget(content);outer->addWidget(scroll);
        auto* layout=new QVBoxLayout(content);layout->setContentsMargins(10,8,10,8);layout->setSpacing(6);
        auto* title=label("多时钟物理观察 · 非 CDC 签核");title->setObjectName("cardTitle");layout->addWidget(title);
        layout->addWidget(label("只关联明确、唯一、同复位区间、实际先后成立的 Token。与主 P08 / F06 验证独立，不推断因果或亚稳态。"));
        mode=new QTabWidget;mode->setObjectName("multiclockMode");mode->setDocumentMode(true);layout->addWidget(mode,1);
        auto* reportPage=new QWidget;auto* reportLayout=new QVBoxLayout(reportPage);reportLayout->setContentsMargins(5,5,5,5);reportLayout->setSpacing(5);
        auto* inputs=new QHBoxLayout;path=new QLineEdit;path->setObjectName("multiclockLog");path->setPlaceholderText("原始运行日志（实际 E03 + P07）");
        auto* browse=button("multiclockBrowse","浏览");load=button("multiclockInspect","核验原始观察");
        inputs->addWidget(path,1);inputs->addWidget(browse);inputs->addWidget(load);reportLayout->addLayout(inputs);
        state=label("选择原始日志；不启动仿真，不修改工程。","multiclockStatus");reportLayout->addWidget(state);
        auto* selector=new QHBoxLayout;selector->addWidget(label("时钟域"));domain=new QComboBox;domain->setObjectName("multiclockDomain");selector->addWidget(domain,1);
        domainNote=label("未核验","multiclockDomainNote");selector->addWidget(domainNote,2);reportLayout->addLayout(selector);
        detail=new QTabWidget;detail->setObjectName("multiclockDetails");detail->setDocumentMode(true);
        samples=new QTableWidget;table(samples,"multiclockSamples",{"全局 fs","复位代次","本地 tick","物理信号","原始四态","事件 #"});
        for(int c=0;c<5;++c)samples->setColumnWidth(c,c==0?122:c==3?130:c==4?120:82);
        detail->addTab(samples,"域样本 / 复位");
        links=new QTableWidget;table(links,"multiclockLinks",{"来源域","来源 fs","目标域","目标 fs","原始 Token"});
        links->setColumnWidth(0,108);links->setColumnWidth(1,122);links->setColumnWidth(2,108);links->setColumnWidth(3,122);
        detail->addTab(links,"唯一关联");
        unlinked=new QTableWidget;table(unlinked,"multiclockUnlinked",{"域","全局 fs","原始 Token / Gate","原因"});
        unlinked->setColumnWidth(0,108);unlinked->setColumnWidth(1,122);unlinked->setColumnWidth(2,150);detail->addTab(unlinked,"未关联");
        event=new EventEvidencePanel;event->setObjectName("multiclockOriginalEvent");
        auto* eventPage=new QWidget;auto* eventLayout=new QVBoxLayout(eventPage);eventLayout->setContentsMargins(0,0,0,0);eventLayout->addWidget(event);eventLayout->addStretch();
        detail->addTab(eventPage,"原始事件");reportLayout->addWidget(detail,1);
        auto* actionRow=new QHBoxLayout;sampleNote=label("选择实际样本或关联。","multiclockSampleNote");
        actionRow->addWidget(sampleNote,1);jump=button("multiclockJump","定位原始事件");jumpTarget=button("multiclockJumpTarget","定位目标事件");
        actionRow->addWidget(jump);actionRow->addWidget(jumpTarget);reportLayout->addLayout(actionRow);
        mode->addTab(reportPage,"观察报告");
        auto* cfgPage=new QWidget;auto* cfgLayout=new QVBoxLayout(cfgPage);cfgLayout->setContentsMargins(5,5,5,5);cfgLayout->setSpacing(5);
        auto* cfgTop=new QHBoxLayout;readConfig=button("multiclockReadConfig","读取工程配置");
        precision=new QLineEdit("1000");precision->setObjectName("multiclockPrecision");precision->setMaximumWidth(110);
        addDomain=button("multiclockAddDomain","增加观察域");removeDomain=button("multiclockRemoveDomain","移除观察域");
        cfgTop->addWidget(readConfig);cfgTop->addWidget(label("精度 fs"));cfgTop->addWidget(precision);cfgTop->addStretch();cfgTop->addWidget(addDomain);cfgTop->addWidget(removeDomain);cfgLayout->addLayout(cfgTop);
        config=new QTableWidget;table(config,"multiclockConfig",{"物理时钟","物理复位","采样沿","有效极性","周期 fs","首边沿 fs","门控信号（逗号）","Token","复位窗口 start:end（逗号）"},true);
        config->setMinimumHeight(122);for(int c=0;c<8;++c)config->setColumnWidth(c,c<4?100:c<6?112:c==6?170:120);
        cfgLayout->addWidget(config);
        cfgLayout->addWidget(label("第一行为主 P08，后续是只读观察域。所有时间是精确整数 fs；窗口按 start:end，用逗号分隔。双击或 F2 编辑。只关联主域到每个观察域。"));
        auto* cfgButtons=new QHBoxLayout;
        cfgState=label("先读取配置；预览不会写入工程。","multiclockConfigStatus");cfgButtons->addWidget(cfgState,1);
        preview=button("multiclockPreview","预览修改");apply=button("multiclockApply","接受并写入");
        cfgButtons->addWidget(preview);cfgButtons->addWidget(apply);cfgLayout->addLayout(cfgButtons);
        diff=new QPlainTextEdit;diff->setObjectName("multiclockDiff");diff->setReadOnly(true);diff->setMinimumHeight(125);cfgLayout->addWidget(diff,1);
        mode->addTab(cfgPage,"域配置 / 审阅");

        process=new QProcess(w);
        QObject::connect(browse,&QPushButton::clicked,w,[this]{auto s=QFileDialog::getOpenFileName(w,"选择原始运行日志",project);if(!s.isEmpty())path->setText(s);});
        QObject::connect(path,&QLineEdit::textChanged,w,[this]{
            if(!settingRun){expectedSha.clear();expectedRun.clear();expectedTask.clear();}
            clearReport("日志已变化，请重新核验。");sync();
        });
        QObject::connect(load,&QPushButton::clicked,w,[this]{clearReport("正在核验精确物理观察…");QStringList args={"multiclock","inspect",project,QFileInfo(path->text()).absoluteFilePath()};if(!expectedSha.isEmpty())args<<"--expect-sha"<<QString::fromLatin1(expectedSha);start("report",args);});
        QObject::connect(domain,qOverload<int>(&QComboBox::currentIndexChanged),w,[this]{renderDomain();});
        for(auto* t:{samples,links,unlinked})QObject::connect(t,&QTableWidget::itemSelectionChanged,w,[this]{syncSelection();});
        QObject::connect(detail,&QTabWidget::currentChanged,w,[this]{syncSelection();});
        QObject::connect(jump,&QPushButton::clicked,w,[this]{locate(false);});
        QObject::connect(jumpTarget,&QPushButton::clicked,w,[this]{locate(true);});
        event->setStateHandler([this]{
            if(!eventLocator.is_object())return;
            if(event->selectExactCoverageEvent(eventLocator)){
                state->setText("已核验并定位原始 E03 精确事件。非 CDC 签核。");eventLocator=nullptr;return;
            }
            if(event->property("eventOriginalVerified").toBool()&&!deepAttempted){
                if(auto* b=event->findChild<QPushButton*>("eventTimelineDeep");b&&b->isEnabled()){deepAttempted=true;QTimer::singleShot(0,event,[b]{b->click();});return;}
            }
            if(event->property("eventState").toString()=="error"||(deepAttempted&&event->property("eventState").toString()=="ready")){
                state->setText("原始事件超出有界索引或原始证据已变化，没有跳转到其他事件。");eventLocator=nullptr;
            }
        });
        QObject::connect(readConfig,&QPushButton::clicked,w,[this]{invalidate();start("config",{"project-ir","inspect",project});});
        QObject::connect(addDomain,&QPushButton::clicked,w,[this]{row(config,{"","","negedge","low","7500000","1250000","","","0:12000000"});invalidate();sync();});
        QObject::connect(removeDomain,&QPushButton::clicked,w,[this]{if(config->currentRow()>0){config->removeRow(config->currentRow());invalidate();sync();}});
        QObject::connect(config,&QTableWidget::itemChanged,w,[this]{if(!loadingConfig)invalidate();sync();});
        QObject::connect(config,&QTableWidget::itemSelectionChanged,w,[this]{sync();});
        QObject::connect(precision,&QLineEdit::textChanged,w,[this]{if(!loadingConfig)invalidate();sync();});
        QObject::connect(preview,&QPushButton::clicked,w,[this]{previewConfig();});
        QObject::connect(apply,&QPushButton::clicked,w,[this]{
            if(reviewDigest.isEmpty()||!tmp||!readyToWrite()){cfgState->setText("工程有未保存修改、运行任务或上下文已变化；没有写入。");sync();return;}
            start("apply",{"project-ir","multiclock",project,tmp->fileName(),"--accept",reviewDigest});
        });
        QObject::connect(process,&QProcess::readyReadStandardOutput,w,[this]{
            output+=process->readAllStandardOutput();if(output.size()>maxReply){overflow=true;process->kill();}
        });
        QObject::connect(process,&QProcess::readyReadStandardError,w,[this]{
            errors+=process->readAllStandardError();if(errors.size()>65536)errors=errors.right(65536);
        });
        QObject::connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),w,[this](int c,QProcess::ExitStatus e){finish(c,e==QProcess::NormalExit);});
        QObject::connect(process,&QProcess::errorOccurred,w,[this](QProcess::ProcessError e){if(e==QProcess::FailedToStart)finish(-1,false);});
        sync();
    }
    ~Impl(){QObject::disconnect(process,nullptr,w,nullptr);if(busy()){process->kill();process->waitForFinished(250);}releaseWrite();}
    MulticlockPanel* w;QString project,cli,op,expectedRun,expectedTask,loadedFile,reviewDigest;
    QByteArray expectedSha,output,errors;bool settingRun=false,overflow=false,loadingConfig=false,deepAttempted=false;
    quint64 revision=0,started=0;
    QProcess* process;QTabWidget *mode,*detail;QLineEdit *path,*precision;QComboBox* domain;
    QLabel *state,*domainNote,*sampleNote,*cfgState;QTableWidget *samples,*links,*unlinked,*config;
    QPushButton *load,*jump,*jumpTarget,*readConfig,*addDomain,*removeDomain,*preview,*apply;QPlainTextEdit* diff;EventEvidencePanel* event;
    std::unique_ptr<QTemporaryFile> tmp;J view=nullptr,eventLocator=nullptr;
    std::map<std::uint64_t,const J*> bySeq;
    std::function<void()> applied;
    std::function<bool()> readyHandler;
    std::function<void(bool)> busyHandler;
    bool writeHeld=false;
    bool readyToWrite()const{return !readyHandler||readyHandler();}
    void releaseWrite(){if(writeHeld){writeHeld=false;if(busyHandler)busyHandler(false);}}

    bool busy()const{return process->state()!=QProcess::NotRunning;}
    void sync(){
        const bool ready=!busy()&&!project.isEmpty()&&!cli.isEmpty();
        load->setEnabled(ready&&!path->text().trimmed().isEmpty());domain->setEnabled(!busy()&&domain->count()>0);
        readConfig->setEnabled(ready);addDomain->setEnabled(ready&&config->rowCount()>0&&config->rowCount()<8);
        removeDomain->setEnabled(ready&&config->currentRow()>0);
        preview->setEnabled(ready&&readyToWrite()&&config->rowCount()>1);
        apply->setEnabled(ready&&readyToWrite()&&!reviewDigest.isEmpty()&&tmp);
        config->setEnabled(!busy());precision->setEnabled(!busy());syncSelection();
    }
    void clearReport(const QString& s){
        view=nullptr;eventLocator=nullptr;bySeq.clear();event->reset();loadedFile.clear();
        {QSignalBlocker blocker(domain);domain->clear();}
        samples->setRowCount(0);links->setRowCount(0);unlinked->setRowCount(0);
        state->setText(s);domainNote->setText("未核验");sampleNote->setText("选择实际样本或关联。");syncSelection();
    }
    void invalidate(){reviewDigest.clear();tmp.reset();diff->clear();cfgState->setText("配置已变化，请先预览。");}
    void bind(QString root,QString command){
        if(project==root&&cli==command)return;
        ++revision;if(busy()){process->kill();process->waitForFinished(250);}
        project=std::move(root);cli=std::move(command);
        expectedSha.clear();expectedRun.clear();expectedTask.clear();path->clear();
        clearReport("选择原始日志；不启动仿真，不修改工程。");
        {QSignalBlocker b(config);config->setRowCount(0);}invalidate();cfgState->setText("先读取工程配置。");sync();
    }
    void setRun(QString raw,QString run,QString task,QByteArray sha){
        if(raw==path->text()&&run==expectedRun&&task==expectedTask&&sha==expectedSha)return;
        ++revision;if(busy()){process->kill();process->waitForFinished(250);}
        settingRun=true;path->setText(raw);settingRun=false;expectedRun=std::move(run);expectedTask=std::move(task);expectedSha=std::move(sha);
        clearReport("已选择原始历史任务；点击核验。");sync();
    }
    void start(const QString& name,const QStringList& args){
        if(busy()||project.isEmpty()||cli.isEmpty())return;
        if(name=="preview"||name=="apply"){
            if(!readyToWrite()){cfgState->setText("工程有未保存修改、运行任务或上下文已变化；没有写入。");sync();return;}
            writeHeld=true;if(busyHandler)busyHandler(true);
        }
        op=name;started=revision;output.clear();errors.clear();overflow=false;
        if(name=="report")loadedFile=QFileInfo(path->text()).absoluteFilePath();
        process->start(cli,args);sync();
    }
    void finish(int code,bool normal){
        if(op.isEmpty())return;auto name=op;op.clear();
        output+=process->readAllStandardOutput();errors+=process->readAllStandardError();
        releaseWrite();
        if(started!=revision){sync();return;}
        auto* status=name=="report"?state:cfgState;
        try{
            if(!normal||code!=0||overflow||output.size()>maxReply)throw std::runtime_error(errors.isEmpty()?"实际核验失败或超过输出上限":errors.toStdString());
            auto result=J::parse(output.constBegin(),output.constEnd());
            if(name=="report"){
                if(!result.value("complete",false)||result.value("cdc_signoff",true)||!result.value("raw_sha256",std::string{}).size())
                    throw std::runtime_error("无合格原始观察报告");
                if((!expectedRun.isEmpty()&&txt(result,"run_id")!=expectedRun)||(!expectedTask.isEmpty()&&txt(result,"task_id")!=expectedTask))
                    throw std::runtime_error("原始运行/任务身份不同");
                if(loadedFile!=QFileInfo(path->text()).absoluteFilePath())throw std::runtime_error("原始路径已变化");
                view=std::move(result);render();
            }else if(name=="config"){loadRows(result);cfgState->setText("工程绑定已读取；编辑并预览。");}
            else if(name=="preview"){
                reviewDigest=txt(result,"review_digest");if(reviewDigest.size()!=64)throw std::runtime_error("缺少有效审阅摘要");
                diff->setPlainText(txt(result,"diff")+"\n审阅摘要 "+reviewDigest);
                cfgState->setText("只预览，未写入。核对后显式接受。");
            }else if(name=="apply"){
                if(!result.value("committed",false))throw std::runtime_error("没有实际提交");
                reviewDigest.clear();tmp.reset();clearReport("配置已变更，旧观察可能不再适用，请重新核验。");
                cfgState->setText("已实际写入受审阅配置。");if(applied)applied();
            }
        }catch(const std::exception& e){
            if(name=="report")clearReport(QString::fromUtf8(e.what()).left(600));else{reviewDigest.clear();status->setText(QString::fromUtf8(e.what()).left(600));}
        }
        sync();
    }
    void render(){
        bySeq.clear();for(const auto& r:view.at("samples"))bySeq.emplace(r.at("event_seq").get<std::uint64_t>(),&r);
        {QSignalBlocker blocker(domain);domain->clear();domain->addItem("全部域","");
            for(auto& d:view.at("domains"))domain->addItem(txt(d,"clock"),txt(d,"clock"));}
        state->setText(QString("实际观察证据完整 · %1 行 · %2 唯一关联 · %3 未关联 · 非 CDC 签核")
            .arg(num(view.at("observation_rows")),num(view.at("link_count")),num(view.at("unlinked_count"))));
        state->setToolTip("运行 "+txt(view,"run_id")+" / "+txt(view,"task_id")+"\n原始 SHA256 "+txt(view,"raw_sha256"));
        renderDomain();
    }
    const J& eventAt(const J& seq)const{return *bySeq.at(seq.get<std::uint64_t>());}
    void renderDomain(){
        samples->setRowCount(0);links->setRowCount(0);unlinked->setRowCount(0);
        if(!view.is_object())return;
        auto selected=domain->currentData().toString();
        domainNote->setText("比较全局 fs，不比较不同域本地 tick。");
        for(const auto& d:view.at("domains"))if(txt(d,"clock")==selected)
            domainNote->setText(QString("%1 · 周期 %2 fs · 首边沿 %3 fs · 代次 %4 · 未知 %5")
                .arg(txt(d,"edge"),txt(d,"period_fs"),txt(d,"phase_fs"),num(d.at("epoch")),num(d.at("unknown_rows"))));
        for(auto& r:view.at("samples"))if(selected.isEmpty()||txt(r,"domain")==selected)
            row(samples,{txt(r,"sim_time_fs"),num(r.at("epoch")),num(r.at("tick")),txt(r,"field"),txt(r,"actual"),num(r.at("event_seq"))},r);
        for(auto& l:view.at("links")){
            const auto& a=eventAt(l.at("source_event_seq"));const auto& b=eventAt(l.at("target_event_seq"));
            if(selected.isEmpty()||txt(a,"domain")==selected||txt(b,"domain")==selected)
                row(links,{txt(a,"domain"),txt(a,"sim_time_fs"),txt(b,"domain"),txt(b,"sim_time_fs"),txt(l,"token")},l);
        }
        for(auto& u:view.at("unlinked")){
            const auto& r=eventAt(u.at("event_seq"));
            if(selected.isEmpty()||txt(r,"domain")==selected)
                row(unlinked,{txt(r,"domain"),txt(r,"sim_time_fs"),txt(r,"actual"),reason(txt(u,"reason"))},r);
        }
        auto cap=[](QTableWidget* t){return t->rowCount()>=maxShown;};
        if(cap(samples)||cap(links)||cap(unlinked))domainNote->setText(domainNote->text()+" · 界面限前10000行（原始统计保留）");
        syncSelection();
    }
    J selectedEvent(bool target=false)const{
        if(!view.is_object())return nullptr;
        if(detail->currentIndex()==0)return chosen(samples);
        if(detail->currentIndex()==2)return chosen(unlinked);
        if(detail->currentIndex()==1){
            auto l=chosen(links);if(l.is_object())return eventAt(l.at(target?"target_event_seq":"source_event_seq"));
        }
        return nullptr;
    }
    void syncSelection(){
        auto selected=selectedEvent();
        jump->setEnabled(!busy()&&selected.is_object());
        jumpTarget->setVisible(detail->currentIndex()==1);
        jumpTarget->setEnabled(!busy()&&detail->currentIndex()==1&&selected.is_object());
        if(selected.is_object())sampleNote->setText(txt(selected,"domain")+" · "+txt(selected,"sample_region")+" · 事件 "+num(selected.at("event_seq")));
        else sampleNote->setText("选择实际样本或关联。");
    }
    void locate(bool target){
        auto selected=selectedEvent(target);if(!selected.is_object())return;
        selected["raw_sha256"]=view.at("raw_sha256");eventLocator=selected;deepAttempted=false;
        // EventEvidencePanel's authoritative originalDigest is the 32-byte
        // binary hash, not the 64-character display/CLI hex representation.
        const auto hash=txt(view,"raw_sha256").toLatin1();
        const auto originalDigest=QByteArray::fromHex(hash);
        if(originalDigest.size()!=32||originalDigest.toHex()!=hash){
            eventLocator=nullptr;state->setText("原始指纹格式无效，没有跳转。");return;
        }
        detail->setCurrentIndex(3);
        event->load(loadedFile,txt(view,"run_id"),txt(view,"task_id"),originalDigest);
    }
    void loadRows(const J& doc){
        loadingConfig=true;QSignalBlocker bc(config);config->setRowCount(0);
        auto name=[&](const J& id,const char* group)->QString{for(auto& x:doc.at(group))if(x.at("id")==id)return txt(x,"name");return {};};
        const auto& ext=doc.at("extensions");
        if(ext.contains("p07_multiclock")){
            const auto& m=ext.at("p07_multiclock");precision->setText(txt(m,"precision_fs"));
            auto append=[&](const J& x,bool main){
                const J *clock=nullptr,*reset=nullptr;
                for(auto& r:doc.at("clock_domains"))if(r.at("id")==x.at("clock_id"))clock=&r;
                for(auto& r:doc.at("resets"))if(r.at("id")==x.at("reset_id"))reset=&r;
                if(!clock||!reset)throw std::runtime_error("时钟 / 复位绑定失效");
                QStringList gates,windows;for(auto& g:x.at("gate_port_ids"))gates<<name(g,"ports");
                if(!main)for(auto& r:x.at("reset_windows_fs"))windows<<txt(r,"start")+":"+txt(r,"end");
                row(config,{txt(*clock,"name"),txt(*reset,"name"),txt(*clock,"edge"),txt(*reset,"polarity"),
                    txt(x,"period_fs"),txt(x,"phase_fs"),gates.join(","),name(x.at("token_port_id"),"ports"),windows.join(",")});
            };
            append(m.at("primary"),true);for(auto& x:m.at("observers"))append(x,false);
        }else{
            const auto& clock=doc.at("clock_domains").at(0);const auto& reset=doc.at("resets").at(0);
            const auto& p=doc.at("channels").at(0).at("protocol");
            auto token=p.at("request_payload").empty()?QString():name(p.at("request_payload").at(0),"ports");
            precision->setText("1000");
            row(config,{txt(clock,"name"),txt(reset,"name"),txt(clock,"edge"),txt(reset,"polarity"),"10000000","5000000",
                name(p.at("request_valid"),"ports")+","+name(p.at("request_ready"),"ports"),token,""});
        }
        for(int c:{0,1,2,3,8})config->item(0,c)->setFlags(config->item(0,c)->flags()&~Qt::ItemIsEditable);
        loadingConfig=false;invalidate();sync();
    }
    void previewConfig(){
        if(!readyToWrite()){cfgState->setText("工程有未保存修改、运行任务或上下文已变化；没有写入。");sync();return;}
        try{
            auto cell=[&](int r,int c){auto* i=config->item(r,c);return i?i->text().trimmed():QString();};
            J cfg={{"schema","svut.multiclock.v1"},{"precision_fs",precision->text().trimmed().toStdString()},
                {"observers",J::array()},{"links",J::array()}};
            for(int r=0;r<config->rowCount();++r){
                J d={{"clock",cell(r,0).toStdString()},{"reset",cell(r,1).toStdString()},{"edge",cell(r,2).toStdString()},
                    {"polarity",cell(r,3).toStdString()},{"period_fs",cell(r,4).toStdString()},{"phase_fs",cell(r,5).toStdString()},
                    {"gate",J::array()},{"token",cell(r,7).toStdString()}};
                for(auto& g:cell(r,6).split(','))d["gate"].push_back(g.trimmed().toStdString());
                if(!r)cfg["primary"]=d;
                else{
                    d["reset_windows_fs"]=J::array();
                    for(auto& f:cell(r,8).split(',')){
                        auto pair=f.split(':');if(pair.size()!=2)throw std::runtime_error("复位窗口必须为 start:end");
                        d["reset_windows_fs"].push_back({{"start",pair[0].trimmed().toStdString()},{"end",pair[1].trimmed().toStdString()}});
                    }
                    cfg["observers"].push_back(d);cfg["links"].push_back({{"source",cfg.at("primary").at("clock")},{"target",d.at("clock")}});
                }
            }
            invalidate();tmp=std::make_unique<QTemporaryFile>();if(!tmp->open())throw std::runtime_error("不能建立私有审阅配置");
            auto bytes=q(cfg.dump()).toUtf8();if(tmp->write(bytes)!=bytes.size()||!tmp->flush())throw std::runtime_error("审阅配置写入失败");
            tmp->close();start("preview",{"project-ir","multiclock",project,tmp->fileName()});
        }catch(const std::exception& e){invalidate();cfgState->setText(QString::fromUtf8(e.what()));sync();}
    }
};
MulticlockPanel::MulticlockPanel(QWidget* parent):QWidget(parent),d(new Impl(this)){}
MulticlockPanel::~MulticlockPanel(){delete d;}
void MulticlockPanel::setProject(const QString& root,const QString& cli){d->bind(root,cli);}
void MulticlockPanel::setRunContext(const QString& raw,const QString& run,const QString& task,const QByteArray& sha){d->setRun(raw,run,task,sha);}
void MulticlockPanel::setAppliedHandler(std::function<void()> handler){d->applied=std::move(handler);}
void MulticlockPanel::setReadyHandler(std::function<bool()> handler){d->readyHandler=std::move(handler);d->sync();}
void MulticlockPanel::setBusyHandler(std::function<void(bool)> handler){d->busyHandler=std::move(handler);}
const J& MulticlockPanel::lastResult()const{return d->view;}
}
