#include "sim/edition.hpp"
#include "gui/protocol_dialog.hpp"
#include "gui/env_check_dialog.hpp"
#include "gui/protocol_runs.hpp"
#include "gui/protocol_plan.hpp"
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
    QLineEdit *rtl,*rm,*out,*top,*params;
    QPushButton* stop;
    QProcess* process=nullptr;
    bool cancelled=false,usingSnapshot=false;
    QJsonObject timing;
    QString liveRtl,liveRm;
    QStringList liveDependencies;
    QJsonObject watchedTargets,liveTargets;
    QLabel *summary,*state;
    QPlainTextEdit* log;
    QTableWidget* pins;
    QComboBox *profile,*pattern,*burstType,*access,*reset;
    QLineEdit* baseAddress;
    QCheckBox *strict,*raw;
    QComboBox *rvMode;
    QTabWidget* pages;
    ProtocolRuns* runs;
    QPushButton* resume;
    QFileSystemWatcher* watch;
    QLabel* version;
    QString parentDir,kind,workspace;
    QJsonObject restoreConfig;
    ProtocolRuns::Action pending=ProtocolRuns::Action::View;
    QPushButton *identify,*build,*run,*open;
    QProgressBar* progress;
    QMap<QString,QSpinBox*> values;
    QMap<QString,QString> engines;
    QString selected,scanned,folder,suggestion;
    QJsonObject detection;
    QJsonArray components,steps;
    QStringList componentTypes;
    bool planOnly=false;
    QPushButton* editPlan;
    bool& busy;

    Wizard(QDialog* dlg,bool& running,const QString& initial,const QString& project):QObject(dlg),busy(running) {
        dlg->setWindowTitle("SVUT Studio   ·   协议激励快速配置");
        dlg->resize(1040,810);
        dlg->setObjectName("protocolWorkspace");
        auto* base=new QVBoxLayout(dlg);
        base->setContentsMargins(20,16,20,16);
        auto* title=new QLabel("协议激励快速配置");
        QFont h=title->font();h.setPointSize(h.pointSize()+5);h.setBold(true);title->setFont(h);
        auto* titleRow=new QHBoxLayout;
        titleRow->addWidget(title,1);
        resume=new QPushButton("打开历史工程…");resume->setObjectName("resumeProtocol");resume->setAutoDefault(false);
        auto* inspect=new QPushButton("核验诊断包…");inspect->setAutoDefault(false);
        titleRow->addWidget(inspect);titleRow->addWidget(resume);
        connect(inspect,&QPushButton::clicked,this,[this]{
            const auto path=QFileDialog::getOpenFileName(body,"打开离线诊断包","","JSON (*.json)");
            if(!path.isEmpty())QMessageBox::information(body,"诊断包核验",ProtocolRuns::checkDiagnostic(path));
        });
        base->addLayout(titleRow);
        auto* caption=new QLabel("导入 RTL 和被动检查器，核对端口后生成激励、驱动、监视器、断言与覆盖点。");
        base->addWidget(caption);
        version=new QLabel;version->setWordWrap(true);version->setTextFormat(Qt::PlainText);
        version->setObjectName("protocolVersion");version->hide();base->addWidget(version);
        pages=new QTabWidget;pages->setObjectName("protocolPages");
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
        rtl=addPath(0,"DUT 源码","rtl","RTL 或嵌套文件清单","RTL (*.v *.sv *.f)");
        rm=addPath(1,"RM / Checker","rm","svut_rm 模块，只采样与比对","SystemVerilog (*.sv *.v)");
        out=addPath(2,"协议工程","dest","新目录或已有协议工程，后续记录自动分目录保留","");
        layout->addLayout(input);

        auto* line=new QHBoxLayout;
        profile=new QComboBox;profile->setObjectName("profile");
        profile->addItem("自动识别协议","auto");
        identify=new QPushButton("重新识别");identify->setObjectName("detect");
        line->addWidget(new QLabel("接口类型"));line->addWidget(profile,1);line->addWidget(identify);
        editPlan=new QPushButton("组合与编排…");
        editPlan->setObjectName("editPlan");
        line->addWidget(editPlan);
        connect(editPlan,&QPushButton::clicked,this,[this]{
            ProtocolPlan edit(body,componentTypes,components,steps,planOnly);
            if(edit.exec()!=QDialog::Accepted)return;
            auto previous=components;
            components=edit.components();
            steps=edit.transactions();planOnly=edit.only();
            if(!components.isEmpty()||profile->currentData()=="composition"){
                const QSignalBlocker block(profile);
                profile->setCurrentIndex(profile->findData(components.isEmpty()?"auto":"composition"));
            }
            if(previous!=components||scanned.isEmpty())detect();
            else updatePlan();
        });
        layout->addLayout(line);
        summary=new QLabel("选择 RTL 后自动分析方向、位宽与角色。");
        summary->setTextFormat(Qt::PlainText);summary->setWordWrap(true);
        layout->addWidget(summary);
        auto* split=new QSplitter;
        auto* left=new QGroupBox("端口绑定");
        auto* ll=new QVBoxLayout(left);
        pins=new QTableWidget(0,4);
        pins->setObjectName("roles");pins->setHorizontalHeaderLabels({"协议角色","方向","DUT 端口与位宽","RM 必检条件"});
        pins->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        pins->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Stretch);
        pins->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Interactive);
        pins->setColumnWidth(3,134);
        pins->verticalHeader()->hide();pins->verticalHeader()->setDefaultSectionSize(33);
        pins->setAlternatingRowColors(true);pins->setEditTriggers(QAbstractItemView::NoEditTriggers);
        ll->addWidget(pins);split->addWidget(left);
        auto* right=new QGroupBox("激励策略");
        auto* form=new QFormLayout(right);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        top=new QLineEdit;top->setObjectName("topModule");top->setPlaceholderText("自动推断根模块");
        params=new QLineEdit;params->setObjectName("parameters");params->setPlaceholderText("如 WIDTH=16, DEPTH=4");
        form->addRow("顶层模块",top);form->addRow("参数覆盖",params);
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
        rvMode=new QComboBox;rvMode->setObjectName("rvMode");
        rvMode->addItem("弹性流水 · 每笔输入对应一笔输出","elastic");
        rvMode->addItem("已确认一拍直传 · 加查数据与延迟","registered");
        form->addRow("握手时序",rvMode);
        raw=new QCheckBox("将恒定输出相关点也计入严格验收");
        raw->setObjectName("requireRaw");form->addRow("覆盖范围",raw);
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
        auto* formScroll=new QScrollArea;
        formScroll->setWidgetResizable(true);formScroll->setFrameShape(QFrame::NoFrame);formScroll->setWidget(right);
        split->addWidget(formScroll);
        split->setSizes({510,415});split->setChildrenCollapsible(false);
        layout->addWidget(split,1);
        pages->addTab(body,"1   导入与配置");
        runs=new ProtocolRuns;
        pages->addTab(runs,"2   运行记录与覆盖补测");
        pages->setTabEnabled(1,false);
        base->addWidget(pages,1);
        watch=new QFileSystemWatcher(this);
        auto changed=[this]{
            if(version->isVisible())return;
            runs->inputsChanged();
            version->setText("磁盘输入已变更 · 旧记录只对应运行时快照。可按当前 RTL 同种子复测。");version->show();
            state->setText("输入已变更，等待复测。");
        };
        connect(watch,&QFileSystemWatcher::fileChanged,this,changed);
        // File watchers follow the old inode on an atomic symlink swap.
        auto* linkTimer=new QTimer(this);
        connect(linkTimer,&QTimer::timeout,this,[this,changed]{
            if(version->isVisible())return;
            for(auto it=watchedTargets.begin();it!=watchedTargets.end();++it){
                if(QFileInfo(it.key()).canonicalFilePath()!=it.value().toString()){
                    changed();return;
                }
            }
        });
        linkTimer->start(200);
        strict=new QCheckBox("要求全部适用覆盖点命中");strict->setChecked(true);strict->setObjectName("strict");
        strict->setToolTip("严格验收检查适用的代码覆盖点、功能点与断言触发，保留原始计数。只读、只写等定向仿真可取消勾选。");
        state=new QLabel;state->setTextFormat(Qt::PlainText);state->setWordWrap(true);state->setObjectName("status");
        base->addWidget(state);
        progress=new QProgressBar;progress->setRange(0,0);progress->setFixedHeight(5);progress->hide();base->addWidget(progress);

        log=new QPlainTextEdit;log->setReadOnly(true);log->setMaximumHeight(106);log->hide();base->addWidget(log);
        auto* bottom=new QHBoxLayout;
        build=new QPushButton("仅生成环境");run=new QPushButton("生成并仿真");open=new QPushButton("打开结果目录");
        build->setObjectName("generate");run->setObjectName("run");open->setEnabled(false);
        if(edition::uvs()){
            run->setToolTip("使用 UVS 仿真，UVD 查看波形与代码覆盖。仅运行可信的本地工程。");
            strict->setText("要求 UVS 全部适用协议点命中");
            strict->setToolTip("逐字段比对、功能点和断言触发。代码覆盖需在 UVD 单独核对。");
        }else run->setToolTip("Verilator 5.054 执行 SVA 与覆盖，严格模式还使用 Icarus 四态复核 RM。仅用于可信文件。");
        for(auto* button:{identify,build,run,open})button->setAutoDefault(false);
        run->setStyleSheet("QPushButton {background:#126753; color:white; border-radius:5px; padding:8px 18px; font-weight:bold} QPushButton:disabled {background:#687e7b}");
        stop=new QPushButton("停止运行");stop->setObjectName("stopRun");stop->hide();
        connect(stop,&QPushButton::clicked,this,[this]{
            if(!process||!busy)return;
            cancelled=true;stop->setEnabled(false);state->setText("正在停止子进程…");
            process->terminate();
        });
        bottom->addWidget(stop);
        auto* environment=new QPushButton("环境检查");
        environment->setObjectName("protocolEnvironment");
        connect(environment,&QPushButton::clicked,this,[this,dlg]{
            const QFileInfo dest(out->text().trimmed());
            showEnvCheckDialog(dlg,executable(),dest.filePath().isEmpty()?QString{}:
                               dest.isDir()?dest.absoluteFilePath():dest.absolutePath());
        });
        bottom->addWidget(strict);bottom->addStretch();bottom->addWidget(environment);
        bottom->addWidget(open);bottom->addWidget(build);bottom->addWidget(run);
        base->addLayout(bottom);
        auto refresh=[=,this]{
            QString type=profile->currentData().toString();
            if(type=="auto") type=selected;
            const auto engine=engines.value(type);
            bool joint=type=="apb_rv"||type=="axi_lite_rv";
            bool stream=type=="composition"||joint||engine=="stream"||engine=="sink";
            auto setRow=[form](QWidget* widget,bool active){
                form->labelForField(widget)->setVisible(active);
                widget->setVisible(active);
            };
            auto show=[&](QString key,bool active){setRow(values[key],active);};
            bool bus=type=="composition"||engine=="apb" || engine=="axi" || engine=="wishbone" || engine=="ahb";
            setRow(rvMode,type=="ready_valid"||joint);
            setRow(raw,engine=="apb");
            setRow(access,bus&&!joint&&type!="composition");setRow(baseAddress,bus);setRow(reset,engine!="exhaustive");
            show("depth",type=="async_fifo"||type=="composition"||engine=="ram" || engine=="fifo" || engine=="single_ram");
            show("deadline",engine=="request" || engine=="simple_req");
            show("address",engine=="i2c");
            show("outstanding",type=="axi4");setRow(burstType,type=="axi4");
            show("burst",type=="composition" || joint || type=="axi4" || engine=="stream");
            show("stall",(stream && type!="axis_sink") || engine=="timer" || engine=="arbiter" || engine=="axi");
            show("gap",engine!="pwm" && engine!="ram" && engine!="exhaustive" &&
                engine!="fifo" && engine!="timer" && engine!="arbiter" && engine!="sink");
            show("timeout",type=="async_fifo"||stream || engine=="axi" || engine=="apb" || engine=="ahb" || engine=="wishbone" ||
                engine=="start" || engine=="divider" || engine=="request" || engine=="simple_req" ||
                engine=="spi" || engine=="uart");
        };
        connect(profile,&QComboBox::currentIndexChanged,this,[this,refresh]{
            if(profile->currentData()!="composition")components={};
            refresh();if(!rtl->text().isEmpty())detect();
        });
        connect(identify,&QPushButton::clicked,this,[this]{detect();});
        connect(rtl,&QLineEdit::returnPressed,this,[this]{if(scanned!=rtl->text() && !rtl->text().isEmpty())detect();});
        for(auto* input:{top,params}){
            connect(input,&QLineEdit::textChanged,this,[this]{
                scanned.clear();build->setEnabled(false);run->setEnabled(false);
                state->setText("顶层或参数已变更，请重新识别。");
            });
            connect(input,&QLineEdit::returnPressed,this,[this]{detect();});
        }
        connect(rtl,&QLineEdit::textChanged,this,[this]{scanned.clear();pins->setRowCount(0);build->setEnabled(false);run->setEnabled(false);});
        connect(build,&QPushButton::clicked,this,[this]{launch(false);});
        connect(run,&QPushButton::clicked,this,[this]{launch(true);});
        connect(open,&QPushButton::clicked,this,[this]{QDesktopServices::openUrl(QUrl::fromLocalFile(folder));});
        build->setEnabled(false);run->setEnabled(false);
        connect(pages,&QTabWidget::currentChanged,this,[this](int page){
            for(QWidget* w:std::initializer_list<QWidget*>{strict,build,run})w->setVisible(!page);
            if(!page&&!busy){state->show();state->setText("请核对当前配置，历史结果保留在运行记录中。");log->hide();}
            if(page&&!busy)state->setText(runs->valid()?"保留每次运行和输入版本。复测使用当前文件，重放使用快照。":"记录不可用");
        });
        connect(resume,&QPushButton::clicked,this,[this]{
            auto roots=ProtocolRuns::recent();
            QString selected;
            if(!roots.empty()){
                roots<<"选择其他目录…";
                selected=QInputDialog::getItem(body,"打开协议工程","最近工程",roots,0,false);
                if(selected.isEmpty())return;
                if(selected==roots.last())selected.clear();
            }
            if(selected.isEmpty())selected=QFileDialog::getExistingDirectory(body,"打开协议工程");
            if(!selected.isEmpty())loadProject(selected);
        });
        runs->onAction=[this](auto action,const auto& dir,const auto& env){restore(action,dir,env);};
        updateFields=refresh;
        refresh();
        invoke({"protocol","list"},[this,initial,project](const QJsonDocument& reply){
            for(auto value:reply.array()){
                auto j=value.toObject();
                auto id=j["id"].toString();engines[id]=j["engine"].toString();
                profile->addItem(j["label"].toString(),id);
                if(j["composable"].toBool())componentTypes<<id;
            }
            profile->addItem("多接口组合","composition");
            state->setText(QString("已加载 %1 个接口模板。运行前请确认输入文件可信。").arg(engines.size()));
            if(!project.isEmpty())loadProject(project);
            else if(!initial.isEmpty()){rtl->setText(initial);detect();}
        });
    }
    std::function<void()> updateFields;
    void updatePlan(){
        editPlan->setText(steps.isEmpty()?"组合与编排…":QString("编排 · %1 步%2").arg(steps.size()).arg(planOnly?" · 仅所选":""));
        QStringList lines;
        for(auto step:steps)
            lines<<QString::fromUtf8(QJsonDocument(step.toObject()).toJson(QJsonDocument::Compact));
        editPlan->setToolTip(lines.join('\n'));
    }
    static QString encoded(const QJsonArray& data){
        return QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact));
    }
    void restoreWorkingFiles(){
        if(!usingSnapshot)return;
        usingSnapshot=false;
        // A replay is a transient execution, never a workspace rebind.
        rtl->setText(liveRtl);rm->setText(liveRm);scanned.clear();
        if(!watch->files().isEmpty())watch->removePaths(watch->files());
        watchedTargets=liveTargets;
        liveDependencies<<liveRtl<<liveRm;liveDependencies.removeDuplicates();
        for(auto& path:liveDependencies)if(QFileInfo(path).isFile())watch->addPath(path);
        build->setEnabled(false);run->setEnabled(false);
    }
    void error(QString text) {
        restoreWorkingFiles();
        state->show();state->setText("未完成，请检查以下信息");
        log->setPlainText(text);log->show();
    }
    void loadProject(const QString& project){
        if(!QFileInfo::exists(project+"/studio.json")){error("请选择有 Studio 运行记录的协议工程。");return;}
        runs->load(project);
        pages->setTabEnabled(1,true);pages->setCurrentIndex(1);
        if(runs->valid())runs->showCurrent();
        else error("记录不完整或文件已变更，不能作为复测依据。");
    }
    QStringList designOptions() const {
        QStringList args;
        if(!top->text().trimmed().isEmpty())args<<"--top"<<top->text().trimmed();
        for(const auto& item:params->text().split(',',Qt::SkipEmptyParts))
            args<<"-P"<<item.trimmed();
        return args;
    }
    void watchInputs(){
        if(!watch->files().empty())watch->removePaths(watch->files());
        QStringList files=detection["inputs"].toObject().keys();
        files<<rtl->text()<<rm->text();
        watchedTargets=detection["links"].toObject();
        if(!rm->text().isEmpty())watchedTargets[rm->text()]=QFileInfo(rm->text()).canonicalFilePath();
        files.removeDuplicates();
        for(const auto& path:files)if(QFileInfo(path).isFile())watch->addPath(path);
        version->hide();
    }
    void restore(ProtocolRuns::Action action,const QString& dir,const QJsonObject& env){
        if(busy)return;
        kind.clear();
        if(env.isEmpty()){error("历史记录无法核验。");return;}
        folder=dir;
        const auto original=env["working_rtl"].toString(env["rtl"].toString());
        liveRtl=original;liveRm=env["working_rm"].toString(env["checker"].toString());
        liveTargets=env["working_links"].toObject();
        liveDependencies=env["working_inputs"].toObject().keys();
        bool replay=action==ProtocolRuns::Action::Replay;
        auto path=replay?dir+"/"+env["replay"].toString("source/"+QFileInfo(env["rtl"].toString()).fileName()):original;
        auto checker=replay?dir+"/user_rm.sv":liveRm;
        if(!QFileInfo(path).isFile()||!QFileInfo(checker).isFile()){
            error("当前输入缺失，可从历史记录重放快照。");return;
        }
        if((action==ProtocolRuns::Action::Fill||action==ProtocolRuns::Action::Reduce) && (ProtocolRuns::digest(path)!=env["rtl_sha256"].toString() ||
           ProtocolRuns::digest(checker)!=env["files"].toObject()["user_rm.sv"].toString())){
            error("补测或缩减需使用同版 RTL 和检查器。请先按当前输入复测。");return;
        }
        usingSnapshot=replay;
        top->setText(env["module"].toString());
        QStringList pairs;
        const auto overrides=env["parameters"].toObject();
        for(auto it=overrides.begin();it!=overrides.end();++it)pairs<<it.key()+"="+it.value().toString();
        params->setText(pairs.join(", "));
        auto cfg=env["config"].toObject();
        profile->blockSignals(true);
        profile->setCurrentIndex(profile->findData(env["profile"].toString()));
        profile->blockSignals(false);
        rtl->setText(path);rm->setText(checker);out->setText(runs->root());
        for(auto it=values.begin();it!=values.end();++it)it.value()->setValue(cfg[it.key()].toInt());
        for(auto item:{std::pair{pattern,"pattern"},std::pair{access,"access"},std::pair{reset,"reset"},std::pair{rvMode,"rv_mode"}})
            item.first->setCurrentIndex(item.first->findData(env[item.second].toString()));
        burstType->setCurrentIndex(cfg["burst_kind"].toInt());
        baseAddress->setText("0x"+QString::number(env["base"].toInteger(),16));
        raw->setChecked(env["require_raw"].toBool());strict->setChecked(env["strict"].toBool());
        components=env["interfaces"].toArray();
        steps=env["steps"].toArray();planOnly=env["plan_only"].toBool();
        restoreConfig=env;pending=action;
        detect();
    }
    void invoke(QStringList args,std::function<void(const QJsonDocument&)> handle) {
        if(busy)return;
        const bool simulating=args.value(1)=="run";
        if(simulating) open->setEnabled(false);
        busy=true;pages->setEnabled(false);resume->setEnabled(false);body->setEnabled(false);build->setEnabled(false);run->setEnabled(false);
        state->show();log->hide();progress->show();strict->setEnabled(false);
        auto* proc=new QProcess(this);
        process=proc;cancelled=false;stop->setVisible(simulating);stop->setEnabled(true);
        QElapsedTimer elapsed;elapsed.start();
        if(simulating){
            timing={};
            auto* tick=new QTimer(proc);
            connect(tick,&QTimer::timeout,this,[this,elapsed,proc]{
                if(cancelled||proc!=process)return;
                QString phase="生成并准备编译";
                for(auto [file,stage]:{std::pair{"compile.log","编译 RTL、RM 和断言"},
                                      std::pair{"runtime.log","仿真和核验覆盖率"},
                                      std::pair{"four-argv.json","四态复核 RM"}}){
                    if(QFileInfo::exists(folder+"/session/"+file)){
                        phase=stage;
                        if(!timing.contains(file))timing[file]=elapsed.elapsed();
                    }
                }
                state->setText(phase+QString("   ·   %1 s").arg(elapsed.elapsed()/1000.,0,'f',1));
            });
            tick->start(100);
        }
        auto finish=[this,proc,simulating,elapsed]{
            if(simulating)timing["total"]=elapsed.elapsed();
            process=nullptr;stop->hide();busy=false;pages->setEnabled(true);resume->setEnabled(true);progress->hide();body->setEnabled(true);strict->setEnabled(true);
            run->setEnabled(!scanned.isEmpty());build->setEnabled(!scanned.isEmpty());
            proc->deleteLater();
        };
        connect(proc,&QProcess::errorOccurred,this,[this,proc,finish](QProcess::ProcessError e){
            if(e!=QProcess::FailedToStart)return;
            finish();error("无法启动 "+executable()+"\n"+proc->errorString());
        });
        connect(proc,&QProcess::finished,this,[this,proc,finish,handle,simulating](int code,QProcess::ExitStatus status){
            auto response=QJsonDocument::fromJson(proc->readAllStandardOutput());
            auto err=QString::fromUtf8(proc->readAllStandardError());
            finish();
            if(cancelled){
                state->setText("已取消 · 保留原结果，本次未通过验收。");
                if(QFileInfo::exists(folder+"/failure.json"))runs->record(workspace,folder,parentDir,"已取消");
                restoreWorkingFiles();kind.clear();return;
            }
            if(simulating&&status==QProcess::NormalExit&&code!=0&&QFileInfo::exists(folder+"/failure.json")){
                finishRun();return;
            }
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
        QStringList args={"protocol","detect",rtl->text(),"--profile",profile->currentData().toString()};
        args<<designOptions();
        if(profile->currentData()=="composition"&&!components.isEmpty())args<<"--interfaces"<<encoded(components);
        auto saved=restoreConfig;auto action=pending;
        restoreConfig={};pending=ProtocolRuns::Action::View;
        auto binding=saved.value("bindings").toObject();
        for(auto i=binding.begin();i!=binding.end();++i)args<<"--map"<<i.key()+"="+i.value().toString();
        invoke(args,[this,saved,action](const QJsonDocument& doc){
            detection=doc.object();scanned=rtl->text();
            selected=detection["profile"].toString();updateFields();
            components=detection["interfaces"].toArray();
            updatePlan();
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
                QString when=detection["obligations"].toObject()[role].toString();
                auto* cell=new QTableWidgetItem(when=="1'b1"?"非复位每拍":when);
                cell->setToolTip(when.isEmpty()?"激励或时钟复位输入":"复位释放后  "+when);
                pins->setItem(i,3,cell);
                if(detection["extra_outputs"].toArray().contains(role)){
                    auto* gate=new QComboBox;
                    gate->setObjectName("gate_"+role);gate->setEditable(true);
                    gate->addItem("默认条件");
                    gate->addItem("always");
                    for(auto v=links.begin();v!=links.end();++v){
                        if(v.key()==role||v.key()=="clk"||v.key()=="rst_n")continue;
                        for(auto entry:detection["ports"].toArray()){
                            auto pin=entry.toObject();
                            if(pin["name"]==v.value()&&pin["width"].toInt()==1)gate->addItem(v.key());
                        }
                    }
                    auto prior=saved["checks"].toObject().value(role).toString();
                    if(!prior.isEmpty())gate->setCurrentText(prior);
                    gate->setToolTip("默认条件为 "+when+"。选择有效信号或输入 m_valid:3:0 限定为低四位。");
                    pins->setCellWidget(i,3,gate);
                }
            }
            summary->setText(QString("%1   /   %2     ·     自动匹配 %3 / %4 个端口")
                .arg(detection["module"].toString(),detection["label"].toString()).arg(links.size()).arg(roles.size()));
            auto extra=detection["extra_outputs"].toArray();
            QStringList names;
            for(auto name:extra)names<<name.toString();
            summary->setText(summary->text()+QString("   ·   %1 个源文件与依赖").arg(detection["inputs"].toObject().size())+
                (names.isEmpty()?QString():"   ·   附加输出可选必检条件  "+names.join(", ")));
            const QString next=QFileInfo(scanned).absolutePath()+"/"+QFileInfo(scanned).baseName()+"_ut";
            if(out->text().isEmpty() || out->text()==suggestion)out->setText(next);
            suggestion=next;
            if(roles.contains("rst_n"))
                reset->setItemText(0,detection["reset"]=="high" ? "自动识别 · 高有效" : "自动识别 · 低有效");
            QStringList clauses;
            auto fixed=detection["constants"].toObject();
            for(auto i=fixed.begin();i!=fixed.end();++i)clauses<<i.value().toObject()["proof"].toString();
            if(!clauses.empty())summary->setText(summary->text()+"\n常量驱动："+clauses.join("  ")+
                "  ·  默认单列相关不可达点，并增设常量断言。");
            build->setEnabled(true);run->setEnabled(true);
            QStringList issues;
            for(auto item:detection["issues"].toArray())issues<<item.toString();
            if(!issues.isEmpty()){pages->setCurrentIndex(0);error(issues.join("\n"));return;}
            watchInputs();
            if(saved.isEmpty()){
                kind.clear();
                pages->setCurrentIndex(0);
                state->setText("请核对端口、时序和检查器，仅运行可信的本地文件。");
                return;
            }
            folder=runs->current();open->setEnabled(true);
            if(action==ProtocolRuns::Action::View){state->setText("已载入配置和历史结果。");return;}
            if(saved["ports"]!=detection["ports"]||saved["bindings"]!=detection["bindings"]||
               saved["constants"]!=detection["constants"]||saved["module"]!=detection["module"]){
                pages->setCurrentIndex(0);error("接口或常量驱动已变更。请重新核对绑定、时序和覆盖范围。");return;
            }
            if(action==ProtocolRuns::Action::Reduce){
                if(saved["input_sha256"]!=detection["input_sha256"]){
                    error("文件清单或依赖已变更。请先复测当前版本。");return;
                }
                auto* count=values["count"];
                count->setValue(qMax(1,qMin(8,count->value()/2)));
                kind="缩减复现";
                launch(true);return;
            }
            if(action==ProtocolRuns::Action::Fill){
                if(saved["input_sha256"]!=detection["input_sha256"]){
                    error("文件清单或依赖已变更。请先复测当前版本。");return;
                }
                const auto gaps=runs->uncovered();
                const auto names=gaps.join(" ");
                const bool backpressure=names.contains("stall")||names.contains("hold")||names.contains("replace");
                const bool transfers=names.contains("read")||names.contains("write");
                QStringList why;
                const auto proposed=runs->proposedSteps();
                planOnly=false;
                if(!proposed.isEmpty()&&steps.size()+proposed.size()<=64){
                    for(auto step:proposed)steps.append(step);
                    why<<QString("已编排 %1 步定向事务，点击「编排」核对").arg(proposed.size());
                }
                updatePlan();
                if(backpressure)why<<"覆盖反压、保持与同拍替换";
                if(transfers)why<<"恢复完整的读写方向";
                if(names.contains("wait"))why<<"检查从设备是否支持等待";
                if(names.contains("err"))why<<"检查错误地址是否落在起始地址和传输范围内";
                if(names.contains("toggle")||names.contains("branch")||names.contains("line"))
                    why<<"组合边界数据与随机向量";
                bool repeated=pattern->currentData()=="mixed"&&values["count"]->value()>=256&&
                    (!transfers||access->currentData()=="both")&&(!backpressure||values["stall"]->value()>0);
                pattern->setCurrentIndex(pattern->findData("mixed"));
                if(repeated){
                    auto* count=values["count"];
                    count->setValue(qMin(count->maximum(),count->value()*2));
                    auto* seed=values["seed"];
                    seed->setValue(seed->value()==seed->maximum()?1:seed->value()+1);
                    why<<"已跑过混合场景，扩大样本并变更种子";
                }
                access->setCurrentIndex(0);
                for(auto key:{"count","stall","gap","burst"}){
                    auto* w=values[key];
                    if(w->isHidden())continue;
                    int minimum=QString(key)=="count"?256:QString(key)=="stall"?4:1;
                    w->setValue(qMax(w->value(),minimum));
                }
                strict->setChecked(true);
                pages->setCurrentIndex(0);
                state->setText(QString("补测草稿 · %1 项缺口。%2。核对后点击「生成并仿真」。")
                    .arg(gaps.size()).arg(why.isEmpty()?"恢复混合策略和足量事务":why.join("，")));
                log->setPlainText(gaps.join("\n"));log->show();
                kind="覆盖补测";
                return;
            }
            kind=action==ProtocolRuns::Action::Replay?"快照重放":"同种子复测";
            launch(true);
        });
    }
    void launch(bool simulate) {
        if(scanned!=rtl->text() || rm->text().isEmpty() || out->text().isEmpty()){
            error("请先识别 RTL，选择检查器并填写新目录。");return;
        }
        workspace=QDir::cleanPath(QFileInfo(out->text()).absoluteFilePath());
        folder=runs->next(workspace);
        if(folder.isEmpty()){error("请选择新的目录或已保存的协议工程，不覆盖其他目录。");return;}
        if(ProtocolRuns::digest(scanned)!=detection["rtl_sha256"].toString()){
            error("RTL 已变更，请重新识别接口。");return;
        }
        parentDir=workspace==runs->root()?runs->current():QString();
        QStringList args={"protocol",simulate?"run":"generate",scanned,rm->text(),folder,"--rtl-sha256",detection["rtl_sha256"].toString(),
            "--profile",selected,"--pattern",pattern->currentData().toString()};
        args<<designOptions()<<"--inputs-sha256"<<detection["input_sha256"].toString();
        if(!components.isEmpty())args<<"--interfaces"<<encoded(components);
        if(!steps.isEmpty())args<<"--steps"<<encoded(steps);
        if(planOnly)args<<"--plan-only";
        args<<"--checker-sha256"<<ProtocolRuns::digest(rm->text());
        if(!rvMode->isHidden())args<<"--rv-mode"<<rvMode->currentData().toString();
        if(!raw->isHidden()&&raw->isChecked())args<<"--require-raw";
        args<<"--reset"<<reset->currentData().toString();
        if(!access->isHidden())args<<"--access"<<access->currentData().toString();
        if(!baseAddress->isHidden())args<<"--base"<<baseAddress->text().trimmed();
        for(auto it=values.begin();it!=values.end();++it)
            if(!it.value()->isHidden())args<<"--"+it.key()<<QString::number(it.value()->value());
        if(!burstType->isHidden())args<<"--burst_kind"<<QString::number(burstType->currentIndex());
        QSet<QString> seen;
        for(int i=0;i<pins->rowCount();i++){
            auto role=pins->item(i,0)->text();
            auto pin=qobject_cast<QComboBox*>(pins->cellWidget(i,2))->currentData().toString();
            if(pin.isEmpty()||seen.contains(pin)){error(role+" 未绑定或与其他角色重复。");return;}
            seen.insert(pin);args<<"--map"<<role+"="+pin;
            if(auto* gate=qobject_cast<QComboBox*>(pins->cellWidget(i,3))){
                auto scope=gate->currentText().trimmed();
                if(scope!="默认条件")args<<"--check"<<role+"="+scope;
            }
        }
        if(simulate) {
            if(edition::uvs()){
                const auto compiler=QStandardPaths::findExecutable("uvs");
                if(compiler.isEmpty()){error("请先加载现场 UVS 环境，将 uvs 加入 PATH。");return;}
                args<<"--execute"<<"--uvs"<<compiler;
            }else{
                auto v=QStandardPaths::findExecutable("verilator"), c=QStandardPaths::findExecutable("verilator_coverage");
                if(v.isEmpty()||c.isEmpty()){error("仿真需要 Verilator 5.054 和同版本的 verilator_coverage。");return;}
                if(strict->isChecked()&&(QStandardPaths::findExecutable("iverilog").isEmpty()||
                                             QStandardPaths::findExecutable("vvp").isEmpty())){
                    error("严格验证需要 Icarus 的 iverilog 和 vvp 复核 X/Z。请检查 PATH。");return;
                }
                args<<"--execute"<<"--verilator"<<v<<"--coverage-tool"<<c;
            }
            if(strict->isChecked())args<<"--strict";
        }
        if(!simulate)kind="仅生成";
        else if(kind.isEmpty())kind="仿真";
        watchInputs();
        open->setEnabled(false);
        state->setText(simulate?"正在生成、编译、仿真和核验覆盖率…":"正在生成验证环境…");
        invoke(args,[this](const QJsonDocument&){finishRun();});
    }
    void finishRun(){
        open->setEnabled(true);
        auto currentKind=kind;kind.clear();
        if(!runs->record(workspace,folder,parentDir,currentKind,currentKind=="仅生成"?QJsonObject{}:timing)){
            error("运行记录无法核验，未发布通过结论。请查看结果目录。");return;
        }
        restoreWorkingFiles();
        pages->setTabEnabled(1,true);
        pages->setCurrentIndex(1);
        state->setText(runs->summary());
        state->hide();
        if(!watch->files().contains(rtl->text())||!watch->files().contains(rm->text())){
            runs->inputsChanged();state->setText("输入可能已变更，请核对历史版本。");state->show();
        }
    }
};
}
ProtocolDialog::ProtocolDialog(QWidget* p,const QString& rtl,const QString& project):QDialog(p) {
    new Wizard(this,running,rtl,project);
}
void ProtocolDialog::reject() {if(!running)QDialog::reject();}
void ProtocolDialog::closeEvent(QCloseEvent* e) {if(running)e->ignore();else QDialog::closeEvent(e);}
}
