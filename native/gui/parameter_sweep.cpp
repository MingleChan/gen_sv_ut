#include "gui/parameter_sweep.hpp"
#include "gui/trust_hud.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include <QAbstractItemView>
#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QScreen>
#include <QGuiApplication>
#include <QSplitter>
#include <QTableWidget>
#include <QTemporaryFile>
#include <QTimer>
#include <QVBoxLayout>
#include <set>
#include <stdexcept>
namespace svut::desktop {
namespace {
using J=nlohmann::json;
QString q(const std::string& s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
QString qs(const J& j){return q(j.get<std::string>());}
std::string bytes(const QString& s){return s.toUtf8().toStdString();}
QString path(const QString& text){return QDir::cleanPath(QFileInfo(text.trimmed()).absoluteFilePath());}
constexpr auto maxReply=64*1024*1024;
J parse(const QByteArray& b){
    if(b.isEmpty()||b.size()>maxReply)throw std::runtime_error("empty or oversized CLI response");
    return J::parse(b.constBegin(),b.constEnd());
}
QTableWidgetItem* item(const QString& s,bool edit=true){
    auto* t=new QTableWidgetItem(s);if(!edit)t->setFlags(t->flags()&~Qt::ItemIsEditable);return t;
}
QString label(const QString& state){
    if(state=="SMOKE_PASS")return "有限验证通过";
    if(state=="FAIL")return "失败";
    if(state=="COMPILE_ERROR")return "编译失败";
    if(state=="FILTERED")return "已过滤";
    if(state=="CANCELLED")return "已取消";
    if(state=="INVALID")return "无效";
    if(state=="BUDGET_BLOCKED")return "预算阻塞";
    if(state=="TIMEOUT")return "超时";
    if(state=="PENDING")return "待执行";
    return "尚未完成";
}
class SweepDialog final:public QDialog {
public:
    SweepDialog(QWidget* owner,const QString& root,const QString& cli):QDialog(owner){
        setObjectName("parameterSweepDialog");setAttribute(Qt::WA_DeleteOnClose);setWindowTitle("参数矩阵扫描");setModal(false);
        auto* l=new QVBoxLayout(this);l->setContentsMargins(0,0,0,0);
        panel=new ParameterSweepPanel(root,cli,this);
        owner->installEventFilter(this);
        auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setWidget(panel);l->addWidget(scroll);
        const auto screen=QGuiApplication::primaryScreen()->availableGeometry();resize(std::min(1080,screen.width()-20),std::min(790,screen.height()-40));
    }
protected:
    bool eventFilter(QObject* watched,QEvent* event)override{
        // Closing Studio must not silently bypass the live sweep guard.
        if(watched==parentWidget()&&event->type()==QEvent::Close&&panel->busy()){
            event->ignore();raise();activateWindow();return true;
        }
        return QDialog::eventFilter(watched,event);
    }
    void closeEvent(QCloseEvent* e)override{if(panel->busy())e->ignore();else QDialog::closeEvent(e);}
    void reject()override{if(!panel->busy())QDialog::reject();}
private:ParameterSweepPanel* panel;
};
}
ParameterSweepPanel::ParameterSweepPanel(const QString& root,const QString& executable,QWidget* parent)
    :QWidget(parent),project(path(root)),cli(path(executable)){
    setObjectName("parameterSweepPanel");
    auto* outer=new QVBoxLayout(this);outer->setContentsMargins(18,12,18,12);outer->setSpacing(8);
    auto* title=new QLabel("参数矩阵扫描 · E07");title->setObjectName("cardTitle");outer->addWidget(title);
    auto* bound=new QLabel("原工程："+project);bound->setTextFormat(Qt::PlainText);bound->setWordWrap(true);bound->setTextInteractionFlags(Qt::TextSelectableByMouse);outer->addWidget(bound);
    auto* desc=new QLabel("从独立的已审场景/黄金配置生成参数组合。每组重新求值端口和位域，构建隔离；过滤、未测和失败不会计入通过。开源轻跑与离线黄金均不作正式签核。");desc->setWordWrap(true);outer->addWidget(desc);
    auto line=[&](const char* id,const QString& placeholder){auto* e=new QLineEdit;e->setObjectName(id);e->setPlaceholderText(placeholder);return e;};
    auto button=[&](const char* id,const QString& text){auto* b=new QPushButton(text);b->setObjectName(id);b->setAutoDefault(false);return b;};
    source=line("sweepConfig","已审参数矩阵 JSON 配置文件");session=line("sweepSession","工程外部尚未创建的新会话目录");
    load=button("sweepLoad","载入配置");openSession=button("sweepOpenSession","打开已有会话");forecast=button("sweepForecast","1 预估 / 审阅");run=button("sweepRun","2 确认并运行");
    cancel=button("sweepCancel","取消运行");resume=button("sweepResume","继续未完成项");refresh=button("sweepRefresh","刷新");
    auto* files=new QGridLayout;files->addWidget(new QLabel("配置"),0,0);files->addWidget(source,0,1);files->addWidget(load,0,2);
    files->addWidget(new QLabel("会话"),1,0);files->addWidget(session,1,1);files->addWidget(openSession,1,2);outer->addLayout(files);
    auto* split=new QSplitter(Qt::Horizontal);
    auto* left=new QWidget;auto* ll=new QVBoxLayout(left);ll->setContentsMargins(0,0,0,0);
    ll->addWidget(new QLabel("参数组 · 双击编辑整数参数"));
    groups=new QTableWidget(0,1);groups->setObjectName("sweepGroups");groups->setHorizontalHeaderLabels({"组名"});
    groups->setAlternatingRowColors(true);groups->setSelectionBehavior(QAbstractItemView::SelectRows);groups->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    groups->horizontalHeader()->setStretchLastSection(true);groups->setMinimumHeight(100);ll->addWidget(groups,1);
    auto* addRow=new QHBoxLayout;add=button("sweepAddGroup","添加参数组");remove=button("sweepRemoveGroup","删除选中组");addRow->addWidget(add);addRow->addWidget(remove);addRow->addStretch();ll->addLayout(addRow);
    auto* right=new QWidget;auto* rr=new QVBoxLayout(right);rr->setContentsMargins(0,0,0,0);
    rr->addWidget(new QLabel("用例 · 取消勾选即过滤，不计入通过"));cases=new QListWidget;cases->setObjectName("sweepCases");cases->setMinimumHeight(90);cases->setMaximumHeight(108);rr->addWidget(cases);
    seeds=line("sweepSeeds","精确十进制种子，逗号分隔");auto* f=new QFormLayout;f->addRow("种子",seeds);
    auto num=[&](const char* id,int min,int max){auto* x=new QSpinBox;x->setObjectName(id);x->setRange(min,max);return x;};
    jobs=num("sweepJobs",1,64);license=num("sweepLicense",0,64);memory=num("sweepMemory",1,1048576);perMemory=num("sweepPerMemory",1,1048576);
    disk=num("sweepDisk",1,1048576);perDisk=num("sweepPerDisk",1,1048576);timeout=num("sweepTimeout",1,3600);
    auto* budget=new QGridLayout;budget->addWidget(new QLabel("并发"),0,0);budget->addWidget(jobs,0,1);budget->addWidget(new QLabel("许可"),0,2);budget->addWidget(license,0,3);
    budget->addWidget(new QLabel("内存 MiB"),1,0);budget->addWidget(memory,1,1);budget->addWidget(new QLabel("每任务"),1,2);budget->addWidget(perMemory,1,3);
    budget->addWidget(new QLabel("磁盘 MiB"),2,0);budget->addWidget(disk,2,1);budget->addWidget(new QLabel("每任务"),2,2);budget->addWidget(perDisk,2,3);
    budget->addWidget(new QLabel("超时（秒）"),3,0);budget->addWidget(timeout,3,1);
    rr->addLayout(f);rr->addLayout(budget);profile=new QLabel("未载入后端及独立黄金配置。");profile->setWordWrap(true);rr->addWidget(profile);split->addWidget(left);split->addWidget(right);split->setStretchFactor(0,2);split->setStretchFactor(1,1);outer->addWidget(split,1);
    auto* actions=new QHBoxLayout;for(auto* b:{forecast,run,cancel,resume,refresh})actions->addWidget(b);actions->addStretch();outer->addLayout(actions);
    summary=new QLabel("等待载入配置。");summary->setObjectName("sweepStatus");summary->setWordWrap(true);outer->addWidget(summary);
    digestLabel=new QLabel;digestLabel->setObjectName("sweepDigest");digestLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);digestLabel->setWordWrap(true);outer->addWidget(digestLabel);
    matrix=new QTableWidget;matrix->setObjectName("sweepMatrix");matrix->setEditTriggers(QAbstractItemView::NoEditTriggers);matrix->setSelectionBehavior(QAbstractItemView::SelectItems);
    matrix->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);matrix->setAlternatingRowColors(true);matrix->setMinimumHeight(110);outer->addWidget(matrix,1);
    detail=new QPlainTextEdit;detail->setObjectName("sweepDetail");detail->setReadOnly(true);detail->setMaximumHeight(115);detail->setPlaceholderText("选择状态单元格查看每个种子和证据路径。");outer->addWidget(detail);
    process=new QProcess(this);query=new QProcess(this);canceller=new QProcess(this);
    timer=new QTimer(this);timer->setInterval(600);
    connect(timer,&QTimer::timeout,this,[this]{queryStatus();});
    connect(load,&QPushButton::clicked,this,[this]{importSpec();});
    connect(openSession,&QPushButton::clicked,this,[this]{openExisting();});
    auto invalidate=[this]{if(!populating&&!busy())resetApproval();};
    connect(groups,&QTableWidget::cellChanged,this,[invalidate](int,int){invalidate();});
    connect(cases,&QListWidget::itemChanged,this,[invalidate](QListWidgetItem*){invalidate();});
    for(auto* e:{source,session,seeds})connect(e,&QLineEdit::textChanged,this,[invalidate](const QString&){invalidate();});
    for(auto* b:{jobs,license,memory,perMemory,disk,perDisk,timeout})connect(b,qOverload<int>(&QSpinBox::valueChanged),this,[invalidate](int){invalidate();});
    connect(add,&QPushButton::clicked,this,[this]{
        if(imported.is_null())return;populating=true;int src=groups->currentRow(),row=groups->rowCount();groups->insertRow(row);
        groups->setItem(row,0,item("group_"+QString::number(row+1)));
        for(int i=1;i<groups->columnCount();++i)groups->setItem(row,i,item(src>=0&&groups->item(src,i)?groups->item(src,i)->text():""));
        populating=false;resetApproval();
    });
    connect(remove,&QPushButton::clicked,this,[this]{auto r=groups->currentRow();if(r>=0){groups->removeRow(r);resetApproval();}});
    connect(forecast,&QPushButton::clicked,this,[this]{launch("plan");});
    connect(run,&QPushButton::clicked,this,[this]{launch("run");});
    connect(resume,&QPushButton::clicked,this,[this]{launch("resume");});
    connect(refresh,&QPushButton::clicked,this,[this]{queryStatus();});
    connect(cancel,&QPushButton::clicked,this,[this]{
        if((!busy()&&!externalRunning)||canceller->state()!=QProcess::NotRunning||approvedSession.isEmpty())return;
        canceller->setProcessEnvironment(studioRunEnvironment());canceller->start(cli,{"parameter-sweep","cancel",approvedSession});
        summary->setText("正在请求停止当前会话中的物理进程；等待实际终止。");
    });
    connect(canceller,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus){
        if(code)summary->setText("取消请求未确认："+QString::fromUtf8(canceller->readAllStandardError()));else summary->setText("取消请求已发出，正在等待物理进程结束。");
    });
    connect(process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){if(e==QProcess::FailedToStart){timer->stop();phase="error";showError(process->errorString());sync();}});
    connect(process,&QProcess::readyReadStandardOutput,this,[this]{if(process->bytesAvailable()>maxReply){overflow=true;process->readAllStandardOutput();}});
    connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int c,QProcess::ExitStatus e){finish(c,e==QProcess::NormalExit);});
    connect(query,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int c,QProcess::ExitStatus e){
        auto payload=query->readAllStandardOutput();query->readAllStandardError();if(c||e!=QProcess::NormalExit)return;
        try{auto j=parse(payload);if(j.at("plan_sha256")==J(bytes(approval))){render(j);if(!busy()){externalRunning=j.at("run_active").get<bool>();started=j.at("started").get<bool>();if(!externalRunning)timer->stop();sync();}}}catch(...){}
    });
    connect(matrix,&QTableWidget::cellClicked,this,[this](int row,int col){
        if(row<0||col<1||!displayed.contains("matrix"))return;
        try{auto cell=displayed.at("matrix").at(row).at("cells").at(col-1);detail->setPlainText(q(cell.dump(2)));}catch(...){}
    });
    sync();
}
ParameterSweepPanel::~ParameterSweepPanel(){
    timer->stop();
    // A manual refresh or the last periodic status poll may still be in
    // Starting/Running after the matrix finished. Reap owned helpers before
    // destroying either the panel's data or any widget used by their slots.
    for(auto* worker:{query,canceller,process}){
        worker->disconnect(this);
        if(worker->state()!=QProcess::NotRunning){
            worker->kill();
            worker->waitForFinished(1000);
        }
    }
}
bool ParameterSweepPanel::busy()const{
    return process->state()!=QProcess::NotRunning||canceller->state()!=QProcess::NotRunning;
}
void ParameterSweepPanel::showError(const QString& s){summary->setText("未达到本阶段验收："+s);}
void ParameterSweepPanel::resetApproval(){
    approval.clear();approvedSession.clear();started=false;externalRunning=false;timer->stop();phase="idle";displayed=J();matrix->clear();matrix->setRowCount(0);matrix->setColumnCount(0);
    detail->clear();digestLabel->clear();summary->setText("配置已编辑；请重新预估生成独立审阅计划。");sync();
}
void ParameterSweepPanel::sync(){
    const bool working=phase=="working";bool loaded=!imported.is_null();
    for(QWidget* w:std::initializer_list<QWidget*>{source,session,seeds,groups,cases,jobs,license,memory,perMemory,disk,perDisk,timeout,load,add,remove,openSession})w->setEnabled(!working&&!externalRunning);
    add->setEnabled(!working&&!externalRunning&&loaded);remove->setEnabled(!working&&!externalRunning&&loaded);
    openSession->setEnabled(!working&&!externalRunning&&!session->text().trimmed().isEmpty());
    forecast->setEnabled(!working&&!externalRunning&&loaded&&approval.isEmpty()&&!session->text().trimmed().isEmpty());
    run->setEnabled(!working&&!externalRunning&&!approval.isEmpty()&&!started);
    resume->setEnabled(!working&&!externalRunning&&!approval.isEmpty()&&started);
    cancel->setEnabled(externalRunning||(working&&(action=="run"||action=="resume")));refresh->setEnabled(!approval.isEmpty());
    setProperty("sweepState",phase);setProperty("sweepSession",approvedSession);
}
void ParameterSweepPanel::importSpec(){
    try{
        QFile f(path(source->text()));if(!f.open(QIODevice::ReadOnly)||f.size()>8*1024*1024)throw std::runtime_error("配置文件不可读或过大");
        auto raw=f.readAll();auto j=ir::parse(raw.toStdString(),"parameter sweep UI config");
        if(j.at("schema")!="svut.parameter-sweep.v1"||!j.at("groups").is_array()||j.at("groups").size()>128)throw std::runtime_error("配置格式无效");
        populateSpec(j);
        populating=false;resetApproval();phase="loaded";summary->setText("配置载入完成，可编辑参数、过滤用例、种子和预算。");sync();
    }catch(const std::exception& e){populating=false;imported=J();resetApproval();phase="error";showError(q(e.what()));sync();}
}
void ParameterSweepPanel::populateSpec(const J& j){
        populating=true;imported=j;std::set<std::string> names;
        for(const auto& g:j.at("groups"))for(auto&[k,v]:g.at("values").items()){(void)v;names.insert(k);}
        parameters.clear();for(const auto& n:names)parameters.append(q(n));QStringList header={"组名"};header+=parameters;
        groups->clear();groups->setColumnCount(header.size());groups->setHorizontalHeaderLabels(header);groups->setRowCount(int(j.at("groups").size()));
        int row=0;for(const auto& g:j.at("groups")){
            groups->setItem(row,0,item(qs(g.at("name"))));
            for(int i=0;i<parameters.size();++i){auto k=bytes(parameters[i]);groups->setItem(row,i+1,item(g.at("values").contains(k)?qs(g.at("values").at(k)):QString()));}
            ++row;
        }
        cases->clear();for(const auto& c:j.at("cases")){
            auto n=qs(c.at("name"));auto* i=new QListWidgetItem(n,cases);i->setFlags(i->flags()|Qt::ItemIsUserCheckable);i->setCheckState(Qt::Checked);
            if(j.contains("filter"))for(const auto& x:j.at("filter").at("exclude"))if(x.size()==1&&x.contains("case")&&qs(x.at("case"))==n)i->setCheckState(Qt::Unchecked);
        }
        QStringList ss;for(const auto& s:j.at("seeds"))ss.append(qs(s));seeds->setText(ss.join(","));
        const auto& b=j.at("budget");
        for(auto pair:{std::pair{jobs,"jobs"},std::pair{license,"license_slots"},std::pair{memory,"memory_mib"},std::pair{perMemory,"memory_per_job_mib"},
             std::pair{disk,"disk_mib"},std::pair{perDisk,"disk_per_task_mib"},std::pair{timeout,"timeout_seconds"}})pair.first->setValue(b.at(pair.second).get<int>());
        profile->setText("已载入 "+qs(j.at("backend").at("kind"))+" 后端配置；独立用例、黄金与掩码由原 JSON 保留，改组时须有对应或 default 配方。");
    populating=false;
}
void ParameterSweepPanel::openExisting(){
    if(busy()||externalRunning)return;
    try{
        auto proposed=QFileInfo(path(session->text())).canonicalFilePath();
        if(proposed.isEmpty())throw std::runtime_error("已有会话目录不存在");
        QFile f(proposed+"/plan.json");if(!f.open(QIODevice::ReadOnly)||f.size()>maxReply)throw std::runtime_error("会话审阅计划不可读");
        auto j=ir::parse(f.readAll().toStdString(),"parameter sweep saved plan");
        if(j.at("schema")!="svut.parameter-sweep.plan.v1"||
           QFileInfo(qs(j.at("project"))).canonicalFilePath()!=QFileInfo(project).canonicalFilePath()||
           QFileInfo(qs(j.at("session"))).canonicalFilePath()!=proposed||
           j.at("project_id")!=ir::load(svut::sv::path_from_utf8(bytes(project))).at("project_id"))
            throw std::runtime_error("已有会话不属于当前工程或原保存位置");
        openingPlan=j;resetApproval();approvedSession=proposed;action="open";phase="working";overflow=false;
        summary->setText("正在核验保存的审阅摘要和原始尝试证据（不会启动任务）…");sync();
        process->setProcessEnvironment(studioRunEnvironment());process->start(cli,{"parameter-sweep","status",approvedSession});
    }catch(const std::exception& e){phase="error";showError(q(e.what()));sync();}
}
ParameterSweepPanel::J ParameterSweepPanel::makeSpec()const{
    auto j=imported;j["groups"]=J::array();
    for(int r=0;r<groups->rowCount();++r){
        J g={{"name",bytes(groups->item(r,0)?groups->item(r,0)->text().trimmed():QString())},{"values",J::object()}};
        for(int c=1;c<groups->columnCount();++c)if(groups->item(r,c)&&!groups->item(r,c)->text().trimmed().isEmpty())g["values"][bytes(parameters[c-1])]=bytes(groups->item(r,c)->text().trimmed());
        j["groups"].push_back(g);
    }
    std::set<std::string> groupNames;for(const auto& g:j["groups"])groupNames.insert(g.at("name").get<std::string>());
    for(auto& c:j["cases"]){auto& v=c["variants"];for(auto i=v.begin();i!=v.end();)if(i.key()!="default"&&!groupNames.contains(i.key()))i=v.erase(i);else ++i;}
    j["seeds"]=J::array();for(auto s:seeds->text().split(','))j["seeds"].push_back(bytes(s.trimmed()));
    J filter=J::array();if(j.contains("filter"))for(const auto& x:j.at("filter").at("exclude")){
        if(x.size()==1&&x.contains("case"))continue;
        if(x.contains("group")&&!groupNames.contains(x.at("group").get<std::string>()))continue;filter.push_back(x);
    }
    for(int i=0;i<cases->count();++i)if(cases->item(i)->checkState()!=Qt::Checked)filter.push_back({{"case",bytes(cases->item(i)->text())}});
    if(filter.empty())j.erase("filter");else j["filter"]={{"exclude",filter}};
    j["budget"]={{"jobs",jobs->value()},{"license_slots",license->value()},{"memory_mib",memory->value()},{"memory_per_job_mib",perMemory->value()},
        {"disk_mib",disk->value()},{"disk_per_task_mib",perDisk->value()},{"timeout_seconds",timeout->value()}};
    return j;
}
void ParameterSweepPanel::launch(const QString& op){
    if(busy())return;QStringList args={"parameter-sweep",op};
    try{
        if(!QFileInfo(cli).isExecutable())throw std::runtime_error("找不到已安装的 svut CLI");
        if(op=="plan"){
            auto j=makeSpec();temporary=std::make_unique<QTemporaryFile>();if(!temporary->open())throw std::runtime_error("无法暂存审阅配置");
            QByteArray b=QByteArray::fromStdString(j.dump(2));if(temporary->write(b)!=b.size()||!temporary->flush())throw std::runtime_error("审阅配置写入失败");
            approvedSession=path(session->text());args<<project<<temporary->fileName()<<"--session"<<approvedSession;
            temporary->close();
        }else{
            if(approval.isEmpty()||approvedSession!=path(session->text()))throw std::runtime_error("计划不匹配");
            args<<approvedSession<<"--approve"<<approval;started=true;
        }
        action=op;phase="working";overflow=false;summary->setText(op=="plan"?"重新求值各组端口和位域，生成预估（不会编译）…":"当前会话正在真实执行，取消会保留已完成证据…");
        sync();process->setProcessEnvironment(studioRunEnvironment());process->start(cli,args);if(op!="plan")timer->start();
    }catch(const std::exception& e){phase="error";showError(q(e.what()));sync();}
}
void ParameterSweepPanel::queryStatus(){
    if(approval.isEmpty()||query->state()!=QProcess::NotRunning||!QFileInfo::exists(approvedSession+"/plan.json"))return;
    query->setProcessEnvironment(studioRunEnvironment());query->start(cli,{"parameter-sweep","status",approvedSession});
}
void ParameterSweepPanel::render(const J& j){
    displayed=j;matrix->clear();const bool plan=j.at("schema")=="svut.parameter-sweep.plan.v1";
    if(plan){
        QStringList head={"参数组合"};for(const auto& c:j.at("spec").at("cases"))head<<qs(c.at("name"));
        matrix->setColumnCount(head.size());matrix->setHorizontalHeaderLabels(head);matrix->setRowCount(int(j.at("groups").size()));
        int row=0;for(const auto& g:j.at("groups")){
            QString text=qs(g.at("name"));if(g.contains("values"))text+="\n"+q(g.at("values").dump());
            matrix->setItem(row,0,item(text,false));for(int col=1;col<head.size();++col){
                int selected=0,filtered=0,invalid=0;for(const auto& t:j.at("tasks"))if(t.at("group")==g.at("name")&&t.at("case")==J(bytes(head[col]))){if(t.at("filtered"))++filtered;else {++selected;if(!t.at("preflight_error").is_null())++invalid;}}
                matrix->setItem(row,col,item(g.at("blocked").is_null()?QString("%1 待执行 / %2 过滤 / %3 无效").arg(selected).arg(filtered).arg(invalid):"阻塞：无法安全重建",false));
                if(!g.at("blocked").is_null())matrix->item(row,col)->setToolTip(qs(g.at("blocked")));
            }++row;
        }
        const auto& f=j.at("forecast");summary->setText(QString("预估 %1 项 | 执行 %2 | 过滤 %3 | 实际并发上限 %4 | 磁盘预估 %5 MiB")
            .arg(f.at("total").get<unsigned>()).arg(f.at("selected").get<unsigned>()).arg(f.at("filtered").get<unsigned>())
            .arg(f.at("effective_jobs").get<unsigned>()).arg(f.at("estimated_disk_mib").get<qulonglong>()));
    }else{
        auto rows=j.at("matrix");QStringList head={"参数组合"};
        if(!rows.empty())for(const auto& c:rows[0].at("cells"))head<<qs(c.at("case"));
        matrix->setColumnCount(head.size());matrix->setHorizontalHeaderLabels(head);matrix->setRowCount(int(rows.size()));
        int row=0;for(const auto& g:rows){matrix->setItem(row,0,item(qs(g.at("group")),false));int col=1;
            for(const auto& c:g.at("cells")){
                auto* t=item(QString("%1\n%2 / %3 种子（过滤 %4）").arg(label(qs(c.at("state"))))
                    .arg(c.at("successes").get<unsigned>()).arg(c.at("seeds").size()-c.at("filtered").get<unsigned>()).arg(c.at("filtered").get<unsigned>()),false);
                t->setToolTip(q(c.dump(2)));matrix->setItem(row,col++,t);
            }++row;
        }
        const auto& s=j.at("summary");summary->setText(QString("有限通过 %1 | 失败 %2 | 编译失败 %3 | 过滤 %4 | 取消 %5 | 无效 %6 | 预算阻塞 %7 | 正式签核 0")
            .arg(s.at("smoke_pass").get<unsigned>()).arg(s.at("fail").get<unsigned>()).arg(s.at("compile_error").get<unsigned>()).arg(s.at("filtered").get<unsigned>())
            .arg(s.at("cancelled").get<unsigned>()).arg(s.at("invalid").get<unsigned>()).arg(s.at("budget_blocked").get<unsigned>()));
    }
    matrix->resizeRowsToContents();
}
void ParameterSweepPanel::finish(int code,bool normal){
    timer->stop();if(query->state()!=QProcess::NotRunning)query->kill();auto payload=process->readAllStandardOutput(),err=process->readAllStandardError();
    try{
        if(overflow||!normal)throw std::runtime_error("进程异常或证据超限");
        auto j=parse(payload);
        if(action=="plan"&&code==0&&j.at("schema")=="svut.parameter-sweep.plan.v1"&&j.at("status")=="WAIT_APPROVAL"&&j.at("session")==J(bytes(approvedSession))){
            approval=qs(j.at("plan_sha256"));phase="review";digestLabel->setText("显式审阅摘要："+approval);render(j);
        }else if(action=="open"&&code==0&&j.at("schema")=="svut.parameter-sweep.status.v1"&&j.at("plan_sha256")==openingPlan.at("plan_sha256")){
            populateSpec(openingPlan.at("spec"));approval=qs(openingPlan.at("plan_sha256"));
            started=j.at("started").get<bool>();externalRunning=j.at("run_active").get<bool>();
            digestLabel->setText("已核验原审阅摘要："+approval);
            phase=started?"complete":"review";render(started?j:openingPlan);
            if(externalRunning){summary->setText("已有会话正在执行；可查看状态或请求取消，不会重复启动。");timer->start();}
            openingPlan=J();
        }else if(action!="plan"&&j.at("schema")=="svut.parameter-sweep.status.v1"&&j.at("plan_sha256")==J(bytes(approval))){
            phase="complete";render(j);
        }else throw std::runtime_error("返回的会话或审阅身份不匹配");
    }catch(const std::exception& e){phase="error";if(action=="plan"||action=="open"){approval.clear();approvedSession.clear();openingPlan=J();}showError(q(e.what())+" "+QString::fromUtf8(err.left(2048))); }
    temporary.reset();sync();
}
void showParameterSweep(QWidget* owner,const QString& project,const QString& executable){
    // One live dialog per Studio Window. Existing project is always
    // explicitly displayed; switching projects requires closing the idle
    // previous panel, never silently replacing an executing session.
    auto* dialog=owner->findChild<QDialog*>("parameterSweepDialog",Qt::FindDirectChildrenOnly);
    if(!dialog)dialog=new SweepDialog(owner,project,executable);
    dialog->show();dialog->raise();
    // A menu can restore focus to the Studio navigation after triggering
    // its action. Activate the requested modeless window after popup teardown.
    QTimer::singleShot(0,dialog,[dialog]{
        if(dialog->isVisible()&&!QApplication::activePopupWidget()&&!QApplication::activeModalWidget())
            dialog->activateWindow();
    });
}
} // namespace svut::desktop
