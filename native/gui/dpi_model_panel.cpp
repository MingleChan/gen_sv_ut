#include "gui/dpi_model_panel.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include <QtWidgets>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <QCryptographicHash>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <memory>
#include <stdexcept>
namespace svut::desktop {
namespace {
using J=nlohmann::json;
QString q(const std::string& s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
std::string s(const QString& x){auto b=x.toUtf8();return {b.constData(),size_t(b.size())};}
[[noreturn]] void bad(const QString& x){throw std::runtime_error(s(x));}
QByteArray small(const QString& path){QFile f(path);if(!f.open(QIODevice::ReadOnly)||f.size()<0||f.size()>1024*1024)bad("无法读取有界配置文件");auto bytes=f.read(1024*1024+1);if(bytes.size()>1024*1024||f.error()!=QFileDevice::NoError)bad("配置文件读取异常");return bytes;}
J parse(const QByteArray& b){return ir::parse(std::string_view(b.constData(),size_t(b.size())),"F09 reviewed model");}
QByteArray sha(const QByteArray& b){return QCryptographicHash::hash(b,QCryptographicHash::Sha256).toHex();}
QString digestFile(const QString& p){QFile f(p);if(!f.open(QIODevice::ReadOnly)||f.size()<=0||f.size()>128ll*1024*1024)bad("模型文件不存在或超限："+p);QCryptographicHash hash(QCryptographicHash::Sha256);if(!hash.addData(&f)||f.error()!=QFileDevice::NoError)bad("模型文件摘要读取失败："+p);return QString::fromLatin1(hash.result().toHex());}
QString canonical(const QString& p){QFileInfo f(p);if(!f.isAbsolute()||!f.isFile()||f.isSymLink())bad("请明确选择真实本地绝对路径（不接受符号链接）："+p);auto result=f.canonicalFilePath();if(result.isEmpty())bad("找不到真实模型文件："+p);return result;}
QLineEdit* edit(const char* id,const QString& placeholder={}){auto* e=new QLineEdit;e->setObjectName(id);e->setPlaceholderText(placeholder);e->setMinimumWidth(0);e->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);return e;}
QPushButton* button(const char* id,const QString& title){auto* b=new QPushButton(title);b->setObjectName(id);b->setAutoDefault(false);return b;}
QLabel* label(const char* id,const QString& title){auto* l=new QLabel(title);l->setObjectName(id);l->setWordWrap(true);l->setTextFormat(Qt::PlainText);l->setTextInteractionFlags(Qt::TextSelectableByMouse);return l;}
struct Draft {QByteArray bytes,originSha;QString origin,error;};
}
class DpiModelPanel::Impl {
public:
    DpiModelPanel* owner;
    QString project,cli,reviewDigest,origin;QByteArray originSha;
    bool externalBusy=false,dirty=false,stale=false,ownBusy=false,applying=false,changing=false,overflow=false;
    quint64 generation=0;
    std::function<bool()> ready;std::function<void(bool)> busy;std::function<void()> reload;
    QComboBox* mode;QLineEdit *config,*library,*signature,*inputs,*outputs;QPlainTextEdit *dependencies,*report;QWidget *localForm,*importForm;
    QLabel *scope,*status,*proof;QCheckBox* approve;QPushButton *preview,*apply,*cancel;
    QProcess* process=nullptr;QFutureWatcher<Draft>* worker=nullptr;QTimer* timer=nullptr;
    std::shared_ptr<QTemporaryFile> staged;QByteArray out,err;
    explicit Impl(DpiModelPanel* w):owner(w){
        w->setObjectName("dpiModelPanel");w->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);w->setAccessibleName("C/C++ 参考模型 F09 审阅配置");
        auto* outer=new QVBoxLayout(w);outer->setContentsMargins(8,8,8,8);outer->setSpacing(5);
        auto* title=new QHBoxLayout;title->addWidget(label("cardTitle","C/C++ 参考模型（DPI-C）"),1);
        cancel=button("dpiModelCancel","取消预览");title->addWidget(cancel);auto* hide=button("dpiModelClose","收起");title->addWidget(hide);outer->addLayout(title);
        scope=label("dpiModelScope","请选择已建立的 P08 工程。");outer->addWidget(scope);
        outer->addWidget(label("dpiModelHint","仅支持已明确配置的单时钟有序 1 入 1 出事务。模型库为可信本地代码，仿真运行时拥有本地用户权限（不是安全沙箱）。预览、应用配置与打开工程均不会加载模型库。"));
        mode=new QComboBox;mode->setObjectName("dpiModelMode");mode->addItems({"本地库 + ABI 声明","已有模型声明 JSON"});outer->addWidget(mode);
        localForm=new QWidget;auto* form=new QFormLayout(localForm);form->setContentsMargins(0,0,0,0);form->setRowWrapPolicy(QFormLayout::WrapLongRows);form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        library=edit("dpiModelLibrary","本地 .so / .dll 绝对路径");form->addRow("模型库",pick(library,"ModelChoose","动态库 (*.so *.dll);;所有文件 (*)"));
        signature=edit("dpiModelSignature","模型 ABI 签名（版本）");form->addRow("ABI v1 签名",signature);
        inputs=edit("dpiModelInputs","输入载荷，逗号分隔，低位在前");outputs=edit("dpiModelOutputs","输出载荷，逗号分隔，低位在前");form->addRow("输入打包顺序",inputs);form->addRow("输出打包顺序",outputs);
        dependencies=new QPlainTextEdit;dependencies->setObjectName("dpiModelDependencies");dependencies->setPlaceholderText("每行一个显式本地依赖路径，不会隐式寻找环境中的库");dependencies->setMaximumHeight(72);
        auto* depRow=new QWidget;auto* depLayout=new QHBoxLayout(depRow);depLayout->setContentsMargins(0,0,0,0);depLayout->addWidget(dependencies,1);auto* depPick=button("dpiModelDependencyChoose","添加…");depLayout->addWidget(depPick);form->addRow("依赖库",depRow);
        outer->addWidget(localForm);importForm=new QWidget;auto* imported=new QFormLayout(importForm);imported->setContentsMargins(0,0,0,0);imported->setRowWrapPolicy(QFormLayout::WrapLongRows);imported->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        config=edit("dpiModelConfig","已有 svut.dpi-model.v1 JSON");imported->addRow("声明 JSON",pick(config,"ConfigChoose","JSON (*.json);;所有文件 (*)"));outer->addWidget(importForm);importForm->hide();
        preview=button("dpiModelPreview","预览 ABI、端口绑定与工程差异");outer->addWidget(preview);
        status=label("dpiModelStatus","未预览 · 未加载 / 未写入 / 未仿真");outer->addWidget(status);
        proof=label("dpiModelProof","尚无审阅摘要");outer->addWidget(proof);
        report=new QPlainTextEdit;report->setObjectName("dpiModelReview");report->setReadOnly(true);report->setLineWrapMode(QPlainTextEdit::WidgetWidth);report->setMinimumHeight(110);report->setMaximumHeight(220);outer->addWidget(report);
        approve=new QCheckBox("确认可信本地模型与已审阅差异（非沙箱）");approve->setObjectName("dpiModelApprove");outer->addWidget(approve);
        apply=button("dpiModelApply","应用已审阅 F09 配置（不启动仿真）");outer->addWidget(apply);
        timer=new QTimer(w);timer->setSingleShot(true);
        QObject::connect(timer,&QTimer::timeout,w,[this]{if(process&&!applying){err+="\n预览超时";process->kill();}});
        QObject::connect(hide,&QPushButton::clicked,w,&QWidget::hide);
        QObject::connect(mode,&QComboBox::currentIndexChanged,w,[this]{localForm->setVisible(mode->currentIndex()==0);importForm->setVisible(mode->currentIndex()==1);invalidate();});
        for(auto* e:{config,library,signature,inputs,outputs})QObject::connect(e,&QLineEdit::textChanged,w,[this]{invalidate();});
        QObject::connect(dependencies,&QPlainTextEdit::textChanged,w,[this]{invalidate();});
        QObject::connect(depPick,&QPushButton::clicked,w,[this]{auto root=project;auto paths=QFileDialog::getOpenFileNames(owner,"选择显式模型依赖",project,"动态库 (*.so *.dll);;所有文件 (*)");if(root!=project||paths.empty())return;auto old=dependencies->toPlainText();dependencies->setPlainText(old+(old.isEmpty()?QString{}:QString("\n"))+paths.join('\n'));});
        QObject::connect(preview,&QPushButton::clicked,w,[this]{prepare();});
        QObject::connect(approve,&QCheckBox::toggled,w,[this]{update();});
        QObject::connect(apply,&QPushButton::clicked,w,[this]{accept();});
        QObject::connect(cancel,&QPushButton::clicked,w,[this]{if(process&&!applying){err+="\n已取消";process->kill();}else if(worker){++generation;status->setText("已取消草稿摘要；不会启动 CLI。");}});
        update();
    }
    ~Impl(){if(process){process->disconnect(owner);if(!applying)process->kill();process->deleteLater();}if(worker){worker->disconnect(owner);worker->deleteLater();}}
    QWidget* pick(QLineEdit* e,const char* id,const QString& filter){auto* row=new QWidget;auto* l=new QHBoxLayout(row);l->setContentsMargins(0,0,0,0);l->addWidget(e,1);auto* b=button(id,"选择…");l->addWidget(b);QObject::connect(b,&QPushButton::clicked,owner,[this,e,filter]{const auto root=project;auto path=QFileDialog::getOpenFileName(owner,"选择本地文件",project,filter);if(root==project&&!path.isEmpty())e->setText(path);});return row;}
    bool can()const{return !project.isEmpty()&&!cli.isEmpty()&&!ownBusy&&!externalBusy&&!dirty&&!stale&&(!ready||ready());}
    void update(){const bool idle=can();preview->setEnabled(idle&&(mode->currentIndex()==1?!config->text().isEmpty():!library->text().isEmpty()&&!signature->text().isEmpty()&&!inputs->text().isEmpty()&&!outputs->text().isEmpty()));apply->setEnabled(idle&&!reviewDigest.isEmpty()&&staged&&approve->isChecked());approve->setEnabled(idle&&!reviewDigest.isEmpty());cancel->setEnabled(ownBusy&&!applying);mode->setEnabled(!ownBusy);localForm->setEnabled(!ownBusy);importForm->setEnabled(!ownBusy);}
    void invalidate(){if(changing)return;++generation;reviewDigest.clear();origin.clear();originSha.clear();staged.reset();approve->setChecked(false);proof->setText("审阅摘要已失效");report->clear();status->setText("输入已变化 · 未加载 / 未写入 / 未仿真");owner->setProperty("dpiModelState","idle");update();}
    void clear(){changing=true;for(auto* e:{config,library,signature,inputs,outputs})e->clear();dependencies->clear();mode->setCurrentIndex(0);changing=false;invalidate();scope->setText(project.isEmpty()?QString("请选择已建立的 P08 工程。"):QString("当前工程：")+project);}
    void bind(QString root,QString tool,bool b,bool d,bool t){bool changed=project!=root||cli!=tool;project=std::move(root);cli=std::move(tool);externalBusy=b;dirty=d;stale=t;
        if(changed){if(process&&!applying)process->kill();clear();try{if(project.isEmpty())throw std::runtime_error("no project");auto doc=ir::load(sv::path_from_utf8(s(project)));const auto& cs=doc.at("channels");if(cs.size()==1&&cs[0].contains("protocol")){const auto& p=cs[0].at("protocol");auto names=[&](const char* role){QStringList n;for(const auto& id:p.at(role))for(const auto& port:doc.at("ports"))if(port.at("id")==id)n<<q(port.at("name").get<std::string>());return n.join(',');};changing=true;inputs->setText(names("request_payload"));outputs->setText(names("response_payload"));if(doc.at("extensions").contains("dpi_model")){const auto& m=doc.at("extensions").at("dpi_model");library->setText(q(m.at("library").at("path").get<std::string>()));signature->setText(q(m.at("signature").get<std::string>()));QStringList deps;for(auto& x:m.at("dependencies"))deps<<q(x.at("path").get<std::string>());dependencies->setPlainText(deps.join('\n'));}changing=false;}}
        catch(...){changing=false;}}
        else if((dirty||stale)&&!ownBusy&&!reviewDigest.isEmpty())invalidate();update();
    }
    void setBusy(bool value){ownBusy=value;owner->setProperty("dpiModelBusy",value);if(busy)busy(value);update();}
    void problem(QString reason){reviewDigest.clear();proof->setText("无有效审阅摘要");approve->setChecked(false);status->setText("未写入 / 未加载："+reason);owner->setProperty("dpiModelState","error");update();}
    void prepare(){if(!can())return;invalidate();const auto stamp=generation;auto useImport=mode->currentIndex()==1;auto conf=config->text(),lib=library->text(),sig=signature->text(),deps=dependencies->toPlainText(),in=inputs->text(),ou=outputs->text();
        setBusy(true);status->setText("计算精确文件摘要，尚未加载模型…");owner->setProperty("dpiModelState","previewing");
        worker=new QFutureWatcher<Draft>(owner);auto* watch=worker;QObject::connect(watch,&QFutureWatcher<Draft>::finished,owner,[this,watch,stamp]{auto result=watch->result();worker=nullptr;watch->deleteLater();if(stamp!=generation){setBusy(false);return;}if(!result.error.isEmpty()){setBusy(false);problem(result.error);return;}staged=std::make_shared<QTemporaryFile>();if(!staged->open()||staged->write(result.bytes)!=result.bytes.size()||!staged->flush()){setBusy(false);problem("无法保存私有临时声明");return;}staged->close();origin=result.origin;originSha=result.originSha;launch(false,stamp);});
        watch->setFuture(QtConcurrent::run([useImport,conf,lib,sig,deps,in,ou]{Draft d;try{if(useImport){d.origin=canonical(conf);d.bytes=small(d.origin);d.originSha=sha(d.bytes);(void)parse(d.bytes);}else{auto p=canonical(lib);J leaf={{"path",s(p)},{"sha256",s(digestFile(p))},
#ifdef _WIN32
            {"platform","windows-x64"}
#else
            {"platform","linux-x86_64"}
#endif
            };J dep=J::array();for(auto& path:deps.split('\n',Qt::SkipEmptyParts)){auto f=canonical(path.trimmed());dep.push_back({{"path",s(f)},{"sha256",s(digestFile(f))}});}auto list=[](const QString& value){J a=J::array();for(auto& n:value.split(',',Qt::KeepEmptyParts))a.push_back(s(n.trimmed()));return a;};J config={{"schema","svut.dpi-model.v1"},{"abi_version",1u},{"signature",s(sig)},{"library",leaf},{"dependencies",dep},{"inputs",list(in)},{"outputs",list(ou)}};d.bytes=QByteArray::fromStdString(config.dump(2)+"\n");}}catch(const std::exception& e){d.error=q(e.what());}return d;}));
    }
    void accept(){if(!can()||reviewDigest.isEmpty()||!approve->isChecked()||!staged)return;try{if(!origin.isEmpty()&&sha(small(origin))!=originSha)bad("原配置已变化，请重新预览");}catch(const std::exception& e){invalidate();problem(q(e.what()));return;}setBusy(true);launch(true,generation);}
    void launch(bool write,quint64 stamp){applying=write;overflow=false;out.clear();err.clear();auto digest=reviewDigest;approve->setChecked(false);QStringList args={"project-ir","dpi-model",project,staged->fileName()};if(write)args<<"--accept"<<digest;auto* proc=new QProcess(owner);process=proc;const auto root=project;proc->setProgram(cli);proc->setArguments(args);proc->setWorkingDirectory(project);proc->setProcessChannelMode(QProcess::SeparateChannels);
        auto drain=[this,proc]{out+=proc->readAllStandardOutput();err+=proc->readAllStandardError();if(out.size()+err.size()>16*1024*1024){overflow=true;out.clear();err.clear();if(!applying)proc->kill();}};QObject::connect(proc,&QProcess::readyReadStandardOutput,owner,drain);QObject::connect(proc,&QProcess::readyReadStandardError,owner,drain);
        auto done=[this,proc,stamp,write,root,drain](int code,QProcess::ExitStatus how){if(process!=proc)return;drain();timer->stop();process=nullptr;proc->deleteLater();applying=false;if(stamp!=generation||root!=project){setBusy(false);return;}
            if(code||how!=QProcess::NormalExit||overflow){setBusy(false);problem(overflow?QString("原生输出超限"):QString::fromUtf8(err+out).left(3000));return;}
            try{auto j=parse(out);if(j.at("committed")!=write)bad("CLI 审阅结果状态不匹配");auto review=q(j.at("review_digest").get<std::string>());if(!QRegularExpression("^[0-9a-f]{64}$").match(review).hasMatch())bad("无有效审阅摘要");const auto& m=j.at("document").at("extensions").at("dpi_model");if(m.at("schema")!="svut.dpi-model.v1")bad("缺少目标 ABI 声明");
                report->setPlainText(q(m.dump(2))+"\n\n"+q(j.at("diff").get<std::string>()));proof->setText("精确审阅 SHA-256："+review);
                if(write){reviewDigest.clear();staged.reset();status->setText("配置已明确应用 · 未加载 / 未仿真 / 未签核");owner->setProperty("dpiModelState","applied");setBusy(false);if(reload&&project==root)reload();}
                else{reviewDigest=review;status->setText("只读差异预览已就绪 · 未加载 / 未写入 / 未仿真");owner->setProperty("dpiModelState","previewed");setBusy(false);}
            }catch(const std::exception& e){setBusy(false);problem(q(e.what()));}};
        QObject::connect(proc,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),owner,done);
        QObject::connect(proc,&QProcess::errorOccurred,owner,[this,proc,done](QProcess::ProcessError e){if(e==QProcess::FailedToStart){err=proc->errorString().toUtf8();done(1,QProcess::CrashExit);}});
        status->setText(write?"正在原子应用此前审阅的差异；不加载模型…":"原生 CLI 只读预览；不加载模型…");update();proc->start();if(!write)timer->start(60000);
    }
};
DpiModelPanel::DpiModelPanel(QWidget* p):QWidget(p),d(new Impl(this)){}
DpiModelPanel::~DpiModelPanel(){delete d;}
void DpiModelPanel::setContext(const QString& p,const QString& c,bool b,bool dirty,bool stale){d->bind(p,c,b,dirty,stale);}
void DpiModelPanel::setReadyHandler(std::function<bool()> f){d->ready=std::move(f);d->update();}
void DpiModelPanel::setBusyHandler(std::function<void(bool)> f){d->busy=std::move(f);}
void DpiModelPanel::setReloadHandler(std::function<void()> f){d->reload=std::move(f);}
void DpiModelPanel::reset(){if(d->process&&!d->applying)d->process->kill();d->project.clear();d->cli.clear();d->clear();}
}
