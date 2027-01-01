#include "gui/table_check.hpp"
#include "gui/table_receipt.hpp"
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
    QPushButton *preview, *save, *run, *saveAndRun=nullptr;
    IcarusToolsPane* tools=nullptr;
    QProcess process{this};
    QTemporaryDir scratch;
    const TableRecorded onRecorded;
    std::unique_ptr<TableRecording> recording;
    QFileSystemWatcher sources;
    QTimer watchDebounce;
    QStringList watchedFiles,watchedDirs;
    QString snapshot,staleReason;
    std::string snapshotSha;
    unsigned snapshotRequired=0;
    std::map<std::string,std::string> snapshotMasks;
    bool changed=false, running=false, staleProject=false, repairTools=false, probing=false;
    std::vector<QWidget*> controls;
    QVector<QStringList> undoState;

    QVector<QStringList> captureGridText() const {
        QVector<QStringList> out;
        out.reserve(grid->rowCount());
        for(int r=0;r<grid->rowCount();++r){
            QStringList row;
            row.reserve(grid->columnCount());
            for(int c=0;c<grid->columnCount();++c)
                row<<(grid->item(r,c)?grid->item(r,c)->text():QString{});
            out.append(std::move(row));
        }
        return out;
    }
    void pushUndoSnapshot() { undoState=captureGridText(); }
    void undoGrid() {
        if(running||undoState.isEmpty())return;
        QSignalBlocker guard(grid);
        const int targetRows=undoState.size();
        while(grid->rowCount()>targetRows) grid->removeRow(grid->rowCount()-1);
        while(grid->rowCount()<targetRows) addRow();
        for(int r=0;r<targetRows;++r){
            const auto& row=undoState[r];
            for(int c=0;c<qMin(grid->columnCount(),int(row.size()));++c)
                if(auto* item=grid->item(r,c)) item->setText(row[c]);
        }
        undoState.clear();
        invalidate();
        showStatus("已撤销上次表格编辑，请重新预览或保存并运行。");
    }
    void focusErrorRow(const QString& reason) {
        static const QRegularExpression rowRe(QStringLiteral("第\\s*(\\d+)\\s*行"));
        const auto m=rowRe.match(reason);
        if(!m.hasMatch())return;
        const int r=m.captured(1).toInt();
        if(r>=1&&r<grid->rowCount()){
            int targetCol=-1;
            for(int c=0;c<grid->columnCount();++c){
                if(!grid->isColumnHidden(c)&&reason.contains(str(spec.columns[c].name))){
                    targetCol=c;
                    break;
                }
            }
            if(targetCol<0&&grid->currentRow()==r&&grid->currentColumn()>=0&&!grid->isColumnHidden(grid->currentColumn()))
                targetCol=grid->currentColumn();
            if(targetCol<0){
                for(int c=0;c<grid->columnCount();++c)
                    if(!grid->isColumnHidden(c)){targetCol=c;break;}
            }
            if(targetCol>=0){
                grid->setCurrentCell(r,targetCol);
                grid->scrollToItem(grid->item(r,targetCol),QAbstractItemView::PositionAtCenter);
            }
        }
    }

    void showStatus(const QString& text) {
        status->setText(text);status->setToolTip(text.toHtmlEscaped());status->setAccessibleDescription(text);
    }
    void refreshButtons() {
        for(auto* widget:controls)widget->setEnabled(!running);
        if(staleProject)save->setEnabled(false);
        tools->setVisible(repairTools);
        tools->setEnabled(!running&&!staleProject);
        run->setEnabled(!running&&!staleProject&&!repairTools&&!snapshot.isEmpty());
        if(saveAndRun) saveAndRun->setEnabled(!running&&!staleProject&&!repairTools);
    }
    void revoke(const QString& reason) {
        snapshot.clear();snapshotSha.clear();snapshotRequired=0;snapshotMasks.clear();
        showStatus(staleProject?staleReason:reason);
        focusErrorRow(reason);
        refreshButtons();
    }
    void invalidate() {
        changed=true;
        revoke("表格已修改，请重新预览或直接保存并运行。");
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
        pushUndoSnapshot();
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
    bool prepare(bool persist) {
        if(running)return false;
        try {
            ProjectTree tree(path);
            if(!currentInputs(tree))return false;
            auto table=capture();
            const auto plan=table_check::compile(doc,table);
            const auto bytes=table.dump(2)+"\n";
            if(bytes.size()>4*1024*1024) throw std::runtime_error("表格超过 4 MiB，请减少行数");
            if(persist){
                // A valid typed table and unchanged original files are
                // both required before the only persistent write.
                if(!currentInputs(tree))return false;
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
            return true;
        } catch(const std::exception& e){
            revoke(QString::fromUtf8(e.what()));
            return false;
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
            recording=std::make_unique<TableRecording>(root,irRaw,bytes);
            probing=false;setRunning(true);
            showStatus("正在编译并检查当前表格…");
            process.setProcessEnvironment(studioRunEnvironment());
            process.start(cliPath(),QStringList{"backend","quick",root,"--profile","table","--table",file,
                                                 "--evidence",recording->evidencePath()}+tools->arguments());
        } catch(const std::exception& e) {revoke(QString::fromUtf8(e.what()));}
    }
    void finish(int code,QProcess::ExitStatus exit) {
        const auto wasProbe=probing;probing=false;
        const auto data=process.readAllStandardOutput();
        const auto error=process.readAllStandardError();
        setRunning(false);
        try {
            if(wasProbe){
                if(!currentInputs())return;
                if(exit!=QProcess::NormalExit||data.isEmpty())
                    throw std::runtime_error(("工具核对异常 · "+QString::fromUtf8(error)).toStdString());
                const auto r=ir::parse(data.toStdString(),"table probe");
                const bool valid=r.at("schema")=="svut.backend.probe.v1"&&r.at("execution")=="NOT_STARTED"&&
                    r.at("formal_signoff")==false;
                const bool ready=valid&&code==0&&r.at("ready")==true&&r.at("backend").at("qualification")=="LIMITED";
                repairTools=!ready;
                revoke(ready?"当前工具路径已实际核对，尚未运行 DUT；请重新预览表格后运行。":
                    "工具未就绪，尚未启动 DUT · "+(valid?str(r.at("reason").get<std::string>()):QString("核对证据异常")));
                return;
            }
            // The immutable input belongs to this launch, even if the
            // watcher revoked the editable preview while the CLI was busy.
            auto run=std::move(recording);
            if(!run)throw std::runtime_error("本次表格输入快照丢失");
            const auto receipt=run->finish(data,exit==QProcess::NormalExit?code:-1);
            if(onRecorded)onRecorded(receipt.id);
            if(!currentInputs())return;
            if(!receipt.verified()){
                revoke(receipt.problem+(error.isEmpty()?QString{}:"\n"+QString::fromUtf8(error)));
                return;
            }
            if(receipt.execution=="NOT_STARTED"&&!receipt.result.at("backend").value("verified_executable",false)){
                repairTools=true;
                revoke("开源工具未就绪 · 尚未启动 DUT；选择当前工具路径并重新核对。\n"+receipt.summary);
                return;
            }
            auto text=receipt.summary;
            if(!receipt.firstIssue.isEmpty()){
                text+="\n"+receipt.firstIssue;
                const auto& issue=receipt.result.at("audit").at("first_issue");
                bool ok=false;
                const int input=str(issue.at("cycle")).toInt(&ok)-delay->value();
                if(ok && input>=0 && input+1<grid->rowCount())grid->selectRow(input+1);
            }
            if(!receipt.uncheckedFields.isEmpty())
                text+="\n未检查完整 · "+receipt.uncheckedFields.join("、");
            if(!receipt.current())text+="\n仅原始记录 · "+receipt.staleReasons.join("、");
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
    Editor(QWidget* parent,const QString& project,TableRecorded callback)
        :QDialog(parent),root(project),path(sv::path_from_utf8(project.toStdString())),
         irRaw(openIr(path)),irSha(sha256(irRaw)),doc(ir::parse(irRaw,ir::filename)),spec(table_check::layout(doc)),
         onRecorded(std::move(callback)) {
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
        delay->setToolTip("从输入有效的采样拍起算。第 0 拍采样输入、第 1 拍比较结果时填 1。请依据设计核对。");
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
        grid->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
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
            // A one-bit output may be PWM data or an error flag.
            int index=combo->findText(combo==request?"in_valid":"out_valid");
            if(index<0 && combo==request)index=combo->findText("valid");
            combo->setCurrentIndex(index);
        }
        if(original) restore(ir::parse(*original,filename));
        else for(int i=0;i<4;++i) addRow();
        bindOutput();
        status->setTextFormat(Qt::PlainText);
        status->setObjectName("tableStatus");
        status->setWordWrap(true);
        showStatus(original?"已读取 svut.table.json，可核对后预览或一键保存并运行。":"请核对有效信号和延迟。例如输入采样为第 0 拍、输出比较为第 1 拍时填 1。弹性握手请用协议激励快速配置。");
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
        saveAndRun=button("tableSaveAndRun","保存并运行");
        saveAndRun->setToolTip("自动校验、保存 svut.table.json 并立即启动检查；校验失败时定位出错行且不运行");
        controls={add,remove,preview,save,request,response,delay,grid};
        connect(add,&QPushButton::clicked,this,[this]{pushUndoSnapshot();addRow();grid->scrollToBottom();});
        connect(remove,&QPushButton::clicked,this,[this]{
            if(grid->rowCount()>2){pushUndoSnapshot();grid->removeRow(grid->rowCount()-1);invalidate();}
        });
        connect(request,&QComboBox::currentIndexChanged,this,[this]{invalidate();});
        connect(response,&QComboBox::currentIndexChanged,this,[this]{bindOutput();invalidate();});
        connect(delay,&QSpinBox::valueChanged,this,[this]{invalidate();});
        connect(grid,&QTableWidget::cellChanged,this,[this]{invalidate();});
        auto* paste=new QShortcut(QKeySequence::Paste,grid);
        paste->setContext(Qt::WidgetShortcut);
        connect(paste,&QShortcut::activated,this,[this]{pasteCells();});
        auto* undo=new QShortcut(QKeySequence::Undo,grid);
        undo->setContext(Qt::WidgetShortcut);
        connect(undo,&QShortcut::activated,this,[this]{undoGrid();});
        connect(preview,&QPushButton::clicked,this,[this]{prepare(false);});
        connect(save,&QPushButton::clicked,this,[this]{prepare(true);});
        connect(run,&QPushButton::clicked,this,[this]{launch();});
        connect(saveAndRun,&QPushButton::clicked,this,[this]{
            if(prepare(true)&&!snapshot.isEmpty()&&!staleProject&&!repairTools) launch();
        });
        connect(tools->recheck,&QPushButton::clicked,this,[this]{probeTools();});
        for(auto* edit:{tools->compiler,tools->runtime})
            connect(edit,&QLineEdit::textChanged,this,[this]{if(repairTools)revoke("工具路径已变更，请重新核对；不沿用旧结果。");});
        connect(&process,&QProcess::finished,this,&Editor::finish);
        connect(&process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
            if(error==QProcess::FailedToStart){recording.reset();probing=false;setRunning(false);revoke("找不到同目录的 svut 可执行文件");}
        });
        watchSources();
    }
};
}

void showTableCheck(QWidget* owner,const QString& project,TableRecorded callback) {
    try {
        auto* dialog=new Editor(owner,project,std::move(callback));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    }
    catch(const std::exception& e){QMessageBox::warning(owner,"无法打开输入与期望",QString::fromUtf8(e.what()));}
}
}
