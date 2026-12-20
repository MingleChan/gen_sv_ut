#include "gui/diagnostics.hpp"
#include "gui/studio.hpp"
#include "sim/sim.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <QtConcurrentRun>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <tlhelp32.h>
#endif
#include <QtWidgets>
#include <QStringDecoder>
#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

namespace svut::desktop {
namespace {
// Stylesheet drop-downs can lose their native indicator on X11.
class Choice final : public QComboBox {
    void paintEvent(QPaintEvent* event) override {
        QComboBox::paintEvent(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(palette().color(QPalette::Text),1.5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        const int x=width()-14,y=height()/2;
        painter.drawPolyline(QPolygon{{x-4,y-2},{x,y+2},{x+4,y-2}});
    }
};

// Compare only editable values, like workbench reconciliation. Never probe
// files or predict a cache hit while the user is choosing a target.
bool sameRows(const QJsonArray& current,const QJsonArray& snapshot) {
    if (current.size()!=snapshot.size()) return false;
    for (qsizetype i=0;i<current.size();++i) {
        if (current[i]==snapshot[i]) continue;
        auto a=current[i].toObject(), b=snapshot[i].toObject();
        a.remove("meta");
        b.remove("meta");
        if (a!=b) return false;
    }
    return true;
}

QString diskNotice(const QJsonObject& gui,const QJsonObject& meta,bool dirty,bool stale) {
    const bool draft=gui["draft"].toBool();
    QStringList parts;
    if (stale) parts<<"读取当前磁盘 SV，外部变化待核对";
    else if (dirty || draft) parts<<"读取回写前的磁盘 SV";
    else parts<<"读取当前磁盘 SV，已同步"<<"以下参数仅用于本次运行";
    if (draft && dirty) parts<<"已保存草稿和未保存的编辑均未回写";
    else if (draft) parts<<"已保存草稿未回写";
    else if (dirty) parts<<"未保存的编辑不参与 SV 编译";
    if (dirty || draft) {
        const auto proto=meta["proto_snapshot"].toObject();
        const auto unknown=meta["proto_unparsed"].toObject();
        QStringList changed,unverified;
        auto compare=[&](QString title,QJsonValue value,QJsonValue base,bool unparsed){
            if (unparsed || base.isUndefined() || value.type()!=base.type()) unverified<<title;
            else if (value.isArray() ? !sameRows(value.toArray(),base.toArray()) : value!=base)
                changed<<title;
        };
        compare("采样",gui["in_cond"],proto["in_cond"],unknown["in_cond"].toBool());
        compare("指令",gui["instrs"],proto["instrs"],unknown["instrs"].toBool());
        compare("激励",gui["stim"],meta["stim_snapshot"],meta["stim_unparsed"].toBool());
        compare("用例与 RM",gui["cases"],meta["cases_snapshot"],false);
        if (!changed.isEmpty()) parts<<"与载入时磁盘 SV 的差异  "+changed.join("、");
        if (!unverified.isEmpty()) parts<<"待核对  "+unverified.join("、");
        else if (changed.isEmpty()) parts<<"与载入时 SV 配置无差异";
    }
    return parts.join("  ·  ")+"。仅运行可信工程。";
}

QString buildNotice(const QString& target,const QString& mode) {
    if (target=="regress")
        return "运行时判定  ·  由工程的 make regress 规则决定编译或复用。默认先执行 comp，仅 fast 关闭波形和覆盖率且无 DPI 源文件时才检查缓存。";
    if (target!="sim" && target!="all") return {};
    if (mode=="normal")
        return "运行时判定  ·  默认工程仅在本次会话的编译输入和产物均匹配时复用，否则先编译。自定义规则或无法核验时交给 make all。";
    if (mode=="fast")
        return "运行时判定  ·  由 make all 的编译规则决定。默认工程满足快速缓存条件且核验匹配时复用，否则先编译。";
    return "运行时判定  ·  由 make all 的编译规则决定。默认工程为调试或覆盖率重新编译，不复用普通模式产物。";
}

struct Build {
    std::string inputs, binary;
    std::string key() const {
        return inputs.empty() || binary.empty() ? std::string{} : inputs+binary;
    }
};

// Only infer the command for the exact bundled normal-mode recipe. Any
// custom rules or untracked compile switches must go back through make all.
Build inspectBuild(const QString& root) try {
    using namespace svut::sim;
    const auto dir=root+"/sim/";
    QFile state(root+"/.ut-state.json"), make(dir+"Makefile");
    if (!state.open(QIODevice::ReadOnly) || !make.open(QIODevice::ReadOnly)) return {};
    const auto metadata=QJsonDocument::fromJson(state.readAll());
    const auto name=metadata["dut"]["module"].toString().toStdString();
    const auto recipe=make.readAll().toStdString();
    if (name.empty() || recipe!=builtin_makefile(name) ||
        metadata["files"]["sim/Makefile"].toString().toStdString()!=sha256(recipe) ||
        QFileInfo::exists(dir+"GNUmakefile")) return {};
#ifndef Q_OS_WIN
    if (QFileInfo::exists(dir+"makefile")) return {};
#endif
    const auto cwd=sv::path_from_utf8(dir.toStdString());
    const auto key=fingerprint(cwd,{"uvs","-filelist","../rtl/rtl.f","-filelist","../tb/tb.f"});
    if (key.empty()) return {};
    return {key,executable_id(cwd/"uvsim")};
} catch (const std::exception&) { return {}; }

class Session final : public QDialog {
public:
    using QDialog::QDialog;
    QProcess process;
    QFutureWatcher<Build>* checking=nullptr;
    bool stopping=false;
    qint64 group=0;
#ifdef Q_OS_WIN
    HANDLE job=nullptr;
    // Start make suspended. Even a very short-lived parent must not have
    // time to spawn an untracked simulator before assignment to the job.
    bool attach() {
        job=CreateJobObjectW(nullptr,nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION options{};
        options.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job || !SetInformationJobObject(job,JobObjectExtendedLimitInformation,&options,sizeof(options)))
            return false;
        HANDLE leader=OpenProcess(PROCESS_SET_QUOTA|PROCESS_TERMINATE,FALSE,DWORD(group));
        if (!leader) return false;
        const bool assigned=AssignProcessToJobObject(job,leader);
        CloseHandle(leader);
        if (!assigned) return false;
        HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
        if (snapshot==INVALID_HANDLE_VALUE) return false;
        THREADENTRY32 entry{};
        entry.dwSize=sizeof(entry);
        bool resumed=false;
        for (BOOL ok=Thread32First(snapshot,&entry);ok;ok=Thread32Next(snapshot,&entry)) {
            if (entry.th32OwnerProcessID!=DWORD(group)) continue;
            if (HANDLE thread=OpenThread(THREAD_SUSPEND_RESUME,FALSE,entry.th32ThreadID)) {
                resumed=ResumeThread(thread)!=DWORD(-1);
                CloseHandle(thread);
            }
            break;
        }
        CloseHandle(snapshot);
        return resumed;
    }
    void release(bool viewer) {
        if (!job) return;
        if (viewer) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION options{};
            SetInformationJobObject(job,JobObjectExtendedLimitInformation,&options,sizeof(options));
        }
        CloseHandle(job);
        job=nullptr;
    }
#endif
    ~Session() override {
        process.disconnect(this);
#ifdef Q_OS_WIN
        release(false);
#else
        if (group>0) ::kill(-group,SIGKILL);
#endif
        if (process.state()!=QProcess::NotRunning) {
            process.kill();
            process.waitForFinished(2000);
        }
    }
    void reject() override {
        if (!checking && process.state()==QProcess::NotRunning && !stopping) QDialog::reject();
    }
};

QProcessEnvironment environment() {
    auto env=QProcessEnvironment::systemEnvironment();
    auto bin=QCoreApplication::applicationDirPath();
    env.insert("SVUT",bin+"/gen_sv_ut"
#ifdef Q_OS_WIN
        ".exe"
#endif
    );
    // Only strip the workbench's own private Qt paths. Keep the user's EDA
    // search paths and license variables, even when launched from a terminal.
    for (auto key : {"LD_LIBRARY_PATH","QT_PLUGIN_PATH","QT_QPA_PLATFORM_PLUGIN_PATH"}) {
        if (!env.contains(key)) continue;
        auto paths=env.value(key).split(QDir::listSeparator());
        for (const auto& own : {bin,bin+"/../lib",bin+"/../plugins",bin+"/platforms"})
            paths.removeAll(QDir::cleanPath(own));
        if (paths.empty()) env.remove(key);
        else env.insert(key,paths.join(QDir::listSeparator()));
    }
    return env;
}
}

Jump simulate(QWidget* owner,const QString& root,const QJsonObject& document,bool dirty,
              std::shared_ptr<RunRecord> previous,bool stale,bool failuresOnly) {
    Session dialog(owner);
    dialog.setObjectName("activity");
    if (!previous) previous=std::make_shared<RunRecord>();
    auto& last=*previous;
    Jump jump;
    dialog.setWindowTitle("仿真与回归  ·  "+document["dut"]["module"].toString());
    sizeForScreen(dialog,1120,738);
    if (!owner) {
        QListWidget nav;
        styleStudio(&dialog,&nav,false,14);
    }
    auto layout=new QVBoxLayout(&dialog);
    layout->setContentsMargins(20,18,20,16);
    layout->setSpacing(12);
    auto gui=document["gui"].toObject(), run=gui["run"].toObject();
    const bool pending=dirty || stale || gui["draft"].toBool();
    auto header=new QHBoxLayout;
    header->setSpacing(12);
    auto title=new QLabel("仿真与回归");
    title->setObjectName("heading");
    auto tag=new QLabel("磁盘 SV");
    tag->setObjectName("count");
    header->addWidget(title);
    header->addWidget(tag);
    auto module=new QLabel(document["dut"]["module"].toString());
    module->setObjectName("summary");
    module->setTextFormat(Qt::PlainText);
    module->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    header->addWidget(module,1);
    auto state=new QLabel(last.state.isEmpty()?"就绪":"上次运行    "+last.state);
    state->setObjectName("runStatus");
    state->setTextFormat(Qt::PlainText);
    state->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
    state->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    header->addWidget(state,2);
    layout->addLayout(header);
    auto notice=new QHBoxLayout;
    auto hint=new QLabel(pending?
        "编辑、草稿或外部变化尚未核对。仿真使用磁盘上的 SV。仅运行可信工程。":
        "使用磁盘上的 SV 和 sim/Makefile。以下参数只用于本次运行，请仅运行可信工程。");
    hint->setObjectName(pending?"pending":"summary");
    hint->setWordWrap(true);
    auto messages=new QVBoxLayout;
    messages->setSpacing(3);
    messages->addWidget(hint);
    auto rule=new QLabel;
    rule->setObjectName("summary");
    rule->setAccessibleName("编译与复用规则");
    rule->setWordWrap(true);
    messages->addWidget(rule);
    notice->addLayout(messages,1);
    auto preview=new QPushButton("预览回写");
    preview->setObjectName("previewRun");
    preview->setVisible(pending && owner);
    notice->addWidget(preview);
    layout->addLayout(notice);
    auto center=new QHBoxLayout;
    center->setSpacing(18);
    layout->addLayout(center,1);
    auto rail=new QScrollArea;
    rail->setWidgetResizable(true);
    rail->setFixedWidth(244);
    auto setup=new QFrame;
    setup->setObjectName("settings");
    auto settings=new QVBoxLayout(setup);
    settings->setContentsMargins(14,14,14,14);
    settings->setSpacing(7);
    auto label=new QLabel("运行设置");
    label->setObjectName("module");
    settings->addWidget(label);
    rail->setWidget(setup);
    center->addWidget(rail);
    auto output=new Diagnostics(root,last);
    center->addWidget(output,1);
    auto field=[&](QString title,QWidget* control,QString id) {
        auto text=new QLabel(title);
        text->setObjectName("summary");
        text->setBuddy(control);
        control->setObjectName(id);
        control->setAccessibleName(title);
        control->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        settings->addWidget(text);
        settings->addWidget(control);
        return text;
    };
    auto target=new Choice;
    target->addItems({"all","comp","sim","regress","report","gui","cov_gui"});
    field("目标",target,"target");
    auto mode=new Choice;
    mode->addItems({"normal","fast","debug","coverage"});
    auto modeTitle=field("模式",mode,"mode");
    auto jobs=new QSpinBox;
    jobs->setButtonSymbols(QAbstractSpinBox::PlusMinus);
    jobs->setRange(1,64);
    auto jobsTitle=field("并发数",jobs,"jobs");
    auto tc=new Choice;
    tc->setEditable(true);
    for (QJsonValue name : document["sync_meta"]["builtin_cases"].toArray()) tc->addItem(name.toString());
    for (QJsonValue item : gui["cases"].toArray()) {
        auto name=item["name"].toString();
        if (item["meta"]["origin"]!="external") {
            name=name.toLower();
            if (!name.startsWith("tc_")) name.prepend("tc_");
        }
        tc->addItem(name);
    }
    QSet<QString> availableCases;
    for (int i=0;i<tc->count();++i) availableCases.insert(tc->itemText(i));
    availableCases.remove("all");
    tc->addItem("all");
    if (!run["case"].toString().isEmpty()) tc->setCurrentText(run["case"].toString());
    auto caseTitle=field("用例",tc,"testcase");
    auto seed=new QLineEdit(run["seed"].toString());
    seed->setPlaceholderText("默认 123456");
    auto seedTitle=field("种子",seed,"seed");
    auto count=new QLineEdit(run["txn_num"].toString());
    count->setPlaceholderText("默认 100");
    auto countTitle=field("事务数",count,"count");
    auto cases=new QLineEdit("all");
    auto casesTitle=field("回归用例    空格分隔",cases,"cases");
    auto seeds=new QLineEdit("101 102 103 104 105");
    auto seedsTitle=field("回归种子",seeds,"seeds");
    auto wave=new QCheckBox("波形"), cov=new QCheckBox("覆盖率");
    cov->setChecked(true);
    auto checks=new QHBoxLayout;
    checks->addWidget(wave);
    checks->addWidget(cov);
    settings->addLayout(checks);
    settings->addStretch();
    const auto noticeText=hint->text();
    const auto versionText=diskNotice(gui,document["sync_meta"].toObject(),dirty,stale);
    auto updateNotice=[=]{
        const auto policy=buildNotice(target->currentText(),mode->currentText());
        hint->setText(policy.isEmpty()?noticeText:versionText);
        rule->setText(policy);
        rule->setVisible(!policy.isEmpty());
    };
    auto update=[=]{
        const auto t=target->currentText();
        updateNotice();
        const bool reg=t=="regress", single=t=="all" || t=="sim" || t=="gui" || t=="cov_gui";
        auto show=[](bool enabled,QList<QWidget*> widgets){
            for (auto w:widgets) { w->setEnabled(enabled); w->setVisible(enabled); }
        };
        show(reg,{cases,seeds,jobs,wave,cov,casesTitle,seedsTitle,jobsTitle});
        show(single,{tc,seed,caseTitle,seedTitle});
        show(t=="sim" || t=="all" || reg,{count,countTitle});
        show(t=="comp" || reg || t=="sim" || t=="all",{mode,modeTitle});
    };
    QObject::connect(target,&QComboBox::currentTextChanged,&dialog,update);
    QObject::connect(mode,&QComboBox::currentTextChanged,&dialog,updateNotice);
    update();
    auto bar=new QHBoxLayout;
    layout->addLayout(bar);
    const auto sim=root+"/sim";
    const auto html=sim+"/log/report.html";
    auto button=[&](QString text,QString id){
        auto b=new QPushButton(text);
        b->setObjectName(id);
        b->setAutoDefault(false);
        bar->addWidget(b);
        return b;
    };
    auto folder=button("日志目录","folder"), page=button("打开报告","report");
    page->setEnabled(QFileInfo::exists(html));
    auto rm=button("用例与 RM","runCase"), timing=button("查看协议时序","runTiming");
    auto waveform=button("查看波形","waveform");
    bar->addStretch();
    auto ack=new QCheckBox("确认用磁盘 SV");
    ack->setObjectName("ackDisk");
    ack->setVisible(pending);
    bar->addWidget(ack);
    auto cancel=button("停止","cancel"),start=button("▷  执行","start");
    cancel->setEnabled(false);
    start->setEnabled(!pending);
    QObject::connect(ack,&QCheckBox::toggled,start,&QPushButton::setEnabled);
    QObject::connect(ack,&QCheckBox::toggled,output,&Diagnostics::allowReplay);
    QObject::connect(folder,&QPushButton::clicked,&dialog,[=]{QDesktopServices::openUrl(QUrl::fromLocalFile(sim+"/log"));});
    QObject::connect(page,&QPushButton::clicked,&dialog,[=]{QDesktopServices::openUrl(QUrl::fromLocalFile(html));});
    auto navigate=[&](Jump::Target where){
        jump={where,output->testcase(),output->failureContext()};
        dialog.reject();
    };
    auto links=[&](bool enabled){
        preview->setEnabled(enabled);
        rm->setEnabled(enabled && owner && !last.command.isEmpty());
        timing->setEnabled(rm->isEnabled());
        waveform->setEnabled(enabled && !last.command.isEmpty());
        ack->setEnabled(enabled);
        output->allowReplay(enabled && (!pending || ack->isChecked()));
    };
    links(true);
    QObject::connect(preview,&QPushButton::clicked,&dialog,[&]{navigate(Jump::Preview);});
    QObject::connect(rm,&QPushButton::clicked,&dialog,[&]{navigate(Jump::Case);});
    QObject::connect(timing,&QPushButton::clicked,&dialog,[&]{navigate(Jump::Timing);});
    QObject::connect(waveform,&QPushButton::clicked,&dialog,[&]{
        if (output->testcase().isEmpty()) {
            state->setText("请先选择用例和种子");
            return;
        }
        target->setCurrentText("gui");
        tc->setCurrentText(output->testcase());
        seed->setText(output->seed());
        start->click();
    });
    auto& proc=dialog.process;
    proc.setWorkingDirectory(sim);
    proc.setProcessEnvironment(environment());
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.setStandardInputFile(QProcess::nullDevice());
#ifdef Q_OS_UNIX
    proc.setChildProcessModifier([]{if (::setpgid(0,0)!=0) ::_exit(126);});
#else
    proc.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args){
        args->flags|=CREATE_SUSPENDED;
    });
#endif
    QStringDecoder decoder(QStringDecoder::Utf8);
    auto drain=[&]{output->feed(decoder.decode(proc.readAllStandardOutput()));};
    auto highlightStatus=[state](bool failed){
        state->setProperty("problem",failed);
        state->style()->unpolish(state);
        state->style()->polish(state);
    };
    Build compiling;
    QStringList afterCompile;
    struct ReplayQueue {
        QList<RunPair> pairs;
        int started=0, problems=0, skipped=0;
    } replay;
    std::function<void()> runNext;
    auto finish=[&](QString text,bool completed=false){
        compiling={};
        afterCompile.clear();
        if (text!="执行完成") last.normalBuild.clear();
        dialog.stopping=false;
        dialog.group=0;
#ifdef Q_OS_WIN
        dialog.release((target->currentText()=="gui" || target->currentText()=="cov_gui") && text=="执行完成");
#endif
        last.history.prepend(QDateTime::currentDateTime().toString("MM-dd  HH:mm:ss")+"    "+text+
            "    "+last.command+"\n\n"+last.tail.right(128*1024));
        if (last.history.size()>8) last.history.removeLast();
        if (!replay.pairs.empty()) {
            if (completed) {
                if (text!="执行完成") ++replay.problems;
                if (replay.started<replay.pairs.size()) return runNext();
                text=QString("调试 %1 项    异常 %2    跳过 %3")
                    .arg(replay.started).arg(replay.problems).arg(replay.skipped);
                last.failed=replay.problems>0 || replay.skipped>0;
            }
            replay={}; // Stop, launch error and crash also discard the remaining pairs.
        }
        last.state=text;
        highlightStatus(last.failed || text.contains("失败") || text.startsWith("进程异常") || text.contains("无法"));
        state->setText(text);
        state->setToolTip(text.toHtmlEscaped());
        setup->setEnabled(true);
        links(true);
        start->setEnabled(!pending || ack->isChecked());
        cancel->setEnabled(false);
        page->setEnabled(QFileInfo::exists(html));
    };
    auto check=[&](auto done){
        auto watch=new QFutureWatcher<Build>(&dialog);
        dialog.checking=watch;
        cancel->setEnabled(true);
        state->setText("正在核对编译输入和产物…");
        QObject::connect(watch,&QFutureWatcher<Build>::finished,&dialog,[&,watch,done]{
            watch->deleteLater();
            if (dialog.checking!=watch) return;
            dialog.checking=nullptr;
            cancel->setEnabled(false);
            done(watch->result());
        });
        watch->setFuture(QtConcurrent::run(inspectBuild,root));
    };
    auto launch=[&](const QStringList& args,QString note=QString()){
        // The displayed command must match the actual target, including
        // fallback to all. Never pass the display string through a shell.
        auto display=args;
        for (auto& arg:display) if (arg.contains(' ')) {
            arg.insert(arg.indexOf('=')+1,'"');
            arg+='"';
        }
        const auto cmd="make "+display.join(" ");
        if (last.command.isEmpty()) {
            last.command=cmd;
            output->begin();
        } else {
            last.command+=" && "+cmd;
            output->feed("$ "+cmd+"\n");
        }
        if (!note.isEmpty()) output->feed(note+"\n");
        decoder.resetState();
        state->setText(replay.pairs.empty() ? "运行中    make "+args.first() :
                       QString("正在调试    %1 / %2").arg(replay.started).arg(replay.pairs.size()));
        proc.start("make",args);
    };
    runNext=[&]{
        const auto pair=replay.pairs.at(replay.started++);
        auto history=std::move(last.history);
        auto original=std::move(last.regression);
        last={};
        last.history=std::move(history);
        last.regression=std::move(original);
        last.testcase=pair.first;
        last.seed=pair.second;
        last.replayDir="replay-"+QUuid::createUuid().toString(QUuid::WithoutBraces);
        last.regression.debugDirs.insert(pair,last.replayDir);
        target->setCurrentText("all");
        mode->setCurrentText("debug");
        tc->setCurrentText(pair.first);
        seed->setText(pair.second);
        count->setText(last.regression.transactions);
        QStringList args{"all","MODE=debug","TC="+pair.first,"SEED="+pair.second,
                         "WAVE=1","COV=0","LOG_DIR=log/"+last.replayDir,"WAVE_DIR=wave/"+last.replayDir};
        if (!last.regression.transactions.isEmpty()) args<<"TXN_NUM="+last.regression.transactions;
        cancel->setEnabled(false);
        launch(args,QString("调试 %1 / %2    %3    SEED=%4")
               .arg(replay.started).arg(replay.pairs.size()).arg(pair.first,pair.second));
    };
    auto enqueue=[&](bool selected){
        if (!start->isEnabled() || !last.regression.requested || (selected && !output->hasSelection())) return;
        // Pairs come only from the strict result parser. Never use the editable
        // combo's current text as proof that an old case still exists.
        const auto candidates=selected ? QList<RunPair>{{output->testcase(),output->seed()}} : last.regression.retries;
        for (const auto& pair:candidates) {
            if (availableCases.contains(pair.first)) replay.pairs.append(pair);
            else ++replay.skipped;
        }
        if (replay.pairs.empty()) {
            highlightStatus(true);
            state->setText(QString("用例已失效    跳过 %1 项").arg(replay.skipped));
            state->setToolTip(state->text());
            replay={};
            return;
        }
        links(false);
        setup->setEnabled(false);
        start->setEnabled(false);
        highlightStatus(false);
        runNext();
    };
    QObject::connect(output->debugSelected,&QPushButton::clicked,&dialog,[&]{enqueue(true);});
    QObject::connect(output->retryFailed,&QPushButton::clicked,&dialog,[&]{enqueue(false);});
    QObject::connect(&proc,&QProcess::readyReadStandardOutput,&dialog,drain);
    QObject::connect(&proc,&QProcess::errorOccurred,&dialog,[&](QProcess::ProcessError error){
        if (error==QProcess::FailedToStart) {
            output->finish();
            finish("无法启动 make    "+proc.errorString());
        }
    });
    QObject::connect(&proc,&QProcess::finished,&dialog,[&](int rc,QProcess::ExitStatus how){
        drain();
        if (!dialog.stopping && how==QProcess::NormalExit && !rc && !compiling.inputs.empty()) {
            dialog.group=0;
#ifdef Q_OS_WIN
            dialog.release(false);
#endif
            output->feed("\n");
            if (!last.failed) {
                check([&](const Build& built) {
                    if (built.inputs!=compiling.inputs || built.binary.empty() || built.binary==compiling.binary) {
                        output->feed("编译期间输入发生变化，或未生成新的可执行文件。请核对后重新编译。\n");
                        output->finish();
                        return finish("编译核验失败");
                    }
                    compiling={};
                    last.normalBuild=built.key();
                    if (!afterCompile.isEmpty()) return launch(afterCompile);
                    output->finish();
                    finish("执行完成");
                });
                return;
            }
        }
        output->finish();
        if (dialog.stopping) return;
        if (how==QProcess::CrashExit) {
#ifdef Q_OS_UNIX
            if (dialog.group>0) ::kill(-dialog.group,SIGKILL);
#endif
            finish("进程异常结束");
        } else if (rc!=0) finish(QString("执行失败    返回码 %1").arg(rc),true);
        else if (last.failed) finish("执行完成    日志含未通过项",true);
        else finish("执行完成",true);
    });
    QObject::connect(&proc,&QProcess::started,&dialog,[&]{
        dialog.group=proc.processId();
#ifdef Q_OS_WIN
        if (!dialog.attach()) {
            proc.kill();
            output->feed("无法建立 Windows 进程组，已拒绝运行。\n");
            return;
        }
#endif
        cancel->setEnabled(true);
    });
    QObject::connect(cancel,&QPushButton::clicked,&dialog,[&]{
        if (dialog.checking) {
            // The worker owns only a path. Its eventual result must never
            // start make after a cancellation, even if another run has begun.
            dialog.checking=nullptr;
            if (last.command.isEmpty()) output->begin();
            output->finish();
            return finish("已停止");
        }
        const auto id=dialog.group;
        if (id<=0) return;
        dialog.stopping=true;
        cancel->setEnabled(false);
        state->setText("正在停止进程组…");
#ifdef Q_OS_UNIX
        ::kill(-id,SIGTERM);
#else
        TerminateJobObject(dialog.job,1);
#endif
        QTimer::singleShot(1200,&dialog,[&,id]{
#ifdef Q_OS_UNIX
            // The make leader may exit before an unresponsive simulator.
            ::kill(-id,SIGKILL);
#else
            if (proc.processId()==id) proc.kill();
#endif
            if (proc.state()==QProcess::NotRunning) finish("已停止");
            else QObject::connect(&proc,&QProcess::finished,&dialog,[&]{finish("已停止");},Qt::SingleShotConnection);
        });
    });
    QObject::connect(start,&QPushButton::clicked,&dialog,[&]{
        if (dialog.checking || proc.state()!=QProcess::NotRunning || dialog.stopping) return;
        const auto t=target->currentText();
        QStringList args{t,"MODE="+mode->currentText()};
        auto append=[&](QString key,QString value,QString pattern,bool optional=false){
            value=value.simplified();
            if (optional && value.isEmpty()) return true;
            if (!QRegularExpression(QRegularExpression::anchoredPattern(pattern)).match(value).hasMatch()) {
                highlightStatus(true);
                state->setText("参数无效    "+key);
                return false;
            }
            args<<key+"="+value;
            return true;
        };
        const QString name="[A-Za-z_][A-Za-z0-9_]*";
        if (tc->isEnabled() && (!append("TC",tc->currentText(),name) ||
            !append("SEED",seed->text(),"[0-9]+",true))) return;
        if (count->isEnabled() && !append("TXN_NUM",count->text(),"[1-9][0-9]*",true)) return;
        if (t=="regress") {
            if (!append("REGRESS_TCS",cases->text(),name+"( "+name+")*") ||
                !append("REGRESS_SEEDS",seeds->text(),"[0-9]+( [0-9]+)*")) return;
            args<<"REGRESS_JOBS="+QString::number(jobs->value())
                <<"REGRESS_WAVE="+QString::number(wave->isChecked())
                <<"REGRESS_COV="+QString::number(cov->isChecked());
        }
        auto history=std::move(last.history);
        auto proof=std::move(last.normalBuild);
        RegressionRecord original;
        QString waveDir;
        if (t=="gui" && last.regression.requested) {
            original=std::move(last.regression);
            waveDir=original.debugDirs.value({tc->currentText().simplified(),seed->text().simplified()});
            if (!waveDir.isEmpty()) args<<"WAVE_DIR=wave/"+waveDir;
        }
        last={};
        if (t=="regress") {
            last.regression.requested=true;
            last.regression.transactions=count->text().simplified();
        } else if (original.requested) {
            last.regression=std::move(original);
            last.replayDir=waveDir;
        }
        last.history=std::move(history);
        if (tc->isEnabled()) {
            last.testcase=tc->currentText().simplified();
            last.seed=seed->text().simplified();
        }
        links(false);
        setup->setEnabled(false);
        start->setEnabled(false);
        highlightStatus(false);
        if (t!="all" && t!="sim" && t!="comp") return launch(args);

        // Fast mode always goes through the native compiler cache. Wave and
        // coverage builds also require databases we cannot certify here.
        const auto fallback=[&,args,t]{
            auto command=args;
            if (t=="sim") command[0]="all";
            launch(command,t=="sim" ? "先由 make all 核对编译产物。" : "");
        };
        if (mode->currentText()!="normal") return fallback();
        const auto env=proc.processEnvironment();
        for (auto var : {"MAKEFLAGS","MFLAGS","GNUMAKEFLAGS","MAKEFILES","WAVE","COV","DEFINES"})
            if (!env.value(var).isEmpty()) return fallback();

        check([&,args,t,proof=std::move(proof),fallback](const Build& current) {
            if (current.inputs.empty()) return fallback();
            auto next=args;
            if (t!="comp") {
                next[0]="sim";
                if (!proof.empty() && proof==current.key()) {
                    last.normalBuild=proof;
                    return launch(next,"已核对本次会话的编译输入和可执行文件，直接仿真。");
                }
                afterCompile=next;
            }
            compiling=current;
            next[0]="comp";
            launch(next,t=="sim" ? "未找到匹配的编译产物，先编译再仿真。" : "");
        });
    });
    output->restoreSelection(failuresOnly);
    dialog.exec();
    output->rememberSelection();
    return jump;
}
} // namespace svut::desktop
