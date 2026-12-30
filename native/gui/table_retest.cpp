#include "gui/table_retest.hpp"
#include "gui/trust_hud.hpp"
#include "core/project.hpp"
#include "core/project_ir_sources.hpp"
#include "core/sv_text.hpp"
#include <QtConcurrentRun>
#include <QtWidgets>

namespace svut::desktop {
namespace {
using Json=nlohmann::json;
using std::string;
namespace fs=std::filesystem;
QString qt(const string& s){return QString::fromStdString(s);}
void ensure(bool test,const string& reason){
    if(!test)throw std::runtime_error(reason);
}
struct Candidate {
    string key,ir,table,base;
    Json changes=Json::array();
    QString title,error;
    QStringList tools;
    bool review=false;
};

bool matchesFrozenInterface(const Json& doc,const DutInfo& observed) {
    const auto& dut=doc.at("dut");
    const auto& clock=doc.at("clock_domains").at(0);
    const auto& reset=doc.at("resets").at(0);
    if(dut.at("module")!=observed.module_name||clock.at("name")!=observed.clk_name||
       clock.at("edge")!=observed.clk_edge||clock.at("port_id").is_null()==observed.has_clk_port||
       reset.at("name")!=observed.rst_name||reset.at("polarity")!=observed.rst_pol||
       reset.at("port_id").is_null()==observed.has_rst_port)return false;

    Json parameters=Json::object();
    for(const auto& parameter:observed.params)
        parameters[parameter.name]={{"kind",parameter.param_kind},{"declaration",parameter.decl_str(false)}};
    if(parameters!=doc.at("parameters"))return false;

    const auto& ports=doc.at("ports");
    if(ports.size()!=observed.ports.size())return false;
    for(size_t i=0;i<ports.size();++i){
        const auto& frozen=ports.at(i);
        const auto& port=observed.ports.at(i);
        // This is the same canonical declaration used when importing the
        // IR. Together with the frozen elaborated parameters it preserves
        // shape, direction and signedness independently of .ut-state.json.
        if(frozen.at("name")!=port.name||frozen.at("direction")!=port.direction||
           frozen.at("declaration")!=port.declaration())return false;
    }
    return true;
}

// Build the current implementation from the imported declaration. Preserve
// every reviewed setting, source name/order and parameter, checking actual
// file-list/header closure and re-elaborating the top before executing.
void inspectSources(ProjectTree& tree,Json& doc,Candidate& next) {
    const auto& dut=doc.at("dut");
    const auto& clock=doc.at("clock_domains").at(0);
    const auto& reset=doc.at("resets").at(0);
    ParseOptions options;
    options.top_module=dut.at("module");
    options.clk_override=clock.at("name");
    options.rst_override=reset.at("name");
    options.rst_pol_override=reset.at("polarity");
    options.defines=dut.at("defines").get<std::vector<string>>();
    for(const auto& dir:dut.at("include_dirs"))
        options.include_dirs.push_back(tree.root()/sv::path_from_utf8(dir.get<string>()));
    std::map<string,string> parameters;
    for(const auto& group:doc.at("parameter_sets"))if(group.at("id")==dut.at("parameter_set_id"))
        for(const auto& [name,value]:group.at("values").items())
            parameters.emplace(name,value.is_string()?value.get<string>():value.dump());
    const auto input=tree.root()/sv::path_from_utf8(dut.at("input_path").get<string>());
    const auto graph=ir::discover(input,options);
    auto remaining=graph.fingerprints;
    std::map<string,string> changed;
    std::map<string,fs::path> rtlPaths;
    for(auto& source:doc.at("sources")){
        const auto id=source.at("id").get<string>(),name=source.at("path").get<string>();
        if(doc.at("ownership").at(id).at("kind")!="external")continue;
        const auto file=sv::path_from_utf8(name);
        const auto full=fs::weakly_canonical(tree.root()/file);
        ensure(fs::is_regular_file(fs::symlink_status(tree.root()/file))&&remaining.contains(full),
               "编译输入或依赖已改变 · "+name);
        const auto actual=remaining.at(full);
        remaining.erase(full);
        if(source.at("kind")=="rtl")rtlPaths.emplace(id,full);
        if(source.at("sha256")==actual)continue;
        ensure(source.at("kind")=="rtl"||source.at("kind")=="header","文件列表或编译宏已变化 · "+name);
        changed.emplace(id,actual);
        next.changes.push_back({{"path",name},{"kind",source.at("kind")},{"from",source.at("sha256")},{"to",actual}});
    }
    ensure(remaining.empty(),"新增未核准编译依赖");
    std::vector<fs::path> sourceOrder;
    for(const auto& source:dut.at("source_order"))sourceOrder.push_back(rtlPaths.at(source.get<string>()));
    const auto top=ir::elaborate(graph,clock.at("edge"),parameters);
    ensure(graph.sources==sourceOrder&&top.dut_file==rtlPaths.at(dut.at("source_id").get<string>()),
           "顶层源文件或编译顺序已变化");
    ensure(matchesFrozenInterface(doc,top),"端口、位宽、符号、参数或时序接口已变化");
    graph.verify();
    ir::check_editor_sources(tree,doc,false,changed);
    for(auto& source:doc.at("sources")){
        auto it=changed.find(source.at("id").get<string>());
        if(it!=changed.end())source["sha256"]=it->second;
    }
    doc["dut"]["compile_identity"]=ir::compile_fingerprint(doc);
    ir::validate(doc,ir::filename);
}

// An implementation edit does not authorize writing the user's reviewed IR.
// Only the CLI's short-lived project view gets an updated source fingerprint.
// Existing external absolute paths point at the actual user's RTL throughout.
void stage(ProjectTree& tree,const Json& doc,const Candidate& next,const QString& directory){
    ProjectTree copy(sv::path_from_utf8(directory.toStdString()));
    for(const auto& source:doc.at("sources")){
        const auto name=source.at("path").get<string>();
        const auto id=source.at("id").get<string>();
        if(doc.at("ownership").at(id).at("kind")=="external"){
            ensure(sv::path_from_utf8(name).is_absolute(),"工程内相对源路径需先审阅 · "+name);
            continue;
        }
        copy.set(name,tree.bytes(name));
    }
    for(const auto& path:doc.at("dut").at("include_dirs"))
        ensure(sv::path_from_utf8(path.get<string>()).is_absolute(),"相对头文件目录需先审阅");
    copy.set(ir::filename,next.ir);
    tree.verify();
    copy.commit(false);
}

Candidate observe(const QString& root,const QString& id,const QString& directory={}) {
    Candidate next;
    try{
        TableInputs frozen;
        const auto parent=inspectTableReceipt(root,id,frozen);
        ensure(isTableFailure(parent),"父失败的原始证据已变化，请恢复原件后再核对");
        ensure(frozen.retestDepth<tableRetestDepthLimit,"已达到复测链上限，请从输入与期望启动新的检查");
        ensure(parent.seed=="1"&&parent.result.at("actual_level")=="L1"&&
               parent.result.at("judgment").at("staleness").at("reasons").empty(),
               "缺少可核对的固定 seed 或实测 L1 证据，请从输入与期望重新运行");
        ProjectTree tree(sv::path_from_utf8(root.toStdString()));
        const auto& table=tree.bytes("svut.table.json");
        ensure(table&&*table==frozen.tableBytes,"输入场景、时序或期望已变更或未保存，请先恢复原表格");
        next.review=true;
        const auto& original=tree.bytes(ir::filename);
        ensure(original&&sha256(*original)==frozen.baseIrSha,"工程设置、参数或编译宏已变化");
        auto doc=ir::parse(frozen.irBytes,ir::filename);
        // A failed child may itself become a parent. Its private project
        // view may differ from the open project's declaration only in
        // external implementation fingerprints and the derived identity.
        // Never inherit paths, tool flags or ownership from an archive.
        if(*original!=frozen.irBytes)(void)tableRetestChanges(ir::parse(*original,ir::filename),doc);
        inspectSources(tree,doc,next);
        next.table=std::move(frozen.tableBytes);
        next.ir=next.changes.empty()?std::move(frozen.irBytes):doc.dump(2)+"\n";
        next.base=frozen.baseIrSha;
        next.review=false;
        const auto path=studioRunEnvironment().value("PATH").split(QDir::listSeparator(),Qt::SkipEmptyParts);
        for(const auto* key:{"compiler","runtime"}){
            const auto& tool=parent.result.at("backend").at(key);
            const auto program=QString::fromLatin1(key)=="compiler"?"iverilog":"vvp";
            // Never execute an untrusted path from a historical JSON.
            const auto file=QFileInfo(QStandardPaths::findExecutable(program,path)).canonicalFilePath();
            ensure(!file.isEmpty()&&file==qt(tool.at("path"))&&tool.at("sha256")==sha256_file(sv::path_from_utf8(file.toStdString())),
                   "本机 Icarus / vvp 路径或版本已变化，请在输入与期望重新核对");
            next.tools<<file;
        }
        if(!directory.isEmpty())stage(tree,doc,next,directory);
        tree.verify();
        next.key=sha256(next.ir);
        if(next.changes.empty())next.title="与原失败输入一致，可原样重放";
        else{
            QStringList changed;
            for(const auto& delta:next.changes)
                changed<<(delta.at("kind")=="header"?QString("头文件 "):QString("RTL "))+
                    QFileInfo(qt(delta.at("path"))).fileName()+"  "+qt(delta.at("from")).left(10)+" → "+qt(delta.at("to")).left(10);
            next.title="已感知保存 · "+changed.join("，")+" · 接口一致，仅可按当前版本复测";
        }
    }catch(const std::exception& e){
        next.error=QString::fromUtf8(e.what());
        if(next.review)next.error+=" · 请转变更审阅";
    }
    return next;
}
}

struct TableRetest::State {
    QString root,id;
    TableFailureActions actions;
    Candidate ready;
    QStringList paths;
    QFileSystemWatcher files;
    QTimer debounce;
    quint64 generation=0;
    bool running=false,cancelled=false,focus=false,recorded=false;
    Json retest;
    std::unique_ptr<QTemporaryDir> temporary;
    std::unique_ptr<TableRecording> recording;
    QProcess* process;
    QLabel *status,*outcome;
    QPushButton *exact,*current,*review,*cancel;
};

TableRetest::TableRetest(QDialog* dialog,QString project,const TableReceipt& parent,bool focus,TableFailureActions actions)
    :QWidget(dialog),s(std::make_unique<State>()){
    s->root=std::move(project);s->id=parent.id;s->actions=std::move(actions);s->focus=focus;
    s->paths=parent.observedPaths;
    for(const auto& path:parent.observedPaths)s->paths<<QFileInfo(path).absolutePath();
    s->paths.removeDuplicates();
    auto* layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);layout->setSpacing(4);
    auto label=[layout](const char* id){
        auto* l=new QLabel;l->setTextFormat(Qt::PlainText);l->setWordWrap(true);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
        l->setObjectName(id);layout->addWidget(l);return l;
    };
    s->status=label("on05TableStatus");s->outcome=label("on05TableChild");s->outcome->hide();
    auto* line=new QHBoxLayout;
    layout->addLayout(line);
    auto button=[line](const char* id,const QString& title){
        auto* b=new QPushButton(title);b->setObjectName(id);b->setAutoDefault(false);
        line->addWidget(b);return b;
    };
    s->current=button("on05TableCurrent","按当前 RTL 复测");
    s->exact=button("on05TableExact","原样重放");
    s->review=button("on05TableReview","转变更审阅");
    s->cancel=button("on05TableCancel","停止复测");
    line->addStretch();
    auto* hint=new QLabel("Icarus · 固定向量 · LIMITED · 非正式");
    hint->setWordWrap(true);line->addWidget(hint);
    s->process=new QProcess(this);
    connect(s->current,&QPushButton::clicked,this,[this]{launch(false);});
    connect(s->exact,&QPushButton::clicked,this,[this]{launch(true);});
    connect(s->review,&QPushButton::clicked,this,[this,dialog]{
        if(s->running||!s->actions.review)return;
        auto review=s->actions.review;
        dialog->reject();
        review();
    });
    connect(s->cancel,&QPushButton::clicked,this,[this]{
        if(!s->running||!s->temporary)return;
        s->cancelled=true;s->cancel->setEnabled(false);
        QFile marker(s->temporary->filePath(".cancel"));
        const auto stop=marker.open(QIODevice::WriteOnly|QIODevice::NewOnly);
        s->outcome->setText(stop?"正在停止复测，保留原失败记录":"无法发送停止请求，等待工具退出后丢弃本次结果");
    });
    connect(s->process,&QProcess::finished,this,[this](int code,QProcess::ExitStatus status){
        finish(status==QProcess::NormalExit?code:-1);
    });
    connect(s->process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
        if(error==QProcess::FailedToStart)finish(-1);
    });
    connect(dialog,&QDialog::finished,this,[this]{
        if(s->recorded&&s->actions.recorded)s->actions.recorded();
    });
    s->debounce.setSingleShot(true);
    connect(&s->files,&QFileSystemWatcher::fileChanged,this,[this]{invalidate();});
    connect(&s->files,&QFileSystemWatcher::directoryChanged,this,[this]{invalidate();});
    connect(&s->debounce,&QTimer::timeout,this,[this]{check();});
    invalidate();
}

TableRetest::~TableRetest()=default;
bool TableRetest::running() const{return s->running;}

void TableRetest::invalidate(){
    ++s->generation;
    s->ready={};
    if(s->running)return;
    s->status->setText("正在核对保存内容与接口…");
    enable();
    s->debounce.start(95);
}

void TableRetest::enable(){
    const bool allowed=!s->running&&!s->ready.key.empty()&&s->ready.error.isEmpty();
    s->current->setEnabled(allowed);
    s->exact->setEnabled(allowed&&s->ready.changes.empty());
    s->review->setVisible(s->ready.review&&!s->running&&bool(s->actions.review));
    s->current->setVisible(!s->ready.review&&!s->running);
    s->exact->setVisible(!s->ready.review&&!s->running);
    s->cancel->setVisible(s->running);s->cancel->setEnabled(!s->cancelled);
    if(s->focus&&allowed){s->focus=false;s->current->setFocus(Qt::OtherFocusReason);}
}

void TableRetest::check(){
    const auto known=s->files.files()+s->files.directories();
    QSet<QString> active(known.begin(),known.end());
    QStringList watch;
    for(const auto& path:s->paths)if(!active.contains(path)&&QFileInfo::exists(path))watch<<path;
    if(!watch.isEmpty())s->files.addPaths(watch);
    auto* worker=new QFutureWatcher<Candidate>(this);
    connect(worker,&QFutureWatcher<Candidate>::finished,this,[this,worker,token=s->generation]{
        worker->deleteLater();
        if(token!=s->generation||s->running)return;
        s->ready=worker->result();
        if(s->ready.error.isEmpty())s->ready.error=s->actions.executionBlock?s->actions.executionBlock():"窗口未授权复测";
        s->status->setText(s->ready.error.isEmpty()?s->ready.title:s->ready.error);
        s->status->setToolTip(s->status->text().toHtmlEscaped());
        enable();
    });
    worker->setFuture(QtConcurrent::run(observe,s->root,s->id,QString{}));
}

void TableRetest::launch(bool exact){
    if(s->running||s->ready.key.empty()||!s->ready.error.isEmpty())return;
    s->outcome->show();
    try{
        ensure(bool(s->actions.executionBlock),"未授权复测");
        const auto denied=s->actions.executionBlock();
        ensure(denied.isEmpty(),denied.toStdString());
        s->temporary=std::make_unique<QTemporaryDir>();
        ensure(s->temporary->isValid(),"无法创建独立复测目录");
        const auto frozen=observe(s->root,s->id,s->temporary->path());
        ensure(frozen.error.isEmpty(),frozen.error.toStdString());
        ensure(frozen.key==s->ready.key&&(!exact||frozen.changes.empty()),"点击前输入已变化，已阻止启动，请重新核对");
        s->retest={{"mode",exact?"exact":"current"},{"seed","1"},{"changes",frozen.changes},
                   {"base_ir_sha256",frozen.base},{"reason",frozen.changes.empty()?"unchanged":"implementation_changed"}};
        QSaveFile inputs(s->temporary->filePath("inputs.json"));
        const auto table=QByteArray::fromStdString(frozen.table);
        ensure(inputs.open(QIODevice::WriteOnly)&&inputs.write(table)==table.size()&&inputs.commit(),"表格快照保存失败");
        s->recording=std::make_unique<TableRecording>(s->root,frozen.ir,table,s->id);
        auto env=studioRunEnvironment();env.insert("SVUT_TABLE_CANCEL","1");
        const auto cli=env.value("SVUT");
        ensure(QFileInfo(cli).isExecutable(),"找不到同目录的 svut");
        ++s->generation;
        s->debounce.stop();
        s->running=true;s->cancelled=false;
        s->outcome->setText(exact?"原样重放中…":"正在编译并检查当前 RTL…");
        enable();
        s->process->setProcessEnvironment(env);
        s->process->start(cli,{"backend","quick",s->temporary->path(),"--profile","table",
            "--table",inputs.fileName(),"--evidence",s->recording->evidencePath(),
            "--iverilog",frozen.tools.at(0),"--vvp",frozen.tools.at(1),"--require","L1"});
    }catch(const std::exception& e){
        s->temporary.reset();s->recording.reset();
        s->outcome->setText("未启动 · "+QString::fromUtf8(e.what()));
        invalidate();
    }
}

void TableRetest::finish(int code){
    if(!s->running)return;
    const auto output=s->process->readAllStandardOutput();
    const auto error=s->process->readAllStandardError();
    try{
        ensure(!s->cancelled,"已取消复测，原失败保留");
        ensure((code==0||code==1)&&!output.isEmpty(),"运行器异常退出，原失败保留 · "+error.toStdString());
        const auto result=s->recording->finish(output,code,s->retest);
        s->recorded=true;
        ensure(result.verified(),result.problem.toStdString());
        auto message=result.status+" · "+result.execution+" · "+result.summary.section(" · 父失败 ",0,0)+
            " · 子记录 "+result.id.right(12);
        if(!result.current())message+=" · 已过期，运行期间输入发生变化";
        s->outcome->setText(message);
        s->outcome->setToolTip(result.summary.toHtmlEscaped());
    }catch(const std::exception& e){s->outcome->setText(QString::fromUtf8(e.what()));}
    s->running=false;
    s->temporary.reset();s->recording.reset();
    invalidate();
}
}
