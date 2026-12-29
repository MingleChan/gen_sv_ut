#include "gui/ai_assist_panel.hpp"
#include <QtWidgets>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringDecoder>
namespace svut::desktop {
namespace {
QByteArray regularBytes(const QString& path,qint64 limit=4*1024*1024){QFileInfo i(path);QFile f(path);if(!i.isFile()||i.isSymLink()||i.size()>limit||!f.open(QIODevice::ReadOnly))return {};auto b=f.read(limit+1);if(f.error()!=QFile::NoError||b.size()>limit)return {};return b;}
QString digest(QByteArray bytes){return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());}
bool validHash(QString v){static QRegularExpression re("^[0-9a-f]{64}$");return re.match(v).hasMatch();}
}
class AiAssistPanel::Impl {
public:
    AiAssistPanel* w; QTabWidget* tabs; QLineEdit *policy,*request,*session,*credential; QLabel *status,*recipient,*note;
    QPushButton *preview,*send,*cancel,*useStaged;QCheckBox* approved;QPlainTextEdit *body,*response;QProcess *job,*cancelJob;
    QWidget* stagedBox;QLineEdit *stagedEndpoint,*stagedModel;QPlainTextEdit* stagedView;QTemporaryDir stagedDir;
    nlohmann::json projection=nullptr; QString purpose;
    QString root,cli,state="OFF",planSha,bodySha,reviewedSession,operation;bool externalBusy=false,dirty=false,stale=false,localBusy=false,credentialMode=false;
    std::function<bool()> ready;std::function<void(bool)> busy;
    explicit Impl(AiAssistPanel* owner):w(owner){
        w->setObjectName("aiAssistPanel");w->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
        auto* outer=new QVBoxLayout(w);outer->setContentsMargins(6,6,6,6);auto* title=new QHBoxLayout;auto* titleLabel=new QLabel("辅助分析 · 本地优先");titleLabel->setStyleSheet("font-weight:600");title->addWidget(titleLabel,1);auto* hide=new QPushButton("收起");title->addWidget(hide);outer->addLayout(title);QObject::connect(hide,&QPushButton::clicked,w,&QWidget::hide);
        tabs=new QTabWidget;tabs->setObjectName("aiAssistTabs");tabs->setDocumentMode(true);outer->addWidget(tabs);
        auto* scroll=new QScrollArea;scroll->setObjectName("aiPrivacyScroll");scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);auto* page=new QWidget;auto* col=new QVBoxLayout(page);col->setContentsMargins(4,6,4,6);scroll->setWidget(page);tabs->addTab(scroll,"隐私与模型");
        status=new QLabel;status->setObjectName("aiPrivacyStatus");status->setTextFormat(Qt::PlainText);status->setWordWrap(true);col->addWidget(status);
        note=new QLabel("默认 OFF、零外发。仅使用本工程明确选择的白名单及请求；先审阅实际发送字节，批准后仅一次请求。本地失败不回退远程。模型回复未经验证，不会改判或修改工程。`取消`不能撤回已发送的数据。");note->setWordWrap(true);note->setTextFormat(Qt::PlainText);col->addWidget(note);
        auto* form=new QFormLayout;form->setContentsMargins(0,0,0,0);col->addLayout(form);
        auto field=[&](QString label,const char* id,bool destination){auto* row=new QWidget;auto* h=new QHBoxLayout(row);h->setContentsMargins(0,0,0,0);auto* e=new QLineEdit;e->setObjectName(id);e->setPlaceholderText(destination?"尚不存在的绝对目录，位于工程之外":"明确选择 JSON 文件");h->addWidget(e,1);auto* choose=new QPushButton("选择");h->addWidget(choose);QObject::connect(choose,&QPushButton::clicked,w,[this,e,destination]{auto p=destination?QFileDialog::getExistingDirectory(w,"选择会话父目录"):QFileDialog::getOpenFileName(w,"选择本地声明",{},"JSON (*.json)");if(!p.isEmpty()){if(destination)p=QDir(p).filePath("svut-ai-"+QDateTime::currentDateTimeUtc().toString("yyyyMMdd-hhmmss-zzz"));e->setText(p);}});form->addRow(label,row);return e;};
        policy=field("工程隐私策略","aiPolicyPath",false);request=field("待审阅请求","aiRequestPath",false);session=field("本地审计会话","aiSessionPath",true);
        stagedBox=new QWidget;auto* stagedLayout=new QFormLayout(stagedBox);stagedLayout->setContentsMargins(0,0,0,0);
        stagedView=new QPlainTextEdit;stagedView->setObjectName("aiStagedProjection");stagedView->setReadOnly(true);stagedView->setMaximumHeight(90);stagedLayout->addRow("匿名候选（仅本地）",stagedView);
        stagedEndpoint=new QLineEdit;stagedEndpoint->setObjectName("aiStagedEndpoint");stagedEndpoint->setPlaceholderText("从已选择的策略中明确指定原始 URL");stagedLayout->addRow("实际接收 URL",stagedEndpoint);
        stagedModel=new QLineEdit;stagedModel->setObjectName("aiStagedModel");stagedModel->setPlaceholderText("从策略白名单中明确指定模型");stagedLayout->addRow("实际模型",stagedModel);
        useStaged=new QPushButton("生成本地候选请求 · 不发送");useStaged->setObjectName("aiUseStagedProjection");stagedLayout->addRow("",useStaged);col->addWidget(stagedBox);stagedBox->hide();
        auto stageChanged=[this]{if(!projection.is_null()&&!localBusy){if(state=="WAIT_APPROVAL")invalidate("OFF · 匿名候选接收方已变化，旧审批已失效。");if(request->text().startsWith(stagedDir.path()+"/")){request->clear();session->clear();}}update();};
        QObject::connect(stagedEndpoint,&QLineEdit::textChanged,w,stageChanged);QObject::connect(stagedModel,&QLineEdit::textChanged,w,stageChanged);
        QObject::connect(useStaged,&QPushButton::clicked,w,[this]{if(!canStart()||projection.is_null()||!stagedDir.isValid()||stagedEndpoint->text().trimmed().isEmpty()||stagedModel->text().trimmed().isEmpty())return;
            const nlohmann::json req={{"schema","svut.ai.request.v1"},{"endpoint",stagedEndpoint->text().trimmed().toStdString()},{"model",stagedModel->text().trimmed().toStdString()},{"purpose",purpose.toStdString()},{"sections",nlohmann::json::array({projection})}};
            QTemporaryFile file(stagedDir.filePath("request-XXXXXX.json"));if(!file.open()){status->setText("无法建立本地候选文件，未发送。");return;}auto bytes=QByteArray::fromStdString(req.dump());if(file.write(bytes)!=bytes.size()||!file.flush()){status->setText("本地候选文件写入失败，未发送。");return;}
            file.setAutoRemove(false);file.close();request->setText(file.fileName());status->setText("已生成本地匿名候选请求。请选择策略及全新会话目录，再预览实际字节。");});
        recipient=new QLabel("未审阅 · 不会连接模型");recipient->setObjectName("aiRecipient");recipient->setTextFormat(Qt::PlainText);recipient->setWordWrap(true);col->addWidget(recipient);
        auto* buttons=new QHBoxLayout;preview=new QPushButton("生成本地预览");preview->setObjectName("aiPreview");cancel=new QPushButton("取消");cancel->setObjectName("aiCancel");buttons->addWidget(preview);buttons->addWidget(cancel);buttons->addStretch();col->addLayout(buttons);
        auto* reviewTabs=new QTabWidget;reviewTabs->setDocumentMode(true);body=new QPlainTextEdit;body->setObjectName("aiRequestBody");body->setReadOnly(true);body->setLineWrapMode(QPlainTextEdit::WidgetWidth);body->setMinimumHeight(115);response=new QPlainTextEdit;response->setObjectName("aiResponseBody");response->setReadOnly(true);response->setMinimumHeight(115);reviewTabs->addTab(body,"实际请求字节");reviewTabs->addTab(response,"模型回复 · 未验证");col->addWidget(reviewTabs,1);
        credential=new QLineEdit;credential->setObjectName("aiEphemeralCredential");credential->setEchoMode(QLineEdit::Password);credential->setPlaceholderText("仅本次 HTTPS 凭据，内存输入、不保存");credential->hide();col->addWidget(credential);
        auto* approvalRow=new QHBoxLayout;approved=new QCheckBox("我已审阅精确接收方、模型和请求内容");approved->setObjectName("aiApproved");approved->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Preferred);send=new QPushButton("批准并发送一次");send->setObjectName("aiSend");approvalRow->addWidget(approved,1);approvalRow->addWidget(send);col->addLayout(approvalRow);
        job=new QProcess(w);cancelJob=new QProcess(w);job->setProcessChannelMode(QProcess::SeparateChannels);cancelJob->setProcessChannelMode(QProcess::SeparateChannels);
        for(auto* edit:{policy,request,session})QObject::connect(edit,&QLineEdit::textChanged,w,[this]{if(!localBusy)invalidate("OFF · 路径已变化，请重新生成本地预览。");});
        QObject::connect(approved,&QCheckBox::toggled,w,[this]{update();});QObject::connect(credential,&QLineEdit::textChanged,w,[this]{update();});
        QObject::connect(preview,&QPushButton::clicked,w,[this]{if(!canStart()||!pathsReady())return;invalidate("正在生成本地预览 · 零外发");reviewedSession=session->text().trimmed();start("plan",{"ai","plan",root,"--policy",policy->text().trimmed(),"--request",request->text().trimmed(),"--session",reviewedSession});});
        QObject::connect(send,&QPushButton::clicked,w,[this]{if(!canStart()||state!="WAIT_APPROVAL"||!approved->isChecked()||!validHash(planSha)||reviewedSession!=session->text().trimmed())return;QStringList args={"ai","send",reviewedSession,"--approve",planSha};QByteArray token;if(credentialMode){if(credential->text().isEmpty())return;args<<"--token-stdin";token=credential->text().toUtf8();token+='\n';}credential->clear();approved->setChecked(false);setState("SENDING","已明确批准，正在发送一次；已发送的字节无法撤回。");start("send",args,token);token.fill('\0');});
        QObject::connect(cancel,&QPushButton::clicked,w,[this]{if(reviewedSession.isEmpty())return;if(localBusy&&operation=="send"&&cancelJob->state()==QProcess::NotRunning){cancel->setEnabled(false);cancelJob->start(cli,{"ai","cancel",reviewedSession});status->setText("已请求取消；等待实际审计，无法撤回已发送字节。");}else if(!localBusy&&!externalBusy&&state=="WAIT_APPROVAL"&&!cli.isEmpty())start("cancel",{"ai","cancel",reviewedSession});});
        QObject::connect(job,&QProcess::finished,w,[this](int rc,QProcess::ExitStatus how){complete(rc,how);});
        QObject::connect(job,&QProcess::errorOccurred,w,[this](QProcess::ProcessError e){if(e==QProcess::FailedToStart&&localBusy){operation.clear();localBusy=false;if(busy)busy(false);setState("ERROR","本地 CLI 无法启动；未确认传输结果，不自动重试。");update();}});
        QObject::connect(cancelJob,&QProcess::finished,w,[this](int,QProcess::ExitStatus){auto j=QJsonDocument::fromJson(cancelJob->readAllStandardOutput()).object();if(localBusy&&operation=="send")status->setText(j.value("status").toString()=="CANCEL_REQUESTED"?"取消请求已记录。等待真实审计。":"取消状态待最终审计；不宣称零外发。");});
        invalidate("OFF · 未配置，不会发出网络请求。");
    }
    bool pathsReady()const{return QDir::isAbsolutePath(policy->text().trimmed())&&QDir::isAbsolutePath(request->text().trimmed())&&QDir::isAbsolutePath(session->text().trimmed());}
    bool canStart()const{return !root.isEmpty()&&!cli.isEmpty()&&!localBusy&&!externalBusy&&!dirty&&!stale&&(!ready||ready());}
    void setState(QString next,QString message){state=next;w->setProperty("aiPrivacyState",state);status->setText(message);}
    void invalidate(QString msg){planSha.clear();bodySha.clear();reviewedSession.clear();credentialMode=false;credential->clear();credential->hide();approved->setChecked(false);body->clear();response->clear();recipient->setText("未审阅 · 不会连接模型");setState("OFF",msg);update();}
    void update(){const bool available=canStart();for(auto* e:{policy,request,session})e->setEnabled(!localBusy);preview->setEnabled(available&&pathsReady());approved->setEnabled(available&&state=="WAIT_APPROVAL");send->setEnabled(available&&state=="WAIT_APPROVAL"&&approved->isChecked()&&validHash(planSha)&&(!credentialMode||!credential->text().isEmpty()));cancel->setEnabled((!localBusy&&!externalBusy&&!cli.isEmpty()&&state=="WAIT_APPROVAL")||(localBusy&&operation=="send"&&cancelJob->state()==QProcess::NotRunning));if(useStaged)useStaged->setEnabled(available&&!projection.is_null()&&!stagedEndpoint->text().trimmed().isEmpty()&&!stagedModel->text().trimmed().isEmpty());w->setProperty("aiBusy",localBusy);}
    void start(QString op,QStringList args,QByteArray token={}){if(job->state()!=QProcess::NotRunning)return;operation=op;localBusy=true;update();if(busy)busy(true);job->start(cli,args);if(!token.isEmpty())job->write(token);job->closeWriteChannel();token.fill('\0');}
    void complete(int rc,QProcess::ExitStatus how){const QString op=operation;operation.clear();const auto raw=job->readAllStandardOutput();auto parsed=QJsonDocument::fromJson(raw);auto j=parsed.object();const auto result=j.value("status").toString();localBusy=false;approved->setChecked(false);credential->clear();
        if(how!=QProcess::NormalExit||!parsed.isObject()||result.isEmpty()){setState("ERROR",op=="send"?"本地进程中断；网络结果未知，请核验本地会话，不自动重试。":"本地命令失败，不自动重试。");}
        else if(op=="plan"&&rc==0&&result=="WAIT_APPROVAL"){
            auto bytes=regularBytes(QDir(reviewedSession).filePath("request.body"));auto sh=j.value("request_sha256").toString(),ph=j.value("plan_sha256").toString();QStringDecoder decoder(QStringDecoder::Utf8);auto text=decoder(bytes);
            if(bytes.isEmpty()||decoder.hasError()||!validHash(sh)||!validHash(ph)||digest(bytes)!=sh||j.value("request_body").toString().toUtf8()!=bytes||j.value("network_attempted")!=false){setState("ERROR","实际请求字节、摘要或无网络证明不匹配，禁止发送。");}
            else{planSha=ph;bodySha=sh;body->setPlainText(text);credentialMode=j.value("headers").toObject().contains("Authorization");credential->setVisible(credentialMode);recipient->setText(QString("接收方 %1\n模型 %2 · %3 · %4 字节\n请求 SHA-256 %5\n批准 SHA-256 %6\n请求头 %7") .arg(j.value("endpoint").toString(),j.value("model").toString(),j.value("service_label").toString()).arg(bytes.size()).arg(sh,ph,QString::fromUtf8(QJsonDocument(j.value("headers").toObject()).toJson(QJsonDocument::Compact))));setState("WAIT_APPROVAL","本地预览：未建立连接。请人工审阅接收方和实际发送字节。");}
        }else if(result=="RECEIVED"&&op=="send"&&rc==0&&j.value("model_verified")==false){auto bytes=regularBytes(QDir(reviewedSession).filePath("response.json"));if(bytes.isEmpty()||digest(bytes)!=j.value("response_sha256").toString()){setState("ERROR","实际回复摘要不一致，拒绝显示或使用；请核验本地审计，不自动重试。");}else{response->setPlainText(QString::fromUtf8(bytes));setState("RECEIVED","模型已回复（未经验证）；仅保留原始回复，未修改任何判定、覆盖率或工程。");}planSha.clear();}
        else if(result=="CANCELLED"||result=="CANCELLED_AFTER_SEND"){setState(result,result=="CANCELLED"&&j.value("network_attempted")==false?"已取消，审计确认未建立网络请求。":"已取消，但可能已有数据发送；请查看实际审计。");planSha.clear();}
        else{setState("ERROR",QString("%1 · %2；不自动重试。") .arg(result,j.value("error").toString().left(500)));planSha.clear();}
        if(busy)busy(false);update();
    }
};
AiAssistPanel::AiAssistPanel(QWidget* p):QWidget(p),d(new Impl(this)){}
AiAssistPanel::~AiAssistPanel(){d->job->disconnect(this);d->cancelJob->disconnect(this);if(d->job->state()!=QProcess::NotRunning){d->job->terminate();if(!d->job->waitForFinished(1500)){d->job->kill();d->job->waitForFinished(1500);}}if(d->cancelJob->state()!=QProcess::NotRunning){d->cancelJob->kill();d->cancelJob->waitForFinished(1500);}delete d;}
void AiAssistPanel::setContext(const QString& root,const QString& cli,bool busy,bool dirty,bool stale){bool changed=d->root!=root;d->root=root;d->cli=cli;d->externalBusy=busy;d->dirty=dirty;d->stale=stale;if(changed&&!d->localBusy)reset();d->update();}
void AiAssistPanel::setReadyHandler(std::function<bool()> fn){d->ready=std::move(fn);d->update();}
void AiAssistPanel::setBusyHandler(std::function<void(bool)> fn){d->busy=std::move(fn);}
void AiAssistPanel::reset(){if(d->localBusy)return;d->policy->clear();d->request->clear();d->session->clear();d->projection=nullptr;d->purpose.clear();d->stagedEndpoint->clear();d->stagedModel->clear();d->stagedView->clear();d->stagedBox->hide();d->invalidate("OFF · 未配置，不会发出网络请求。");}
void AiAssistPanel::stageProjection(const nlohmann::json& projection,const QString& purpose){
    if(d->localBusy||d->root.isEmpty()||!projection.is_object()||!projection.contains("kind"))return;
    if((projection.at("kind")!="diagnostic"||purpose!="diagnosis")&&(projection.at("kind")!="spec"||purpose!="test_draft")&&(projection.at("kind")!="coverage"||purpose!="coverage_gap"))return;
    const auto raw=projection.dump();if(raw.size()>4*1024*1024)return;
    d->invalidate("OFF · 已选择新的匿名候选，旧请求及审批已失效。");d->request->clear();d->session->clear();d->projection=projection;d->purpose=purpose;d->stagedEndpoint->clear();d->stagedModel->clear();d->stagedView->setPlainText(QString::fromStdString(raw));d->stagedBox->show();d->tabs->setCurrentIndex(0);d->update();
}
QTabWidget* AiAssistPanel::tabs()const{return d->tabs;}
}
