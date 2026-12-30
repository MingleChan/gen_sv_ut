#include "gui/task_workspace.hpp"
#include "gui/editor.hpp"
#include "gui/event_evidence.hpp"
#include <QtWidgets>
namespace svut::desktop {
namespace {
QString text(const std::string& s){return QString::fromStdString(s);}
QString number(const std::optional<std::uint64_t>& x){return x?QString::number(qulonglong(*x)):QString{};}
QString shown(const QString& s){return s.isEmpty()?QString("未采集"):s;}
const std::array<int,6> defaults{Overview,Instructions,Stimulus,Regression,History,Regression};
}
TaskWorkspace::TaskWorkspace(QWidget* parent):QWidget(parent){
    setObjectName("taskWorkspace");setAccessibleName("四区共享任务选择与状态");
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(12,3,12,3);layout->setSpacing(3);
    auto* row=new QHBoxLayout;row->setSpacing(5);
    // This strip retains only shared selection/evidence controls. The
    // four-zone sidebar is the sole user navigation; old stage routes are
    // still logical identities for keyboard/deep links, not a second row of
    // hidden or duplicate buttons.
    summary=new QLabel;summary->setObjectName("workspaceContext");summary->setTextFormat(Qt::PlainText);
    summary->setAccessibleName("当前共享参数、任务、事务和时间窗");
    summary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);summary->setMinimumWidth(0);
    row->addWidget(summary,1);
    coverage=new QPushButton("配置覆盖率");coverage->setObjectName("workspaceCoverageConfig");
    coverage->setAutoDefault(false);coverage->setMaximumHeight(27);
    coverage->setToolTip("只设置现有运行页的 coverage 模式，不会启动仿真或声明覆盖率结果");
    row->addWidget(coverage);coverage->hide();
    connect(coverage,&QPushButton::clicked,this,[this]{if(onCoverage)onCoverage();});
    expand=new QPushButton("选择详情");expand->setObjectName("workspaceSelectionDetails");
    expand->setAutoDefault(false);expand->setCheckable(true);expand->setMaximumHeight(27);row->addWidget(expand);
    layout->addLayout(row);
    details=new QPlainTextEdit;details->setObjectName("workspaceSelectionText");
    details->setReadOnly(true);
    details->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
    details->setTabChangesFocus(true);
    details->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    details->setWordWrapMode(QTextOption::WrapAnywhere);
    details->setAccessibleName("完整工程路径、共享选择身份和实际采集范围");
    details->setFocusPolicy(Qt::StrongFocus);
    // A long path or wide failure identity remains fully readable/copyable,
    // without expanding the whole strip beyond a compact viewport.
    details->setFixedHeight(90);details->setMinimumWidth(0);
    details->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    layout->addWidget(details);details->hide();
    connect(expand,&QPushButton::toggled,details,&QWidget::setVisible);
    lastPages=defaults;setStage(0,Overview);refresh();
}
// Auxiliary workflow controls share the original one-line strip. The
// detailed panel contributes height only when the user explicitly opens it.
bool TaskWorkspace::dismissDetails(){
    if(!expand->isChecked()||!details->isVisible())return false;
    expand->setChecked(false);
    if(expand->isVisible()&&expand->isEnabled())expand->setFocus(Qt::ShortcutFocusReason);
    return true;
}
void TaskWorkspace::mountAccessory(QWidget* compact,QWidget* expanded){
    auto* vertical=qobject_cast<QVBoxLayout*>(layout());
    auto* row=vertical&&vertical->count()?qobject_cast<QHBoxLayout*>(vertical->itemAt(0)->layout()):nullptr;
    if(!row||!compact||!expanded)return;
    compact->setMaximumHeight(27);
    row->insertWidget(qMax(0,row->count()-1),compact);
    vertical->addWidget(expanded);
    expanded->hide();
}
void TaskWorkspace::mountTaskControl(QWidget* control){
    // One context-dependent task menu owned by the same strip; it is not
    // another stage/navigation bar. Repeated mounting is idempotent.
    if(!control||taskControl)return;
    auto* vertical=qobject_cast<QVBoxLayout*>(layout());
    auto* row=vertical&&vertical->count()?qobject_cast<QHBoxLayout*>(vertical->itemAt(0)->layout()):nullptr;
    if(!row)return;
    taskControl=control;
    control->setMaximumHeight(27);
    row->insertWidget(qMax(0,row->count()-1),control);
}
int TaskWorkspace::stageForPage(int page){
    if(page==Instructions||page==Review)return 1;
    if(page==Stimulus||page==Cases)return 2;
    if(page==Regression)return 3;
    if(page==History)return 4;
    return 0;
}
QString TaskWorkspace::stageName(int stage){
    static const QStringList labels{"接入","协议","激励","运行","调试","覆盖"};
    return labels.value(stage);
}
int TaskWorkspace::zoneForRoute(int stage,int page){
    // Review's old logical phase remains 1 for Ctrl+2/cache compatibility.
    // Its product primary belongs to Engineering in the new hierarchy.
    if(page==Overview||page==Ports||page==Parameters||page==Review)return 0;
    if(page==Instructions||page==Stimulus||page==Cases)return 1;
    // Run and Coverage intentionally share the old Regression page ID, but
    // not a user task zone, logical route, or displayed result surface.
    if(page==Regression)return stage==5?3:2;
    if(page==History)return 3;
    return 0;
}
QString TaskWorkspace::zoneName(int zone){
    static const QStringList names{"工程","用例与检查","运行","结果"};
    return names.value(zone);
}
int TaskWorkspace::route(int stage)const{return stage>=0&&stage<6?lastPages[std::size_t(stage)]:Overview;}
void TaskWorkspace::setStage(int stage,int page){
    if(stage<0||stage>=6)return;
    currentStage=stage;lastPages[std::size_t(stage)]=page;
    currentZone=zoneForRoute(stage,page);
    setProperty("workspaceStage",stage);
    setProperty("workspaceZone",currentZone);
    coverage->setVisible(page==Regression&&stage==5&&!project.isEmpty());
    // Mouse navigation can restore an unchanged archived row without
    // emitting currentItemChanged. Its own task must still regain focus
    // after a replay, even if the child has the same testcase and seed.
    if(stage==4)activateSource("history");
    refresh();
}
void TaskWorkspace::setCoverageEnabled(bool enabled){coverage->setEnabled(enabled&&!project.isEmpty());}
void TaskWorkspace::resetProject(const QString& root){
    ++generation;
    for(auto& s:sources){if(s.panel)s.panel->removeEventFilter(this);if(s.wave)s.wave->removeEventFilter(this);}
    sources.clear();project=root;paramId.clear();paramGroup.clear();paramRevision.clear();parameter.clear();paramValue.clear();focus.clear();shared.clear();
    lastPages=defaults;expand->setChecked(false);setStage(0,Overview);refresh();
}
void TaskWorkspace::setParameterGroup(const QString& id,const QString& name,const QString& revision){
    if(id==paramId&&name==paramGroup&&revision==paramRevision)return;
    if(!paramId.isEmpty()&&(paramId!=id||paramRevision!=revision)){parameter.clear();paramValue.clear();}
    paramId=id;paramGroup=name;paramRevision=revision;refresh();
}
void TaskWorkspace::selectParameter(const QString& name,const QString& value){
    if(project.isEmpty()||(name==parameter&&value==paramValue))return;
    parameter=name;paramValue=value;refresh();
}
void TaskWorkspace::clearTask(){
    for(const auto* k:{"case","registered","seed","run","task","eventSeq","domain","epoch","channel","transaction","beat","field","tick","timeFs","windowFirst","windowLast"})
        shared.remove(k);
}
void TaskWorkspace::selectCase(const QString& registeredName,bool registered){
    if(project.isEmpty()||registeredName.isEmpty())return;
    // Selecting the same testcase in another editor is not a new run
    // selection and must not destroy the original archived event.
    if(shared.value("case").toString()==registeredName&&shared.contains("run"))return;
    clearTask();focus="case";shared["case"]=registeredName;shared["registered"]=registered;refresh();
}
void TaskWorkspace::selectRunForm(const QString& registeredName,const QString& seed){
    if(project.isEmpty())return;
    clearTask();focus="form";shared["case"]=registeredName;shared["seed"]=seed;refresh();
}
bool TaskWorkspace::activeOwner(const QString& owner)const{
    return owner=="history"?currentStage==4:owner=="run"&&(currentStage==3||currentStage==5);
}
void TaskWorkspace::selectTask(const QString& owner,const QString& run,const QString& task,const QString& tc,const QString& seed){
    if(project.isEmpty())return;
    auto& s=sources[owner];
    if(s.run!=run||s.task!=task||s.tc!=tc||s.seed!=seed){s.event.reset();s.window.reset();}
    s.run=run;s.task=task;s.tc=tc;s.seed=seed;
    if(activeOwner(owner)||(focus==owner&&!run.isEmpty()))publish(owner);
}
void TaskWorkspace::bindEvidence(const QString& owner,EventEvidencePanel* panel,const QString& root){
    if(!panel||root!=project)return;
    auto& source=sources[owner];source.panel=panel;source.wave=panel->findChild<QWidget*>("miniWavePanel");
    if(source.wave)source.wave->installEventFilter(this);
    const auto serial=generation;QPointer<TaskWorkspace> guard(this);QPointer<QWidget> bound(panel);
    panel->setSelectionHandler([guard,bound,serial,owner](const events::Event* e){
        if(!guard||!bound||guard->generation!=serial)return;
        auto it=guard->sources.constFind(owner);
        if(it==guard->sources.cend()||it->panel!=bound)return;
        guard->acceptEvent(owner,e);
    });
}
void TaskWorkspace::acceptEvent(const QString& owner,const events::Event* event){
    auto it=sources.find(owner);if(it==sources.end())return;
    auto& s=it.value();
    if(!event){s.event.reset();s.window.reset();if(focus==owner)publish(owner);return;}
    const auto run=text(event->run),task=text(event->task);
    // EventEvidencePanel has validated exact original run/task/log. Never
    // parse a testcase or seed by splitting a task token.
    if(s.run!=run||s.task!=task){s.run=run;s.task=task;s.tc.clear();s.seed.clear();}
    if(!s.event||s.event->seq!=event->seq||s.event->run!=event->run||s.event->task!=event->task)
        s.window.reset();
    s.event=*event;
    if(activeOwner(owner)||focus==owner)publish(owner);
    updateWindow(owner);
}
void TaskWorkspace::activateSource(const QString& owner){
    const auto it=sources.constFind(owner);
    if(owner=="history"&&activeOwner(owner)&&it!=sources.cend()&&
       !it->run.isEmpty()&&!it->task.isEmpty()){
        publish(owner);
        return;
    }
    // An empty Run form is not newer evidence than the selected historical
    // transaction: keep it shared across non-producing stages.
    if(it!=sources.cend()&&!it->run.isEmpty()&&it->event&&
       (focus==owner||focus=="form"||focus=="case"||focus.isEmpty()))publish(owner);
}
void TaskWorkspace::publish(const QString& owner){
    const auto it=sources.constFind(owner);if(it==sources.cend())return;
    const auto& s=it.value();clearTask();focus=owner;
    shared["run"]=s.run;shared["task"]=s.task;shared["case"]=s.tc;shared["seed"]=s.seed;
    if(s.event){
        const auto& e=*s.event;
        if(text(e.run)==s.run&&text(e.task)==s.task){
            shared["eventSeq"]=QString::number(qulonglong(e.seq));shared["domain"]=text(e.domain);shared["epoch"]=number(e.epoch);
            shared["channel"]=text(e.channel);shared["transaction"]=number(e.input_seq);shared["beat"]=number(e.beat);
            shared["field"]=text(e.field);shared["tick"]=number(e.tick);shared["timeFs"]=number(e.time_fs);
            if(s.window){shared["windowFirst"]=QString::number(qulonglong(s.window->first));shared["windowLast"]=QString::number(qulonglong(s.window->second));}
        }
    }
    refresh();
}
void TaskWorkspace::updateWindow(const QString& owner){
    auto it=sources.find(owner);if(it==sources.end())return;
    auto& s=it.value();auto* wave=s.wave.data();auto old=s.window;
    s.window.reset();
    if(s.event&&wave&&wave->property("miniWaveState").toString()=="ready"){
        const auto lo=wave->property("miniWaveFirstTick"),hi=wave->property("miniWaveLastTick");
        bool a=false,b=false;const auto first=lo.toULongLong(&a),last=hi.toULongLong(&b);
        if(lo.isValid()&&hi.isValid()&&a&&b&&first<=last)s.window=std::pair<std::uint64_t,std::uint64_t>{first,last};
    }
    if(s.window!=old&&focus==owner)publish(owner);
}
bool TaskWorkspace::eventFilter(QObject* watched,QEvent* event){
    if(event->type()==QEvent::DynamicPropertyChange){
        const auto* change=static_cast<QDynamicPropertyChangeEvent*>(event);
        if(change->propertyName()=="miniWaveFirstTick"||change->propertyName()=="miniWaveLastTick"||change->propertyName()=="miniWaveState"){
            for(auto it=sources.cbegin();it!=sources.cend();++it)if(it->wave.data()==watched){
                const auto owner=it.key();const auto serial=generation;QPointer<QObject> old(watched);
                // Both bounds are published by the wave renderer in one
                // synchronous refresh. Read the coherent pair next turn.
                QTimer::singleShot(0,this,[this,owner,serial,old]{
                    if(generation!=serial||!old)return;
                    auto now=sources.constFind(owner);if(now!=sources.cend()&&now->wave.data()==old.data())updateWindow(owner);
                });
                break;
            }
        }
    }
    return QWidget::eventFilter(watched,event);
}
void TaskWorkspace::refresh(){
    shared["project"]=project;shared["parameterId"]=paramId;shared["parameterGroup"]=paramGroup;shared["parameterIdentity"]=paramRevision;shared["parameter"]=parameter;shared["parameterValue"]=paramValue;
    shared["origin"]=focus;setProperty("workspaceSelection",shared);
    const auto get=[&](const char* key){return shared.value(key).toString();};
    QString origin=focus=="history"?"历史":focus=="run"?"运行结果":focus=="case"?"用例配置":focus=="form"?"待运行配置":"未选择";
    QString shortText=QString("参数组 %1").arg(shown(paramGroup));
    if(!parameter.isEmpty())shortText+=" / "+parameter+(paramValue.isEmpty()?QString{}:"="+paramValue);
    if(!get("case").isEmpty())shortText+=" · "+get("case");
    if(!get("seed").isEmpty())shortText+=" · seed "+get("seed");
    if(!get("field").isEmpty())shortText+=" · "+get("field");
    if(!get("transaction").isEmpty())shortText+=" · 输入序号 "+get("transaction");
    if(!get("windowFirst").isEmpty())shortText+=" · "+get("windowFirst")+"–"+get("windowLast")+" 拍";
    fullText=project.isEmpty()?"未打开工程；选择工程后共享任务身份与原始事件。":
        QString("工程 %1 · 参数组 %2 · 参数 %3 · 来源 %4\n用例 %5 · 原始 seed %6 · 运行 %7 · 任务 %8\n域 %9 · epoch %10 · 通道 %11 · 输入序号 %12 · beat %13 · 字段 %14 · 事件 # %15 · tick %16 · fs %17 · 实际时间窗 %18 – %19 拍")
        .arg(QFileInfo(project).fileName(),shown(paramGroup),shown(parameter+(paramValue.isEmpty()?QString{}:"="+paramValue)),origin)
        .arg(shown(get("case")),shown(get("seed")),shown(get("run")),shown(get("task")))
        .arg(shown(get("domain")),shown(get("epoch")),shown(get("channel")),shown(get("transaction")))
        .arg(shown(get("beat")),shown(get("field")),shown(get("eventSeq")),shown(get("tick")))
        .arg(shown(get("timeFs")),shown(get("windowFirst")),shown(get("windowLast")));
    if(!project.isEmpty())fullText.prepend("完整工程路径 "+project+"\n");
    summary->setProperty("workspaceShort",project.isEmpty()?QString("未打开工程"):shortText);
    summary->setToolTip("<pre>"+fullText.toHtmlEscaped()+"</pre>");summary->setAccessibleDescription(fullText);
    // Do not reset cursor, selection or scroll position on a background
    // refresh with the same actual identity.
    if(details->toPlainText()!=fullText){details->setPlainText(fullText);details->setAccessibleDescription(fullText);}
    elide();QTimer::singleShot(0,this,[this]{elide();});
}
void TaskWorkspace::elide(){
    const auto source=summary->property("workspaceShort").toString();
    summary->setText(summary->fontMetrics().elidedText(source,Qt::ElideRight,qMax(0,summary->width())));
}
void TaskWorkspace::resizeEvent(QResizeEvent* event){QWidget::resizeEvent(event);elide();}
}
