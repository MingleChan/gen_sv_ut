#include "gui/simulation.hpp"
#include <QtWidgets>
#include <QStringDecoder>
#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

namespace svut::desktop {
namespace {
class Session final : public QDialog {
public:
    using QDialog::QDialog;
    QProcess process;
    bool stopping=false;
    void reject() override {
        if (process.state()==QProcess::NotRunning && !stopping) QDialog::reject();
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

void simulate(QWidget* owner,const QString& root,const QJsonObject& document,bool dirty) {
    Session dialog(owner);
    dialog.setWindowTitle("仿真与回归  ·  "+document["dut"]["module"].toString());
    dialog.resize(950,690);
    auto layout=new QVBoxLayout(&dialog);
    auto gui=document["gui"].toObject(), run=gui["run"].toObject();
    auto hint=new QLabel(dirty || gui["draft"].toBool()?
        "当前有编辑或草稿。仿真将使用磁盘上的 SV，若需应用修改请先回写。":
        "使用工程 sim 目录下的 Makefile。仅运行可信工程。");
    layout->addWidget(hint);
    auto setup=new QWidget;
    auto grid=new QGridLayout(setup);
    grid->setContentsMargins(0,0,0,0);
    layout->addWidget(setup);
    auto field=[&](int row,int col,QString title,QWidget* control,QString id) {
        grid->addWidget(new QLabel(title),row,col*2);
        control->setObjectName(id);
        grid->addWidget(control,row,col*2+1);
    };
    auto target=new QComboBox;
    target->addItems({"all","comp","sim","regress","report","gui","cov_gui"});
    field(0,0,"目标",target,"target");
    auto mode=new QComboBox;
    mode->addItems({"normal","fast","debug","coverage"});
    field(0,1,"模式",mode,"mode");
    auto jobs=new QSpinBox;
    jobs->setRange(1,64);
    field(0,2,"并发数",jobs,"jobs");
    auto tc=new QComboBox;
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
    tc->addItem("all");
    if (!run["case"].toString().isEmpty()) tc->setCurrentText(run["case"].toString());
    field(1,0,"用例",tc,"testcase");
    auto seed=new QLineEdit(run["seed"].toString());
    seed->setPlaceholderText("默认 123456");
    field(1,1,"种子",seed,"seed");
    auto count=new QLineEdit(run["txn_num"].toString());
    count->setPlaceholderText("默认 100");
    field(1,2,"事务数",count,"count");
    auto cases=new QLineEdit("all");
    field(2,0,"回归用例",cases,"cases");
    auto seeds=new QLineEdit("101 102 103 104 105");
    field(2,1,"回归种子",seeds,"seeds");
    auto wave=new QCheckBox("波形"), cov=new QCheckBox("覆盖率");
    cov->setChecked(true);
    grid->addWidget(wave,2,4);
    grid->addWidget(cov,2,5);
    auto update=[=]{
        const auto t=target->currentText();
        const bool reg=t=="regress", single=t=="all" || t=="sim" || t=="gui" || t=="cov_gui";
        for (QWidget* widget : QList<QWidget*>{cases,seeds,jobs,wave,cov}) widget->setEnabled(reg);
        tc->setEnabled(single);
        seed->setEnabled(single);
        count->setEnabled(t=="sim" || t=="all" || reg);
        mode->setEnabled(t=="comp" || reg || t=="sim" || t=="all");
    };
    QObject::connect(target,&QComboBox::currentTextChanged,&dialog,update);
    update();
    auto output=new QPlainTextEdit;
    output->setObjectName("console");
    output->setReadOnly(true);
    output->setMaximumBlockCount(5000);
    output->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    layout->addWidget(output,1);
    auto state=new QLabel("就绪");
    state->setObjectName("runStatus");
    state->setTextFormat(Qt::PlainText);
    layout->addWidget(state);
    auto bar=new QHBoxLayout;
    layout->addLayout(bar);
    const auto sim=root+"/sim";
    const auto html=sim+"/log/report.html";
    auto folder=new QPushButton("日志目录"), page=new QPushButton("打开报告");
    page->setEnabled(QFileInfo::exists(html));
    bar->addWidget(folder);
    bar->addWidget(page);
    bar->addStretch();
    auto start=new QPushButton("执行"), cancel=new QPushButton("停止");
    start->setObjectName("start");
    cancel->setObjectName("cancel");
    cancel->setEnabled(false);
    bar->addWidget(start);
    bar->addWidget(cancel);
    QObject::connect(folder,&QPushButton::clicked,&dialog,[=]{QDesktopServices::openUrl(QUrl::fromLocalFile(sim+"/log"));});
    QObject::connect(page,&QPushButton::clicked,&dialog,[=]{QDesktopServices::openUrl(QUrl::fromLocalFile(html));});
    auto& proc=dialog.process;
    proc.setWorkingDirectory(sim);
    proc.setProcessEnvironment(environment());
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.setStandardInputFile(QProcess::nullDevice());
#ifdef Q_OS_UNIX
    proc.setChildProcessModifier([]{if (::setpgid(0,0)!=0) ::_exit(126);});
#endif
    QStringDecoder decoder(QStringDecoder::Utf8);
    auto drain=[&]{
        const auto bytes=proc.readAllStandardOutput();
        if (bytes.isEmpty()) return;
        output->moveCursor(QTextCursor::End);
        output->insertPlainText(decoder.decode(bytes));
    };
    auto finish=[&](QString text){
        dialog.stopping=false;
        state->setText(text);
        setup->setEnabled(true);
        start->setEnabled(true);
        cancel->setEnabled(false);
        page->setEnabled(QFileInfo::exists(html));
    };
    QObject::connect(&proc,&QProcess::readyReadStandardOutput,&dialog,drain);
    QObject::connect(&proc,&QProcess::errorOccurred,&dialog,[&](QProcess::ProcessError error){
        if (error==QProcess::FailedToStart) finish("无法启动 make    "+proc.errorString());
    });
    QObject::connect(&proc,&QProcess::finished,&dialog,[&](int rc,QProcess::ExitStatus how){
        drain();
        if (dialog.stopping) return;
        if (how==QProcess::CrashExit) finish("进程异常结束");
        else finish(rc==0?QString("执行完成"):QString("执行失败    返回码 %1").arg(rc));
    });
    QObject::connect(&proc,&QProcess::started,&dialog,[&]{cancel->setEnabled(true);});
    QObject::connect(cancel,&QPushButton::clicked,&dialog,[&]{
        const auto id=proc.processId();
        if (id<=0) return;
        dialog.stopping=true;
        cancel->setEnabled(false);
        state->setText("正在停止进程组…");
#ifdef Q_OS_UNIX
        ::kill(-id,SIGTERM);
#else
        QProcess::startDetached("taskkill",{"/T","/F","/PID",QString::number(id)});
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
        if (proc.state()!=QProcess::NotRunning || dialog.stopping) return;
        const auto t=target->currentText();
        QStringList args{t,"MODE="+mode->currentText()};
        auto append=[&](QString key,QString value,QString pattern,bool optional=false){
            value=value.simplified();
            if (optional && value.isEmpty()) return true;
            if (!QRegularExpression(QRegularExpression::anchoredPattern(pattern)).match(value).hasMatch()) {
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
        decoder.resetState();
        setup->setEnabled(false);
        start->setEnabled(false);
        state->setText("运行中    make "+t);
        output->appendPlainText("$ make "+args.join(" ")+"\n");
        proc.start("make",args);
    });
    dialog.exec();
}
} // namespace svut::desktop
