#include "gui/table_check.hpp"
#include "gui/icarus_tools.hpp"
#include "gui/trust_hud.hpp"
#include "sim/table_check.hpp"
#include "core/project_ir.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <QtWidgets>
#include <stdexcept>

namespace svut::desktop {
namespace {
using namespace table_check;
constexpr char filename[] = "svut.table.json";
QString str(const std::string& s) { return QString::fromStdString(s); }

// Read and validate exactly the canonical bytes whose digest the dialog
// freezes. Never bind a table to a separately read, newer/older IR.
std::string openIr(const std::filesystem::path& path) {
    ProjectTree tree(path);
    const auto raw=tree.bytes(ir::filename);
    if(!raw)throw std::runtime_error("缺少已核对的 svut.project.json，请先导入 RTL");
    const auto doc=ir::parse(*raw,ir::filename);
    ir::validate(doc,ir::filename);
    tree.verify();
    return *raw;
}

// Audit samples are raw hex, including X/Z. Small signed values are easier
// to compare in the same decimal notation used to enter their expectations.
QString displaySample(const Json& issue,const char* key,const Layout& spec) {
    const auto hex=str(issue.at(key).get<std::string>());
    for(const auto& c:spec.columns) if(c.name==issue.at("field").get<std::string>() && c.bits<64){
        bool ok=false;
        auto n=hex.toULongLong(&ok,16);
        if(!ok) break;
        if(c.is_signed && (n & (1ULL<<(c.bits-1))))
            return "-"+QString::number((1ULL<<c.bits)-n);
        return QString::number(n);
    }
    return hex=="-" ? hex : "0x"+hex;
}

class Editor final : public QDialog {
    const QString root;
    const std::filesystem::path path;
    const std::string irRaw,irSha;
    const Json doc;
    const Layout spec;
    FileImage original;
    QTableWidget *grid=new QTableWidget(this);
    QComboBox *request=new QComboBox(this), *response=new QComboBox(this);
    QSpinBox *delay=new QSpinBox(this);
    QLabel *status=new QLabel(this);
    QPushButton *preview, *save, *run;
    IcarusToolsPane* tools=nullptr;
    QProcess process{this};
    QTemporaryDir scratch;
    QFileSystemWatcher sources;
    QTimer watchDebounce;
    QStringList watchedFiles,watchedDirs;
    QString snapshot,staleReason;
    std::string snapshotSha;
    unsigned snapshotRequired=0;
    std::map<std::string,std::string> snapshotMasks;
    bool changed=false, running=false, staleProject=false, repairTools=false, probing=false;
    std::vector<QWidget*> controls;

    void showStatus(const QString& text) {
        status->setText(text);status->setToolTip(text.toHtmlEscaped());status->setAccessibleDescription(text);
    }
    void refreshButtons() {
        for(auto* widget:controls)widget->setEnabled(!running);
        if(staleProject)save->setEnabled(false);
        tools->setVisible(repairTools);
        tools->setEnabled(!running&&!staleProject);
        run->setEnabled(!running&&!staleProject&&!repairTools&&!snapshot.isEmpty());
    }
    void revoke(const QString& reason) {
        snapshot.clear();snapshotSha.clear();snapshotRequired=0;snapshotMasks.clear();
        showStatus(staleProject?staleReason:reason);
        refreshButtons();
    }
    void invalidate() {
        changed=true;
        revoke("表格已修改，请重新预览。");
    }
    void projectChanged(const QString& detail) {
        staleProject=true;
        staleReason="工程已改变 · 源文件、接口或表格文件需重新核对；请关闭后重新打开输入与期望。\n"+detail;
        revoke(staleReason);
    }
    void armSources() {
        for(const auto& file:watchedFiles)
            if(QFileInfo(file).isFile()&&!sources.files().contains(file))sources.addPath(file);
        for(const auto& dir:watchedDirs)
            if(QFileInfo(dir).isDir()&&!sources.directories().contains(dir))sources.addPath(dir);
    }
    void watchSources() {
        watchedFiles<<QDir(root).absoluteFilePath(ir::filename)<<QDir(root).absoluteFilePath(filename);
        for(const auto& source:doc.at("sources")) {
            const auto name=str(source.at("path").get<std::string>());
            if(name=="ut_gui_config.json")continue;
            const auto file=QDir::cleanPath(QDir(root).absoluteFilePath(name));
            watchedFiles<<file;
        }
        watchedFiles.removeDuplicates();
        for(const auto& file:watchedFiles)watchedDirs<<QFileInfo(file).absolutePath();
        watchedDirs.removeDuplicates();
        armSources();
        watchDebounce.setSingleShot(true);watchDebounce.setInterval(120);
        connect(&sources,&QFileSystemWatcher::fileChanged,this,[this]{watchDebounce.start();});
        connect(&sources,&QFileSystemWatcher::directoryChanged,this,[this]{watchDebounce.start();});
        connect(&watchDebounce,&QTimer::timeout,this,[this]{
            if(staleProject)return;
            // A watch notification only prompts a fresh exact read. An
            // equal-byte save or our own table save does not revoke proof.
            if(currentInputs())armSources();
        });
    }
    void bindOutput() {
        for(int i=0;i<grid->columnCount();++i)
            grid->setColumnHidden(i,str(spec.columns[i].name)==response->currentText());
    }
    void addRow() {
        int r=grid->rowCount();
        if(r>1024) {status->setText("一次最多 1024 拍。"); return;}
        grid->insertRow(r);
        grid->setVerticalHeaderItem(r,new QTableWidgetItem(QString("拍 %1").arg(r-1)));
        for(int i=0;i<grid->columnCount();++i) {
            auto* cell=new QTableWidgetItem(str(spec.columns[i].name)==request->currentText()?"1":"");
            grid->setItem(r,i,cell);
        }
    }
    void pasteCells() {
        auto lines=QApplication::clipboard()->text().replace("\r\n","\n").split('\n');
        if(lines.size()>1 && lines.last().isEmpty()) lines.removeLast();
        int row=qMax(1,grid->currentRow()), start=qMax(0,grid->currentColumn());
        if(row+lines.size()>1025) { status->setText("粘贴超出 1024 拍。"); return; }
        QList<int> columns;
        for(int i=start;i<grid->columnCount();++i) if(!grid->isColumnHidden(i)) columns<<i;
        for(const auto& line:lines) if(line.count('\t')>=columns.size()){
            status->setText("粘贴列数越界，未修改表格。"); return;
        }
        QSignalBlocker guard(grid);
        for(const auto& line:lines){
            if(row>=grid->rowCount()) addRow();
            int col=0;
            for(const auto& cell:line.split('\t')) grid->item(row,columns[col++])->setText(cell.trimmed());
            ++row;
        }
        invalidate();
    }
    Json capture() const {
        Json t={{"schema","svut.table.v1"},{"binding",spec.binding},{"latency",delay->value()},
                {"input_valid",request->currentText().toStdString()},
                {"output_valid",response->currentText().toStdString()},
                {"rows",Json::array()},{"masks",Json::object()}};
        for(int r=0;r<grid->rowCount();++r){
            Json row=Json::object();
            for(int i=0;i<grid->columnCount();++i){
                const auto& c=spec.columns[i];
                if(grid->isColumnHidden(i) || (!r && c.input)) continue;
                auto value=grid->item(r,i)->text().trimmed();
                if(!value.isEmpty()) row[c.name]=value.toStdString();
            }
            if(!r) t["masks"]=row;
            else t["rows"].push_back(row);
        }
        return t;
    }
    void restore(const Json& t) {
        table_check::compile(doc,t);
        request->setCurrentText(str(t.at("input_valid")));
        response->setCurrentText(str(t.at("output_valid")));
        delay->setValue(t.at("latency").get<int>());
        for(std::size_t r=0;r<=t.at("rows").size();++r) {
            if(r) addRow();
            const auto& cells=r?t.at("rows")[r-1]:t.at("masks");
            for(int i=0;i<grid->columnCount();++i){
                const auto& name=spec.columns[i].name;
                if(cells.contains(name)) grid->item(int(r),i)->setText(str(cells.at(name)));
            }
        }
    }
    void checkProject(ProjectTree& tree) const {
        const auto raw=tree.bytes(ir::filename);
        if(!raw||sha256(*raw)!=irSha)
            throw std::runtime_error("svut.project.json 已改变（接口、位宽或参数可能不同）");
        // Same strict canonical source guard as the actual backend. Do
        // not start version probes, writes or DUT on already stale input.
        ir::check_editor_sources(tree,doc,false);
        tree.verify();
    }
    bool currentInputs(ProjectTree& tree) {
        if(staleProject){showStatus(staleReason);return false;}
        try {
            checkProject(tree);
            if(tree.bytes(filename)!=original)
                throw std::runtime_error("svut.table.json 已被外部修改，已阻止覆盖或沿用旧表格");
            tree.verify();
            return true;
        }catch(const std::exception& e){projectChanged(QString::fromUtf8(e.what()));return false;}
    }
    bool currentInputs(){
        try {ProjectTree tree(path);return currentInputs(tree);}
        catch(const std::exception& e){projectChanged(QString::fromUtf8(e.what()));return false;}
    }
    void prepare(bool persist) {
        if(running)return;
        try {
            ProjectTree tree(path);
            if(!currentInputs(tree))return;
            auto table=capture();
            const auto plan=table_check::compile(doc,table);
            const auto bytes=table.dump(2)+"\n";
            if(bytes.size()>4*1024*1024) throw std::runtime_error("表格超过 4 MiB，请减少行数");
            if(persist){
                // A valid typed table and unchanged original files are
                // both required before the only persistent write.
                if(!currentInputs(tree))return;
                tree.set(filename,bytes);
                tree.commit(false);
                original=bytes;
                changed=false;
                armSources();
            }
            snapshot=QString::fromStdString(bytes);
            snapshotSha=sha256(bytes);
            snapshotRequired=plan.required;snapshotMasks=plan.masks;
            showStatus(QString("%1 · %2 拍输入，%3 笔有效，%4 个必检字段 · 输入拍 + %5 比较%6")
                .arg(persist?"已保存 svut.table.json":"预览就绪").arg(grid->rowCount()-1)
                .arg(plan.required).arg(plan.masks.size()).arg(delay->value())
                .arg(repairTools?" · 工具未核对，请先修复路径":QString{}));
            refreshButtons();
        } catch(const std::exception& e){
            revoke(QString::fromUtf8(e.what()));
        }
    }
    void setRunning(bool active) {running=active;refreshButtons();}
    QString cliPath() const {
        auto cli=QCoreApplication::applicationDirPath()+"/svut";
#ifdef Q_OS_WIN
        cli+=".exe";
#endif
        return cli;
    }
    void probeTools(){
        if(running||!repairTools||!currentInputs())return;
        if(!QFileInfo(cliPath()).isExecutable()){revoke("找不到同目录的 svut，未核对工具。");return;}
        probing=true;setRunning(true);
        showStatus("正在实际核对当前 Icarus / vvp 工具；未启动 DUT。");
        process.setProcessEnvironment(studioRunEnvironment());
        process.start(cliPath(),QStringList{"backend","probe"}+tools->arguments());
    }
    void launch() {
        if(running||snapshot.isEmpty()||repairTools||!currentInputs())return;
        try {
            if(sha256(capture().dump(2)+"\n")!=snapshotSha||!snapshotRequired||snapshotMasks.empty())
                throw std::runtime_error("表格输入已改变或功能检查无效，请重新预览");
            if(!QFileInfo(cliPath()).isExecutable())throw std::runtime_error("找不到同目录的 svut 可执行文件");
            if(!scratch.isValid()) throw std::runtime_error("无法创建临时目录");
            const auto file=scratch.filePath("inputs.json");
            QSaveFile f(file);
            const auto bytes=snapshot.toUtf8();
            if(!f.open(QIODevice::WriteOnly)||f.write(bytes)!=bytes.size()||!f.commit())
                throw std::runtime_error("无法写入临时表格");
            probing=false;setRunning(true);
            showStatus("正在编译并检查当前表格…");
            process.setProcessEnvironment(studioRunEnvironment());
            process.start(cliPath(),QStringList{"backend","quick",root,"--profile","table","--table",file}+tools->arguments());
        } catch(const std::exception& e) {revoke(QString::fromUtf8(e.what()));}
    }
    void finish(int code,QProcess::ExitStatus exit) {
        const auto wasProbe=probing;probing=false;
        const auto data=process.readAllStandardOutput();
        const auto error=process.readAllStandardError();
        setRunning(false);
        if(!currentInputs())return;
        try {
            if(exit!=QProcess::NormalExit||data.isEmpty())
                throw std::runtime_error(("轻跑进程异常，未取得结果。"+QString::fromUtf8(error)).toStdString());
            const auto r=ir::parse(data.toStdString(),"table run");
            if(wasProbe){
                const bool valid=r.at("schema")=="svut.backend.probe.v1"&&r.at("execution")=="NOT_STARTED"&&
                    r.at("formal_signoff")==false;
                const bool ready=valid&&code==0&&r.at("ready")==true&&r.at("backend").at("qualification")=="LIMITED";
                repairTools=!ready;
                revoke(ready?"当前工具路径已实际核对，尚未运行 DUT；请重新预览表格后运行。":
                    "工具未就绪，尚未启动 DUT · "+(valid?str(r.at("reason").get<std::string>()):QString("核对证据异常")));
                return;
            }
            if(r.at("schema")!="svut.backend.quick.v1"||r.at("profile")!="table")
                throw std::runtime_error("不是本次表格轻跑结果");
            const auto& j=r.at("judgment");
            if(j.at("execution")=="NOT_STARTED"&&!r.at("backend").value("verified_executable",false)){
                repairTools=true;
                revoke("开源工具未就绪 · 尚未启动 DUT；选择当前工具路径并重新核对。\n"+
                    str(r.value("error",j.value("reason",std::string{}))));
                return;
            }
            if(r.contains("error"))throw std::runtime_error(r.at("error").get<std::string>());
            if(r.at("table").at("sha256")!=snapshotSha||r.at("table").at("binding")!=spec.binding||
               r.at("table").at("required_per_field")!=snapshotRequired||
               r.at("table").at("masks")!=Json(snapshotMasks)||
               r.at("project").at("ir_sha256")!=irSha||
               r.at("project").at("id")!=doc.at("project_id")||
               r.at("log_sha256")!=sha256(r.at("log").get<std::string>())||
               j.at("formal_pass")!=false||j.at("qualification")!="LIMITED"||
               (code==0)!=j.at("smoke_pass").get<bool>())
                throw std::runtime_error("结果与本次表格、工程或验证资格不匹配");
            const auto& audit=r.at("audit");
            int required=0,checked=0,missed=0,diff=0,unknown=0;
            auto expected=snapshotMasks;
            bool inventory=true;
            for(const auto& field:audit.at("obligations")) {
                const auto it=expected.find(field.at("field").get<std::string>());
                if(it==expected.end()||field.at("required")!=snapshotRequired||field.at("mask")!=it->second||
                   field.at("channel")!="quick"||field.at("beat")!=0||field.at("unreached")!=0||field.at("waived")!=0)
                    inventory=false;
                else expected.erase(it);
                required+=field.at("required").get<int>();checked+=field.at("checked").get<int>();
                missed+=field.at("missed").get<int>();diff+=field.at("diff").get<int>();unknown+=field.at("unknown").get<int>();
            }
            if(code==0&&(!snapshotRequired||!required||required!=checked||missed||diff||unknown||
                         !inventory||!expected.empty()||audit.at("verdict")!="COMPLETE"||r.at("actual_level")!="L1"||
                         audit.value("backend_scope",std::string{})!="L1_LIGHTWEIGHT"||
                         !r.at("backend").value("verified_executable",false)||
                         j.at("execution")!="SUCCESS"||j.at("audit")!="COMPLETE"||j.at("status")!="SMOKE_PASS"||
                         j.at("staleness").at("state")!="CURRENT"||!j.at("staleness").at("reasons").empty()))
                throw std::runtime_error("未完成有效检查");
            auto text=QString("%1 · 应检 %2，已检 %3 · 差异 %4，漏检 %5，未知 %6")
                .arg(code==0?"表格冒烟通过":"未通过").arg(required).arg(checked).arg(diff).arg(missed).arg(unknown);
            const auto& issue=audit.at("first_issue");
            if(!issue.is_null()){
                text+=QString("\n首错 · 事务 %1 · 拍 %2 · %3 · %4 · 期望 %5，实测 %6")
                    .arg(str(issue.at("txn")),str(issue.at("cycle")),str(issue.at("field")),
                         str(issue.at("kind")),displaySample(issue,"expected",spec),displaySample(issue,"actual",spec));
                bool ok=false;
                int input=str(issue.at("cycle")).toInt(&ok)-delay->value();
                if(ok && input>=0 && input+1<grid->rowCount()) grid->selectRow(input+1);
            } else if(code!=0) text+=" · "+str(j.at("reason"));
            showStatus(text);
        } catch(const std::exception& e){revoke("未核验 · "+QString::fromUtf8(e.what()));}
    }
    void reject() override {
        if(running) return;
        if(changed && QMessageBox::question(this,"输入与期望","放弃未保存的修改？",
            QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes) return;
        QDialog::reject();
    }
public:
    Editor(QWidget* parent,const QString& project)
        :QDialog(parent),root(project),path(sv::path_from_utf8(project.toStdString())),
         irRaw(openIr(path)),irSha(sha256(irRaw)),doc(ir::parse(irRaw,ir::filename)),spec(table_check::layout(doc)) {
        ProjectTree tree(path);
        const auto raw=tree.bytes(ir::filename);
        if(!raw||sha256(*raw)!=irSha)throw std::runtime_error("工程已改变，请重新打开输入与期望");
        original=tree.bytes(filename);tree.verify();
        // A saved table with an obsolete binding must explain that exact
        // interface/width mismatch before showing any editor. Still verify
        // all actual source bytes before opening even a compatible table.
        if(original)table_check::compile(doc,ir::parse(*original,filename));
        checkProject(tree);
        setObjectName("tableCheckDialog");
        setWindowTitle("输入与期望 · 固定延迟");
        resize(740,480);
        auto* outer=new QVBoxLayout(this);
        auto* title=new QLabel("每行一拍，填写输入和独立期望。输入有效为 0 时期望留空。支持十进制、0x 位模式及 Ctrl+V 粘贴。",this);
        title->setWordWrap(true);
        outer->addWidget(title);
        auto* top=new QHBoxLayout;
        outer->addLayout(top);
        request->setObjectName("tableInputValid");
        response->setObjectName("tableOutputValid");
        delay->setObjectName("tableDelay");
        delay->setRange(0,1024);
        delay->setValue(2);
        delay->setSuffix(" 拍");
        top->addWidget(new QLabel("输入有效"));
        top->addWidget(request,1);
        top->addWidget(new QLabel("输出有效"));
        top->addWidget(response,1);
        top->addWidget(new QLabel("延迟"));
        top->addWidget(delay);
        request->setAccessibleName("输入有效");
        response->setAccessibleName("输出有效");
        delay->setAccessibleName("比较延迟");
        grid->setObjectName("tableVectors");
        grid->setAccessibleName("逐拍输入与期望");
        grid->setRowCount(1);
        grid->setColumnCount(int(spec.columns.size()));
        grid->setVerticalHeaderItem(0,new QTableWidgetItem("比较掩码"));
        grid->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        grid->horizontalHeader()->setMinimumSectionSize(145);
        grid->setAlternatingRowColors(true);
        outer->addWidget(grid,1);
        for(int i=0;i<grid->columnCount();++i) {
            const auto& c=spec.columns[i];
            auto* combo=c.input?request:response;
            if(c.bits==1) combo->addItem(str(c.name));
            auto* h=new QTableWidgetItem(QString("%1 %2 · %3%4").arg(c.input?"输入":"期望",str(c.name),c.is_signed?"S":"U").arg(c.bits));
            h->setToolTip(h->text());
            grid->setHorizontalHeaderItem(i,h);
            auto* cell=new QTableWidgetItem;
            if(c.input)cell->setFlags(Qt::NoItemFlags);
            else {
                QString mask((c.bits+3)/4,'f');
                if(c.bits%4) mask[0]=QChar("0123456789abcdef"[(1u<<(c.bits%4))-1]);
                cell->setText("0x"+mask);
            }
            grid->setItem(0,i,cell);
        }
        for(auto* combo:{request,response}){
            if(!combo->count()) throw std::runtime_error("请使用具有一位输入有效和输出有效端口的固定延迟工程");
            combo->setCurrentIndex(combo->count()==1?0:combo->findText(combo==request?"in_valid":"out_valid"));
        }
        if(original) restore(ir::parse(*original,filename));
        else for(int i=0;i<4;++i) addRow();
        bindOutput();
        status->setTextFormat(Qt::PlainText);
        status->setObjectName("tableStatus");
        status->setWordWrap(true);
        showStatus(original?"已读取 svut.table.json，请核对后预览。":"填写后预览，确认比较范围。");
        outer->addWidget(status);
        auto* scope=new QLabel("Icarus 12 · L1 LIMITED · 仅检查表格与输出有效时序，不作正式签核");
        scope->setWordWrap(true);
        outer->addWidget(scope);
        // Reuse the same explicit local tool repair UI as other L1 routes.
        // It is absent from the ordinary workflow unless a tool probe fails.
        tools=new IcarusToolsPane("tableCheck",this);tools->hide();outer->addWidget(tools);
        auto* actions=new QHBoxLayout;
        outer->addLayout(actions);
        auto button=[&](const char* id,const char* title){
            auto* b=new QPushButton(title);
            b->setObjectName(id);
            b->setAutoDefault(false);
            actions->addWidget(b);
            return b;
        };
        auto* add=button("tableAdd","添加一拍");
        auto* remove=button("tableRemove","删末拍");
        actions->addStretch();
        preview=button("tablePreview","预览");
        save=button("tableSave","保存");
        run=button("tableRun","运行检查");
        run->setEnabled(false);
        controls={add,remove,preview,save,request,response,delay,grid};
        connect(add,&QPushButton::clicked,this,[this]{addRow();grid->scrollToBottom();});
        connect(remove,&QPushButton::clicked,this,[this]{
            if(grid->rowCount()>2){grid->removeRow(grid->rowCount()-1);invalidate();}
        });
        connect(request,&QComboBox::currentIndexChanged,this,[this]{invalidate();});
        connect(response,&QComboBox::currentIndexChanged,this,[this]{bindOutput();invalidate();});
        connect(delay,&QSpinBox::valueChanged,this,[this]{invalidate();});
        connect(grid,&QTableWidget::cellChanged,this,[this]{invalidate();});
        auto* paste=new QShortcut(QKeySequence::Paste,grid);
        paste->setContext(Qt::WidgetShortcut);
        connect(paste,&QShortcut::activated,this,[this]{pasteCells();});
        connect(preview,&QPushButton::clicked,this,[this]{prepare(false);});
        connect(save,&QPushButton::clicked,this,[this]{prepare(true);});
        connect(run,&QPushButton::clicked,this,[this]{launch();});
        connect(tools->recheck,&QPushButton::clicked,this,[this]{probeTools();});
        for(auto* edit:{tools->compiler,tools->runtime})
            connect(edit,&QLineEdit::textChanged,this,[this]{if(repairTools)revoke("工具路径已变更，请重新核对；不沿用旧结果。");});
        connect(&process,&QProcess::finished,this,&Editor::finish);
        connect(&process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
            if(error==QProcess::FailedToStart){probing=false;setRunning(false);revoke("找不到同目录的 svut 可执行文件");}
        });
        watchSources();
    }
};
}

void showTableCheck(QWidget* owner,const QString& project) {
    try {
        auto* dialog=new Editor(owner,project);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    }
    catch(const std::exception& e){QMessageBox::warning(owner,"无法打开输入与期望",QString::fromUtf8(e.what()));}
}
}
