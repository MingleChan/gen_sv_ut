#include "gui/coverage_merge_panel.hpp"
#include "gui/event_evidence.hpp"
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace svut::desktop {
namespace {
using J=nlohmann::json;
constexpr qsizetype maxReply=64ll*1024*1024;
constexpr int maxShown=10000;
QString q(const std::string& s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
QString txt(const J& j,const char* key,const QString& fallback={}){
    auto it=j.find(key);return it!=j.end()&&it->is_string()?q(it->get<std::string>()):fallback;
}
QString num(const J& j){return j.is_number_unsigned()?QString::number(j.get<qulonglong>()):QString("未采集");}
QString shortId(const J& j){return j.is_string()?q(j.get<std::string>()).left(12):QString("未采集");}
QString filePath(QString s){return QDir::cleanPath(QFileInfo(s.trimmed()).absoluteFilePath());}
QString showRate(const J& r){
    if(!r.contains("value")||r.at("value").is_null())return r.value("state",std::string{})=="not_reached"?"未触达":"未采集 / 不完整";
    return QString::number(r.at("value").get<double>()*100,'f',1)+"%";
}
QString hit(const J& j){
    if(j.at("hits").is_number_unsigned())return num(j.at("hits"));
    return j.at("known_hits").is_number_unsigned()&&j.at("known_hits")!=0?"至少 "+num(j.at("known_hits")):"未采集";
}
QString statusName(const QString& s){
    if(s=="COMPLETE")return "实际证据完整";if(s=="FAILED"||s=="FAIL")return "失败";
    if(s=="SMOKE_PASS")return "冒烟通过";if(s=="COMPILE_ERROR")return "编译失败";
    if(s=="FILTERED")return "已过滤";if(s=="CANCELLED")return "已取消";
    if(s=="PENDING")return "待运行";if(s=="TIMEOUT")return "超时";
    if(s=="INVALID")return "证据无效";if(s=="UNVERIFIED_SESSION_END")return "缺少运行终结";
    if(s=="INTERRUPTED_OR_RUNNING")return "中断 / 未完成";return "未核验";
}
QLabel* label(const QString& text,const char* id=nullptr){
    auto* p=new QLabel(text);p->setTextFormat(Qt::PlainText);p->setWordWrap(true);p->setTextInteractionFlags(Qt::TextSelectableByMouse);
    p->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Maximum);if(id)p->setObjectName(id);return p;
}
QLineEdit* line(const char* id,const QString& hint){
    auto* p=new QLineEdit;p->setObjectName(id);p->setPlaceholderText(hint);return p;
}
QPushButton* button(const char* id,const QString& text){
    auto* p=new QPushButton(text);p->setObjectName(id);p->setAutoDefault(false);return p;
}
void setup(QTableWidget* table,const char* name,const QStringList& columns){
    table->setObjectName(name);table->setColumnCount(columns.size());table->setHorizontalHeaderLabels(columns);
    table->verticalHeader()->hide();table->verticalHeader()->setDefaultSectionSize(26);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->setAlternatingRowColors(true);
    table->setWordWrap(false);table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->horizontalHeader()->setStretchLastSection(true);
    for(int c=0;c<columns.size()-1;++c)table->horizontalHeader()->setSectionResizeMode(c,QHeaderView::Interactive);
    table->setMinimumHeight(84);
}
void row(QTableWidget* t,const QStringList& cells,const QString& detail={}){
    auto r=t->rowCount();if(r>=maxShown)return;t->insertRow(r);
    for(int c=0;c<cells.size();++c){auto* i=new QTableWidgetItem(cells[c]);i->setToolTip(detail.isEmpty()?cells[c]:detail);t->setItem(r,c,i);}
}
}
class CoverageMergePanel::Impl {
public:
    explicit Impl(CoverageMergePanel* owner):w(owner){
        w->setObjectName("coverageMergePanel");
        auto* frame=new QVBoxLayout(w);frame->setContentsMargins(0,0,0,0);
        auto* scroll=new QScrollArea;scroll->setObjectName("coverageMergeScroll");scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        auto* content=new QWidget;auto* outer=new QVBoxLayout(content);outer->setContentsMargins(10,8,10,8);outer->setSpacing(6);
        scroll->setWidget(content);frame->addWidget(scroll);
        auto* title=label("回归覆盖汇总 · 不同配置分组");
        title->setObjectName("cardTitle");outer->addWidget(title);
        auto* captureBox=new QGroupBox("从原始运行冻结汇总包（可折叠）");captureBox->setCheckable(true);captureBox->setChecked(false);
        auto* captureOuter=new QVBoxLayout(captureBox);captureOuter->setContentsMargins(8,5,8,5);
        auto* body=new QWidget;auto* inputs=new QGridLayout(body);inputs->setContentsMargins(0,0,0,0);inputs->setHorizontalSpacing(6);
        mode=new QComboBox;mode->setObjectName("coverageMergeMode");
        mode->addItem("场景运行收据","receipt");mode->addItem("实际回归历史","history");mode->addItem("参数矩阵会话","matrix");
        origin=line("coverageMergeOrigin","原始收据 / 历史清单 / 矩阵目录");
        auto* browseOrigin=button("coverageMergeBrowseOrigin","浏览");
        destination=line("coverageMergeDestination","新证据包目录（必须不存在）");
        capture=button("coverageMergeCapture","冻结并加入");
        inputs->addWidget(mode,0,0);inputs->addWidget(origin,0,1);inputs->addWidget(browseOrigin,0,2);
        inputs->addWidget(label("新目录"),1,0);inputs->addWidget(destination,1,1);inputs->addWidget(capture,1,2);
        inputs->setColumnStretch(1,1);captureOuter->addWidget(body);body->setVisible(false);
        QObject::connect(captureBox,&QGroupBox::toggled,body,&QWidget::setVisible);outer->addWidget(captureBox);
        auto* imports=new QGridLayout;imports->setContentsMargins(0,0,0,0);imports->setHorizontalSpacing(6);
        importPath=line("coverageMergeImportPath","已有冻结包目录（含 manifest.json）");
        auto* browse=button("coverageMergeBrowse","浏览");add=button("coverageMergeAdd","加入");
        remove=button("coverageMergeRemove","移除选择");merge=button("coverageMergeSummarize","核验并汇总");
        imports->addWidget(importPath,0,0,1,3);imports->addWidget(browse,0,3);imports->addWidget(add,0,4);
        capsules=new QListWidget;capsules->setObjectName("coverageMergeCapsules");capsules->setSelectionMode(QAbstractItemView::ExtendedSelection);
        capsules->setMaximumHeight(68);capsules->setMinimumHeight(40);
        imports->addWidget(capsules,1,0,1,3);imports->addWidget(remove,1,3);imports->addWidget(merge,1,4);imports->setColumnStretch(0,1);
        outer->addLayout(imports);
        state=label("选择原始证据包；不启动仿真，不改源代码。","coverageMergeStatus");outer->addWidget(state);
        auto* split=new QSplitter(Qt::Vertical);split->setChildrenCollapsible(false);
        groups=new QTableWidget;setup(groups,"coverageMergeGroups",{"DUT / 配置","参数组","运行数","已激励点","已验证点","证据状态"});
        groups->setColumnWidth(0,150);groups->setColumnWidth(1,110);groups->setColumnWidth(2,75);groups->setColumnWidth(3,105);groups->setColumnWidth(4,105);
        split->addWidget(groups);
        details=new QTabWidget;details->setObjectName("coverageMergeDetails");details->setDocumentMode(true);
        auto* pointsPage=new QWidget;auto* pointsLayout=new QVBoxLayout(pointsPage);pointsLayout->setContentsMargins(0,0,0,0);pointsLayout->setSpacing(4);
        points=new QTableWidget;setup(points,"coverageMergePoints",{"覆盖点","采样阶段","最小命中","已激励","已验证","状态"});
        points->setColumnWidth(0,145);points->setColumnWidth(1,90);points->setColumnWidth(2,80);points->setColumnWidth(3,90);points->setColumnWidth(4,90);
        pointsLayout->addWidget(points,1);
        auto* actions=new QHBoxLayout;pointNote=label("请选择覆盖组。","coverageMergePointNote");actions->addWidget(pointNote,1);
        jump=button("coverageMergeFirstHit","定位首命中");actions->addWidget(jump);pointsLayout->addLayout(actions);
        details->addTab(pointsPage,"场景覆盖点");
        tasks=new QTableWidget;setup(tasks,"coverageMergeTasks",{"用例","原始 Seed","归一值","运行标识","状态"});
        tasks->setColumnWidth(0,110);tasks->setColumnWidth(1,165);tasks->setColumnWidth(2,165);tasks->setColumnWidth(3,132);details->addTab(tasks,"任务 / Seed");
        funnel=new QTableWidget;setup(funnel,"coverageMergeFunnel",{"阶段 / 义务","测得总数","已知下界","单位"});
        funnel->setColumnWidth(0,155);funnel->setColumnWidth(1,95);funnel->setColumnWidth(2,95);details->addTab(funnel,"激励漏斗");
        identity=new QPlainTextEdit;identity->setObjectName("coverageMergeIdentity");identity->setReadOnly(true);details->addTab(identity,"配置身份 / 诊断");
        event=new EventEvidencePanel;event->setObjectName("coverageMergeEvent");details->addTab(event,"原始事件");details->setMinimumHeight(120);
        split->addWidget(details);split->setSizes({112,280});split->setStretchFactor(0,0);split->setStretchFactor(1,1);outer->addWidget(split,1);
        process=new QProcess(w);
        QObject::connect(browseOrigin,&QPushButton::clicked,w,[this]{
            auto kind=mode->currentData().toString();auto p=kind=="matrix"?QFileDialog::getExistingDirectory(w,"选择已有参数矩阵",project):
                QFileDialog::getOpenFileName(w,"选择实际运行收据或回归历史",project,"JSON (*.json)");
            if(!p.isEmpty())origin->setText(p);
        });
        QObject::connect(browse,&QPushButton::clicked,w,[this]{auto p=QFileDialog::getExistingDirectory(w,"选择证据包目录",project);if(!p.isEmpty())importPath->setText(p);});
        QObject::connect(add,&QPushButton::clicked,w,[this]{append(importPath->text());});
        QObject::connect(remove,&QPushButton::clicked,w,[this]{for(auto* i:capsules->selectedItems())delete i;clearResults("列表已变化，请重新核验汇总。");});
        QObject::connect(merge,&QPushButton::clicked,w,[this]{
            QStringList args={"coverage-merge","summarize"};for(int i=0;i<capsules->count();++i)args<<capsules->item(i)->data(Qt::UserRole).toString();
            clearResults("正在核验原始收据、原始日志和兼容身份…");request("summary",args);
        });
        QObject::connect(capture,&QPushButton::clicked,w,[this]{
            auto kind=mode->currentData().toString();pendingOutput=filePath(destination->text());
            QStringList args={"coverage-merge"};
            if(kind=="matrix")args<<"capture-matrix"<<filePath(origin->text());
            else args<<"capture"<<project<<"--"+kind<<filePath(origin->text());
            args<<"--out"<<pendingOutput;request("capture",args);
        });
        for(auto* e:{origin,destination,importPath})QObject::connect(e,&QLineEdit::textChanged,w,[this]{sync();});
        QObject::connect(mode,qOverload<int>(&QComboBox::currentIndexChanged),w,[this]{sync();});
        QObject::connect(capsules,&QListWidget::itemSelectionChanged,w,[this]{sync();});
        QObject::connect(groups,&QTableWidget::itemSelectionChanged,w,[this]{renderGroup();});
        QObject::connect(points,&QTableWidget::itemSelectionChanged,w,[this]{pointSelection();});
        QObject::connect(jump,&QPushButton::clicked,w,[this]{jumpFirst();});
        QObject::connect(process,&QProcess::readyReadStandardOutput,w,[this]{takeOutput();});
        QObject::connect(process,&QProcess::readyReadStandardError,w,[this]{
            errors+=process->readAllStandardError();if(errors.size()>65536)errors=errors.right(65536);
        });
        QObject::connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),w,[this](int code,QProcess::ExitStatus e){finish(code,e==QProcess::NormalExit);});
        QObject::connect(process,&QProcess::errorOccurred,w,[this](QProcess::ProcessError e){if(e==QProcess::FailedToStart)finish(-1,false);});
        event->setStateHandler([this]{
            if(eventLocator.is_null())return;
            if(event->selectExactCoverageEvent(eventLocator)){
                state->setText("已核验并定位原始 E03 首命中（独立档案，不替换为最近运行）。");
                auto exact=eventLocator;eventLocator=nullptr;if(locatorHandler)locatorHandler(exact);return;
            }
            if(event->property("eventOriginalVerified").toBool()&&!deepAttempted){
                if(auto* deep=event->findChild<QPushButton*>("eventTimelineDeep");deep&&deep->isEnabled()){
                    deepAttempted=true;QTimer::singleShot(0,event,[deep]{deep->click();});return;
                }
            }
            const auto status=event->property("eventState").toString();
            if(status=="error"||(status=="ready"&&deepAttempted)){
                state->setText("原始首命中不在当前有界索引或证据已变化，未跳转到其他事件。");eventLocator=nullptr;
            }
        });
        sync();
    }
    ~Impl(){if(process){QObject::disconnect(process,nullptr,w,nullptr);if(process->state()!=QProcess::NotRunning){process->kill();process->waitForFinished(250);}}}
    CoverageMergePanel* w;
    QString project,cli,op,pendingOutput;
    QComboBox* mode=nullptr;QLineEdit *origin=nullptr,*destination=nullptr,*importPath=nullptr;
    QListWidget* capsules=nullptr;QPushButton *add=nullptr,*remove=nullptr,*merge=nullptr,*capture=nullptr,*jump=nullptr;
    QLabel *state=nullptr,*pointNote=nullptr;QTableWidget *groups=nullptr,*tasks=nullptr,*points=nullptr,*funnel=nullptr;
    QPlainTextEdit* identity=nullptr;QTabWidget* details=nullptr;EventEvidencePanel* event=nullptr;QProcess* process=nullptr;
    QByteArray output,errors;J view=nullptr,selectedLocator=nullptr,eventLocator=nullptr;
    std::function<void(const J&)> locatorHandler;bool overflow=false,deepAttempted=false;quint64 epoch=0,started=0;
    bool busy()const{return process->state()!=QProcess::NotRunning;}
    void sync(){
        bool ready=!busy()&&!project.isEmpty()&&!cli.isEmpty();
        add->setEnabled(ready&&!importPath->text().trimmed().isEmpty()&&capsules->count()<128);
        remove->setEnabled(ready&&!capsules->selectedItems().isEmpty());merge->setEnabled(ready&&capsules->count()>0);
        capture->setEnabled(ready&&!origin->text().trimmed().isEmpty()&&!destination->text().trimmed().isEmpty()&&capsules->count()<128);
        jump->setEnabled(ready&&selectedLocator.is_object());
    }
    void clearResults(const QString& message){
        view=nullptr;selectedLocator=nullptr;eventLocator=nullptr;
        groups->setRowCount(0);points->setRowCount(0);tasks->setRowCount(0);funnel->setRowCount(0);
        identity->clear();event->reset();pointNote->setText("请选择覆盖组。");state->setToolTip({});state->setText(message);sync();
    }
    void bind(const QString& p,const QString& c){
        auto now=p.isEmpty()?QString():QFileInfo(p).canonicalFilePath();if(now==project&&cli==c)return;
        ++epoch;project=now;cli=c;capsules->clear();origin->clear();destination->clear();importPath->clear();
        clearResults("当前工程已切换；重新选择历史证据包。");
    }
    void append(const QString& path){
        auto p=filePath(path);QFileInfo info(p+"/manifest.json");
        if(!QFileInfo(p).isDir()||!info.isFile()||info.isSymLink()){state->setText("请选择包含 manifest.json 的物理证据包目录。");return;}
        if(capsules->count()>=128){state->setText("最多加入 128 个包，请分批核验。");return;}
        // Preserve explicit repeated imports as rows; authoritative CLI
        // performs digest-based idempotence across different paths.
        auto* i=new QListWidgetItem(QFileInfo(p).fileName(),capsules);i->setData(Qt::UserRole,p);i->setToolTip(p);
        importPath->clear();clearResults("已加入；点击“核验并汇总”后才读取结果。");
    }
    void takeOutput(){
        auto more=process->readAllStandardOutput();
        if(overflow)return;
        if(output.size()>maxReply-more.size()){overflow=true;output.clear();process->kill();}
        else output+=more;
    }
    void request(const QString& action,const QStringList& args){
        if(busy()||project.isEmpty()||cli.isEmpty())return;
        op=action;started=epoch;output.clear();errors.clear();overflow=false;
        state->setText(action=="capture"?"正在冻结原始证据（不启动仿真）…":action=="locate"?"正在重新核验首命中证据…":"正在核验并汇总…");
        process->setProgram(cli);process->setArguments(args);process->start();sync();
    }
    void finish(int code,bool normal){
        takeOutput();errors+=process->readAllStandardError();
        if(started!=epoch){sync();return;}
        if(!normal||overflow){state->setText(overflow?"结果超过显示上限；未展示不完整汇总。":"无法执行覆盖汇总工具："+process->errorString());sync();return;}
        try{
            auto j=J::parse(output.constData(),output.constData()+output.size());
            if(op=="capture"&&code==0&&j.at("schema")=="svut.coverage.capsule.v1"){append(pendingOutput);destination->clear();}
            else if(op=="summary"&&j.at("schema")=="svut.coverage.merge.v1"){
                view=std::move(j);render();
            }else if(op=="locate"&&code==0){
                eventLocator=j;deepAttempted=false;details->setCurrentIndex(4);
                event->load(txt(j,"raw_path"),txt(j,"run_id"),txt(j,"task_id"),QByteArray::fromHex(txt(j,"raw_sha256").toLatin1()));
            }else throw std::runtime_error("无法核验原始证据");
        }catch(...){
            state->setText("核验未通过："+QString::fromUtf8(errors).trimmed().left(1500));
            if(op=="summary")clearResults(state->text());
        }
        sync();
    }
    void render(){
        const QSignalBlocker block(groups);groups->setRowCount(0);
        auto message=QString("独立运行 %1 · 重复忽略 %2 · 独立配置 %3 · 不提供签核结论")
            .arg(num(view.at("unique_runs")),num(view.at("duplicate_runs"))).arg(view.at("groups").size());
        if(!view.at("accepted").get<bool>())message+=" · 存在冲突 / 无效证据，禁止完整率";
        state->setText(message);state->setToolTip(q(view.at("diagnostics").dump(2))+"\n"+q(view.at("conflicts").dump(2)));
        for(const auto& g:view.at("groups")){
            const auto& id=g.at("identity");auto param=id.at("parameter_set");
            auto name=txt(id,"dut",g.value("adapter",std::string{})=="E07"?"参数矩阵":"历史回归");
            QString pn=param.is_object()?txt(param,"name",shortId(param.at("id"))):"未采集";
            row(groups,{name+" · "+shortId(g.at("group_id")),pn,QString::number(g.at("runs").size()),
                 showRate(g.at("point_coverage").at("stimulated")),showRate(g.at("point_coverage").at("verified")),
                 g.at("complete")==true?"所选证据完整":"部分 / 未采集"},q(id.dump(2)));
        }
        if(groups->rowCount()){groups->setCurrentCell(0,0);groups->selectRow(0);}renderGroup();sync();
    }
    const J* selectedGroup()const{
        int r=groups->currentRow();return view.is_object()&&r>=0&&r<int(view.at("groups").size())?&view.at("groups").at(r):nullptr;
    }
    void renderGroup(){
        selectedLocator=nullptr;eventLocator=nullptr;event->reset();points->setRowCount(0);tasks->setRowCount(0);funnel->setRowCount(0);
        auto* g=selectedGroup();if(!g){pointNote->setText("无可用配置。");identity->clear();sync();return;}
        for(const auto& p:g->at("points")){
            auto& h=p.at("verified");auto covered=h.at("covered");
            auto condition=txt(p,"disposition")!="normal"?txt(p,"disposition"):covered.is_null()?"未采集":covered==true?"达到阈值":"未达到阈值";
            row(points,{txt(p,"id"),txt(p,"phase"),num(p.at("min_hits")),hit(p.at("stimulated")),hit(h),condition},q(p.dump(2)));
        }
        auto taskRow=[&](const J& t,const QString& run){
            const auto& s=t.at("seed");row(tasks,{txt(t,"case"),txt(s,"raw","原拼写未采集"),txt(s,"decimal"),run,statusName(txt(t,"status"))},q(t.dump(2)));
        };
        if(g->contains("expected_tasks")){
            for(const auto& t:g->at("expected_tasks")){
                QString run="—";if(!t.at("attempts").empty())run=txt(t.at("attempts").back(),"run_id","—").left(12);
                taskRow(t,run);
            }
        }else for(const auto& run:g->at("runs"))for(const auto& t:run.at("tasks"))taskRow(t,txt(run,"run_id").left(12));
        for(const auto& [name,c]:g->at("funnel").at("counts").items()){
            auto known=c.at("count").is_null()&&c.at("known_count")==0?"—":num(c.at("known_count"));
            row(funnel,{q(name),num(c.at("count")),known,txt(c,"unit")},q(c.dump(2)));
        }
        identity->setPlainText(q(g->at("identity").dump(2))+"\n\n"+q(view.at("diagnostics").dump(2))+"\n"+q(view.at("conflicts").dump(2)));
        pointNote->setText(points->rowCount()?
            (g->value("functional_complete",false)&&!g->value("funnel_complete",false)?"场景覆盖点可核验；漏斗有未采集指标，不代表整体完整。":"选择覆盖点，定位已采集的首命中。"):
            "该配置没有原始场景覆盖点；未采集不等于零。");
        sync();
    }
    void pointSelection(){
        selectedLocator=nullptr;auto* g=selectedGroup();auto r=points->currentRow();
        if(g&&r>=0&&r<int(g->at("points").size())){
            const auto& p=g->at("points").at(r);auto l=p.at("verified").at("first");
            if(l.is_null())l=p.at("stimulated").at("first");selectedLocator=l;
            pointNote->setText(l.is_null()?"未采集可定位的原始命中。":QString("原始运行 %1 · 事件 %2").arg(txt(l,"run_id").left(16),num(l.at("event_seq"))));
        }
        sync();
    }
    void jumpFirst(){
        if(!selectedLocator.is_object())return;
        auto key=txt(selectedLocator,"capsule_sha256");QString chosen;
        for(int i=0;i<capsules->count();++i){
            auto p=capsules->item(i)->data(Qt::UserRole).toString();QFile f(p+"/manifest.json");
            if(!f.open(QIODevice::ReadOnly)||f.size()>maxReply)continue;
            try{auto bytes=f.readAll();auto m=J::parse(bytes.constData(),bytes.constData()+bytes.size());
                if(txt(m,"capsule_sha256")==key){chosen=p;break;}}catch(...){}
        }
        if(chosen.isEmpty()){state->setText("原始证据包不可用，未跳转。");return;}
        eventLocator=nullptr;event->reset();request("locate",{"coverage-merge","locate",chosen,"--locator",q(selectedLocator.dump())});
    }
};
CoverageMergePanel::CoverageMergePanel(QWidget* parent):QWidget(parent),d(new Impl(this)){}
CoverageMergePanel::~CoverageMergePanel(){delete d;}
void CoverageMergePanel::setProject(const QString& project,const QString& cli){d->bind(project,cli);}
void CoverageMergePanel::setHistoryContext(const QString& historyFile){if(!historyFile.isEmpty()&&d->origin->text().isEmpty()){d->mode->setCurrentIndex(1);d->origin->setText(historyFile);}}
void CoverageMergePanel::setLocatorHandler(std::function<void(const J&)> handler){d->locatorHandler=std::move(handler);}
const J& CoverageMergePanel::lastResult()const{return d->view;}
}
