#include "gui/event_evidence.hpp"
#include "gui/event_timeline.hpp"
#include "gui/event_values.hpp"
#include "gui/ev05_source_panel.hpp"
#include "gui/mini_wave.hpp"
#include "gui/wave_jump.hpp"
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QScrollArea>
#include <QtConcurrent/QtConcurrentRun>

namespace svut::desktop {
namespace {
struct Load {
    std::shared_ptr<events::Index> index;
    QString error;
};
QString text(const std::string& s) { return QString::fromStdString(s); }
}
EventEvidencePanel::EventEvidencePanel(QWidget* parent):QWidget(parent) {
    setObjectName("eventEvidencePanel");
    auto* layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(4);
    auto* tools=new QHBoxLayout;
    tools->setContentsMargins(0,0,0,0);tools->setSpacing(4);
    status=new QLabel;
    status->setObjectName("eventEvidenceStatus");
    status->setAccessibleName("V2事件证据");
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    status->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Minimum);
    layout->addWidget(status);
    cancel=new QPushButton("取消索引");
    cancel->setObjectName("cancelEventEvidence");
    cancel->setAutoDefault(false);
    toggle=new QPushButton("事务时间轴");
    toggle->setObjectName("eventTimelineToggle");
    first=new QPushButton("定位首错");
    first->setObjectName("eventTimelineFirst");
    first->setToolTip("定位原始首错 event_seq，即使没有采样时间也不制造时刻。");
    deep=new QPushButton("深追踪");
    deep->setObjectName("eventTimelineDeep");
    deep->setToolTip("明确请求同一日志快照的有界 32 MiB 前段记录及首错窗口；后台加载，不扫描其他运行。");
    valueToggle=new QPushButton("值与位差异");
    valueToggle->setObjectName("eventValueToggle");
    valueToggle->setAccessibleName("展开选中原始事件的值与四态位差异");
    waveToggle=new QPushButton("微波形");waveToggle->setObjectName("eventMiniWaveToggle");
    waveToggle->setAccessibleName("查看原始波形、实际采样或有界事务轨迹");
    jumpToggle=new QPushButton("跳转波形");jumpToggle->setObjectName("eventWaveJumpToggle");
    sourceToggle=new QPushButton("对应源码");sourceToggle->setObjectName("eventSourceToggle");
    sourceToggle->setAccessibleName("只读查看已核对快照版本的对应 RTL 源码候选");
    for(auto b:{toggle,first,deep,waveToggle,jumpToggle,sourceToggle,valueToggle,cancel}){b->setAutoDefault(false);tools->addWidget(b);}
    tools->addStretch(1);
    layout->addLayout(tools);
    timelinePanel=new EventTimelinePanel(this);layout->addWidget(timelinePanel);
    wavePanel=new MiniWavePanel(this);layout->addWidget(wavePanel);
    wavePanel->setEventSelector([this](std::uint64_t seq){timelinePanel->selectEventSeq(seq);});
    wavePanel->setWindowHandler([this](std::optional<std::uint64_t> fromFs,std::optional<std::uint64_t> toFs){
        activeWindowFromFs=fromFs;activeWindowToFs=toFs;
        jumpContext.window_from_fs=fromFs;jumpContext.window_to_fs=toFs;
        setProperty("eventWindowFromFs",fromFs?QVariant::fromValue(qulonglong(*fromFs)):QVariant());
        setProperty("eventWindowToFs",toFs?QVariant::fromValue(qulonglong(*toFs)):QVariant());
    });
    connect(waveToggle,&QPushButton::clicked,this,[this]{
        if(!data)return;
        if(!waveCenter&&timelinePanel->hasFirst()){
            expanded=true;updateActions();timelinePanel->selectFirst();
        }
        if(!waveCenter)return;
        waveOpen=!waveOpen;updateActions();
    });
    jumpPanel=new WaveJumpPanel(this);layout->addWidget(jumpPanel);
    connect(jumpToggle,&QPushButton::clicked,this,[this]{
        if(!data)return;
        if(!waveCenter&&timelinePanel->hasFirst()){
            expanded=true;updateActions();timelinePanel->selectFirst();
        }
        if(!waveCenter)return;
        jumpContext.window_from_fs=activeWindowFromFs;
        jumpContext.window_to_fs=activeWindowToFs;
        jumpPanel->bind(data,*waveCenter,jumpContext,selectedPath);
        jumpOpen=!jumpOpen;updateActions();
    });
    sourcePanel=new Ev05SourcePanel(this);layout->addWidget(sourcePanel);
    sourcePanel->setReturnHandler([this](const svut::ev05::SourceLinkRequest&){
        // EV05-02: returning from source view preserves original task, selected field & time window!
        sourceOpen=false;updateActions();
    });
    connect(sourceToggle,&QPushButton::clicked,this,[this]{
        if(!data)return;
        if(!waveCenter&&timelinePanel->hasFirst()){
            expanded=true;updateActions();timelinePanel->selectFirst();
        }
        if(!waveCenter)return;
        sourceOpen=!sourceOpen;
        if(sourceOpen){
            svut::ev05::SourceLinkRequest req;
            req.file_path=sourceRtlPath.toStdString();
            req.expected_sha256=sourceExpectedSha.toStdString();
            req.signal_field=selectedField.toStdString();
            req.run_id=selectedRun.toStdString();
            req.task_id=selectedTask.toStdString();
            req.window_from_fs=activeWindowFromFs;
            req.window_to_fs=activeWindowToFs;
            sourcePanel->inspectSource(req);
        }
        updateActions();
    });
    // Inline collapsible panel: preserve the compact timeline and avoid a
    // second window; the selected source record is copied into D03 directly.
    valueScroll=new QScrollArea(this);valueScroll->setObjectName("eventValueScroll");
    valueScroll->setWidgetResizable(true);valueScroll->setFrameShape(QFrame::NoFrame);
    valueScroll->setMinimumHeight(300);valueScroll->setMaximumHeight(420);
    valuePanel=new EventValuePanel;valueScroll->setWidget(valuePanel);
    layout->addWidget(valueScroll);
    connect(valueToggle,&QPushButton::clicked,this,[this]{
        if(!data||!selectedValue||!expanded)return;
        valueOpen=!valueOpen;updateActions();
    });
    timelinePanel->setSelectionHandler([this](const events::Event* e){selectEvent(e);});
    connect(cancel,&QPushButton::clicked,this,[this]{
        stop();
        clearData();
        setState("cancelled","事件索引已取消；未发布部分或旧任务证据。");
    });
    connect(toggle,&QPushButton::clicked,this,[this]{
        if(!data)return;
        expanded=!expanded;updateActions();
    });
    connect(first,&QPushButton::clicked,this,[this]{
        if(!data)return;
        expanded=true;updateActions();timelinePanel->selectFirst();
    });
    connect(deep,&QPushButton::clicked,this,[this]{
        if(!data||deepScope)return;
        // Keep the original source identity + exact digest even when the
        // caller had no archived digest. Never reinterpret a replaced file.
        auto old=data->source;expanded=true;
        startLoad(selectedPath,selectedRun,selectedTask,selectedDigest,true,std::move(old));
    });
    reset();
}
EventEvidencePanel::~EventEvidencePanel() {
    stop();selectionHandler={};stateHandler={};timelinePanel->setSelectionHandler({});wavePanel->setEventSelector({});wavePanel->setWindowHandler({});clearData();
}

void EventEvidencePanel::setSelectionHandler(Selection handler) {
    selectionHandler=std::move(handler);
    // Rebind through the existing validated selection callback.
    timelinePanel->setSelectionHandler([this](const events::Event* e){selectEvent(e);});
}

void EventEvidencePanel::setWaveSource(mini_wave::Context context){
    if(context.wave&&(context.wave->run!=selectedRun.toStdString()||context.wave->task!=selectedTask.toStdString())){
        context={};context.reason="原波形上下文不属于当前运行与任务";
    }
    waveContext=std::move(context);
    if(data&&waveCenter)wavePanel->bind(data,*waveCenter,waveContext,selectedPath);
}
void EventEvidencePanel::setWaveJumpSource(wave_jump::Context context){
    if(context.source&&(context.source->run!=selectedRun.toStdString()||context.source->task!=selectedTask.toStdString())){
        context={};context.reason="原波形不属于当前运行与任务";
    }
    if(selectedDigest.size()==32)context.original_event_sha256=selectedDigest.toHex().toStdString();
    if(!waveContext.wave&&context.source&&selectedDigest.size()==32&&
        context.source->event_sha256==context.original_event_sha256&&
        context.source->wave.bytes>16*1024*1024&&context.source->wave.path.ends_with(".vcd")){
        waveContext.reason="原始 VCD 超过 16 MiB，内嵌视图仅显示事件证据。选择“跳转波形”可用外部查看器，打开前将再核对原文件";
        if(data&&waveCenter)wavePanel->bind(data,*waveCenter,waveContext,selectedPath);
    }
    if(!context.window_from_fs&&activeWindowFromFs)context.window_from_fs=activeWindowFromFs;
    if(!context.window_to_fs&&activeWindowToFs)context.window_to_fs=activeWindowToFs;
    jumpContext=std::move(context);
    if(data&&waveCenter)jumpPanel->bind(data,*waveCenter,jumpContext,selectedPath);
}
void EventEvidencePanel::setSourceProof(const QString& rtlPath,const QString& expectedSha256){
    sourceRtlPath=rtlPath;sourceExpectedSha=expectedSha256;
}
void EventEvidencePanel::setDecodeContext(const QString& root,const nlohmann::json& proof,const QString& run){
    const auto state=property("eventState").toString();
    if(run==selectedRun&&(state=="loading"||state=="ready"||state=="incomplete"))
        valuePanel->setDecodeContext(root,proof,run);
    else valuePanel->setDecodeContext({},nlohmann::json::object(),{});
}
void EventEvidencePanel::selectEvent(const events::Event* event) {
    if(!event){
        selectedValue=false;valueOpen=false;valuePanel->reset();selectedField.clear();
        waveCenter.reset();waveOpen=false;wavePanel->reset();jumpOpen=false;jumpPanel->reset();sourceOpen=false;sourcePanel->reset();updateActions();
        if(selectionHandler)selectionHandler(nullptr);
        return;
    }
    try {
        if(!data||event->run!=selectedRun.toStdString()||event->task!=selectedTask.toStdString()||
            QFileInfo(selectedPath).canonicalFilePath()!=selectedPath||
            events::file_identity(selectedPath.toStdString())!=data->source.identity)
            throw std::runtime_error("所选事件日志已变化");
        valuePanel->setEvent(*event);selectedValue=true;
        selectedField=text(event->field);
        setProperty("eventSelectedTask",selectedTask);
        setProperty("eventSelectedField",selectedField);
        if(!waveCenter||*waveCenter!=event->seq){
            waveCenter=event->seq;wavePanel->bind(data,*waveCenter,waveContext,selectedPath);
            jumpPanel->bind(data,*waveCenter,jumpContext,selectedPath);
        }
        updateActions();
        if(selectionHandler)selectionHandler(event);
    }catch(const std::exception& e){
        // The selection signal can be emitted within a model currentChanged
        // callback. Clear downstream evidence immediately, then reset the
        // model outside the current selection traversal.
        valuePanel->reset("选中事件证据已变化");selectedValue=false;valueOpen=false;selectedField.clear();
        waveCenter.reset();waveOpen=false;wavePanel->reset();jumpOpen=false;jumpPanel->reset();sourceOpen=false;sourcePanel->reset();
        if(selectionHandler)selectionHandler(nullptr);
        setState("error",QString("事件证据不可用：")+QString::fromUtf8(e.what()));
        const auto request=generation;
        QTimer::singleShot(0,this,[this,request]{
            if(request!=generation)return;stop();clearData();updateActions();
        });
    }
}
void EventEvidencePanel::stop() {
    ++generation;
    if (cancelled) cancelled->store(true,std::memory_order_relaxed);
    cancelled.reset();
}
bool EventEvidencePanel::selectExactCoverageEvent(const nlohmann::json& locator) try {
    if(!data||!property("eventOriginalVerified").toBool()||!locator.is_object()||
       !locator.contains("event_seq")||!locator.at("event_seq").is_number_unsigned()||
       locator.value("run_id",std::string{})!=data->summary.run||
       locator.value("task_id",std::string{})!=data->summary.task||
       locator.value("raw_sha256",std::string{})!=data->source.digest||
       events::file_identity(selectedPath.toStdString())!=data->source.identity)return false;
    const auto seq=locator.at("event_seq").get<std::uint64_t>();
    const auto exact=[&](const events::Event& e){
        const auto num=[&](const char* name,const std::optional<std::uint64_t>& n){
            if(!locator.contains(name)||locator.at(name).is_null())return true;
            return locator.at(name).is_number_unsigned()&&n&&*n==locator.at(name).get<std::uint64_t>();
        };
        return e.seq==seq&&e.run==data->summary.run&&e.task==data->summary.task&&
            locator.value("domain",std::string{})==e.domain&&locator.value("channel",std::string{})==e.channel&&
            num("epoch",e.epoch)&&num("input_seq",e.input_seq)&&num("tick",e.tick)&&num("beat",e.beat);
    };
    bool retained=data->summary.first&&exact(*data->summary.first);
    for(const auto& [tick,rows]:data->window){(void)tick;for(const auto& e:rows)if(exact(e))retained=true;}
    for(const auto& e:data->deep)if(exact(e))retained=true;
    if(!retained||!timelinePanel->selectEventSeq(seq))return false;
    expanded=true;updateActions();return true;
}catch(...){return false;}
void EventEvidencePanel::updateActions(){
    const auto state=property("eventState").toString();
    const bool usable=bool(data)&&(state=="ready"||state=="incomplete");
    toggle->setVisible(usable);toggle->setEnabled(usable);
    toggle->setText(expanded?"收起时间轴":"事务时间轴");
    first->setVisible(usable);first->setEnabled(usable&&timelinePanel->hasFirst());
    deep->setVisible(usable);deep->setEnabled(usable&&!deepScope);
    deep->setText(deepScope?"深追踪已加载":"深追踪");
    timelinePanel->setVisible(usable&&expanded);
    const bool valueAvailable=usable&&expanded&&selectedValue;
    valueToggle->setVisible(valueAvailable);valueToggle->setEnabled(valueAvailable);
    valueToggle->setText(valueOpen?"收起位差异":"值与位差异");
    valueScroll->setVisible(valueAvailable&&valueOpen);
    const bool waveAvailable=usable&&(waveCenter.has_value()||timelinePanel->hasFirst());
    waveToggle->setVisible(waveAvailable);waveToggle->setEnabled(waveAvailable);
    waveToggle->setText(waveOpen?"收起微波形":"微波形");
    const bool showWave=usable&&waveOpen&&waveCenter.has_value();
    wavePanel->setVisible(showWave);wavePanel->setActive(showWave);
    jumpToggle->setVisible(waveAvailable);jumpToggle->setEnabled(waveAvailable);
    jumpToggle->setText(jumpOpen?"收起跳转":"跳转波形");
    const bool showJump=usable&&jumpOpen&&waveCenter.has_value();
    jumpPanel->setVisible(showJump);jumpPanel->setActive(showJump);
    sourceToggle->setVisible(waveAvailable);sourceToggle->setEnabled(waveAvailable);
    sourceToggle->setText(sourceOpen?"收起源码":"对应源码");
    sourcePanel->setVisible(usable&&sourceOpen&&waveCenter.has_value());
}
void EventEvidencePanel::setState(const QString& state,const QString& message) {
    setProperty("eventState",state);
    status->setProperty("eventState",state);
    status->setText(message);
    status->setToolTip(message.toHtmlEscaped());
    cancel->setVisible(state=="loading");
    cancel->setEnabled(state=="loading");
    if(state=="error"||state=="legacy"||state=="cancelled"||state=="idle")
        valuePanel->setDecodeContext({},nlohmann::json::object(),{});
    updateActions();
    setVisible(state!="idle");
    if(stateHandler)stateHandler();
}
void EventEvidencePanel::clearData() {
    // Clear exact selected event while the previous source is still alive.
    timelinePanel->clear();
    valuePanel->reset();selectedValue=false;valueOpen=false;selectedField.clear();
    wavePanel->reset();waveCenter.reset();waveOpen=false;activeWindowFromFs.reset();activeWindowToFs.reset();
    sourcePanel->reset();sourceOpen=false;
    data.reset();
    for (auto* widget:{static_cast<QWidget*>(this),static_cast<QWidget*>(status)}) {
        widget->setProperty("eventRunId",QString());
        widget->setProperty("eventTaskId",QString());
        widget->setProperty("eventCount",QVariant::fromValue(qulonglong(0)));
        widget->setProperty("eventFailureCount",QVariant::fromValue(qulonglong(0)));
        widget->setProperty("eventFirstSeq",QVariant::fromValue(qulonglong(0)));
        widget->setProperty("eventWindowTicks",0);
        widget->setProperty("eventWindowTruncated",false);
        widget->setProperty("eventOriginalVerified",false);
        widget->setProperty("eventSourceSha256",QString());
        widget->setProperty("eventTimelineScope",QString());
    }
}
void EventEvidencePanel::reset() {
    stop();
    clearData();
    expanded=false;deepScope=false;waveContext={};jumpContext={};
    selectedPath.clear();selectedRun.clear();selectedTask.clear();selectedDigest.clear();
    setState("idle",{});
}
void EventEvidencePanel::load(QString path,QString expectedRun,QString expectedTask,QByteArray originalDigest) {
    expanded=false;waveContext={};jumpContext={};valuePanel->setDecodeContext({},nlohmann::json::object(),{});
    startLoad(std::move(path),std::move(expectedRun),std::move(expectedTask),std::move(originalDigest),false,{});
}
void EventEvidencePanel::startLoad(QString path,QString expectedRun,QString expectedTask,QByteArray originalDigest,
                                   bool wantDeep,std::optional<events::SourceStamp> expected) {
    stop();clearData();deepScope=wantDeep;
    selectedPath=path;selectedRun=expectedRun;selectedTask=expectedTask;selectedDigest=originalDigest;
    if (path.isEmpty()) {
        setState("error","事件证据未采集或原始日志不可读。");
        return;
    }
    if (QFileInfo(path).canonicalFilePath()!=path) {
        setState("error","事件证据路径失效。");
        return;
    }
    setState("loading",wantDeep?"正在后台加载同一快照的有界深追踪…":"正在后台加载事件证据…");
    auto token=std::make_shared<std::atomic_bool>(false);
    cancelled=token;
    const auto request=generation;
    auto* watcher=new QFutureWatcher<std::shared_ptr<Load>>(this);
    connect(watcher,&QFutureWatcher<std::shared_ptr<Load>>::finished,this,
            [this,watcher,request,token,path,expectedRun,expectedTask,originalDigest,wantDeep]{
        auto outcome=watcher->result();
        watcher->deleteLater();
        if (request!=generation || token->load(std::memory_order_relaxed)) return;
        cancelled.reset();
        if (!outcome->index) {
            clearData();
            setState("error","事件证据不可用："+outcome->error);
            return;
        }
        auto index=outcome->index;
        try {
            if (QFileInfo(path).canonicalFilePath()!=path ||
                events::file_identity(path.toStdString())!=index->source.identity)
                throw std::runtime_error("事件日志在加载后被替换或修改");
        } catch(const std::exception& e) {
            clearData();
            setState("error",QString("事件证据不可用：")+QString::fromUtf8(e.what()));
            return;
        }
        const bool originalVerified=originalDigest.size()==32 &&
            index->source.digest==originalDigest.toHex().toStdString();
        const auto& s=index->summary;
        if (!s.began) {
            setState("legacy","V1 旧日志：原始位宽、四态值、绝对时间未知，不构造 V2 事件。");
            return;
        }
        if (expectedRun.isEmpty() || expectedTask.isEmpty() ||
            text(s.run)!=expectedRun || text(s.task)!=expectedTask) {
            clearData();
            setState("error","事件 run/task 身份与所选运行不匹配；禁止归属或显示旧窗口。");
            return;
        }
        data=std::move(index);
        try{timelinePanel->setIndex(data,wantDeep?timeline::Scope::deep:timeline::Scope::window);}
        catch(const std::exception& e){
            clearData();setState("error",QString("事务时间轴不可用：")+QString::fromUtf8(e.what()));return;
        }
        const auto& summary=data->summary;
        const auto sequence=summary.first?summary.first->seq:0;
        for (auto* widget:{static_cast<QWidget*>(this),static_cast<QWidget*>(status)}) {
            widget->setProperty("eventRunId",expectedRun);
            widget->setProperty("eventTaskId",expectedTask);
            widget->setProperty("eventCount",QVariant::fromValue(qulonglong(summary.count)));
            widget->setProperty("eventFailureCount",QVariant::fromValue(qulonglong(summary.failures)));
            widget->setProperty("eventFirstSeq",QVariant::fromValue(qulonglong(sequence)));
            widget->setProperty("eventWindowTicks",int(data->window.size()));
            widget->setProperty("eventWindowTruncated",data->window_truncated);
            widget->setProperty("eventOriginalVerified",originalVerified);
            widget->setProperty("eventSourceSha256",text(data->source.digest));
            widget->setProperty("eventTimelineScope",wantDeep?"deep":"window");
        }
        auto message=QString("V2事件 %1 · 未通过 %2 · 首错 %3 · 窗口 %4 拍")
            .arg(qulonglong(summary.count)).arg(qulonglong(summary.failures))
            .arg(sequence?QString::number(qulonglong(sequence)):QString("无"))
            .arg(data->window.size());
        if (data->window_truncated||data->deep_truncated) message+=" · 明细已截断（计数完整）";
        if (!originalVerified) message+=" · 当前快照，未绑定原始指纹";
        if (!summary.complete()) message+=" · 证据未结束，仅为已观察前缀";
        setState(summary.complete()?"ready":"incomplete",message);
    });
    watcher->setFuture(QtConcurrent::run([path,originalDigest,token,wantDeep,expected]{
        auto result=std::make_shared<Load>();
        try {
            auto index=std::make_shared<events::Index>(events::index_file(path.toStdString(),wantDeep?events::deep_limit:0,[token]{
                return token->load(std::memory_order_relaxed);
            },expected));
            if (!originalDigest.isEmpty() && (originalDigest.size()!=32 ||
                index->source.digest!=originalDigest.toHex().toStdString()))
                throw std::runtime_error("原始日志指纹已变化");
            result->index=std::move(index);
        } catch(const std::exception& e) { result->error=QString::fromUtf8(e.what()); }
        return result;
    }));
}
}
