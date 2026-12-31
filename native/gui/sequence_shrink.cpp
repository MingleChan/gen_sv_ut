#include "gui/sequence_shrink.hpp"
#include "gui/ev03_regression_panel.hpp"
#include "gui/trust_hud.hpp"
#include "core/scenario_shrink.hpp"
#include "core/project_ir.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <QtWidgets>
#include <QProcess>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <algorithm>
#include <utility>
#include <stdexcept>

namespace svut::desktop {
namespace {
using J=nlohmann::json;
constexpr qint64 reportLimit=32*1024*1024;
QString txt(const std::string& s){return QString::fromStdString(s);}
[[noreturn]] void bad(const QString& why){throw std::runtime_error(why.toStdString());}
std::filesystem::path path(const QString& s){return sv::path_from_utf8(s.toUtf8().toStdString());}
QByteArray read(const QString& p,qint64 limit){
    QFileInfo info(p);if(!info.isFile()||info.isSymLink()||info.size()<0||info.size()>limit)
        bad("文件不存在、不是普通文件或超限："+p);
    QFile f(p);
    if(!f.open(QIODevice::ReadOnly))bad("不能读取："+p);
    auto bytes=f.read(limit+1);
    if(bytes.size()>limit||f.error()!=QFileDevice::NoError)bad("文件读取失败："+p);
    return bytes;
}
J parse(const QByteArray& bytes,const QString& label){
    return ir::parse(std::string_view(bytes.constData(),std::size_t(bytes.size())),label.toStdString());
}
QString canonicalDirectory(const QString& p){
    const QFileInfo info(p);
    if(!info.isDir()||info.isSymLink()||info.canonicalFilePath().isEmpty())bad("请选择真实存在的目录："+p);
    return info.canonicalFilePath();
}
QString canonicalFile(const QString& p,bool executable=false){
    const QFileInfo info(p);
    if(!info.isFile()||info.isSymLink()||info.canonicalFilePath().isEmpty()||(executable&&!info.isExecutable()))
        bad("无效"+QString(executable?"可执行":"")+"文件："+p);
    return info.canonicalFilePath();
}
bool inside(const QString& candidate,const QString& root){
    const auto relative=QDir(root).relativeFilePath(candidate);
    return relative=="."||(!relative.startsWith("../")&&relative!=".."&&!QDir::isAbsolutePath(relative));
}
class ShrinkDialog final:public QDialog {
    QString project,cli,resultRoot;
    std::function<bool()> ready;
    std::function<void(bool)> busy;
    ShrinkSelection selected;
    QLabel* origin=nullptr;
    QPushButton* independent=nullptr;
    QLineEdit *bundle=nullptr,*planPath=nullptr,*simulator=nullptr,*testcase=nullptr,*output=nullptr;
    QSpinBox *attempts=nullptr,*seconds=nullptr;
    QPushButton *preview=nullptr,*run=nullptr,*copyResult=nullptr;
    QLabel *status=nullptr,*scopeLabel=nullptr;
    QTableWidget* table=nullptr;
    QPlainTextEdit* detail=nullptr;
    QProcess* process=nullptr;
    QTimer* progressTimer=nullptr;
    QElapsedTimer elapsed;
    QByteArray approved,out,err;
    QString approvedSeed,approvedBundle,approvedPlan,approvedSimulator;
    unsigned approvedRows=0;
    bool overflow=false;
    QList<QWidget*> inputs;

    void invalidate(){
        if(process)return;
        approved.clear();table->setRowCount(0);run->setEnabled(false);
        resultRoot.clear();copyResult->setEnabled(false);detail->clear();setProperty("shrinkState","");
        status->setText("选择原始静态场景与片段计划后，先核验；不会猜测初始化或依赖。");
        scopeLabel->setText("尚未核验；源工程保持不变。");
    }
    QLineEdit* pathRow(QFormLayout* form,const QString& label,const char* object,const char* browseName,bool directory,bool executable=false,bool destination=false){
        auto* edit=new QLineEdit;edit->setObjectName(object);inputs<<edit;
        auto* choose=new QPushButton(destination?"选择父目录…":"浏览…");choose->setObjectName(browseName);inputs<<choose;
        auto* holder=new QWidget;auto* layout=new QHBoxLayout(holder);layout->setContentsMargins(0,0,0,0);
        layout->addWidget(edit,1);layout->addWidget(choose);form->addRow(label,holder);
        connect(choose,&QPushButton::clicked,this,[this,edit,directory,executable,destination,label]{
            if(process)return;
            if(destination){
                auto p=QFileDialog::getExistingDirectory(this,"选择结果父目录",edit->text().isEmpty()?QDir::homePath():QFileInfo(edit->text()).absolutePath());
                if(p.isEmpty())return;
                auto target=QDir(p).filePath("shrink-"+QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss-zzz"));
                edit->setText(target);
            }else{
                auto p=directory?QFileDialog::getExistingDirectory(this,"选择"+label,edit->text()):
                    QFileDialog::getOpenFileName(this,"选择"+label,edit->text(),executable?"所有文件 (*)":"JSON (*.json);;所有文件 (*)");
                if(!p.isEmpty())edit->setText(p);
            }
        });
        return edit;
    }
    QString targetPath() const {
        if(output->text().trimmed().isEmpty())bad("请选择新结果目录");
        auto absolute=QDir::cleanPath(QFileInfo(output->text()).absoluteFilePath());
        const QFileInfo info(absolute);auto root=info.dir().canonicalPath();
        if(root.isEmpty()||info.fileName().isEmpty()||info.exists()||info.isSymLink())
            bad("输出必须是尚不存在的新目录（已有目录不会覆盖）");
        auto target=QDir(root).filePath(info.fileName());
        if(inside(target,project)||inside(target,approvedBundle))bad("输出目录必须位于原工程和原场景之外");
        return target;
    }
    struct Review {
        scenarios::Bundle bundle;
        shrink::Plan plan;
        QByteArray digest;
        QString scene,planFile,sim;
    };
    Review review(bool checkReady=true){
        if(selected.bound()&&(selected.bundle.isEmpty()||selected.layoutSha.isEmpty()))
            bad("原失败未采集可核验的场景绑定。不能以同名或同 seed 的当前场景代替；可清除历史绑定，独立核验。");
        if(checkReady&&ready&&!ready())bad("当前工程或运行状态已变化，请先结束其他任务、处理草稿和未应用配置");
        Review r;r.scene=canonicalDirectory(bundle->text());r.planFile=canonicalFile(planPath->text());
        if(!simulator->text().trimmed().isEmpty())r.sim=canonicalFile(simulator->text(),true);
        r.bundle=scenarios::verify(path(project),path(r.scene));
        if(selected.bound()&&(r.scene!=canonicalDirectory(selected.bundle)||
           txt(r.bundle.layout.at("seed").get<std::string>())!=selected.seed||
           txt(r.bundle.layout.at("layout_sha256").get<std::string>())!=selected.layoutSha||testcase->text()!=selected.testcase))
            bad("场景、用例、原始 seed 或布局身份与选定失败不符");
        if(r.bundle.layout.at("total_cycles").get<unsigned>()>4096)bad("当前版本最多审阅 4096 个具体行");
        auto planBytes=read(r.planFile,2*1024*1024);
        r.plan=shrink::parse(r.bundle,parse(planBytes,"reviewed shrink plan"));
        QCryptographicHash h(QCryptographicHash::Sha256);
        h.addData(planBytes);h.addData(read(QDir(r.scene).filePath(scenarios::source_name),1024*1024));
        h.addData(read(QDir(r.scene).filePath(scenarios::layout_name),1024*1024));
        h.addData(read(QDir(r.scene).filePath(scenarios::memh_name),70*1024*1024));
        h.addData(r.scene.toUtf8());h.addData(r.planFile.toUtf8());h.addData(r.sim.toUtf8());
        if(!r.sim.isEmpty())h.addData(QByteArray::fromStdString(sha256_file(path(r.sim))));
        else {
            auto bin=QDir(project).filePath("sim/uvsim");
#ifdef _WIN32
            bin+=".exe";
#endif
            if(QFileInfo(bin).isFile()&&!QFileInfo(bin).isSymLink())h.addData(QByteArray::fromStdString(sha256_file(path(bin))));
        }
        r.digest=h.result().toHex();
        return r;
    }
    void reviewPlan(){
        if(process)return;
        invalidate();
        try{
            auto r=review();
            approved=r.digest;approvedBundle=r.scene;approvedPlan=r.planFile;approvedSimulator=r.sim;
            approvedSeed=txt(r.bundle.layout.at("seed").get<std::string>());approvedRows=r.plan.rows;
            table->setRowCount(int(r.plan.fragments.size()));
            unsigned removable=0,declared=0;
            for(int i=0;i<table->rowCount();++i){
                const auto& f=r.plan.fragments.at(static_cast<std::size_t>(i));
                QStringList deps;for(auto dep:f.requires_ids)deps<<txt(r.plan.fragments.at(dep).id);
                if(!f.protected_unit)++removable;
                declared+=f.last-f.first+1;
                QStringList cells{txt(f.id),QString("%1–%2").arg(f.first).arg(f.last),
                    f.protected_unit?"保护":"可尝试删除",deps.join(", "),txt(f.reason)};
                for(int j=0;j<cells.size();++j)table->setItem(i,j,new QTableWidgetItem(cells[j]));
            }
            scopeLabel->setText(QString("原始 %1 行 · %2 个片段可尝试删除 · %3 个未声明行自动保留 · Seed %4")
                .arg(r.plan.rows).arg(removable).arg(r.plan.rows-declared).arg(approvedSeed));
            status->setText("预览通过，保护/依赖仅为可尝试范围；真正候选仍需两次实际相同失败签名。限定资格，非正式签核。");
            run->setEnabled(true);
        }catch(const std::exception& e){status->setText("核验失败："+QString::fromUtf8(e.what()));}
    }
    void setRunning(bool on){
        setProperty("shrinkBusy",on);for(auto* w:inputs)w->setEnabled(!on);
        preview->setEnabled(!on);run->setEnabled(!on&&!approved.isEmpty());
        copyResult->setEnabled(!on&&!resultRoot.isEmpty());
        if(busy)busy(on);
    }
    void launch(){
        if(process)return;
        try{
            if(approved.isEmpty())bad("请先核验原场景与片段计划");
            auto r=review();
            if(r.digest!=approved||r.scene!=approvedBundle||r.planFile!=approvedPlan||r.sim!=approvedSimulator){
                invalidate();bad("已审阅输入发生变化，必须重新核验");
            }
            const auto tc=testcase->text().trimmed();
            const auto raw=tc.toUtf8().toStdString();
            if(tc.isEmpty()||tc=="all"||!std::all_of(raw.begin(),raw.end(),sv::word))
                bad("必须指定单个测试用例");
            const auto executable=canonicalFile(cli,true);
            resultRoot=targetPath();
            QStringList args{"scenario","shrink",project,r.scene,"--plan",r.planFile,"--output",resultRoot,
                "--attempts",QString::number(attempts->value()),"--seconds",QString::number(seconds->value()),"--case",tc};
            if(!r.sim.isEmpty())args<<"--sim"<<r.sim;
            auto* p=new QProcess(this);process=p;p->setProcessEnvironment(studioRunEnvironment());p->setWorkingDirectory(project);
            p->setProcessChannelMode(QProcess::SeparateChannels);
            out.clear();err.clear();overflow=false;
            detail->clear();setRunning(true);elapsed.start();
            status->setText("正在实际复现基线并缩减…");
            connect(p,&QProcess::readyReadStandardOutput,this,[this,p]{if(process==p)drain();});
            connect(p,&QProcess::readyReadStandardError,this,[this,p]{if(process==p)drain();});
            connect(p,&QProcess::errorOccurred,this,[this,p](QProcess::ProcessError error){
                if(process==p&&error==QProcess::FailedToStart)finish(-1,false,p->errorString());
            });
            connect(p,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this,p](int code,QProcess::ExitStatus state){
                if(process==p)finish(code,state==QProcess::NormalExit);
            });
            progressTimer->start();p->start(executable,args);
        }catch(const std::exception& e){status->setText("不能启动："+QString::fromUtf8(e.what()));}
    }
    void drain(){
        if(!process)return;
        auto append=[&](QByteArray& to,const QByteArray& bytes){
            if(qint64(to.size())+bytes.size()>reportLimit)overflow=true;
            else if(!overflow)to+=bytes;
        };
        append(out,process->readAllStandardOutput());append(err,process->readAllStandardError());
    }
    void finish(int code,bool normal,const QString& error={}){
        auto* p=process;if(!p)return;drain();process=nullptr;progressTimer->stop();p->deleteLater();
        setRunning(false);
        try{
            if(!normal||overflow)bad(error.isEmpty()?"进程异常或报告超限":error);
            auto bytes=read(QDir(resultRoot).filePath("report.json"),reportLimit);
            if(bytes!=out)bad("实际 CLI 输出与独立保存的报告不一致");
            auto j=parse(bytes,"actual R04 report");
            if(j.at("schema")!="svut.scenario.shrink.result.v1"||j.at("formal_signoff")!=false||
                j.at("seed").get<std::string>()!=approvedSeed.toStdString()||j.at("original_rows").get<unsigned>()!=approvedRows)
                bad("结果身份或资格未核验");
            QString state=txt(j.at("status").get<std::string>());
            bool current=j.at("best").at("current_applicability").get<bool>();
            if(current)try{current=review(false).digest==approved;}catch(...){current=false;}
            if(!current&&(state=="DONE"||state=="BUDGET_EXHAUSTED"))state="STALE";
            const QString best=QDir(resultRoot).filePath(txt(j.at("best").at("bundle").get<std::string>()));
            const QString original=QDir(resultRoot).filePath(txt(j.at("original_bundle").get<std::string>()));
            if(!inside(QDir::cleanPath(best),resultRoot)||!inside(QDir::cleanPath(original),resultRoot)||
                !QFileInfo(best).isDir()||!QFileInfo(original).isDir())bad("证据目录缺失或越界");
            const auto& b=j.at("budget");
            const auto target=j.at("best_rows").get<unsigned>();
            const auto local=j.at("local_minimal").get<bool>();
            QString head;
            if(state=="DONE"&&code==0&&current)head=local?"实际缩减完成，局部最小已验证（非全局）":"实际运行结束，最短已知候选（未证明局部最小）";
            else if(state=="BUDGET_EXHAUSTED"&&code==0&&current)head="预算用尽，保留已确认最短候选";
            else if(state=="STALE")head="输入身份已变化；原结果仅作历史证据，不可当当前复现";
            else head="基线/实际失败证据未核验，不宣称缩减成功";
            status->setText(QString("%1 · %2 → %3 行 · 尝试 %4/%5 · LIMITED")
                .arg(head).arg(approvedRows).arg(target).arg(b.at("attempts_used").get<unsigned>()).arg(b.at("attempts_limit").get<unsigned>()));
            setProperty("shrinkState",state);setProperty("shrinkBestRows",target);
            setProperty("shrinkLocalMinimal",local&&current);setProperty("shrinkReportPath",QDir(resultRoot).filePath("report.json"));
            QStringList blocked;
            for(const auto& d:j.at("blocked_single_deletions"))blocked<<txt(d.at("fragment").get<std::string>())+": "+txt(d.at("reason").get<std::string>());
            detail->setPlainText("原始证据："+original+"\n最短已知场景："+best+
                "\n报告："+QDir(resultRoot).filePath("report.json")+
                "\n阻断："+(blocked.isEmpty()?"无":blocked.join("\n"))+
                "\n实际预算与当前适用性：\n"+txt(b.dump(2))+"\n"+
                QString("当前适用性：%1\n合法单片段删除 %2，已定论 %3")
                .arg(current?"已核对":"未核对").arg(j.at("single_deletion_legal").get<unsigned>()).arg(j.at("single_deletion_definitive").get<unsigned>())+
                "\n真实基线失败签名：\n"+txt(j.at("baseline_signature").dump(2))+
                "\n确认该最短候选的实际尝试：\n"+txt(j.at("best").at("confirmed_attempts").dump(2))+
                "\n原始及每次实际尝试、原始日志与收据均保存；未验证商用资格，非正式签核。");
        }catch(const std::exception& e){
            setProperty("shrinkState","ERROR");status->setText("结果未核验："+QString::fromUtf8(e.what()));
            detail->setPlainText(QString::fromUtf8(err.left(256*1024))+"\n原始输出目录："+resultRoot);
        }
    }
protected:
    void closeEvent(QCloseEvent* e) override {
        if(process){
            // The child owns a real process group and deadline. Do not kill
            // the CLI from the GUI and discard a live trial's evidence.
            status->setText("实际缩减任务仍运行，请等待本轮预算截止或完成；可将面板最小化。");
            e->ignore();return;
        }
        QDialog::closeEvent(e);
    }
public:
    ShrinkDialog(QWidget* owner,QString root,QString exe,std::function<bool()> canRun,std::function<void(bool)> running,const ShrinkSelection& frozen)
        :QDialog(owner),project(std::move(root)),cli(std::move(exe)),ready(std::move(canRun)),busy(std::move(running)),selected(frozen){
        setObjectName("sequenceShrinkDialog");setWindowTitle("失败序列缩减 · R04");
        setAttribute(Qt::WA_DeleteOnClose);setModal(false);setProperty("shrinkProject",project);setProperty("shrinkBusy",false);
        setProperty("shrinkBinding",selected.key());
        auto* layout=new QVBoxLayout(this);
        auto* description=new QLabel("先选择已核验的静态 P08 场景及显式片段依赖计划，再按有限预算实际复现、缩减。未核验的动态/标签/多拍边界不会自动删除。");
        description->setWordWrap(true);layout->addWidget(description);
        auto* projectLabel=new QLabel("工程："+project);projectLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);projectLabel->setWordWrap(true);layout->addWidget(projectLabel);
        origin=new QLabel;origin->setObjectName("shrinkOriginalIdentity");origin->setWordWrap(true);
        origin->setTextFormat(Qt::PlainText);origin->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(origin);
        independent=new QPushButton("清除历史绑定，独立核验原始场景");
        independent->setObjectName("shrinkIndependent");layout->addWidget(independent,0,Qt::AlignLeft);
        auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);layout->addWidget(scroll,1);
        auto* body=new QWidget;auto* content=new QVBoxLayout(body);scroll->setWidget(body);
        auto* form=new QFormLayout;content->addLayout(form);
        bundle=pathRow(form,"原始场景目录","shrinkBundle","shrinkBundleBrowse",true);
        planPath=pathRow(form,"保护/依赖 JSON","shrinkPlan","shrinkPlanBrowse",false);
        simulator=pathRow(form,"可选显式本机 harness","shrinkSimulator","shrinkSimulatorBrowse",false,true);
        simulator->setPlaceholderText("留空：使用核验过的工程原生 simulator");
        output=pathRow(form,"新结果目录","shrinkOutput","shrinkOutputBrowse",true,false,true);
        testcase=new QLineEdit("tc_sanity");testcase->setObjectName("shrinkCase");inputs<<testcase;form->addRow("单个测试用例",testcase);
        auto* limits=new QWidget;auto* row=new QHBoxLayout(limits);row->setContentsMargins(0,0,0,0);
        attempts=new QSpinBox;attempts->setObjectName("shrinkAttempts");attempts->setRange(2,256);attempts->setValue(80);
        seconds=new QSpinBox;seconds->setObjectName("shrinkSeconds");seconds->setRange(1,3600);seconds->setValue(180);seconds->setSuffix(" 秒");
        row->addWidget(new QLabel("尝试上限（含基线）"));row->addWidget(attempts);row->addWidget(new QLabel("总时间"));row->addWidget(seconds);row->addStretch();
        inputs<<attempts<<seconds;form->addRow("实际执行预算",limits);
        auto* actions=new QHBoxLayout;content->addLayout(actions);
        preview=new QPushButton("核验与预览");preview->setObjectName("shrinkPreview");actions->addWidget(preview);
        run=new QPushButton("实际运行缩减");run->setObjectName("shrinkRun");run->setEnabled(false);actions->addWidget(run);
        copyResult=new QPushButton("复制结果目录");copyResult->setObjectName("shrinkCopyResult");copyResult->setEnabled(false);actions->addWidget(copyResult);
        auto* saveRegBtn=new QPushButton("保存为回归用例与选测…");saveRegBtn->setObjectName("shrinkSaveRegression");
        connect(saveRegBtn,&QPushButton::clicked,this,[this]{showEv03RegressionDialog(this,project);});
        actions->addWidget(saveRegBtn);actions->addStretch();
        scopeLabel=new QLabel("尚未核验");scopeLabel->setObjectName("shrinkScope");scopeLabel->setWordWrap(true);content->addWidget(scopeLabel);
        table=new QTableWidget(0,5);table->setObjectName("shrinkProtectedTable");table->setHorizontalHeaderLabels({"片段 ID","原始行（0 基）","保护/删除","依赖","理由"});
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->setSelectionBehavior(QAbstractItemView::SelectRows);table->verticalHeader()->hide();
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);table->horizontalHeader()->setStretchLastSection(true);table->setMinimumHeight(140);content->addWidget(table);
        auto* note=new QLabel("计划 JSON：schema=svut.scenario.shrink.plan.v1，layout_sha256，fragments[{id, first, last, protected, requires, reason}]。未声明行自动保护。");
        note->setWordWrap(true);content->addWidget(note);
        detail=new QPlainTextEdit;detail->setObjectName("shrinkReport");detail->setReadOnly(true);detail->setMinimumHeight(140);content->addWidget(detail,1);
        status=new QLabel("请选择场景并核验");status->setObjectName("shrinkStatus");status->setWordWrap(true);layout->addWidget(status);
        for(auto* edit:{bundle,planPath,simulator})connect(edit,&QLineEdit::textChanged,this,[this]{invalidate();});
        const auto bind=[this]{
            const bool history=selected.bound();
            testcase->setReadOnly(history);
            bundle->setReadOnly(history);
            if(auto* browse=findChild<QPushButton*>("shrinkBundleBrowse"))browse->setEnabled(!history);
            independent->setVisible(history);
            if(history){
                testcase->setText(selected.testcase);
                bundle->setText(selected.bundle);
                origin->setText("已选原始失败 · run "+selected.run+" · task "+selected.task+
                    " · 原始 seed "+selected.seed+(selected.bundle.isEmpty()?"\n未采集可核验的原始场景绑定；不能从此历史任务启动缩减。":"\n已绑定原始场景与布局。"));
            }else origin->setText("独立场景核验：不关联任何历史任务；必须实际复现相同失败签名。");
            const bool eligible=!history||(!selected.bundle.isEmpty()&&!selected.layoutSha.isEmpty());
            preview->setEnabled(eligible);run->setEnabled(false);
            if(!eligible)status->setText("场景原件或布局身份未采集；清除历史绑定后可使用独立场景工作流。");
        };
        connect(independent,&QPushButton::clicked,this,[this,bind]{
            if(process)return;
            selected={};setProperty("shrinkBinding",QString{});invalidate();bundle->clear();
            bind();status->setText("独立模式；请选择可核验原场景和片段依赖计划。");
        });
        bind();
        connect(preview,&QPushButton::clicked,this,[this]{reviewPlan();});
        connect(run,&QPushButton::clicked,this,[this]{launch();});
        connect(copyResult,&QPushButton::clicked,this,[this]{QApplication::clipboard()->setText(resultRoot);});
        progressTimer=new QTimer(this);progressTimer->setInterval(500);
        connect(progressTimer,&QTimer::timeout,this,[this]{
            if(!process)return;unsigned written=0;
            const QDir root(resultRoot);for(const auto& name:root.entryList(QStringList{"attempt-*"},QDir::Dirs|QDir::NoDotAndDotDot))
                if(QFileInfo(root.filePath(name+"/attempt.json")).isFile())++written;
            status->setText(QString("实际缩减运行中 · 已记录 %1/%2 次 · elapsed %3 / %4 秒；不覆盖任何旧结果")
                .arg(written).arg(attempts->value()).arg(elapsed.elapsed()/1000).arg(seconds->value()));
        });
        const QRect available=QGuiApplication::primaryScreen()->availableGeometry();
        resize(std::max(500,std::min(880,available.width()-32)),std::max(420,std::min(720,available.height()-32)));
        move(available.center()-rect().center());
    }
};
}
void showSequenceShrink(QWidget* owner,const QString& project,const QString& cli,std::function<bool()> ready,std::function<void(bool)> busy,const ShrinkSelection& selected){
    if(owner)if(auto* existing=owner->findChild<QDialog*>("sequenceShrinkDialog",Qt::FindDirectChildrenOnly)){
        if((existing->property("shrinkProject").toString()==project&&existing->property("shrinkBinding").toString()==selected.key())||existing->property("shrinkBusy").toBool()){
            existing->showNormal();existing->raise();existing->activateWindow();return;
        }
        existing->close();
    }
    auto* panel=new ShrinkDialog(owner,project,cli,std::move(ready),std::move(busy),selected);panel->show();
}
}
