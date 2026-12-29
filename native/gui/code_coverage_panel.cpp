#include "gui/code_coverage_panel.hpp"
#include "gui/studio.hpp"
#include "gui/trust_hud.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPalette>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSplitter>
#include <QTableWidget>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextEdit>
#include <QVBoxLayout>
#include <set>
#include <stdexcept>

namespace svut::desktop {
namespace {
using J=nlohmann::json;
constexpr qsizetype maxReply=128ll*1024*1024;
constexpr size_t maxRows=20000;
QString q(const std::string& s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
QString qs(const J& j){return q(j.get<std::string>());}
QString path(const QString& p){return QDir::cleanPath(QFileInfo(p.trimmed()).absoluteFilePath());}
QString label(const QString& s){
    if(s=="COVERED")return "已覆盖";if(s=="UNCOVERED")return "未覆盖";if(s=="PARTIAL")return "部分覆盖";
    if(s=="EXCLUDED")return "已排除";if(s=="STALE")return "源码过期";return "无数据";
}
QString metricLabel(const QString& s){if(s=="line")return "行点";if(s=="branch")return "分支";if(s=="toggle")return "翻转";return "FSM";}
QString n(const J& value){return QString::number(value.get<qulonglong>());}
QTableWidgetItem* item(const QString& text){auto* i=new QTableWidgetItem(text);i->setFlags(i->flags()&~Qt::ItemIsEditable);return i;}
QTableWidgetItem* numeric(const QString& text){auto* i=item(text);i->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));i->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);return i;}
QString reasonText(const J& row){
    QStringList why;for(const auto& p:row.at("points")){
        if(p.at("reason").is_string())why<<qs(p.at("reason"));
        else {
            QString detail=qs(p.at("point_id"))+" 命中 "+(p.at("count").is_null()?"—":qs(p.at("count")));
            if(p.contains("transition")){
                const auto& t=p.at("transition");detail=qs(t.at("signal"))+" "+qs(t.at("from"))+" → "+qs(t.at("to"))+" · "+(p.at("count").is_null()?"—":qs(p.at("count")));
            }
            why<<detail;
        }
        if(why.size()>=12){why<<"更多点见完整快照";break;}
    }return why.join(" / ");
}
}
CodeCoveragePanel::CodeCoveragePanel(QWidget* parent):QWidget(parent){
    setObjectName("codeCoveragePanel");
    auto* outer=new QVBoxLayout(this);outer->setContentsMargins(14,10,14,10);outer->setSpacing(8);
    auto* title=new QLabel("RTL 代码覆盖率 · 源码反标");title->setObjectName("cardTitle");outer->addWidget(title);
    projectLabel=new QLabel("尚未打开工程");projectLabel->setTextFormat(Qt::PlainText);projectLabel->setWordWrap(true);outer->addWidget(projectLabel);
    auto line=[&](const char* id,const QString& placeholder){auto* w=new QLineEdit;w->setObjectName(id);w->setPlaceholderText(placeholder);return w;};
    auto button=[&](const char* id,const QString& name){auto* b=new QPushButton(name);b->setObjectName(id);b->setAutoDefault(false);return b;};
    path=line("codeCoveragePath","选择已有规范化覆盖快照 JSON 路径");
    load=button("codeCoverageLoad","打开快照");compare=button("codeCoverageCompare","追加对照");refresh=button("codeCoverageRefresh","刷新源状态");
    auto* entry=new QHBoxLayout;entry->addWidget(path,1);entry->addWidget(load);entry->addWidget(compare);entry->addWidget(refresh);outer->addLayout(entry);
    auto* showImport=new QCheckBox("导入原始 LCOV / Verilator / 授权文本报告");showImport->setObjectName("codeCoverageShowImport");outer->addWidget(showImport);
    importBox=new QWidget;auto* inputs=new QGridLayout(importBox);inputs->setContentsMargins(0,0,0,0);
    rawPath=line("codeCoverageReport","原报告文件");manifest=line("codeCoverageManifest","捕获时源摘要清单；无清单只显示未绑定");
    destination=line("codeCoverageDestination","新的快照 JSON 输出路径（不覆盖）");
    format=new QComboBox;format->setObjectName("codeCoverageFormat");format->addItem("LCOV 行 / 分支","lcov");format->addItem("Verilator 原始数据","verilator");format->addItem("显式文本适配器","text");
    import=button("codeCoverageImport","显式导入");
    inputs->addWidget(new QLabel("格式"),0,0);inputs->addWidget(format,0,1);inputs->addWidget(new QLabel("报告"),0,2);inputs->addWidget(rawPath,0,3);
    inputs->addWidget(new QLabel("源清单"),1,0);inputs->addWidget(manifest,1,1,1,3);
    inputs->addWidget(new QLabel("新快照"),2,0);inputs->addWidget(destination,2,1,1,2);inputs->addWidget(import,2,3);
    inputs->setColumnStretch(3,1);outer->addWidget(importBox);importBox->hide();connect(showImport,&QCheckBox::toggled,importBox,&QWidget::setVisible);
    auto* filters=new QGridLayout;
    snapshotChoice=new QComboBox;snapshotChoice->setObjectName("codeCoverageSnapshot");
    metric=new QComboBox;metric->setObjectName("codeCoverageMetric");metric->addItem("全部指标","*");
    for(auto m:{"line","branch","toggle","fsm"})metric->addItem(metricLabel(m),m);
    instance=new QComboBox;instance->setObjectName("codeCoverageInstance");sourceChoice=new QComboBox;sourceChoice->setObjectName("codeCoverageFile");
    state=new QComboBox;state->setObjectName("codeCoverageState");state->addItem("全部状态","*");
    for(auto st:{"PARTIAL","UNCOVERED","COVERED","EXCLUDED","NO_DATA","STALE"})state->addItem(label(st),st);
    filters->addWidget(new QLabel("快照"),0,0);filters->addWidget(snapshotChoice,0,1,1,3);
    filters->addWidget(new QLabel("实例"),0,4);filters->addWidget(instance,0,5,1,2);
    filters->addWidget(new QLabel("文件"),1,0);filters->addWidget(sourceChoice,1,1,1,3);
    filters->addWidget(metric,1,4);filters->addWidget(state,1,5,1,2);filters->setColumnStretch(2,1);filters->setColumnStretch(6,1);outer->addLayout(filters);
    status=new QLabel("等待打开快照 · 不会自动运行仿真或合并版本。");status->setObjectName("codeCoverageStatus");status->setWordWrap(true);outer->addWidget(status);
    summary=new QLabel("无覆盖证据");summary->setObjectName("codeCoverageSummary");summary->setWordWrap(true);outer->addWidget(summary);
    split=new QSplitter(Qt::Horizontal);
    auto* left=new QWidget;auto* l=new QVBoxLayout(left);l->setContentsMargins(0,0,0,0);
    lines=new QTableWidget;lines->setObjectName("codeCoverageLines");lines->setColumnCount(6);
    lines->setHorizontalHeaderLabels({"源文件 / 实例","指标","行","状态","覆盖 / 总数","排除 / 无数据"});
    lines->setSelectionBehavior(QAbstractItemView::SelectRows);lines->setEditTriggers(QAbstractItemView::NoEditTriggers);
    lines->setAlternatingRowColors(true);lines->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
    for(int c=1;c<6;++c)lines->horizontalHeader()->setSectionResizeMode(c,QHeaderView::ResizeToContents);
    lines->verticalHeader()->setVisible(false);lines->setMinimumHeight(150);l->addWidget(lines,1);
    auto* right=new QWidget;auto* r=new QVBoxLayout(right);r->setContentsMargins(0,0,0,0);
    sourceTitle=new QLabel("从左侧选择未覆盖或部分覆盖行。源码只读。");sourceTitle->setObjectName("codeCoverageSourceTitle");
    sourceTitle->setWordWrap(true);sourceTitle->setTextFormat(Qt::PlainText);sourceTitle->setTextInteractionFlags(Qt::TextSelectableByMouse);r->addWidget(sourceTitle);
    sourceCode=new QPlainTextEdit;sourceCode->setObjectName("codeCoverageSource");sourceCode->setReadOnly(true);sourceCode->setLineWrapMode(QPlainTextEdit::NoWrap);
    sourceCode->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));sourceCode->setMinimumHeight(150);highlightSv(sourceCode);r->addWidget(sourceCode,1);
    detail=new QLabel;detail->setWordWrap(true);detail->setTextFormat(Qt::PlainText);detail->setObjectName("codeCoverageDetail");r->addWidget(detail);
    split->addWidget(left);split->addWidget(right);split->setStretchFactor(0,1);split->setStretchFactor(1,1);outer->addWidget(split,1);
    process=new QProcess(this);
    connect(load,&QPushButton::clicked,this,[this]{loadSnapshots(false);});
    connect(compare,&QPushButton::clicked,this,[this]{loadSnapshots(true);});
    connect(refresh,&QPushButton::clicked,this,[this]{refreshView();});
    connect(import,&QPushButton::clicked,this,[this]{
        if(busy()||project.isEmpty()||rawPath->text().trimmed().isEmpty()||destination->text().trimmed().isEmpty())return;
        QStringList args={"code-coverage","import",project,::svut::desktop::path(rawPath->text()),"--format",format->currentData().toString(),"--out",::svut::desktop::path(destination->text())};
        if(!manifest->text().trimmed().isEmpty())args<<"--manifest"<<::svut::desktop::path(manifest->text());
        pendingSnapshots={::svut::desktop::path(destination->text())};request("import",args);
    });
    for(auto* e:{path,rawPath,manifest,destination})connect(e,&QLineEdit::textChanged,this,[this]{sync();});
    connect(snapshotChoice,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{if(!updating)rebuildFilters();});
    for(auto* c:{metric,instance,sourceChoice,state})connect(c,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{if(!updating)render();});
    connect(lines,&QTableWidget::cellClicked,this,[this](int r,int){selectLine(r);});
    connect(process,&QProcess::readyReadStandardOutput,this,[this]{
        if(process->bytesAvailable()>maxReply){overflow=true;process->readAllStandardOutput();}
    });
    connect(process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){if(e==QProcess::FailedToStart){showError(process->errorString());sync();}});
    connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int c,QProcess::ExitStatus e){finish(c,e==QProcess::NormalExit);});
    sync();
}
CodeCoveragePanel::~CodeCoveragePanel()=default;
void CodeCoveragePanel::resizeEvent(QResizeEvent* e){
    QWidget::resizeEvent(e);
    if(split){auto direction=e->size().width()<880?Qt::Vertical:Qt::Horizontal;
        if(split->orientation()!=direction)split->setOrientation(direction);}
}
bool CodeCoveragePanel::busy()const{return process&&process->state()!=QProcess::NotRunning;}
void CodeCoveragePanel::setProject(const QString& p){
    auto root=p.isEmpty()?QString():QFileInfo(p).canonicalFilePath();if(root==project)return;
    ++epoch;if(busy())process->kill();project=root;snapshots.clear();pendingSnapshots.clear();view=J();
    updating=true;snapshotChoice->clear();sourceChoice->clear();instance->clear();updating=false;lines->setRowCount(0);
    projectLabel->setText(project.isEmpty()?"尚未打开工程":"原工程："+project);
    summary->setText("无覆盖证据");status->setText("选择原捕获快照或显式导入文本报告。");clearSelection();sync();
}
void CodeCoveragePanel::setCli(const QString& p){cli=p;sync();}
void CodeCoveragePanel::clearSelection(){
    sourceCode->clear();sourceCode->setExtraSelections({});sourceTitle->setText("从左侧选择未覆盖或部分覆盖行。源码只读。");detail->clear();
}
void CodeCoveragePanel::sync(){
    bool ready=!project.isEmpty()&&!cli.isEmpty()&&!busy();
    load->setEnabled(ready&&!path->text().trimmed().isEmpty());compare->setEnabled(ready&&!snapshots.empty()&&!path->text().trimmed().isEmpty());
    refresh->setEnabled(ready&&!snapshots.empty());import->setEnabled(ready&&!rawPath->text().trimmed().isEmpty()&&!destination->text().trimmed().isEmpty());
    snapshotChoice->setEnabled(!busy());metric->setEnabled(!busy());instance->setEnabled(!busy());sourceChoice->setEnabled(!busy());state->setEnabled(!busy());
}
void CodeCoveragePanel::showError(const QString& reason){status->setText("未能核验当前证据："+reason);clearSelection();}
void CodeCoveragePanel::request(const QString& op,const QStringList& args){
    if(busy()||project.isEmpty()||!QFileInfo(cli).isExecutable()){showError("CLI 或当前工程不可用");return;}
    operation=op;pendingEpoch=epoch;overflow=false;
    process->setProcessEnvironment(studioRunEnvironment());process->start(cli,args);sync();
}
void CodeCoveragePanel::loadSnapshots(bool append){
    if(path->text().trimmed().isEmpty())return;
    const auto file=QFileInfo(path->text()).canonicalFilePath();if(file.isEmpty()){showError("快照不存在");return;}
    pendingSnapshots=append?snapshots:QStringList{};
    if(pendingSnapshots.contains(file)){showError("同一快照已打开，不重复导入");return;}
    if(pendingSnapshots.size()>=32){showError("最多同时比较 32 份独立快照");return;}
    pendingSnapshots.append(file);clearSelection();
    QStringList args={"code-coverage","inspect",project};args+=pendingSnapshots;request("inspect",args);
}
void CodeCoveragePanel::refreshView(){
    if(snapshots.empty()||busy())return;pendingSnapshots=snapshots;clearSelection();
    QStringList args={"code-coverage","inspect",project};args+=pendingSnapshots;request("inspect",args);
}
void CodeCoveragePanel::finish(int code,bool normal){
    auto output=process->readAllStandardOutput(),error=process->readAllStandardError();
    if(pendingEpoch!=epoch){sync();return;}
    try{
        if(code||!normal||overflow||output.size()>maxReply)throw std::runtime_error(QString::fromUtf8(error.left(2048)).toStdString());
        auto j=J::parse(output.constBegin(),output.constEnd());
        if(operation=="import"){
            if(j.at("schema")!="svut.code.coverage.v1")throw std::runtime_error("返回的快照格式不符");
            path->setText(pendingSnapshots.front());snapshots=pendingSnapshots;
            QStringList args={"code-coverage","inspect",project};args+=snapshots;request("inspect",args);return;
        }else if(operation=="inspect"){
            if(j.at("schema")!="svut.code.coverage.view.v1"||j.at("snapshots").size()!=size_t(pendingSnapshots.size()))throw std::runtime_error("返回的快照数或类型不一致");
            view=std::move(j);snapshots=pendingSnapshots;updating=true;snapshotChoice->clear();
            for(size_t i=0;i<view.at("snapshots").size();++i){
                const auto& row=view.at("snapshots")[i];QString name=row.at("run_id").is_null()?"未绑定":qs(row.at("run_id"));
                snapshotChoice->addItem(name+" · "+QFileInfo(snapshots[int(i)]).fileName(),int(i));
            }
            updating=false;rebuildFilters();
        }else if(operation=="source"){
            if(j.at("schema")!="svut.code.coverage.source.v1"||j.at("source_id")!=J(pendingSource.toUtf8().toStdString())||
               j.at("line")!=pendingLine)throw std::runtime_error("源跳转身份不一致");
            sourceTitle->setText(qs(j.at("path"))+" · 行 "+QString::number(pendingLine));
            sourceCode->setPlainText(qs(j.at("text")));auto b=sourceCode->document()->findBlockByNumber(int(pendingLine)-1);
            if(!b.isValid())throw std::runtime_error("源行超界");QTextCursor cursor(b);sourceCode->setTextCursor(cursor);sourceCode->centerCursor();
            QTextEdit::ExtraSelection selection;selection.cursor=cursor;selection.format.setProperty(QTextFormat::FullWidthSelection,true);
            auto color=sourceCode->palette().color(QPalette::Highlight);color.setAlpha(55);selection.format.setBackground(color);
            sourceCode->setExtraSelections({selection});
            for(auto* parent=sourceCode->parentWidget();parent;parent=parent->parentWidget())if(auto* scroll=qobject_cast<QScrollArea*>(parent))scroll->ensureWidgetVisible(sourceCode,8,8);
        }else throw std::runtime_error("未知操作");
    }catch(const std::exception& e){showError(q(e.what()));}
    sync();
}
void CodeCoveragePanel::rebuildFilters(){
    clearSelection();if(view.is_null()||snapshotChoice->currentIndex()<0)return;
    const auto& snap=view.at("snapshots").at(snapshotChoice->currentIndex());
    std::set<std::string> instances,files;for(const auto& row:snap.at("lines")){instances.insert(row.at("instance").get<std::string>());files.insert(row.at("path").get<std::string>());}
    updating=true;instance->clear();sourceChoice->clear();instance->addItem("全部实例","*");sourceChoice->addItem("全部文件","*");
    for(const auto& inst:instances)instance->addItem(inst=="<combined>"?"合并（无实例粒度）":q(inst),q(inst));
    for(const auto& file:files)sourceChoice->addItem(QFileInfo(q(file)).fileName(),q(file));updating=false;render();
}
void CodeCoveragePanel::render(){
    clearSelection();visibleRows.clear();lines->setRowCount(0);if(view.is_null()||snapshotChoice->currentIndex()<0)return;
    const auto& snap=view.at("snapshots").at(snapshotChoice->currentIndex());
    QStringList metricsText;bool stale=false;
    for(auto m:{"line","branch","toggle","fsm"}){
        const auto& c=snap.at("summary").at(m);
        QString val=c.at("total").get<qulonglong>()?n(c.at("covered"))+"/"+n(c.at("total")):"无数据";
        if(QString(m)=="fsm"&&c.contains("submetrics")){
            const auto& units=c.at("submetrics");auto unit=[&](const char* k){const auto& u=units.at(k);
                return u.at("total").get<qulonglong>()?n(u.at("covered"))+"/"+n(u.at("total")):QString("无数据");};
            val="状态 "+unit("state")+" / 状态迁移 "+unit("arc");
        }
        if(c.at("stale").get<qulonglong>()){val+="（源码过期 "+n(c.at("stale"))+"）";stale=true;}
        if(c.at("excluded").get<qulonglong>())val+="（排除 "+n(c.at("excluded"))+"）";
        metricsText<<metricLabel(m)+" "+val;
    }
    summary->setText(metricsText.join("  |  "));
    auto current=[&](QComboBox* x){return x->currentData().toString();};
    auto matches=[&](QComboBox* filter,const J& row,const char* name){auto v=current(filter);return v=="*"||v==qs(row.at(name));};
    size_t i=0,total=0;
    for(const auto& row:snap.at("lines")){
        if(matches(metric,row,"metric")&&matches(instance,row,"instance")&&matches(sourceChoice,row,"path")&&matches(state,row,"state")){
            if(visibleRows.size()<maxRows)visibleRows.push_back(i);++total;
        }++i;
    }
    lines->setUpdatesEnabled(false);lines->setRowCount(int(visibleRows.size()));
    for(size_t r=0;r<visibleRows.size();++r){
        const auto& row=snap.at("lines").at(visibleRows[r]);auto st=qs(row.at("state"));
        auto* f=item(QFileInfo(qs(row.at("path"))).fileName()+"\n"+qs(row.at("instance")));f->setToolTip(qs(row.at("path")));lines->setItem(int(r),0,f);
        lines->setItem(int(r),1,item(metricLabel(qs(row.at("metric")))));lines->setItem(int(r),2,numeric(n(row.at("line"))));
        auto* tag=item(label(st));tag->setData(Qt::UserRole,st);auto palette=lines->palette();
        if(st=="STALE"||st=="NO_DATA"||st=="EXCLUDED")tag->setForeground(palette.color(QPalette::Disabled,QPalette::Text));
        else if(st=="UNCOVERED"||st=="PARTIAL"){auto color=palette.color(QPalette::Text);tag->setForeground(color);QFont font=tag->font();font.setBold(true);tag->setFont(font);}
        else {QFont font=tag->font();font.setBold(true);tag->setFont(font);}
        lines->setItem(int(r),3,tag);
        lines->setItem(int(r),4,numeric(row.at("total").get<qulonglong>()?n(row.at("covered"))+"/"+n(row.at("total")):"—"));
        lines->setItem(int(r),5,numeric(n(row.at("excluded"))+" / "+n(row.at("unavailable"))));
        tag->setToolTip(reasonText(row));
    }
    lines->resizeRowsToContents();lines->setUpdatesEnabled(true);
    QString msg=view.at("mixed_versions")==true?"混合版本 · 分开显示，不自动合并。":"按快照、源摘要与实例独立显示。";
    if(stale)msg+=" 当前源码过期；历史计数不进入分母。";
    if(snap.at("source_binding")=="UNBOUND")msg+=" 无原始源摘要 · 不可反标。";
    if(snap.value("native_evidence_state",std::string{})=="UNVERIFIED")msg+=" 原生运行证据缺失或被修改 · 未核验，不可反标。";
    if(total>visibleRows.size())msg+=" 当前展示前 "+QString::number(visibleRows.size())+" / "+QString::number(total)+" 行，请缩小过滤范围。";
    msg+=" 代码覆盖率，不等于正式验证通过。";status->setText(msg);sync();
}
nlohmann::json CodeCoveragePanel::selectedUncoveredPoint() const try {
    const auto row=lines->currentRow(),idx=snapshotChoice->currentIndex();
    if(row<0||idx<0||size_t(row)>=visibleRows.size()||idx>=snapshots.size()||busy()||view.is_null())return nullptr;
    const auto& snap=view.at("snapshots").at(idx);
    const auto& r=snap.at("lines").at(visibleRows[size_t(row)]);
    if((r.at("metric")!="line"&&r.at("metric")!="branch")||
       (r.at("state")!="PARTIAL"&&r.at("state")!="UNCOVERED")||r.at("source_id").is_null()||
       snap.at("native_evidence_state")=="UNVERIFIED")return nullptr;
    for(const auto& point:r.at("points")){
        if(point.at("availability")!="MEASURED"||point.at("count").is_null()||point.at("threshold").is_null())continue;
        if(std::stoull(point.at("count").get<std::string>())>=std::stoull(point.at("threshold").get<std::string>()))continue;
        return {{"snapshot",snapshots[idx].toUtf8().toStdString()},{"source",r.at("source_id")},
            {"instance",r.at("instance")},{"metric",r.at("metric")},{"point",point.at("point_id")},{"line",point.at("anchor_line")}};
    }
    return nullptr;
}catch(...){return nullptr;}
void CodeCoveragePanel::selectLine(int row){
    if(row<0||size_t(row)>=visibleRows.size()||busy()||view.is_null())return;
    const auto idx=snapshotChoice->currentIndex();if(idx<0||idx>=snapshots.size())return;
    const auto& r=view.at("snapshots").at(idx).at("lines").at(visibleRows[size_t(row)]);
    clearSelection();detail->setText(reasonText(r));auto st=qs(r.at("state"));
    if(st=="STALE"||st=="NO_DATA"||st=="EXCLUDED"||r.at("source_id").is_null()){
        sourceTitle->setText(label(st)+" · 不打开未核验的当前源行。");
        if(st=="STALE")status->setText("源码过期：保留原始数据，不跳转到改变后的源代码。");return;
    }
    pendingLine=r.at("line").get<unsigned>();pendingSource=qs(r.at("source_id"));pendingSnapshot=snapshots[idx];
    request("source",{"code-coverage","source",project,pendingSnapshot,"--source",pendingSource,"--line",QString::number(pendingLine)});
}
void showCodeCoverage(QWidget* owner,const QString& project,const QString& cli){
    if(auto* existing=owner->findChild<QDialog*>("codeCoverageDialog",Qt::FindDirectChildrenOnly)){existing->show();existing->raise();existing->activateWindow();return;}
    auto* dialog=new QDialog(owner);dialog->setObjectName("codeCoverageDialog");dialog->setWindowTitle("RTL 代码覆盖率源码反标");
    dialog->setAttribute(Qt::WA_DeleteOnClose);dialog->setModal(false);auto* layout=new QVBoxLayout(dialog);layout->setContentsMargins(0,0,0,0);
    auto* panel=new CodeCoveragePanel;panel->setProject(project);panel->setCli(cli);auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setWidget(panel);layout->addWidget(scroll);
    const auto screen=QGuiApplication::primaryScreen()->availableGeometry();dialog->resize(std::min(1180,screen.width()-20),std::min(770,screen.height()-30));dialog->show();dialog->raise();
}
}
