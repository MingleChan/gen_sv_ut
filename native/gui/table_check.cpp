#include "gui/table_check.hpp"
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
    const std::string irSha;
    const Json doc;
    const Layout spec;
    FileImage original;
    QTableWidget *grid=new QTableWidget(this);
    QComboBox *request=new QComboBox(this), *response=new QComboBox(this);
    QSpinBox *delay=new QSpinBox(this);
    QLabel *status=new QLabel(this);
    QPushButton *preview, *save, *run;
    QProcess process;
    QTemporaryDir scratch;
    QString snapshot;
    std::string snapshotSha;
    bool changed=false, running=false;
    std::vector<QWidget*> controls;

    void invalidate() {
        changed=true;
        snapshot.clear();
        run->setEnabled(false);
        status->setText("表格已修改，请重新预览。");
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
    void checkProject() const {
        if(sha256_file(path/ir::filename)!=irSha)
            throw std::runtime_error("工程已改变，请重新打开输入与期望");
    }
    void prepare(bool persist) {
        try {
            checkProject();
            auto table=capture();
            const auto plan=table_check::compile(doc,table);
            const auto bytes=table.dump(2)+"\n";
            if(bytes.size()>4*1024*1024) throw std::runtime_error("表格超过 4 MiB，请减少行数");
            if(persist){
                ProjectTree tree(path);
                if(tree.bytes(filename)!=original || !tree.bytes(ir::filename) ||
                   sha256(*tree.bytes(ir::filename))!=irSha)
                    throw std::runtime_error("文件已被外部修改，已阻止覆盖。请重新打开。");
                tree.set(filename,bytes);
                tree.commit(false);
                original=bytes;
                changed=false;
            }
            snapshot=QString::fromStdString(bytes);
            snapshotSha=sha256(bytes);
            run->setEnabled(true);
            status->setText(QString("%1 · %2 拍输入，%3 笔有效，%4 个必检字段 · 输入拍 + %5 比较")
                .arg(persist?"已保存 svut.table.json":"预览就绪").arg(grid->rowCount()-1)
                .arg(plan.required).arg(plan.masks.size()).arg(delay->value()));
        } catch(const std::exception& e){
            snapshot.clear();
            run->setEnabled(false);
            status->setText(QString::fromUtf8(e.what()));
        }
    }
    void setRunning(bool active) {
        running=active;
        for(auto* widget:controls) widget->setEnabled(!active);
        run->setEnabled(!active && !snapshot.isEmpty());
    }
    void launch() {
        if(running || snapshot.isEmpty()) return;
        try {
            checkProject();
            if(!scratch.isValid()) throw std::runtime_error("无法创建临时目录");
            const auto file=scratch.filePath("inputs.json");
            QSaveFile f(file);
            const auto bytes=snapshot.toUtf8();
            if(!f.open(QIODevice::WriteOnly)||f.write(bytes)!=bytes.size()||!f.commit())
                throw std::runtime_error("无法写入临时表格");
            auto cli=QCoreApplication::applicationDirPath()+"/svut";
#ifdef Q_OS_WIN
            cli+=".exe";
#endif
            setRunning(true);
            status->setText("正在编译并检查当前表格…");
            process.start(cli,{"backend","quick",root,"--profile","table","--table",file});
        } catch(const std::exception& e) {status->setText(QString::fromUtf8(e.what()));}
    }
    void finish(int code,QProcess::ExitStatus exit) {
        setRunning(false);
        try {
            checkProject();
            auto data=process.readAllStandardOutput();
            if(exit!=QProcess::NormalExit || data.isEmpty()) throw std::runtime_error("轻跑进程异常，未取得结果");
            const auto r=ir::parse(data.toStdString(),"table run");
            if(r.contains("error")) throw std::runtime_error(r.at("error").get<std::string>());
            const auto& j=r.at("judgment");
            if(r.at("profile")!="table" || r.at("table").at("sha256")!=snapshotSha ||
               r.at("project").at("ir_sha256")!=irSha || j.at("formal_pass")!=false ||
               j.at("qualification")!="LIMITED" || (code==0)!=j.at("smoke_pass").get<bool>())
                throw std::runtime_error("结果与本次表格、工程或验证资格不匹配");
            const auto& audit=r.at("audit");
            int required=0,checked=0;
            for(const auto& field:audit.at("obligations")) {
                required+=field.at("required").get<int>();
                checked+=field.at("checked").get<int>();
            }
            if(code==0 && (!required || required!=checked || audit.at("verdict")!="COMPLETE"))
                throw std::runtime_error("未完成有效检查");
            auto text=QString("%1 · 应检 %2，已检 %3").arg(code==0?"表格冒烟通过":"未通过").arg(required).arg(checked);
            const auto& issue=audit.at("first_issue");
            if(!issue.is_null()){
                text+=QString("\n首错 · 事务 %1 · 拍 %2 · %3 · %4 · 期望 %5，实测 %6")
                    .arg(str(issue.at("txn")),str(issue.at("cycle")),str(issue.at("field")),
                         str(issue.at("kind")),displaySample(issue,"expected",spec),displaySample(issue,"actual",spec));
                bool ok=false;
                int input=str(issue.at("cycle")).toInt(&ok)-delay->value();
                if(ok && input>=0 && input+1<grid->rowCount()) grid->selectRow(input+1);
            } else if(code!=0) text+=" · "+str(j.at("reason"));
            status->setText(text);
        } catch(const std::exception& e){status->setText("未核验 · "+QString::fromUtf8(e.what()));}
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
         irSha(sha256_file(path/ir::filename)),doc(ir::load(path)),spec(table_check::layout(doc)) {
        checkProject();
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
        ProjectTree tree(path);
        original=tree.bytes(filename);
        if(original) restore(ir::parse(*original,filename));
        else for(int i=0;i<4;++i) addRow();
        bindOutput();
        status->setTextFormat(Qt::PlainText);
        status->setObjectName("tableStatus");
        status->setWordWrap(true);
        status->setText(original?"已读取 svut.table.json，请核对后预览。":"填写后预览，确认比较范围。");
        outer->addWidget(status);
        auto* scope=new QLabel("Icarus 12 · L1 LIMITED · 仅检查表格与输出有效时序，不作正式签核");
        scope->setWordWrap(true);
        outer->addWidget(scope);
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
        connect(&process,&QProcess::finished,this,&Editor::finish);
        connect(&process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
            if(error==QProcess::FailedToStart){setRunning(false);status->setText("找不到同目录的 svut 可执行文件");}
        });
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
