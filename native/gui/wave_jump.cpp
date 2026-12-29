#include "gui/wave_jump.hpp"
#include "gui/trust_hud.hpp"
#include "core/sv_text.hpp"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <filesystem>
namespace svut::desktop {
namespace {
using V=wave_jump::Viewer;
using M=wave_jump::Mode;
QString qtext(const std::string& s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
QString name(V v){return v==V::uvd?"UVD":v==V::verdi?"Verdi":"GTKWave";}
std::optional<wave_jump::Profile> gtkProfile(const QProcessEnvironment& env,const events::Cancel& cancel){
    // Only the documented GTKWave 3.3 CLI/Tcl family; startup Tcl additionally
    // checks actual command presence and exact marker readback, never claims
    // the license-dependent viewers support arbitrary flags.
    const auto path=QStandardPaths::findExecutable("gtkwave",env.value("PATH").split(QDir::listSeparator(),Qt::SkipEmptyParts));
    if(path.isEmpty())return {};
    auto program=sv::utf8(std::filesystem::canonical(sv::path_from_utf8(path.toUtf8().toStdString())));
    auto artifact=wave_jump::capture_artifact(program,{256ull*1024*1024,1},cancel);
    auto probe=[&](const QString& option)->QString{
        QProcess process;process.setProgram(qtext(program));process.setArguments({option});process.setProcessEnvironment(env);
        process.start();if(!process.waitForStarted(1500))return {};
        for(int i=0;i<30&&!process.waitForFinished(100);++i){
            if(cancel&&cancel()){process.kill();process.waitForFinished(300);return {};}
        }
        if(process.state()!=QProcess::NotRunning){process.kill();process.waitForFinished(300);return {};}
        auto bytes=process.readAllStandardOutput()+process.readAllStandardError();
        if(bytes.size()>65536||process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0)return {};
        return QString::fromUtf8(bytes);
    };
    const auto version=probe("--version"),help=probe("--help");
    const auto match=QRegularExpression("GTKWave[^\\n]*[vV]?(3\\.3\\.[0-9]+)").match(version);
    if(!match.hasMatch()||!help.contains("--dump")||!help.contains("--script"))return {};
    if(!wave_jump::verify_artifact(artifact,{256ull*1024*1024,1},cancel))return {};
    return wave_jump::Profile{V::gtkwave,program,artifact.sha256,match.captured(1).toStdString(),
        "GTKWave 3.3 actual CLI --version/--help plus official Tcl commands; exact runtime receipt required","gtkwave_tcl",{},{}};
}
void writeTemp(const QString& path,const std::string& data){
    QSaveFile file(path);if(!file.open(QIODevice::WriteOnly)||file.write(data.data(),qint64(data.size()))!=qint64(data.size())||!file.commit())
        throw std::runtime_error("不能保存本次安全临时定位文件");
}
struct Work {
    wave_jump::Location location;
    wave_jump::LaunchPlan plan;
    std::shared_ptr<QTemporaryDir> dir;
    QString receipt,version,error;
    bool builtinGtk=false;
};
}
WaveJumpPanel::WaveJumpPanel(QWidget* parent):QWidget(parent){
    setObjectName("waveJumpPanel");
    auto layout=new QVBoxLayout(this);layout->setContentsMargins(0,2,0,2);layout->setSpacing(4);
    status=new QLabel;status->setObjectName("waveJumpStatus");status->setTextFormat(Qt::PlainText);status->setWordWrap(true);layout->addWidget(status);
    auto row=new QHBoxLayout;
    viewer=new QComboBox;viewer->setObjectName("waveJumpViewer");
    for(auto v:{V::uvd,V::verdi,V::gtkwave})viewer->addItem(name(v),int(v));row->addWidget(viewer);
    auto button=[&](const char* id,const QString& label){auto b=new QPushButton(label);b->setObjectName(id);b->setAutoDefault(false);row->addWidget(b);return b;};
    launch=button("waveJumpLaunch","打开 / 跳时");verify=button("waveJumpVerify","重新核对");
    copy=button("waveJumpCopy","复制定位");profileButton=button("waveJumpProfile","查看器能力…");
    cancel=button("waveJumpCancel","取消");row->addStretch();layout->addLayout(row);
    manual=new QPlainTextEdit;manual->setObjectName("waveJumpManual");manual->setReadOnly(true);
    manual->setMinimumHeight(100);manual->setMaximumHeight(155);manual->setPlaceholderText("选择已核对原始事件，查看可复制的准确时间、层级和缺失证据。");layout->addWidget(manual);
    connect(verify,&QPushButton::clicked,this,[this]{start(Action::verify);});
    connect(copy,&QPushButton::clicked,this,[this]{start(Action::copy);});
    connect(launch,&QPushButton::clicked,this,[this]{start(Action::launch);});
    connect(cancel,&QPushButton::clicked,this,[this]{stop();clearView();state("manual","校验已取消；没有发布旧波形或跳时请求");});
    connect(profileButton,&QPushButton::clicked,this,[this]{chooseProfile();});
    connect(viewer,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int){
        if(current)state(current->wave_verified?"ready":"manual",status->text());
    });
    reset();
}
WaveJumpPanel::~WaveJumpPanel(){stop();}
void WaveJumpPanel::stop(){++generation;if(token)token->store(true,std::memory_order_relaxed);token.reset();}
void WaveJumpPanel::clearView(){
    current.reset();manual->clear();setProperty("waveJumpVerified",false);setProperty("waveJumpSeq",QVariant());
    setProperty("waveJumpMode",QString());setProperty("waveJumpReceipt",QString());setProperty("waveJumpPid",QVariant());
}
void WaveJumpPanel::state(const QString& key,const QString& message){
    setProperty("waveJumpState",key);status->setText(message);
    bool busy=key=="loading";const bool selected=active&&index&&sequence;
    const auto v=static_cast<V>(viewer->currentData().toInt());
    const bool qualified=profiles.contains(v)||v==V::gtkwave;
    verify->setEnabled(selected&&!busy);copy->setEnabled(selected&&!busy&&current&&current->original_verified);
    launch->setEnabled(selected&&!busy&&current&&current->wave_verified&&qualified);
    profileButton->setEnabled(!busy);viewer->setEnabled(!busy);cancel->setVisible(busy);
    launch->setToolTip(qualified?"每次启动前重新校验完整原波形、原日志、原数据库及查看器身份":
        "该查看器未配置精确版本的本地实测能力，仅复制手工定位");
}
void WaveJumpPanel::reset(){
    stop();clearView();index.reset();sequence=0;context={};logPath.clear();active=false;state("idle",{});
}
void WaveJumpPanel::bind(std::shared_ptr<const events::Index> source,std::uint64_t seq,wave_jump::Context next,const QString& log){
    stop();clearView();index=std::move(source);sequence=seq;context=std::move(next);logPath=log;
    if(context.source){
        const auto ext=QFileInfo(qtext(context.source->wave.path)).suffix().toLower();
        const auto v=ext=="usdb"?V::uvd:ext=="fsdb"?V::verdi:V::gtkwave;
        viewer->setCurrentIndex(viewer->findData(int(v)));
    }
    if(active&&index&&sequence)start(Action::verify);else state("idle","展开查看准确波形定位");
}
void WaveJumpPanel::setActive(bool enabled){
    if(active==enabled)return;active=enabled;
    if(!enabled){stop();clearView();state("idle",{});return;}
    if(index&&sequence)start(Action::verify);
}
void WaveJumpPanel::setProfile(wave_jump::Profile p){
    const auto v=p.viewer;profiles.insert_or_assign(v,std::move(p));
    viewer->setCurrentIndex(viewer->findData(int(v)));
    if(current)state(current->wave_verified?"ready":"manual",status->text()+" · 已选择本地能力，启动时验证版本指纹");
}
void WaveJumpPanel::chooseProfile(){
    const auto path=QFileDialog::getOpenFileName(this,"选择本地已实测查看器能力（不从工程自动加载）",QDir::homePath(),"JSON (*.json)");
    if(path.isEmpty())return;
    try{
        QFileInfo info(path);
        if(!info.isFile()||info.isSymLink()||info.size()<=0||info.size()>64*1024)throw std::runtime_error("能力配置必须为本地普通 JSON，最多 64 KiB");
        QFile file(path);if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("能力配置打不开");
        auto bytes=file.read(64*1024+1);
        if(bytes.size()!=info.size())throw std::runtime_error("能力文件读取不完整");
        setProfile(wave_jump::parse_profile(nlohmann::json::parse(bytes.constBegin(),bytes.constEnd())));
    }catch(const std::exception& e){state(current&&current->wave_verified?"ready":"manual","能力配置无效："+QString::fromUtf8(e.what()));}
}
void WaveJumpPanel::start(Action action){
    stop();clearView();
    if(!active||!index||!sequence||logPath.isEmpty()){state("manual","缺少真实选中原始事件");return;}
    state("loading","后台核对原始完整波形、时间精度和层级…");
    const auto source=index;const auto seq=sequence;const auto ctx=context;const auto log=logPath;
    const auto v=static_cast<V>(viewer->currentData().toInt());
    std::optional<wave_jump::Profile> profile;
    if(auto it=profiles.find(v);it!=profiles.end())profile=it->second;
    const auto env=studioRunEnvironment();
    auto flag=std::make_shared<std::atomic_bool>(false);token=flag;const auto request=generation;
    auto watcher=new QFutureWatcher<std::shared_ptr<Work>>(this);
    connect(watcher,&QFutureWatcher<std::shared_ptr<Work>>::finished,this,[this,watcher,request,flag,action,env]{
        auto result=watcher->result();watcher->deleteLater();
        if(request!=generation||flag->load(std::memory_order_relaxed))return;token.reset();
        if(!result->error.isEmpty()){state("manual","波形定位不可用："+result->error);return;}
        current=std::move(result->location);manual->setPlainText(qtext(current->manual));
        setProperty("waveJumpVerified",current->wave_verified);
        if(current->event&&current->original_verified)setProperty("waveJumpSeq",QVariant::fromValue(qulonglong(current->event->seq)));
        const auto key=current->wave_verified?"ready":"manual";
        state(key,qtext(current->reason));
        if(action==Action::copy&&current->original_verified){QApplication::clipboard()->setText(manual->toPlainText());status->setText(status->text()+" · 已复制当前核对后的定位信息");}
        if(action!=Action::launch)return;
        auto& plan=result->plan;
        if(plan.mode==M::manual){setProperty("waveJumpMode","manual");status->setText("未启动查看器："+qtext(plan.reason)+"；可复制手工定位");return;}
        QStringList arguments;for(const auto& a:plan.argv)arguments<<qtext(a);
        QProcess process;process.setProgram(qtext(plan.program));process.setArguments(arguments);
        process.setProcessEnvironment(env);process.setWorkingDirectory(result->dir->path());
        qint64 pid=0;
        if(!process.startDetached(&pid)){setProperty("waveJumpMode","manual");status->setText("查看器启动失败；请复制定位信息");return;}
        // The viewer may load scripts asynchronously after startDetached.
        // Keep only these small, private generated files for its lifetime.
        // Do not modify or create files inside the original project.
        result->dir->setAutoRemove(false);
        setProperty("waveJumpPid",QVariant::fromValue(pid));
        setProperty("waveJumpMode",plan.mode==M::jump?"jump_requested":"open_only");
        status->setText("已启动 "+result->version+" · "+qtext(plan.reason));
        if(plan.mode==M::jump&&result->builtinGtk&&current->actual_time_fs)
            pollReceipt(result->receipt,*current->actual_time_fs,int(current->hierarchy.size()),request);
    });
    watcher->setFuture(QtConcurrent::run([source,seq,ctx,log,flag,action,profile,v,env]{
        auto result=std::make_shared<Work>();auto cancelled=[flag]{return flag->load(std::memory_order_relaxed);};
        try{
            result->location=wave_jump::inspect(source,seq,log.toUtf8().toStdString(),ctx,cancelled);
            if(action!=Action::launch)return result;
            auto selected=profile;
            if(!selected&&v==V::gtkwave)selected=gtkProfile(env,cancelled);
            if(!selected){result->plan.reason="没有可核对精确版本/可执行 SHA 的查看器能力";return result;}
            result->dir=std::make_shared<QTemporaryDir>();if(!result->dir->isValid())throw std::runtime_error("无法创建独立定位临时目录");
            auto script=result->dir->filePath("jump.tcl"),signalsFile=result->dir->filePath("signals.txt");
            result->receipt=result->dir->filePath("receipt.txt");
            result->version=qtext(selected->version);
            result->builtinGtk=selected->viewer==V::gtkwave&&selected->protocol=="gtkwave_tcl";
            result->plan=wave_jump::plan(result->location,*selected,script.toUtf8().toStdString(),
                signalsFile.toUtf8().toStdString(),result->receipt.toUtf8().toStdString(),cancelled);
            if(result->plan.mode!=M::manual){
                if(!result->plan.script.empty())writeTemp(script,result->plan.script);
                if(!result->plan.signal_file.empty())writeTemp(signalsFile,result->plan.signal_file);
            }
        }catch(const std::exception& e){result->error=QString::fromUtf8(e.what());}
        return result;
    }));
}
void WaveJumpPanel::pollReceipt(const QString& path,std::uint64_t fs,int count,quint64 request,int attempt){
    if(request!=generation)return;
    QFileInfo info(path);
    if(info.exists()){
        QFile file(path);
        if(info.isFile()&&!info.isSymLink()&&info.size()<=4096&&file.open(QIODevice::ReadOnly)){
            const auto data=QString::fromUtf8(file.read(4097)).trimmed();const auto parts=data.split(' ',Qt::SkipEmptyParts);
            if(parts.size()==5&&parts[0]=="EXACT"&&parts[1]==QString::number(qulonglong(fs))&&parts[4]==QString::number(count)){
                const std::map<QString,std::uint64_t> factors={{"f",1},{"p",1000},{"n",1000000},{"u",1000000000ull},{"m",1000000000000ull},{"s",1000000000000000ull}};
                if(auto at=factors.find(parts[3]);at!=factors.end()){
                    const auto exact=wave_jump::exact_ticks(fs,at->second);
                    if(exact&&parts[2]==QString::number(qulonglong(*exact))){
                        setProperty("waveJumpReceipt","exact");status->setText("GTKWave 已回读相同 marker 与完整信号组 · "+parts[1]+" fs");return;
                    }
                }
            }
            if(data.startsWith("MANUAL ")){setProperty("waveJumpReceipt","manual");status->setText("GTKWave 未能精确跳转："+data.mid(7)+"；请手工定位");return;}
        }
    }
    if(attempt>=150){setProperty("waveJumpReceipt","unconfirmed");status->setText(status->text()+" · 未取得实际回读，不能宣称跳时成功");return;}
    QTimer::singleShot(100,this,[this,path,fs,count,request,attempt]{pollReceipt(path,fs,count,request,attempt+1);});
}
}
