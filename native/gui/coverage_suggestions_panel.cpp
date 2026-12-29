#include "gui/coverage_suggestions_panel.hpp"
#include "gui/trust_hud.hpp"
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QComboBox>
#include <QSignalBlocker>

namespace svut::desktop {
namespace {
using J=nlohmann::json;
constexpr qsizetype maxReply=64ll*1024*1024;
QString q(const std::string& s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
QString field(const J& j,const char* key){auto i=j.find(key);return i!=j.end()&&i->is_string()?q(i->get<std::string>()):QString();}
QLabel* label(const QString& s,const char* id=nullptr){
    auto* p=new QLabel(s);p->setTextFormat(Qt::PlainText);p->setWordWrap(true);p->setTextInteractionFlags(Qt::TextSelectableByMouse);
    p->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Maximum);if(id)p->setObjectName(id);return p;
}
QPushButton* button(const char* name,const QString& s){auto* b=new QPushButton(s);b->setObjectName(name);b->setAutoDefault(false);return b;}
QString caption(const QString& s){
    if(s=="CANDIDATE")return "候选";
    if(s=="APPLIED_NOT_EXECUTED")return "已批准 / 未执行";
    if(s=="EXECUTED_NO_HIT")return "已执行 / 未命中";
    if(s=="ACTUAL_HIT")return "真实命中";
    if(s=="ALREADY_COVERED")return "已覆盖 / 不重复";
    return "无法验证";
}
QString title(const J& row){
    const auto& t=row.at("target");
    if(row.at("kind")=="functional")return field(t,"bin_id")+" · "+field(t,"column");
    return field(t,"metric")+" · "+field(t,"instance")+" : "+QString::number(t.at("line").get<qulonglong>());
}
}
class CoverageSuggestionsPanel::Impl {
public:
    explicit Impl(CoverageSuggestionsPanel* owner):w(owner){
        w->setObjectName("coverageSuggestionsPanel");
        auto* frame=new QVBoxLayout(w);frame->setContentsMargins(0,0,0,0);
        auto* scroll=new QScrollArea;scroll->setObjectName("coverageSuggestionsScroll");scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);frame->addWidget(scroll);
        auto* page=new QWidget;scroll->setWidget(page);auto* box=new QVBoxLayout(page);box->setContentsMargins(10,8,10,8);box->setSpacing(6);
        auto* heading=label("RTL 差异 × 实际覆盖缺口");heading->setObjectName("cardTitle");box->addWidget(heading);
        box->addWidget(label("本地核验原始证据，不联网、不改变覆盖率。候选/已执行/真实命中严格区分；只有现有 C03 可显式审批应用。"));
        auto* input=new QHBoxLayout;path=new QLineEdit;path->setObjectName("coverageSuggestionsRequest");path->setPlaceholderText("明确选择的 RTL / 覆盖证据请求 JSON");
        auto* browse=button("coverageSuggestionsBrowse","浏览");inspectButton=button("coverageSuggestionsInspect","核验建议");
        input->addWidget(path,1);input->addWidget(browse);input->addWidget(inspectButton);box->addLayout(input);
        auto* strip=new QHBoxLayout;status=label("请选择原始证据请求。","coverageSuggestionsStatus");strip->addWidget(status,1);
        filter=new QComboBox;filter->setObjectName("coverageSuggestionsFilter");filter->addItem("全部状态","");
        for(const auto& s:QStringList{"CANDIDATE","APPLIED_NOT_EXECUTED","EXECUTED_NO_HIT","ACTUAL_HIT","ALREADY_COVERED","UNVERIFIABLE"})
            filter->addItem(caption(s),s);
        strip->addWidget(filter);box->addLayout(strip);
        rows=new QTableWidget;rows->setObjectName("coverageSuggestionsRows");rows->setColumnCount(4);
        rows->setHorizontalHeaderLabels({"状态","具体覆盖目标","源码差异关联","原始证据"});
        rows->verticalHeader()->hide();rows->verticalHeader()->setDefaultSectionSize(27);rows->setAlternatingRowColors(true);
        rows->setSelectionBehavior(QAbstractItemView::SelectRows);rows->setSelectionMode(QAbstractItemView::SingleSelection);
        rows->setEditTriggers(QAbstractItemView::NoEditTriggers);rows->setWordWrap(false);
        rows->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);rows->horizontalHeader()->setStretchLastSection(true);
        rows->setColumnWidth(0,131);rows->setColumnWidth(1,220);rows->setColumnWidth(2,135);rows->setMinimumHeight(130);box->addWidget(rows,1);
        auto* actions=new QHBoxLayout;actions->addWidget(label("选择证据点，查看实际差异和精确原始引用。"),1);
        previewButton=button("coverageSuggestionsPreview","预览 C03 草案");handoffButton=button("coverageSuggestionsHandoff","交给 C03 审阅");
        actions->addWidget(previewButton);actions->addWidget(handoffButton);box->addLayout(actions);
        detail=new QPlainTextEdit;detail->setObjectName("coverageSuggestionsDetail");detail->setReadOnly(true);detail->setMinimumHeight(150);
        detail->setPlaceholderText("当前 RTL Diff / 已有检查 / 实测原始引用 / 建议与审阅草案；不会自动运行或写入。");
        box->addWidget(detail,2);
        process=new QProcess(w);
        QObject::connect(browse,&QPushButton::clicked,w,[this]{auto chosen=QFileDialog::getOpenFileName(w,"选择明确的覆盖缺口请求",project,"JSON (*.json)");if(!chosen.isEmpty())path->setText(chosen);});
        QObject::connect(path,&QLineEdit::textChanged,w,[this]{++generation;clear("请求已变化，请重新核验。");sync();});
        QObject::connect(inspectButton,&QPushButton::clicked,w,[this]{
            clear("正在本地核验实际源差异、测点和原始证据…");requested=QFileInfo(path->text()).canonicalFilePath();
            if(requested.isEmpty()){status->setText("请求文件不可读。");sync();return;}
            start("inspect",{"ai","coverage-suggestions","inspect",project,requested});
        });
        QObject::connect(filter,qOverload<int>(&QComboBox::currentIndexChanged),w,[this]{renderRows();});
        QObject::connect(rows,&QTableWidget::itemSelectionChanged,w,[this]{
            ++generation;draft=nullptr;renderSelection();sync();
        });
        QObject::connect(previewButton,&QPushButton::clicked,w,[this]{
            draft=nullptr;auto i=selected();if(!i)return;
            start("preview",{"ai","coverage-suggestions","preview",project,requested,"--id",field(*i,"id"),
                "--expect-report",field(view,"report_sha256")});
        });
        QObject::connect(handoffButton,&QPushButton::clicked,w,[this]{
            auto i=selected();if(!i||!draft.is_object())return;
            // User's explicit handoff replays actual current report and C03
            // preview again, and only exact unchanged draft reaches C03.
            start("handoff",{"ai","coverage-suggestions","preview",project,requested,"--id",field(*i,"id"),
                "--expect-report",field(view,"report_sha256")});
        });
        QObject::connect(process,&QProcess::readyReadStandardOutput,w,[this]{
            stdoutData+=process->readAllStandardOutput();if(stdoutData.size()>maxReply){overflow=true;process->kill();}
        });
        QObject::connect(process,&QProcess::readyReadStandardError,w,[this]{
            stderrData+=process->readAllStandardError();if(stderrData.size()>65536)stderrData=stderrData.right(65536);
        });
        QObject::connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),w,[this](int c,QProcess::ExitStatus e){finish(c,e==QProcess::NormalExit);});
        QObject::connect(process,&QProcess::errorOccurred,w,[this](QProcess::ProcessError e){if(e==QProcess::FailedToStart)finish(1,false);});
        sync();
    }
    ~Impl(){QObject::disconnect(process,nullptr,w,nullptr);if(busy()){process->kill();process->waitForFinished(250);}release();}
    CoverageSuggestionsPanel* w;
    QString project,cli,requested,op;
    QLineEdit* path=nullptr;QLabel* status=nullptr;QComboBox* filter=nullptr;QTableWidget* rows=nullptr;
    QPushButton *inspectButton=nullptr,*previewButton=nullptr,*handoffButton=nullptr;
    QPlainTextEdit* detail=nullptr;QProcess* process=nullptr;
    std::function<bool()> readyHandler;std::function<void(bool)> busyHandler;std::function<bool(const J&)> handoffHandler;
    J view=nullptr,draft=nullptr;
    QByteArray stdoutData,stderrData;bool overflow=false,held=false;quint64 generation=0,started=0;
    bool busy()const{return process->state()!=QProcess::NotRunning||!op.isEmpty();}
    bool ready()const{return !busy()&&!project.isEmpty()&&!cli.isEmpty()&&(!readyHandler||readyHandler());}
    void release(){if(held){held=false;if(busyHandler)busyHandler(false);}}
    const J* selected()const{
        auto* item=rows->item(rows->currentRow(),0);if(!item||!view.is_object())return nullptr;
        auto id=item->data(Qt::UserRole).toString().toStdString();for(auto& r:view.at("items"))if(r.at("id")==id)return &r;return nullptr;
    }
    bool can_preview()const{auto* i=selected();return i&&i->at("state")=="CANDIDATE"&&i->value("suggestible",false)&&i->at("c03_request").is_object();}
    void sync(){
        auto can=ready();inspectButton->setEnabled(can&&!path->text().trimmed().isEmpty());
        path->setEnabled(!busy());rows->setEnabled(!busy());filter->setEnabled(!busy()&&view.is_object());
        previewButton->setEnabled(can&&can_preview());
        handoffButton->setEnabled(can&&can_preview()&&draft.is_object()&&draft.value("status",std::string{})=="READY"&&bool(handoffHandler));
    }
    void clear(const QString& message){
        view=nullptr;draft=nullptr;requested.clear();QSignalBlocker block(rows);rows->setRowCount(0);detail->clear();status->setText(message);sync();
    }
    void bind(QString p,QString executable){
        if(project==p&&cli==executable){sync();return;}
        ++generation;if(busy()){process->kill();process->waitForFinished(250);}
        project=std::move(p);cli=std::move(executable);path->clear();clear("请选择原始证据请求。");sync();
    }
    void renderRows(){
        auto old=selected();QString oldId=old?field(*old,"id"):QString();
        {QSignalBlocker b(rows);rows->setRowCount(0);
        if(view.is_object())for(const auto& r:view.at("items")){
            auto state=field(r,"state");if(!filter->currentData().toString().isEmpty()&&filter->currentData().toString()!=state)continue;
            auto idx=rows->rowCount();rows->insertRow(idx);
            QStringList cells={caption(state),title(r),QString::number(r.at("diff_refs").size())+" 个精确引用",
                QString::number(r.at("evidence_refs").size())+" 份原始证据"};
            for(int c=0;c<cells.size();++c){auto* item=new QTableWidgetItem(cells[c]);item->setToolTip(cells[c]);rows->setItem(idx,c,item);}
            rows->item(idx,0)->setData(Qt::UserRole,field(r,"id"));
            if(field(r,"id")==oldId)rows->setCurrentCell(idx,0);
        }}
        draft=nullptr;renderSelection();sync();
    }
    void renderSelection(){
        auto i=selected();if(!i){detail->clear();return;}
        QString text="状态："+field(*i,"state")+" · "+caption(field(*i,"state"))+"\n\n";
        text+="目标身份\n"+q(i->at("target").dump(2))+"\n";
        text+="\n当前实际 RTL 差异引用（非因果推断）\n";
        for(const auto& d:i->at("diff_refs")){
            text+=field(d,"relation")+" · "+field(d,"source_id")+" · "+field(d,"hunk_id")+"\n";
            // Compact per-point refs resolve only the exact top-level
            // physical hunk with matching current source and both SHAs.
            const J* hunk=nullptr;
            for(const auto& change:view.at("changes"))if(change.at("source_id")==d.at("source_id"))
                for(const auto& h:change.at("hunks"))if(h.at("hunk_id")==d.at("hunk_id")&&h.at("current_sha256")==d.at("current_sha256")&&h.at("before_sha256")==d.at("before_sha256"))
                    hunk=&h;
            if(hunk)text+="旧版本：\n"+field(*hunk,"old_context")+"\n当前版本：\n"+field(*hunk,"new_context")+"\n";
            else text+="原始差异上下文不可用。\n";
        }
        text+="\n原始证据引用\n"+q(i->at("evidence_refs").dump(2))+"\n";
        text+="\n已有检查（配置存在不等于该缺口命中；显示有界引用）\n"+q(i->at("existing_checks").dump(2))+"\n";
        text+="\n状态理由 / 独立审批与运行\n"+q(i->at("reasons").dump(2))+"\n"+q(i->at("applications").dump(2));
        if(draft.is_object()){
            text+="\n\n现有 C03 草案："+field(draft,"status")+" · 审阅摘要 "+field(draft,"review_digest");
            if(draft.contains("source_ref"))text+="\n"+q(draft.at("source_ref").dump(2));
            if(draft.contains("diff"))text+="\n"+field(draft,"diff");
            if(draft.contains("conflicts"))text+="\n"+q(draft.at("conflicts").dump(2));
        }
        detail->setPlainText(text);
    }
    void start(const QString& name,const QStringList& args){
        if(!ready()){status->setText("工程忙或上下文已变化，未执行。");sync();return;}
        op=name;started=generation;stdoutData.clear();stderrData.clear();overflow=false;
        held=true;if(busyHandler)busyHandler(true);
        status->setText(name=="inspect"?"正在本地核验实际证据…":"正在重新核验原始报告及 exact C03 请求…");
        process->setProcessEnvironment(studioRunEnvironment());process->setWorkingDirectory(project);process->start(cli,args);sync();
    }
    void finish(int code,bool normal){
        if(op.isEmpty())return;
        auto name=op;op.clear();stdoutData+=process->readAllStandardOutput();stderrData+=process->readAllStandardError();
        release();
        if(started!=generation){sync();return;}
        try{
            if(!normal||code||overflow||stdoutData.size()>maxReply)throw std::runtime_error(stderrData.isEmpty()?"本地核验失败或超限":stderrData.toStdString());
            auto result=J::parse(stdoutData.constBegin(),stdoutData.constEnd());
            if(name=="inspect"){
                if(result.at("schema")!="svut.ai.coverage.suggestions.v1"||result.value("formal_signoff",true)||
                   QFileInfo(field(result,"project")).canonicalFilePath()!=QFileInfo(project).canonicalFilePath()||
                   QFileInfo(path->text()).canonicalFilePath()!=requested||field(result,"report_sha256").size()!=64)throw std::runtime_error("当前工程或原始报告身份不成立");
                view=std::move(result);
                status->setText(QString("实际核验 %1 个独立语义目标 · 不增加覆盖率").arg(qulonglong(view.at("items").size())));
                renderRows();
            }else{
                auto i=selected();
                if(!i||result.at("schema")!="svut.coverage.gap.draft.v1"||
                   result.value("formal_signoff",true)||result.at("request")!=i->at("c03_request")||
                   QFileInfo(field(result,"project")).canonicalFilePath()!=QFileInfo(project).canonicalFilePath())
                    throw std::runtime_error("C03 原始审阅请求或当前工程不一致");
                if(name=="handoff"){
                    if(draft!=result||result.at("status")!="READY"||!ready()||!handoffHandler)
                        throw std::runtime_error("当前审阅已变化；重新预览");
                    // Existing C03 panel receives exact verified draft only.
                    // The existing C03 Apply remains an independently clicked action.
                    if(!handoffHandler(result))throw std::runtime_error("当前工程的 C03 审阅入口不可用");
                    status->setText("已交给现有 C03 审阅。未应用、未执行。");
                }else{
                    draft=std::move(result);status->setText("C03 "+field(draft,"status")+" · 仅预览，未写入或执行。");renderSelection();
                }
            }
        }catch(const std::exception& e){
            draft=nullptr;if(name=="inspect")clear("核验未通过："+QString::fromUtf8(e.what()).left(600));
            else{status->setText("核验未通过："+QString::fromUtf8(e.what()).left(600));renderSelection();}
        }
        sync();
    }
};
CoverageSuggestionsPanel::CoverageSuggestionsPanel(QWidget* parent):QWidget(parent),d(new Impl(this)){}
CoverageSuggestionsPanel::~CoverageSuggestionsPanel(){delete d;}
void CoverageSuggestionsPanel::setProject(const QString& project,const QString& cli){d->bind(project,cli);}
void CoverageSuggestionsPanel::setReadyHandler(std::function<bool()> handler){d->readyHandler=std::move(handler);d->sync();}
void CoverageSuggestionsPanel::setBusyHandler(std::function<void(bool)> handler){d->busyHandler=std::move(handler);}
void CoverageSuggestionsPanel::setHandoffHandler(std::function<bool(const J&)> handler){d->handoffHandler=std::move(handler);d->sync();}
const J& CoverageSuggestionsPanel::lastResult()const{return d->view;}
}
