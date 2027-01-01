#include "gui/protocol_dialog.hpp"
#include <QtWidgets>
#include <functional>

namespace svut::desktop {
namespace {
QString executable() {
    auto cli=QDir(QCoreApplication::applicationDirPath()).filePath("svut");
#ifdef Q_OS_WIN
    cli+=".exe";
#endif
    return cli;
}

// Run all generation and simulation in the same independently installed CLI.
// No user-supplied argument is interpreted by a shell.
struct Wizard : QObject {
    QWidget *body;
    QLineEdit *rtl,*rm,*out;
    QLabel *summary,*state,*evidence;
    QPlainTextEdit* log;
    QTableWidget* pins;
    QComboBox *profile,*pattern,*burstType,*access,*reset;
    QLineEdit* baseAddress;
    QCheckBox *strict;
    QPushButton *identify,*build,*run,*open;
    QProgressBar* progress;
    QMap<QString,QSpinBox*> values;
    QMap<QString,QString> engines;
    QString selected,scanned,folder,suggestion;
    QJsonObject detection;
    bool& busy;

    explicit Wizard(QDialog* dlg,bool& running):QObject(dlg),busy(running) {
        dlg->setWindowTitle("SVUT Studio   ·   协议激励快速配置");
        dlg->resize(1010,790);
        auto* base=new QVBoxLayout(dlg);
        base->setContentsMargins(20,16,20,16);
        auto* title=new QLabel("协议激励快速配置");
        QFont h=title->font();h.setPointSize(h.pointSize()+5);h.setBold(true);title->setFont(h);
        base->addWidget(title);
        auto* caption=new QLabel("导入 RTL 和被动检查器，核对端口后生成激励、驱动、监视器、断言与覆盖点。");
        base->addWidget(caption);
        body=new QWidget;
        auto* layout=new QVBoxLayout(body);
        layout->setContentsMargins(0,3,0,0);
        auto* input=new QGridLayout;
        auto addPath=[&](int row,QString label,QString id,QString hint,QString mask) {
            auto edit=new QLineEdit;
            edit->setObjectName(id);
            edit->setPlaceholderText(hint);
            auto button=new QPushButton("浏览…");
            button->setAutoDefault(false);
            input->addWidget(new QLabel(label),row,0);input->addWidget(edit,row,1);input->addWidget(button,row,2);
            connect(button,&QPushButton::clicked,this,[=,this]{
                QString path=mask.isEmpty()?QFileDialog::getExistingDirectory(body,"选择新目录的上级目录"):
                    QFileDialog::getOpenFileName(body,label,edit->text(),mask);
                if(path.isEmpty())return;
                if(mask.isEmpty())path=QDir(path).filePath(QFileInfo(rtl->text()).baseName()+"_ut");
                edit->setText(path);
                if(edit==rtl)detect();
            });
            return edit;
        };
        rtl=addPath(0,"DUT 源码","rtl","单个 Verilog 文件","RTL (*.v *.sv)");
        rm=addPath(1,"RM / Checker","rm","svut_rm 模块，只采样与比对","SystemVerilog (*.sv *.v)");
        out=addPath(2,"输出目录","dest","填写尚不存在的新目录，或选择上级目录","");
        layout->addLayout(input);

        auto* line=new QHBoxLayout;
        profile=new QComboBox;profile->setObjectName("profile");
        profile->addItem("自动识别协议","auto");
        identify=new QPushButton("重新识别");identify->setObjectName("detect");
        line->addWidget(new QLabel("接口类型"));line->addWidget(profile,1);line->addWidget(identify);
        layout->addLayout(line);
        summary=new QLabel("选择 RTL 后自动分析方向、位宽与角色。");
        summary->setTextFormat(Qt::PlainText);summary->setWordWrap(true);
        layout->addWidget(summary);
        auto* split=new QSplitter;
        auto* left=new QGroupBox("端口绑定");
        auto* ll=new QVBoxLayout(left);
        pins=new QTableWidget(0,3);
        pins->setObjectName("roles");pins->setHorizontalHeaderLabels({"协议角色","方向","DUT 端口与位宽"});
        pins->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        pins->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Stretch);
        pins->verticalHeader()->hide();pins->verticalHeader()->setDefaultSectionSize(33);
        pins->setAlternatingRowColors(true);pins->setEditTriggers(QAbstractItemView::NoEditTriggers);
        ll->addWidget(pins);split->addWidget(left);
        auto* right=new QGroupBox("激励策略");
        auto* form=new QFormLayout(right);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        pattern=new QComboBox;pattern->setObjectName("pattern");
        pattern->addItem("混合回归 · 推荐","mixed");
        pattern->addItem("连续传输","continuous");
        pattern->addItem("种子随机","random");
        pattern->addItem("边界值","boundary");
        pattern->addItem("异常与长停顿","exception");
        form->addRow("数据与时序",pattern);
        reset=new QComboBox;reset->setObjectName("reset");
        reset->addItem("按复位端口名识别","auto");reset->addItem("低有效","low");reset->addItem("高有效","high");
        form->addRow("复位极性",reset);
        access=new QComboBox;access->setObjectName("access");
        access->addItem("读写混合","both");access->addItem("只读","read");access->addItem("只写","write");
        form->addRow("访问方向",access);
        baseAddress=new QLineEdit("0x0");baseAddress->setObjectName("baseAddress");
        baseAddress->setToolTip("32 位地址，支持十进制和 0x 前缀。AXI4 需要 4 KiB 对齐。");
        form->addRow("起始地址",baseAddress);
        auto spin=[&](QString key,QString text,int lo,int hi,int value) {
            auto* item=new QSpinBox;item->setRange(lo,hi);item->setValue(value);
            item->setObjectName(key);values[key]=item;form->addRow(text,item);
        };
        spin("count","事务数 / 循环数",1,65536,256);
        spin("seed","随机种子",1,2147483647,107);
        spin("gap","间隔 / 位等待拍数",0,1000,1);
        spin("stall","最大反压拍数",0,1000,4);
        spin("timeout","等待上限（拍）",1,1000000,512);
        spin("depth","存储深度",1,4096,4);
        spin("deadline","应答期限（拍）",1,1000,4);
        spin("address","I²C 地址（十进制）",0,127,80);
        spin("burst","最大包长 / 突发拍数",1,256,8);
        spin("outstanding","最大在途数",1,32,4);
        burstType=new QComboBox;burstType->addItems({"FIXED","INCR","WRAP"});burstType->setCurrentIndex(1);
        burstType->setObjectName("burst_kind");form->addRow("AXI 突发类型",burstType);
        auto* hint=new QLabel("只显示当前接口适用的参数。混合模式会穷举小位宽组合逻辑及 8 位除法。");
        hint->setWordWrap(true);form->addRow(hint);
        split->addWidget(right);
        split->setSizes({560,365});split->setChildrenCollapsible(false);
        layout->addWidget(split,1);
        base->addWidget(body,1);
        strict=new QCheckBox("要求全部实测覆盖点命中");strict->setChecked(true);strict->setObjectName("strict");
        strict->setToolTip("严格验收会检查所有代码覆盖点、功能点与断言触发。只读、只写等定向仿真可取消勾选。");
        state=new QLabel;state->setTextFormat(Qt::PlainText);state->setWordWrap(true);state->setObjectName("status");
        base->addWidget(state);
        progress=new QProgressBar;progress->setRange(0,0);progress->setFixedHeight(5);progress->hide();base->addWidget(progress);
        evidence=new QLabel;evidence->setWordWrap(true);evidence->setTextFormat(Qt::PlainText);evidence->hide();base->addWidget(evidence);
        log=new QPlainTextEdit;log->setReadOnly(true);log->setMaximumHeight(106);log->hide();base->addWidget(log);
        auto* bottom=new QHBoxLayout;
        build=new QPushButton("仅生成环境");run=new QPushButton("生成并仿真");open=new QPushButton("打开结果目录");
        build->setObjectName("generate");run->setObjectName("run");open->setEnabled(false);
        run->setToolTip("使用 Verilator 5.054 编译并执行所选本地 RTL 与检查器。仅用于可信文件。");
        for(auto* button:{identify,build,run,open})button->setAutoDefault(false);
        run->setStyleSheet("QPushButton {background:#126753; color:white; border-radius:5px; padding:8px 18px; font-weight:bold} QPushButton:disabled {background:#687e7b}");
        bottom->addWidget(strict);bottom->addStretch();bottom->addWidget(open);bottom->addWidget(build);bottom->addWidget(run);
        base->addLayout(bottom);
        auto refresh=[=,this]{
            QString type=profile->currentData().toString();
            if(type=="auto") type=selected;
            const auto engine=engines.value(type);
            bool stream=engine=="stream"||engine=="sink";
            auto setRow=[form](QWidget* widget,bool active){
                form->labelForField(widget)->setVisible(active);
                widget->setVisible(active);
            };
            auto show=[&](QString key,bool active){setRow(values[key],active);};
            bool bus=engine=="apb" || engine=="axi" || engine=="wishbone" || engine=="ahb";
            setRow(access,bus);setRow(baseAddress,bus);setRow(reset,engine!="exhaustive");
            show("depth",engine=="ram" || engine=="fifo" || engine=="single_ram");
            show("deadline",engine=="request" || engine=="simple_req");
            show("address",engine=="i2c");
            show("outstanding",type=="axi4");setRow(burstType,type=="axi4");
            show("burst",type=="axi4" || engine=="stream");
            show("stall",(stream && type!="axis_sink") || engine=="timer" || engine=="arbiter" || engine=="axi");
            show("gap",engine!="pwm" && engine!="ram" && engine!="exhaustive" &&
                engine!="fifo" && engine!="timer" && engine!="arbiter" && engine!="sink");
            show("timeout",stream || engine=="axi" || engine=="apb" || engine=="ahb" || engine=="wishbone" ||
                engine=="start" || engine=="divider" || engine=="request" || engine=="simple_req" ||
                engine=="spi" || engine=="uart");
        };
        connect(profile,&QComboBox::currentIndexChanged,this,[this,refresh]{refresh();if(!rtl->text().isEmpty()) detect();});
        connect(identify,&QPushButton::clicked,this,[this]{detect();});
        connect(rtl,&QLineEdit::returnPressed,this,[this]{if(scanned!=rtl->text() && !rtl->text().isEmpty())detect();});
        connect(rtl,&QLineEdit::textChanged,this,[this]{scanned.clear();pins->setRowCount(0);build->setEnabled(false);run->setEnabled(false);});
        connect(build,&QPushButton::clicked,this,[this]{launch(false);});
        connect(run,&QPushButton::clicked,this,[this]{launch(true);});
        connect(open,&QPushButton::clicked,this,[this]{QDesktopServices::openUrl(QUrl::fromLocalFile(folder));});
        build->setEnabled(false);run->setEnabled(false);
        updateFields=refresh;
        refresh();
        invoke({"protocol","list"},[this](const QJsonDocument& reply){
            for(auto value:reply.array()){
                auto j=value.toObject();
                auto id=j["id"].toString();engines[id]=j["engine"].toString();
                profile->addItem(j["label"].toString(),id);
            }
            state->setText(QString("已加载 %1 个接口模板。运行前请确认输入文件可信。").arg(engines.size()));
        });
    }
    std::function<void()> updateFields;
    void error(QString text) {
        state->setText("未完成，请检查以下信息");
        log->setPlainText(text);log->show();
    }
    void invoke(QStringList args,std::function<void(const QJsonDocument&)> handle) {
        if(busy)return;
        busy=true;body->setEnabled(false);build->setEnabled(false);run->setEnabled(false);
        log->hide();progress->show();strict->setEnabled(false);evidence->hide();
        auto* proc=new QProcess(this);
        auto finish=[this,proc]{
            busy=false;progress->hide();body->setEnabled(true);strict->setEnabled(true);
            run->setEnabled(!scanned.isEmpty());build->setEnabled(!scanned.isEmpty());
            proc->deleteLater();
        };
        connect(proc,&QProcess::errorOccurred,this,[this,proc,finish](QProcess::ProcessError e){
            if(e!=QProcess::FailedToStart)return;
            finish();error("无法启动 "+executable()+"\n"+proc->errorString());
        });
        connect(proc,&QProcess::finished,this,[this,proc,finish,handle](int code,QProcess::ExitStatus status){
            auto response=QJsonDocument::fromJson(proc->readAllStandardOutput());
            auto err=QString::fromUtf8(proc->readAllStandardError());
            finish();
            if(status!=QProcess::NormalExit || response.isNull() || (code!=0 && !response.object().contains("passed"))){
                QString detail;
                for(auto path:{"/session/runtime.log","/session/compile.log"}){
                    QFile f(folder+path);
                    if(!folder.isEmpty() && f.open(QIODevice::ReadOnly)){
                        detail=QString::fromUtf8(f.readAll()).right(3500);break;
                    }
                }
                open->setEnabled(!folder.isEmpty() && QDir(folder).exists());
                error(err+"\n"+detail);return;
            }
            handle(response);
        });
        proc->start(executable(),args);
    }
    void detect() {
        if(busy || rtl->text().isEmpty())return;
        scanned.clear();pins->setRowCount(0);folder.clear();open->setEnabled(false);
        state->setText("正在识别接口…");
        invoke({"protocol","detect",rtl->text(),"--profile",profile->currentData().toString()},[this](const QJsonDocument& doc){
            detection=doc.object();scanned=rtl->text();
            selected=detection["profile"].toString();updateFields();
            const auto roles=detection["roles"].toObject(),links=detection["bindings"].toObject();
            for(auto it=roles.begin();it!=roles.end();++it){
                auto role=it.key();int i=pins->rowCount();pins->insertRow(i);
                pins->setItem(i,0,new QTableWidgetItem(role));
                pins->setItem(i,1,new QTableWidgetItem(it.value()=="input"?"输入":"输出"));
                auto* choices=new QComboBox;choices->setObjectName("port_"+role);
                choices->addItem("请选择端口…","");
                for(auto port:detection["ports"].toArray()){
                    auto p=port.toObject();if(p["direction"]!=it.value())continue;
                    auto name=p["name"].toString();
                    choices->addItem(name+QString("    %1 bit").arg(p["width"].toInt()),name);
                }
                choices->setCurrentIndex(qMax(0,choices->findData(links[role].toString())));
                pins->setCellWidget(i,2,choices);
            }
            summary->setText(QString("%1   /   %2     ·     自动匹配 %3 / %4 个端口")
                .arg(detection["module"].toString(),detection["label"].toString()).arg(links.size()).arg(roles.size()));
            const QString next=QFileInfo(scanned).absolutePath()+"/"+QFileInfo(scanned).baseName()+"_ut";
            if(out->text().isEmpty() || out->text()==suggestion)out->setText(next);
            suggestion=next;
            if(roles.contains("rst_n"))
                reset->setItemText(0,detection["reset"]=="high" ? "自动识别 · 高有效" : "自动识别 · 低有效");
            build->setEnabled(true);run->setEnabled(true);
            QStringList issues;
            for(auto item:detection["issues"].toArray())issues<<item.toString();
            if(!issues.isEmpty())error(issues.join("\n"));
            else state->setText("请核对协议与端口，选择检查器和新的输出目录。");
        });
    }
    void launch(bool simulate) {
        if(scanned!=rtl->text() || rm->text().isEmpty() || out->text().isEmpty()){
            error("请先识别 RTL，选择检查器并填写新目录。");return;
        }
        if(QFileInfo::exists(out->text())){error("此目录已存在，请指定新目录。");return;}
        QStringList args={"protocol",simulate?"run":"generate",scanned,rm->text(),out->text(),
            "--profile",selected,"--pattern",pattern->currentData().toString()};
        args<<"--reset"<<reset->currentData().toString();
        if(!access->isHidden())args<<"--access"<<access->currentData().toString()<<"--base"<<baseAddress->text().trimmed();
        for(auto it=values.begin();it!=values.end();++it)
            if(!it.value()->isHidden())args<<"--"+it.key()<<QString::number(it.value()->value());
        if(!burstType->isHidden())args<<"--burst_kind"<<QString::number(burstType->currentIndex());
        QSet<QString> seen;
        for(int i=0;i<pins->rowCount();i++){
            auto role=pins->item(i,0)->text();
            auto pin=qobject_cast<QComboBox*>(pins->cellWidget(i,2))->currentData().toString();
            if(pin.isEmpty()||seen.contains(pin)){error(role+" 未绑定或与其他角色重复。");return;}
            seen.insert(pin);args<<"--map"<<role+"="+pin;
        }
        if(simulate) {
            auto v=QStandardPaths::findExecutable("verilator"), c=QStandardPaths::findExecutable("verilator_coverage");
            if(v.isEmpty()||c.isEmpty()){error("仿真需要 Verilator 5.054 和同版本的 verilator_coverage。");return;}
            args<<"--execute"<<"--verilator"<<v<<"--coverage-tool"<<c;
            if(strict->isChecked())args<<"--strict";
        }
        folder=QFileInfo(out->text()).absoluteFilePath();
        open->setEnabled(false);
        state->setText(simulate?"正在生成、编译、仿真和核验覆盖率…":"正在生成验证环境…");
        invoke(args,[this,simulate](const QJsonDocument& doc){
            open->setEnabled(true);
            if(!simulate){state->setText("环境已生成，尚未运行仿真。");return;}
            auto r=doc.object();
            state->setText(QString("%1    ·    %2 次比对    ·    %3 笔传输    ·    %4 次断言触发")
                .arg(!r["passed"].toBool()?"FAIL":r["full"].toBool()?"PASS":"仿真通过，覆盖未满").arg(r["comparisons"].toInt())
                .arg(r["transfers"].toInt()).arg(r["activations"].toInt()));
            QStringList details,missed;
            for(auto key:{"line","branch","toggle","fsm","functional","sva"}){
                auto counts=r["coverage"].toObject()[key].toArray();
                if(counts.size()==2 && counts[1].toInt()>0)
                    details<<QString("%1  %2/%3").arg(key).arg(counts[0].toInt()).arg(counts[1].toInt());
            }
            evidence->setText(details.join("     "));evidence->show();
            for(auto x:r["missing"].toArray())missed<<x.toString();
            if(!missed.isEmpty()){log->setPlainText("未命中\n"+missed.join("\n"));log->show();}
        });
    }
};
}
ProtocolDialog::ProtocolDialog(QWidget* p):QDialog(p) {new Wizard(this,running);}
void ProtocolDialog::reject() {if(!running)QDialog::reject();}
void ProtocolDialog::closeEvent(QCloseEvent* e) {if(running)e->ignore();else QDialog::closeEvent(e);}
}
