#include "gui/trust_hud.hpp"
#include "core/sv_text.hpp"
#include <QtWidgets>
#include <QtConcurrentRun>
#include <algorithm>
#include <set>

namespace svut::desktop {
namespace {
using J=nlohmann::json;
// Responsive top HUD: place independent readable field labels at their
// natural one-line widths, wrapping to the next row only when necessary.
// The last (applicability/reason) label always owns a full-width row.
// Unlike unequal grid contents in equal-width columns, this does not spend
// scarce vertical space wrapping short labels next to unused empty cells.
class HudFlow final : public QLayout {
    QList<QLayoutItem*> items;
public:
    explicit HudFlow(QWidget* parent):QLayout(parent) {
        setContentsMargins(10,1,10,2);
        setSpacing(0);
    }
    ~HudFlow() override {while(auto* item=takeAt(0))delete item;}
    void addItem(QLayoutItem* item) override {items.append(item);invalidate();}
    int count() const override {return int(items.size());}
    QLayoutItem* itemAt(int i) const override {return items.value(i,nullptr);}
    QLayoutItem* takeAt(int i) override {return i>=0&&i<items.size()?items.takeAt(i):nullptr;}
    Qt::Orientations expandingDirections() const override {return Qt::Horizontal;}
    bool hasHeightForWidth() const override {return true;}
    int heightForWidth(int width) const override {return arrange(QRect(0,0,width,0),false);}
    QSize sizeHint() const override {return {1000,heightForWidth(1000)};}
    QSize minimumSize() const override {
        // Width and row count depend on current text/viewport, so reserve
        // the true height via heightForWidth instead of a desktop minimum.
        int row=0;
        for(auto* item:items)if(auto* w=item->widget())row=qMax(row,w->fontMetrics().height());
        const auto m=contentsMargins();
        return {m.left()+m.right(),m.top()+m.bottom()+row*(items.size()>1?2:1)+1};
    }
    void setGeometry(const QRect& rect) override {QLayout::setGeometry(rect);arrange(rect,true);}
private:
    int arrange(const QRect& rect,bool place) const {
        const auto m=contentsMargins();
        const int left=rect.x()+m.left(), top=rect.y()+m.top();
        const int usable=qMax(1,rect.width()-m.left()-m.right());
        const int horizontal=usable<1050?6:10,vertical=1;
        int x=left,y=top,rowHeight=0;
        for(int i=0;i<items.size();++i) {
            auto* item=items.at(i);
            auto* label=qobject_cast<QLabel*>(item->widget());
            if(!label)continue;
            const bool notice=i==items.size()-1;
            if(notice&&x>left){x=left;y+=rowHeight+vertical;rowHeight=0;}
            const int natural=label->fontMetrics().horizontalAdvance(label->text())+
                              2*(label->margin()+label->frameWidth())+4;
            const int w=notice?usable:qMin(usable,qMax(1,natural));
            if(!notice&&x>left&&x+w>left+usable){x=left;y+=rowHeight+vertical;rowHeight=0;}
            const int h=qMax(label->fontMetrics().height(),label->heightForWidth(w));
            if(place)item->setGeometry(QRect(x,y,w,h));
            rowHeight=qMax(rowHeight,h);
            x+=w+horizontal;
        }
        return y-top+rowHeight+m.top()+m.bottom();
    }
};
QString stringValue(const J& object,const char* key,const QString& fallback={}) {
    if(!object.is_object())return fallback;
    auto found=object.find(key);
    return found!=object.end()&&found->is_string()?QString::fromStdString(found->get<std::string>()):fallback;
}
QString joined(const std::vector<std::string>& reasons) {
    QStringList result;for(const auto& reason:reasons)result<<QString::fromStdString(reason);
    result.removeDuplicates();return result.join("、");
}
QString problems(const J& identity) {
    if(!identity.is_object()||!identity.contains("problems")||!identity["problems"].is_array())return {};
    QStringList out;for(const auto& p:identity["problems"])if(p.is_string())out<<QString::fromStdString(p.get<std::string>());
    return out.join("、");
}
QString proofReasons(const J& proof) {
    if(!proof.is_object()||!proof.contains("finish_reasons"))return {};
    try{return joined(proof["finish_reasons"].get<std::vector<std::string>>());}catch(...){return {};}
}
J origin(const TrustHudEvidence& e) {
    if(!trust::valid_run(e.proof,e.run.toStdString()))return {};
    return e.proof["origin"];
}
}
QProcessEnvironment studioRunEnvironment() {
    auto env=QProcessEnvironment::systemEnvironment();
    const auto bin=QCoreApplication::applicationDirPath();
    const auto cli=bin+"/svut"
#ifdef Q_OS_WIN
        ".exe"
#endif
    ;
    env.insert("SVUT",cli);
    if (QFileInfo(cli).isFile()) {
        const auto sep=QDir::listSeparator();
        auto paths=env.value("PATH").split(sep,Qt::SkipEmptyParts);
        paths.removeAll(bin);
        paths.prepend(bin);
        env.insert("PATH",paths.join(sep));
    }
    // Exactly the actual run environment: strip our private Qt paths and
    // preserve user EDA search paths/license configuration.
    for (auto key : {"LD_LIBRARY_PATH","QT_PLUGIN_PATH","QT_QPA_PLATFORM_PLUGIN_PATH"}) {
        if (!env.contains(key)) continue;
        auto paths=env.value(key).split(QDir::listSeparator());
        for (const auto& own : {bin,bin+"/../lib",bin+"/../plugins",bin+"/platforms"})
            paths.removeAll(QDir::cleanPath(own));
        if (paths.empty()) env.remove(key);
        else env.insert(key,paths.join(QDir::listSeparator()));
    }
    return env;
}
trust::Request trustRunRequest(const QString& root,const QString& profile,const RunRequest& request,
                               const QProcessEnvironment& env){
    trust::Request captured;
    captured.project=sv::path_from_utf8(root.toUtf8().toStdString());
    captured.profile=profile.toStdString();
    captured.cli=env.value("SVUT","svut").toStdString();
    for(const auto& k:env.keys())captured.environment[k.toStdString()]=env.value(k).toUtf8().toStdString();
    std::set<std::string> cases;
    for(const auto& pair:request.pairs)if(!pair.first.isEmpty())cases.insert(pair.first.toStdString());
    if(cases.empty()&&!request.testcase.isEmpty())cases.insert(request.testcase.toStdString());
    captured.cases.assign(cases.begin(),cases.end());
    return captured;
}
TrustHudEvidence trustHudEvidence(const RunSummary& summary,const J& proof,const RunPair& selected){
    TrustHudEvidence info;
    if(summary.request.kind==RunKind::Tool || summary.request.runId.isEmpty())return info;
    info.run=summary.request.runId;info.proof=proof;
    QStringList execution,audit,qualification,verdict;
    bool formal=true;int collected=0;
    auto consume=[&](const std::optional<judge::Outcome>& result) {
        ++collected;
        if(!result){formal=false;execution<<"未采集";audit<<"UNVERIFIED";qualification<<"未采集";verdict<<"UNCHECKED";return;}
        const auto& j=*result;
        execution<<QString::fromStdString(judge::execution_key(j.context.execution));
        audit<<QString::fromStdString(j.audit);
        qualification<<QString::fromStdString(j.context.qualification);
        verdict<<QString::fromStdString(j.status());
        formal&=j.formal_pass();
        if(info.originalReason.isEmpty()&&!j.reason.empty())info.originalReason=QString::fromStdString(j.reason);
    };
    if(!selected.first.isEmpty()) {
        for(const auto& task:summary.tasks)if(task.pair==selected){consume(task.judgment);break;}
    } else if(summary.request.kind==RunKind::Regression) {
        for(const auto& task:summary.tasks)consume(task.judgment);
        formal&=summary.counts.collected&&summary.counts.tasks>0&&
                summary.counts.tasks==collected&&summary.counts.passed==collected;
    } else consume(summary.judgment);
    if(!collected)consume({});
    auto field=[](QStringList values){values.removeDuplicates();return values.join("/");};
    info.execution=field(execution);info.audit=field(audit);
    info.qualification=field(qualification);info.verdict=field(verdict);
    info.formal=formal&&collected>0;return info;
}
TrustHud::TrustHud(QWidget* parent):QWidget(parent) {
    setObjectName("trustHud");
    setAccessibleName("全局验证可信度与原始运行来源");
    auto* grid=new HudFlow(this);
    QSizePolicy sizing(QSizePolicy::Preferred,QSizePolicy::Minimum);
    sizing.setHeightForWidth(true); // top layout must reserve wrapped labels at narrow widths
    setSizePolicy(sizing);
    setAutoFillBackground(true);
    auto create=[&](const char* id,const char* accessible){
        auto* label=new QLabel;
        label->setObjectName(id);label->setAccessibleName(QString::fromUtf8(accessible));
        label->setTextFormat(Qt::PlainText);label->setWordWrap(true);label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
        grid->addWidget(label);
        return label;
    };
    projectLabel=create("trustProject","工程");
    parameterLabel=create("trustParameter","参数组");
    sourceLabel=create("trustSource","当前与原始运行来源");
    backendLabel=create("trustBackend","后端及实际工具标识");
    executionLabel=create("trustExecution","原始执行结论");
    auditLabel=create("trustAudit","原始审计结论");
    qualificationLabel=create("trustQualification","原始验证资格");
    versionLabel=create("trustVersion","当前与原始版本身份");
    applicableLabel=create("trustApplicability","当前适用性及过期原因");
    QFont emphasis=applicableLabel->font();emphasis.setBold(true);applicableLabel->setFont(emphasis);
    debounce.setSingleShot(true);
    connect(&debounce,&QTimer::timeout,this,[this]{check();});
    connect(&periodic,&QTimer::timeout,this,[this]{
        if(!root.isEmpty()&&!busy&&!working&&!debounce.isActive())schedule(0);
    });
    periodic.start(1500);
    connect(&files,&QFileSystemWatcher::fileChanged,this,[this]{invalidate();});
    connect(&files,&QFileSystemWatcher::directoryChanged,this,[this]{invalidate();});
    render();
}
void TrustHud::setText(QLabel* label,const QString& value){
    if(label->text()!=value){label->setText(value);label->setAccessibleDescription(value);label->setToolTip(value.toHtmlEscaped());}
}
void TrustHud::setContext(const QString& path,bool isDraft,bool isHistory,bool isBusy,const TrustHudEvidence& info){
    const auto key=path+"\n"+QString::number(isDraft)+QString::number(isHistory)+QString::number(isBusy)+"\n"+
        info.run+"\n"+info.execution+"\n"+info.audit+"\n"+info.qualification+"\n"+info.verdict+"\n"+
        info.localBackend+"\n"+info.localVersion+"\n"+info.localParameter+"\n"+info.localState+"\n"+
        info.notice+"\n"+QString::number(info.formal)+"\n"+QString::fromStdString(info.proof.dump());
    if(key==contextKey)return;
    const bool changedProject=root!=path;
    root=path;contextKey=key;draft=isDraft;historical=isHistory;busy=isBusy;evidence=info;
    ++epoch;current=nullptr;currentBuild=nullptr;debounce.stop();
    if(changedProject||!info.localState.isEmpty()){
        const auto existing=files.files()+files.directories();if(!existing.isEmpty())files.removePaths(existing);
    }
    checking=!root.isEmpty()&&!busy&&evidence.localState.isEmpty();
    if(checking)schedule(0);
    render();
}
void TrustHud::invalidate(){
    ++epoch;
    if(root.isEmpty())return;
    if(!busy)schedule(60);
    else render();
}
void TrustHud::schedule(int delay){
    if(root.isEmpty()||busy||!evidence.localState.isEmpty())return;
    checking=true;render();
    if(working){refreshPending=true;return;}
    debounce.start(delay);
}
void TrustHud::check(){
    if(root.isEmpty()||busy||working||!evidence.localState.isEmpty())return;
    working=true;checking=true;refreshPending=false;render();
    const auto ticket=++epoch;
    const auto before=origin(evidence);
    RunRequest selected;
    QString profile="normal/0/0";
    if(trust::valid(before)){
        profile=stringValue(before,"profile",profile);
        // Recheck the original run's case set, never the currently selected
        // table row or a Cartesian expansion.
        for(const auto& tc:before.at("cases"))if(tc.is_string())
            selected.pairs.append({QString::fromStdString(tc.get<std::string>()),{}});
    }
    auto request=trustRunRequest(root,profile,selected,studioRunEnvironment());
    // Current applicability is a recheck of the ORIGINAL bound build, never
    // a newly observed binary/cache stamped after the recorded run.
    if(trust::valid_run(evidence.proof,evidence.run.toStdString())&&evidence.proof.value("verified",false)){
        const auto& build=evidence.proof.at("build");
        request.originalCompileKey=build.value("input_key",std::string{});
        request.originalBinaryDigest=build.value("binary_identity",std::string{});
    }
    auto* worker=new QFutureWatcher<trust::Capture>(this);
    connect(worker,&QFutureWatcher<trust::Capture>::finished,this,[this,worker,ticket]{
        auto result=worker->result();worker->deleteLater();working=false;
        if(ticket!=epoch || busy || root.isEmpty() || refreshPending) {
            if(!busy&&!root.isEmpty())schedule(40);
            return;
        }
        current=std::move(result.identity);currentBuild=std::move(result.build);
        checking=false;
        // Watches supplement the full content rescans. Atomic replacement
        // requires re-arming file watches; parent dirs cover absent paths.
        QSet<QString> wanted;
        for(const auto& path:result.watch){
            const QString p=QString::fromStdString(sv::utf8(path));
            QFileInfo info(p);
            if(info.isFile())wanted.insert(p);
            if(QFileInfo(info.absolutePath()).isDir())wanted.insert(info.absolutePath());
            if(wanted.size()>4000)break;
        }
        const auto currentList=files.files()+files.directories();
        QSet<QString> active(currentList.cbegin(),currentList.cend());
        QStringList add,remove;
        for(const auto& p:wanted)if(!active.contains(p))add<<p;
        for(const auto& p:active)if(!wanted.contains(p))remove<<p;
        if(!remove.isEmpty())files.removePaths(remove);
        if(!add.isEmpty())files.addPaths(add);
        render();
    });
    worker->setFuture(QtConcurrent::run(trust::capture,request));
}
void TrustHud::render(){
    const J original=origin(evidence);
    const bool originalValid=trust::valid(original);
    const bool currentValid=trust::valid(current);
    const QString proj=root.isEmpty()?"未打开":QFileInfo(root).fileName();
    const J& visible=historical&&originalValid?original:current;
    const bool local=historical&&!evidence.localState.isEmpty();
    const QString param=local?(evidence.localParameter.isEmpty()?QString("未知"):evidence.localParameter):
        stringValue(visible,"parameter_name","未采集");
    const auto parameterId=stringValue(visible,"parameter_id");
    const auto oldVersion=stringValue(original,"version"),currentVersion=stringValue(current,"version");
    const auto backend=stringValue(visible,"backend",root.isEmpty()?"未选择":"待核验");
    const auto tool=stringValue(visible,"backend_identity");
    setText(projectLabel,"工程 "+proj);
    setText(parameterLabel,"参数 "+param+(parameterId.isEmpty()?QString{}:" · "+parameterId.right(8)));
    setText(sourceLabel,"来源 "+QString(historical?"历史原判":draft?"草稿（未验证）":root.isEmpty()?"未选择":"磁盘")+
            (historical&&draft?" · 当前有草稿":""));
    setText(backendLabel,"后端 "+(local?evidence.localBackend:backend+(tool.isEmpty()?" · 工具未核验":" · SHA "+tool.left(10))));
    setText(executionLabel,"执行 "+(busy&& !historical?QString("RUNNING"):evidence.execution.isEmpty()?QString("未采集"):evidence.execution));
    setText(auditLabel,"审计 "+(evidence.audit.isEmpty()?QString("未采集"):evidence.audit));
    setText(qualificationLabel,"资格 "+(evidence.qualification.isEmpty()?QString("未采集"):evidence.qualification));
    if(local)setText(versionLabel,"原版本 "+(evidence.localVersion.isEmpty()?QString("未核验"):evidence.localVersion));
    else setText(versionLabel,"版本 "+(currentValid?currentVersion.left(12):QString("未核验"))+
        (oldVersion.isEmpty()?QString{}:" · 原 "+oldVersion.left(12)));
    QString state,notice;
    const QString originalText=evidence.verdict.isEmpty()?QString():QString(" · 原判 %1").arg(evidence.verdict);
    if(root.isEmpty()){state="NO_PROJECT";notice="未选择验证工程。";}
    else if(busy&&!historical){state="RUNNING";notice="本次运行尚未完成，不签核当前结果。";}
    else if(local){state=evidence.localState;notice=evidence.notice;}
    else if(historical&&!evidence.notice.isEmpty()){
        state="HISTORICAL_UNVERIFIED";notice=evidence.notice;
    }
    else if(checking){
        state="CHECKING";notice="正在核对实际输入身份，当前结果暂未确认"+originalText;
        if(originalValid&&currentValid){
            const auto previous=joined(trust::difference(original,current));
            if(!previous.isEmpty())notice+=" · 上一次核对："+previous;
        }
    }
    else if(evidence.run.isEmpty()){
        state="NO_RESULT";notice="尚未采集本工程运行结果"+(currentValid&&!trust::verified(current)?" · "+problems(current):QString{});
    } else if(!originalValid) {
        state=historical?"HISTORICAL_UNVERIFIED":"UNVERIFIED";
        notice="历史原判保留，缺少可核验 U04 来源证据"+originalText;
    } else {
        auto changed=joined(trust::difference(original,current));
        const auto finished=proofReasons(evidence.proof);
        const bool runVerified=evidence.proof.value("verified",false);
        const auto built=evidence.proof.value("build",J::object());
        if(runVerified && (!currentBuild.is_object() || !currentBuild.value("verified",false)||built!=currentBuild)) {
            if(!changed.isEmpty())changed+="、";
            changed+="编译产物或缓存戳已变化";
        }
        if(!changed.isEmpty() || !finished.isEmpty()) {
            state=historical?"HISTORICAL_STALE":"STALE";
            notice="历史过期"+originalText+" · "+(changed.isEmpty()?finished:changed+(finished.isEmpty()?"":"；运行期间："+finished));
        } else if(!runVerified || !trust::verified(current)){
            state=historical?"HISTORICAL_UNVERIFIED":"UNVERIFIED";notice="原始运行输入或实际编译产物未完成核验"+originalText;
            const auto reason=stringValue(built,"reason"),known=problems(original);
            if(!known.isEmpty())notice+=" · "+known;
            if(!reason.isEmpty())notice+=" · "+reason;
        } else if(historical){state="HISTORICAL";notice="历史记录（非当前运行） · 输入版本一致"+originalText;}
        else if(draft){state="DRAFT";notice="草稿未验证；磁盘原判保留"+originalText;}
        else if(evidence.formal){state="CURRENT";notice="当前输入版本已核对 · 原始正式 PASS";}
        else if(evidence.audit=="FAIL"&&evidence.qualification=="FULL") {state="CURRENT";notice="当前版本已核对 · 未通过"+originalText;}
        else {state="CURRENT_UNQUALIFIED";notice=QString(evidence.verdict=="UNCHECKED"?"未完成有效签核，不构成正式或非正式 PASS":"当前输入已核对，审计或资格不足，不可正式签核")+originalText;}
    }
    if(draft&&state!="DRAFT"&&!historical&&!busy){
        notice+=" · 草稿未验证";if(state=="CURRENT")state="DRAFT";
    }
    setProperty("applicability",state);
    // Accessible plain text remains the authoritative indication; the
    // subdued palette for historical/unknown results is only supplemental.
    setText(applicableLabel,notice);
    // Relayout synchronously when a pending label becomes a longer machine
    // value; accessibility text and the visible header must agree mid-frame.
    if(layout())layout()->activate();
    const bool active=state=="CURRENT";
    // Use the Studio theme's actual foreground/muted QSS tokens instead of
    // freezing a local palette PlaceholderText value into an inline style.
    // In particular, switching to the dark theme must recolor the text
    // immediately; the previous light palette may still be inherited here.
    if(!applicableLabel->property("trustCurrent").isValid() ||
       applicableLabel->property("trustCurrent").toBool()!=active) {
        applicableLabel->setProperty("trustCurrent",active);
        applicableLabel->style()->unpolish(applicableLabel);
        applicableLabel->style()->polish(applicableLabel);
        applicableLabel->update();
    }
}
}
