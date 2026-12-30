#include "gui/check_mask.hpp"
#include "gui/result_summary.hpp"
#include "gui/table_first_error.hpp"
#include "core/project_ir.hpp"
#include <QtConcurrentRun>
#include <QtWidgets>
#include <limits>

namespace svut::desktop {
namespace {
using Json=nlohmann::json;
QString str(const std::string& s) {return QString::fromStdString(s);}
QString text(const Json& node,const char* field,QString fallback={}) {
    const auto it=node.find(field);
    return it!=node.end()&&it->is_string()?str(it->get_ref<const std::string&>()):fallback;
}
QString kind(const QString& id) {
    if(id.startsWith("table-"))return "独立期望表";
    if(id.startsWith("example-"))return "示例";
    return "轻量仿真";
}
QString howToContinue(const TableReceipt& r) {
    if(!r.verified())return "请在原始证据中查看缺项，恢复原件后刷新。";
    if(!r.firstIssue.isEmpty())return r.firstIssue;
    if(r.execution=="TIMEOUT")return "检查时钟、握手和超时上限后复测。";
    if(r.execution=="TOOL_ERROR"||r.execution=="NOT_STARTED")return "在工程环境检查中确认后端程序与授权。";
    if(!r.current())return "按当前版本复测，原记录将保留。";
    if(r.status=="SMOKE_PASS")return "本次仅完成冒烟检查。签核前请补齐验证范围并进行正式回归。";
    if(r.status=="PASS"&&r.qualification=="FULL")return "复核版本与覆盖缺口，再决定是否移交。";
    if(r.audit=="FAIL")return "定位首错并核对输入与期望。";
    return "核对原始日志与漏检字段，补齐独立期望后重试。";
}
void addCounts(TableReceipt& dest,const audit::Result& actual,const QString& project) {
    // The reader rejects duplicate (channel,field) across both formats.
    // Independent legacy fields and per-beat obligations may coexist.
    QSet<QString> measured;
    qint64 required=0,checked=0,missed=0,diff=0,unknown=0;
    bool valid=true;
    auto sum=[&](qint64& count,quint64 n) {
        if(n>quint64(std::numeric_limits<qint64>::max()-count)){valid=false;return;}
        count+=qint64(n);
    };
    auto add=[&](const audit::Field& f) {
        sum(required,f.required);sum(checked,f.checked);sum(missed,f.missed);
        sum(diff,f.diff);sum(unknown,f.unknown);
        if(f.checked)measured.insert(str(f.name));
        if(f.missed||f.unknown)dest.uncheckedFields<<str(f.name);
    };
    for(const auto& o:actual.obligations){
        add(o);
        if(o.unreached||o.waived)dest.uncheckedFields<<str(o.name);
    }
    for(const auto& f:actual.fields)add(f);
    if(valid&&(!actual.obligations.empty()||!actual.fields.empty())){
        dest.required=required;dest.checked=checked;dest.missed=missed;dest.different=diff;dest.unknown=unknown;
    }
    // Current outputs are a gap checklist, not proof of the historical
    // checker scope. A port missing from evidence must never look covered.
    try {
        const auto path=project+"/"+ir::filename;
        QFile file(path);
        if(QFileInfo(path).canonicalFilePath()!=path||!file.open(QIODevice::ReadOnly)||file.size()>16*1024*1024)
            throw std::runtime_error("no port inventory");
        const auto irDoc=ir::parse(file.readAll().toStdString(),ir::filename);
        QHash<QString,int> widths;
        for(const auto& port:irDoc.at("ports")){
            const auto name=text(port,"name");
            if(text(port,"direction")!="output"||name.isEmpty())continue;
            if(!measured.contains(name))dest.uncheckedFields<<name;
            const auto& bits=port.at("width").at("bits");
            if(bits.is_number_integer()&&bits>0&&bits<=1024)widths.insert(name,bits.get<int>());
        }
        for(const auto& o:actual.obligations){
            const auto name=str(o.name);
            // Only name bits on an exact mapped DUT port. Logical checker
            // fields can have a different layout, so report their raw mask.
            if(widths.contains(name))dest.uncheckedFields<<missingCheckBits(name,widths.value(name),o.mask);
            else if(!o.mask.empty())dest.uncheckedFields<<name+"（掩码 0x"+str(o.mask)+"，端口范围未知）";
        }
    }catch(const std::exception&){dest.uncheckedFields<<"当前输出清单未核对";}
    dest.uncheckedFields.removeDuplicates();
    if(actual.first){
        const auto& issue=*actual.first;
        dest.firstIssue="首错 · 事务 "+str(issue.txn)+" · 拍 "+str(issue.cycle)+" · "+str(issue.field)+
            " · "+str(issue.kind)+" · 期望 "+str(issue.expected)+"，实测 "+str(issue.actual)+"（原始值）";
    }
}
}

ResultSummary::ResultSummary(const QString& project,QWidget* parent):QWidget(parent),root(project) {
    setObjectName("on04ResultSummary");
    setAccessibleName("所选运行的实测结果和证据");
    auto* layout=new QVBoxLayout(this);
    layout->setContentsMargins(6,0,6,0);
    layout->setSpacing(5);
    selection=new QComboBox;
    selection->setObjectName("on04ResultSelection");
    selection->setAccessibleName("选择回归或本地运行记录");
    selection->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    layout->addWidget(selection);
    body=new QWidget;
    auto* view=new QVBoxLayout(body);
    view->setContentsMargins(2,2,2,2);
    view->setSpacing(3);
    layout->addWidget(body);
    auto label=[&](const char* name,QLayout* row){
        auto* item=new QLabel;
        item->setObjectName("on04Result"+QString::fromLatin1(name));
        item->setTextFormat(Qt::PlainText);
        item->setTextInteractionFlags(Qt::TextSelectableByMouse);
        item->setWordWrap(true);
        item->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
        row->addWidget(item);
        return item;
    };
    identity=label("Identity",view);
    auto* status=new QHBoxLayout;
    status->setSpacing(12);
    view->addLayout(status);
    execution=label("Execution",status);
    auditState=label("Audit",status);
    qualification=label("Qualification",status);
    status->setStretch(0,2);status->setStretch(1,2);status->setStretch(2,5);
    counts=label("Counts",view);
    unverified=label("Unverified",view);
    next=label("Next",view);
    auto* lineage=new QPlainTextEdit;
    lineage->setObjectName("on05TableLineage");
    lineage->setAccessibleName("复测父记录与变更明细，只读");
    lineage->setReadOnly(true);
    lineage->setTabChangesFocus(true);
    lineage->hide();
    view->addWidget(lineage);
    for(auto* item:{identity,counts}){
        auto font=item->font();font.setBold(true);item->setFont(font);
    }
    auto* line=new QHBoxLayout;
    view->addLayout(line);
    applicability=label("Applicability",line);
    line->setStretch(0,1);
    tableFirst=new QPushButton("查看首错与波形");
    tableFirst->setObjectName("on05TableFirst");
    tableFirst->hide();
    line->addWidget(tableFirst);
    connect(tableFirst,&QPushButton::clicked,this,[this]{openTableFailure();});
    auto* parentRun=new QPushButton("回看父失败");
    parentRun->setObjectName("on05TableParentRecord");
    parentRun->hide();
    line->addWidget(parentRun);
    connect(parentRun,&QPushButton::clicked,this,[this]{
        if(!local()||!receipt.verified()||receipt.parentId.isEmpty())return;
        const int row=selection->findData(receipt.parentId);
        if(row>=0)selection->setCurrentIndex(row);
    });
    more=new QToolButton;
    more->setObjectName("on04ResultDetails");
    more->setText("原判与证据");
    more->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    more->setArrowType(Qt::RightArrow);
    more->setCheckable(true);
    line->addWidget(more);
    evidence=label("EvidenceStatus",view);
    original=new QPlainTextEdit;
    original->setObjectName("on04ResultOriginalJson");
    original->setAccessibleName("原始 JSON，只读");
    original->setReadOnly(true);
    original->setLineWrapMode(QPlainTextEdit::NoWrap);
    original->setMinimumHeight(110);
    original->setMaximumHeight(235);
    view->addWidget(original);
    body->hide();selection->hide();evidence->hide();original->hide();
    connect(more,&QToolButton::toggled,this,[this](bool show){
        more->setArrowType(show?Qt::DownArrow:Qt::RightArrow);
        original->setVisible(show);
        evidence->setVisible(show);
        if(show&&!displayed.is_null()&&original->document()->isEmpty())
            original->setPlainText(str(displayed.dump(2,' ',false,Json::error_handler_t::replace)));
    });
    connect(selection,&QComboBox::currentIndexChanged,this,[this]{switchMode();});
    debounce.setSingleShot(true);
    connect(&debounce,&QTimer::timeout,this,[this]{if(local())requestLocal();});
    auto dirty=[this]{if(local()&&isVisible())debounce.start(65);};
    connect(&files,&QFileSystemWatcher::fileChanged,this,dirty);
    connect(&files,&QFileSystemWatcher::directoryChanged,this,dirty);
}

void ResultSummary::reload(const RunHistoryPage& history) {
    const auto ids=quickRunIds(root,std::numeric_limits<int>::max());
    const auto old=selection->currentData().toString();
    const auto front=ids.value(0);
    const bool regression=!history.entries.isEmpty()||history.skipped;
    const auto time=history.entries.isEmpty()?QDateTime{}:
        QDateTime::fromString(history.entries.front().at,Qt::ISODateWithMs);
    const auto when=front.section('-',1,1).toLongLong();
    const bool newestIsQuick=!ids.empty()&&(!time.isValid()||when>=time.toMSecsSinceEpoch());
    // Revalidating an input must not clear a live popup or invalidate
    // the item a designer is about to select.
    bool sameRows=populated&&selection->count()==ids.size()+int(regression);
    if(sameRows&&regression)sameRows=selection->itemData(0).toString().isEmpty();
    for(int i=0;sameRows&&i<ids.size();++i)
        sameRows=selection->itemData(i+int(regression)).toString()==ids.at(i);
    if(!sameRows){
        QSignalBlocker block(selection);
        selection->clear();
        if(regression)selection->addItem("单例与回归 · 选择下方运行与任务",QString{});
        for(const auto& id:ids) {
            const auto end=QDateTime::fromMSecsSinceEpoch(id.section('-',1,1).toLongLong());
            selection->addItem(kind(id)+"  ·  "+end.toString("yyyy-MM-dd  HH:mm:ss.zzz")+"  ·  "+id.right(10),id);
        }
        const auto keep=selection->findData(old);
        if(populated&&front==newest&&keep>=0)selection->setCurrentIndex(keep);
        else if(newestIsQuick)selection->setCurrentIndex(selection->findData(front));
        selection->setPlaceholderText("尚无运行记录 · 先从输入与期望或运行页完成一次检查");
        selection->setVisible(!ids.isEmpty()||!regression);
        selection->setEnabled(!ids.isEmpty());
    }
    populated=true;newest=front;
    if(local())requestLocal();
    else if(!old.isEmpty()||!regression)switchMode();
}

bool ResultSummary::hasTableFailure() const {
    return local()&&selection->currentData().toString()==receipt.id&&isTableFailure(receipt);
}

void ResultSummary::openTableFailure(bool focusRetest) {
    if(!hasTableFailure()||QApplication::activeModalWidget())return;
    showTableFailure(this,root,receipt.id,focusRetest,{tableExecutionBlock,tableReview,tableRecorded});
}

void ResultSummary::selectRegression() {
    const auto idx=selection->findData(QString{});
    if(idx>=0)selection->setCurrentIndex(idx);
}

void ResultSummary::switchMode() {
    if(local()){requestLocal();return;}
    debounce.stop();++generation;
    observe({});receipt={};
    clearTask();
    if(selectTask)selectTask();
    if(changed)changed();
}

void ResultSummary::observe(const QStringList& paths) {
    const auto current=files.files()+files.directories();
    QSet<QString> active(current.cbegin(),current.cend()),wanted;
    for(const auto& path:paths){
        const QFileInfo info(path);
        if(info.exists())wanted.insert(path);
        // Do not subscribe to the parent of entire tool directories. A
        // missing file remains observable through its immediate directory.
        if(!info.isDir()&&QFileInfo(info.absolutePath()).isDir())wanted.insert(info.absolutePath());
        if(wanted.size()>=4000)break;
    }
    const auto remove=(active-wanted).values(),add=(wanted-active).values();
    if(!remove.isEmpty())files.removePaths(remove);
    if(!add.isEmpty())files.addPaths(add);
}

void ResultSummary::requestLocal() {
    debounce.stop();
    const auto token=++generation;
    const auto id=selection->currentData().toString();
    TableReceipt pending;pending.id=id;pending.problem="正在核对本次原始记录";
    publishLocal(std::move(pending));
    auto* job=new QFutureWatcher<TableReceipt>(this);
    connect(job,&QFutureWatcher<TableReceipt>::finished,this,[this,token,job,id]{
        job->deleteLater();
        if(token!=generation||id!=selection->currentData().toString())return;
        auto facts=job->result();
        observe(facts.observedPaths);
        publishLocal(std::move(facts));
    });
    job->setFuture(QtConcurrent::run(readQuickRun,root,id));
}


void ResultSummary::publishLocal(TableReceipt facts) {
    receipt=std::move(facts);
    const auto& r=receipt;
    const bool checking=r.problem.startsWith("正在核对");
    const auto report=r.result.find("backend_result");
    const auto& raw=report!=r.result.end()?*report:r.result;
    const auto setup=raw.find("project");
    const auto where=raw.find("backend");
    const bool valid=r.verified();
    hud={};hud.run=r.id;
    hud.localBackend="Icarus";
    if(valid&&where!=raw.end()){
        const auto compiler=where->find("compiler");
        if(compiler!=where->end())hud.localBackend+=" · SHA "+text(*compiler,"sha256","未知").left(10);
        else hud.localBackend+=" · 未启动";
    }else hud.localBackend+=" · 待核验";
    if(valid&&setup!=raw.end()){
        hud.localVersion=text(*setup,"ir_sha256").left(12);
        hud.localParameter=text(*setup,"parameter_set_id").right(12);
    }
    hud.execution=valid?r.execution:"未知";
    hud.audit=valid?r.audit:"UNVERIFIED";
    hud.qualification=valid?r.qualification:"未知";
    hud.verdict=valid?r.status:"";
    if(checking)hud.localState="CHECKING";
    else if(!valid)hud.localState="HISTORICAL_UNVERIFIED";
    else hud.localState=r.current()?"HISTORICAL":"HISTORICAL_STALE";
    hud.notice=checking?"正在核对实测证据…":!valid?"原始证据未核验，不能采信":
        r.current()?"历史记录 · 本次输入未发现变化，不作为正式签核":
                    "历史过期 · "+r.staleReasons.join("、");
    if(valid&&r.qualification=="UNSUPPORTED"){
        hud.notice="本次工具或启动错误 · 仅保留历史原判，未取得功能检查证据";
        hud.originalReason=text(raw,"error");
    }
    const auto profile=text(r.result,"id");
    const auto seed=r.id.startsWith("table-")&&valid?
        QString(" · 固定 seed ")+(r.seed.isEmpty()?QString("未采集"):r.seed):QString{};
    const auto title=kind(r.id)+(profile.isEmpty()?QString{}:" · "+profile)+seed+" · "+r.id;
    render(r,title,"未请求正式资格",hud.notice,valid?r.path:r.problem);
    if(changed)changed();
}

void ResultSummary::clearTask() {
    if(local())return;
    hud={};
    body->hide();
    more->setChecked(false);
    original->clear();
    displayed=nullptr;
}

void ResultSummary::task(const RunHistoryEntry& entry,const RunTask& task,const QString& problem,
                         const judge::Outcome* outcome,const audit::Result* observed) {
    if(local())return;
    const auto& req=entry.summary.request;
    TableReceipt r;
    r.id=req.runId;r.seed=task.pair.second;
    if(task.recordedJudgment)r.result=*task.recordedJudgment;
    else if(task.judgment)r.result=Json::parse(task.judgment->original_json());
    hud={};hud.run=r.id;hud.proof=entry.trustIdentity;
    QString declared=text(r.result,"qualification_request","未单独声明");
    const auto pending=problem.isEmpty()&&!outcome;
    if(!outcome||!observed){
        r.problem=pending?"正在核对实测证据…":problem;
        hud.execution="未知";hud.audit="UNVERIFIED";hud.qualification="未知";
        hud.notice=pending?r.problem:"原始证据未核验，不能采信";
    }else{
        hud.execution=r.execution=str(judge::execution_key(outcome->context.execution));
        hud.audit=r.audit=str(outcome->audit);
        hud.qualification=r.qualification=str(outcome->context.qualification);
        hud.verdict=r.status=str(outcome->status());
        hud.formal=outcome->formal_pass();
        hud.originalReason=str(outcome->reason);
        if(!outcome->context.qualification_request.empty())
            declared=str(outcome->context.qualification_request);
        addCounts(r,*observed,root);
    }
    const auto title=task.pair.first+" · seed "+task.pair.second+" · "+r.id;
    const auto note=r.verified()?"原始日志与任务身份已核对 · 正在核对输入版本":hud.notice;
    const auto path=historyEventLogPath(root,entry,task.pair);
    render(r,title,declared,note,r.verified()?path:r.problem);
    if(changed)changed();
}

void ResultSummary::setVersionNotice(const QString& message) {
    if(!local()&&!hud.run.isEmpty()&&hud.notice.isEmpty()&&!message.isEmpty())
        applicability->setText(message);
}

void ResultSummary::render(const TableReceipt& r,const QString& title,const QString& declaration,
                           const QString& scope,const QString& source) {
    body->show();
    tableFirst->setVisible(hasTableFailure());
    const bool child=local()&&r.verified()&&!r.parentId.isEmpty();
    auto* parentRun=findChild<QPushButton*>("on05TableParentRecord");
    parentRun->setVisible(child);
    parentRun->setEnabled(child&&selection->findData(r.parentId)>=0);
    parentRun->setToolTip(parentRun->isEnabled()?r.parentId:"找不到原父记录，请恢复原件后刷新");
    // A file notification or a project poll is not a user selection.
    // Keep an open, read-only document (including its scroll position)
    // when rechecking the same pinned original. Never reuse it across IDs.
    const auto key=local()?r.id:r.id+"\n"+title;
    const bool same=more->property("receipt").toString()==key;
    if(!same){
        more->setChecked(false);
        more->setProperty("receipt",key);
    }
    if(!same||(!r.result.is_null()&&displayed!=r.result)||
       (r.result.is_null()&&hud.localState!="CHECKING")){
        displayed=r.result;
        original->clear();
        if(more->isChecked()&&!displayed.is_null())
            original->setPlainText(str(displayed.dump(2,' ',false,Json::error_handler_t::replace)));
    }
    const bool usable=r.verified();
    const auto number=[usable](qint64 n){return usable&&n>=0?QString::number(n):QString("未知");};
    identity->setText(QFileInfo(root).fileName()+" · "+title);
    identity->setToolTip(identity->text().toHtmlEscaped());
    execution->setText("执行  "+hud.execution);
    auditState->setText("审计  "+hud.audit);
    const auto cap=!usable?"暂不采信":hud.formal?"本次正式检查":"非正式";
    qualification->setText("实测资格  "+hud.qualification+"（"+cap+"）  ·  声明  "+declaration);
    counts->setText((usable?r.status:QString("待核对"))+
        QString("     应检 %1   ·   已检 %2   ·   漏检 %3   ·   差异 %4   ·   未知 %5")
        .arg(number(r.required),number(r.checked),number(r.missed),number(r.different),number(r.unknown)));
    QStringList gaps=usable?r.uncheckedFields:QStringList{"字段实测未知"};
    gaps<<"覆盖率未由本记录验证";
    if(usable&&r.checked<=0)gaps.prepend("没有可确认的有效比较");
    if(usable&&r.audit=="INVALID")gaps.prepend("原始审计无效，已记录的次数仅供排查");
    unverified->setText("未验证  "+gaps.join("、"));
    next->setText("下一步  "+howToContinue(r));
    auto* lineage=findChild<QPlainTextEdit*>("on05TableLineage");
    lineage->setVisible(child);
    if(child){
        lineage->setFixedHeight(5*lineage->fontMetrics().lineSpacing()+20);
        if(lineage->toPlainText()!=r.summary)lineage->setPlainText(r.summary);
    }else lineage->clear();
    applicability->setText(scope);
    const auto originalStatus=text(r.result,"status");
    evidence->setText((originalStatus.isEmpty()?QString{}:"存档原判 "+originalStatus+"（仅供核对） · ")+
        source+(hud.originalReason.isEmpty()?QString{}:" · "+hud.originalReason));
    original->setPlaceholderText(displayed.is_null()?"未采集可核对的原始 JSON":"");
}
} // namespace svut::desktop
