#include "gui/validation_tools_panel.hpp"
#include "gui/ev02_rules_panel.hpp"
#include "gui/trust_hud.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include "core/vectors.hpp"
#include "sim/table_check.hpp"
#include <QtWidgets>
#include <QProcess>
#include <QTemporaryFile>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <algorithm>
#include <charconv>
#include <stdexcept>
namespace svut::desktop {
namespace {
using J=nlohmann::json;
constexpr qint64 fileLimit=16*1024*1024,outputLimit=32*1024*1024;
QString txt(const std::string& s){return QString::fromStdString(s);}
[[noreturn]] void bad(const QString& s){throw std::runtime_error(s.toStdString());}
const QStringList kinds{"RV_VALID_HOLD","DATA_STABLE","CTRL_KNOWN","DATA_KNOWN","RESET_CONTROL","RESET_RELEASE",
                        "RESPONSE_BOUND","NO_SPURIOUS_RESPONSE","FIFO_LEVEL_RANGE"};
bool resetKind(const QString& s){return s=="RESET_CONTROL"||s=="RESET_RELEASE";}
bool portKind(const QString& s){return resetKind(s)||s=="FIFO_LEVEL_RANGE";}
bool digest(const QString& s){return QRegularExpression("^[0-9a-f]{64}$").match(s).hasMatch();}
QByteArray read(const QString& path,qint64 limit=fileLimit){
    QFile f(path);if(!f.open(QIODevice::ReadOnly)||f.size()<0||f.size()>limit)bad("文件不存在、无法读取或超限："+path);
    auto bytes=f.read(limit+1);if(bytes.size()>limit||f.error()!=QFileDevice::NoError)bad("读取失败或超限："+path);return bytes;
}
J parse(const QByteArray& b,const QString& source){
    return svut::ir::parse(std::string_view(b.constData(),std::size_t(b.size())),source.toStdString());
}
QString valueString(const J& j){
    if(!j.is_number_unsigned())bad("需要无损无符号整数");
    return QString::number(qulonglong(j.get<std::uint64_t>()));
}
std::uint64_t exactUnsigned(const QString& text){
    auto bytes=text.trimmed().toLatin1();std::uint64_t value=0;
    auto p=std::from_chars(bytes.constData(),bytes.constData()+bytes.size(),value);
    if(bytes.isEmpty()||p.ec!=std::errc()||p.ptr!=bytes.constData()+bytes.size())bad("需要精确非负十进制整数："+text);
    return value;
}
QPushButton* button(QLayout* l,const char* id,const QString& title){
    auto* b=new QPushButton(title);b->setObjectName(id);b->setAutoDefault(false);l->addWidget(b);return b;
}
QLabel* label(QVBoxLayout* l,const char* id,const QString& title){
    auto* result=new QLabel(title);result->setObjectName(id);result->setWordWrap(true);
    result->setTextFormat(Qt::PlainText);result->setTextInteractionFlags(Qt::TextSelectableByMouse);l->addWidget(result);return result;
}
QPlainTextEdit* output(QVBoxLayout* l,const char* id){
    auto* out=new QPlainTextEdit;out->setObjectName(id);out->setReadOnly(true);out->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    out->setMinimumHeight(100);out->setMaximumHeight(210);out->setAccessibleName("原生命令完整输出（有界，非重新判定）");
    l->addWidget(out);return out;
}
QLineEdit* pathRow(QFormLayout* form,QWidget* owner,const char* id,const QString& title,bool directory=false,const QString& filter="JSON (*.json);;所有文件 (*)"){
    auto* row=new QWidget;auto* h=new QHBoxLayout(row);h->setContentsMargins(0,0,0,0);h->setSpacing(4);
    auto* edit=new QLineEdit;edit->setObjectName(id);edit->setAccessibleName(title);
    edit->setMinimumWidth(0);edit->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    auto* choose=new QPushButton("选择…");choose->setObjectName(QString::fromLatin1(id)+"Choose");choose->setAutoDefault(false);
    choose->setAccessibleName(title+" 选择文件");
    h->addWidget(edit,1);h->addWidget(choose);form->addRow(title,row);
    QObject::connect(choose,&QPushButton::clicked,owner,[owner,edit,title,directory,filter]{
        const auto p=directory?QFileDialog::getExistingDirectory(owner,title,edit->text()):
            QFileDialog::getOpenFileName(owner,title,edit->text(),filter);
        if(!p.isEmpty())edit->setText(p);
    });
    return edit;
}
QLineEdit* inputRow(QFormLayout* form,const char* id,const QString& title){
    auto* edit=new QLineEdit;edit->setObjectName(id);edit->setAccessibleName(title);edit->setMinimumWidth(0);
    edit->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);form->addRow(title,edit);return edit;
}
QLineEdit* exportPathRow(QFormLayout* form,QWidget* owner,const char* id,const QString& title,const QString& filter){
    auto* row=new QWidget;auto* h=new QHBoxLayout(row);h->setContentsMargins(0,0,0,0);h->setSpacing(4);
    auto* edit=new QLineEdit;edit->setObjectName(id);edit->setAccessibleName(title);
    edit->setMinimumWidth(0);edit->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    edit->setPlaceholderText("新文件绝对路径；留空时可在导出时选择");
    auto* choose=new QPushButton("选路径…");choose->setObjectName(QString::fromLatin1(id)+"Choose");
    choose->setAutoDefault(false);choose->setAccessibleName(title+" 选择新路径");
    h->addWidget(edit,1);h->addWidget(choose);form->addRow(title,row);
    QObject::connect(choose,&QPushButton::clicked,owner,[owner,edit,title,filter]{
        const auto bound=owner->property("validationProject");
        const auto path=QFileDialog::getSaveFileName(owner,title,edit->text(),filter);
        // This only stages a destination; it never writes the chosen file.
        // A nested path chooser must not repopulate a switched project.
        if(!path.isEmpty()&&bound==owner->property("validationProject"))edit->setText(path);
    });
    return edit;
}
QFormLayout* form(QVBoxLayout* l){
    auto* f=new QFormLayout;f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    f->setRowWrapPolicy(QFormLayout::WrapLongRows);f->setHorizontalSpacing(8);f->setVerticalSpacing(4);l->addLayout(f);return f;
}
QVBoxLayout* tabLayout(QTabWidget* tabs,const QString& title){
    auto* page=new QWidget;auto* l=new QVBoxLayout(page);l->setContentsMargins(8,8,8,8);l->setSpacing(6);tabs->addTab(page,title);return l;
}
QString errorText(const J& j){return j.contains("error")&&j.at("error").is_string()?txt(j.at("error").get<std::string>()):QString{};}
}
ValidationToolsPanel::ValidationToolsPanel(QWidget* parent):QWidget(parent){
    setObjectName("validationToolsPanel");setAccessibleName("验证工具：定点黄金、离线黄金与协议断言");
    setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
    auto* l=new QVBoxLayout(this);l->setContentsMargins(8,8,8,8);l->setSpacing(5);
    auto* h=new QHBoxLayout;
    auto* heading=new QLabel("验证工具");heading->setObjectName("cardTitle");h->addWidget(heading,1);
    cancel=button(h,"validationToolsCancel","取消只读任务");
    auto* close=button(h,"validationToolsClose","收起");
    connect(close,&QPushButton::clicked,this,&QWidget::hide);
    l->addLayout(h);
    label(l,"validationToolsHint","真实 CLI 操作。定点计算/向量校验不是签核；SVA 仅在审阅通过并点应用后修改工程。");
    tabs=new QTabWidget;tabs->setObjectName("validationToolsTabs");tabs->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
    l->addWidget(tabs);
    constructFixed();constructOffline();constructAssertions();constructScript();
    {
        auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
        scroll->setMaximumHeight(360);
        ev02=new Ev02RulesPanel(scroll,[this]{if(tabs)tabs->setCurrentIndex(3);});
        scroll->setWidget(ev02);
        tabs->addTab(scroll,"规则与模板");
    }
    connect(tabs,&QTabWidget::currentChanged,this,[this](int i){if(i==4)refreshRuleBindings();});
    timeout=new QTimer(this);timeout->setSingleShot(true);
    connect(timeout,&QTimer::timeout,this,[this]{
        if(process&&running&&!exclusive(running->action)){err+="\n原生只读任务超时";process->kill();}
    });
    connect(cancel,&QPushButton::clicked,this,[this]{
        if(process&&running&&!exclusive(running->action)){err+="\n用户取消";process->kill();}
    });
    updateEnabled();
}
ValidationToolsPanel::~ValidationToolsPanel()=default;
void ValidationToolsPanel::constructFixed(){
    auto* l=tabLayout(tabs,"定点黄金 F07");
    label(l,"fixedHint","选择明确补码位宽/小数位/舍入/溢出规则声明；原值使用精确二进制串，X/Z 不会被解释为 0。");
    auto* f=form(l);
    decl=pathRow(f,this,"fixedDeclaration","定点声明 JSON");
    inputs=pathRow(f,this,"fixedInputs","输入值 JSON");
    auto* row=new QHBoxLayout;evaluate=button(row,"fixedEvaluate","计算");
    emitSv=button(row,"fixedEmitSv","生成 SV");l->addLayout(row);
    expectValue=inputRow(f,"fixedExpected","期望原始位串");
    actualValue=inputRow(f,"fixedActual","实际原始位串");
    compare=button(l,"fixedCompare","按声明容差比较");
    auto* g=form(l);
    fixedBundle=pathRow(g,this,"fixedSceneBundle","S13 场景目录",true);
    mapping=pathRow(g,this,"fixedInputMapping","输入/端口映射 JSON");
    fixedExportDestination=exportPathRow(g,this,"fixedExportDestination","新导出文件（可选）","JSON / SV (*.json *.sv);;所有文件 (*)");
    row=new QHBoxLayout;golden=button(row,"fixedGolden","生成场景绑定黄金");
    fixedExport=button(row,"fixedExport","导出新文件");l->addLayout(row);
    fixedStatus=label(l,"fixedStatus","未计算 · 未签核");fixedOutput=output(l,"fixedOutput");
    for(auto* e:{decl,inputs,expectValue,actualValue,fixedBundle,mapping})
        connect(e,&QLineEdit::textChanged,this,[this](const QString&){if(!changing)invalidateFixed();});
    connect(evaluate,&QPushButton::clicked,this,[this]{start(Action::Evaluate);});
    connect(compare,&QPushButton::clicked,this,[this]{start(Action::Compare);});
    connect(emitSv,&QPushButton::clicked,this,[this]{start(Action::EmitSv);});
    connect(golden,&QPushButton::clicked,this,[this]{start(Action::FixedGolden);});
    connect(fixedExport,&QPushButton::clicked,this,[this]{saveArtifact(fixedArtifact);});
}
void ValidationToolsPanel::constructOffline(){
    auto* l=tabLayout(tabs,"离线黄金 F08");
    label(l,"offlineHint","选择已编译场景。静态计划可结合独立黄金向量；动态事件计划可直接运行并核验物理调度。两者均非正式签核。");
    auto* f=form(l);
    offlineBundle=pathRow(f,this,"offlineBundle","S13 场景目录",true);
    vectors=pathRow(f,this,"offlineVectors","黄金向量 JSON");
    offlineExportDestination=exportPathRow(f,this,"offlineExportDestination","新绑定参考文件（可选）","JSON (*.json);;所有文件 (*)");
    auto* row=new QHBoxLayout;binding=button(row,"offlineBinding","核对绑定");
    validate=button(row,"offlineValidate","校验向量");offlineExport=button(row,"offlineExport","导出绑定参考");l->addLayout(row);
    auto* c=form(l);
    capture=pathRow(c,this,"offlineCapture","已存在采集日志",false,"日志 (*.log *.txt);;所有文件 (*)");
    captureRun=inputRow(c,"offlineRunId","原始运行 ID");
    captureTask=inputRow(c,"offlineTaskId","原始任务 ID");
    compareCapture=button(l,"offlineCompareCapture","诊断比对已有采集（非签核）");
    auto* d=form(l);
    auto* destRow=new QHBoxLayout;runDestination=new QLineEdit;runDestination->setObjectName("offlineDestination");
    runDestination->setAccessibleName("新审计 JSON");runDestination->setPlaceholderText("新审计 JSON；同时产生原始采集日志");
    runDestination->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);destRow->addWidget(runDestination,1);
    auto* pick=button(destRow,"offlineDestinationChoose","选择…");d->addRow("新审计 JSON",destRow);
    connect(pick,&QPushButton::clicked,this,[this]{
        const auto file=QFileDialog::getSaveFileName(this,"选择新审计 JSON",runDestination->text(),"JSON (*.json)");
        if(!file.isEmpty())runDestination->setText(file);
    });
    runCase=inputRow(d,"offlineCase","用例（可选）");runCase->setPlaceholderText("留空使用 CLI 默认注册用例");
    runSimulator=pathRow(d,this,"offlineSimulator","外部 harness（可选）",false,"所有文件 (*)");
    runSimulator->setPlaceholderText("留空使用当前工程已核验的 UVS 编译戳；外部仅限验证");
    auto* runButtons=new QHBoxLayout;
    offlineRun=button(runButtons,"offlineRun","实际离线黄金对比");
    offlineEventRun=button(runButtons,"offlineEventRun","运行动态事件计划");
    l->addLayout(runButtons);
    offlineStatus=label(l,"offlineStatus","未校验");
    rawStatus=label(l,"offlineRawState","原始采集：未运行");
    finalStatus=label(l,"offlineFinalState","最终比对：未运行 / 未签核");
    offlineOutput=output(l,"offlineOutput");
    for(auto* e:{offlineBundle,vectors,capture,captureRun,captureTask,runDestination,runCase,runSimulator})
        connect(e,&QLineEdit::textChanged,this,[this](const QString&){if(!changing)invalidateOffline();});
    connect(binding,&QPushButton::clicked,this,[this]{start(Action::Binding);});
    connect(validate,&QPushButton::clicked,this,[this]{start(Action::Validate);});
    connect(compareCapture,&QPushButton::clicked,this,[this]{start(Action::CompareCapture);});
    connect(offlineRun,&QPushButton::clicked,this,[this]{start(Action::OfflineRun);});
    connect(offlineEventRun,&QPushButton::clicked,this,[this]{start(Action::EventRun);});
    connect(offlineExport,&QPushButton::clicked,this,[this]{saveArtifact(offlineArtifact);});
}
void ValidationToolsPanel::constructAssertions(){
    auto* l=tabLayout(tabs,"协议 / 复位 SVA F10");
    label(l,"assertionsHint","勾选“配置”才纳入 F10 声明，启用独立于配置。P08 握手规则需要真实通道；端口规则要求明确的输出与非负整数。应用替换 F10 规则，不删除自动 X/Z 或用户区。");
    auto* f=form(l);configPath=pathRow(f,this,"assertionsConfig","外部声明 JSON");
    auto* row=new QHBoxLayout;
    importConfig=button(row,"assertionsImportConfig","载入声明");
    loadCurrent=button(row,"assertionsLoadCurrent","读取工程当前规则");l->addLayout(row);
    ruleTable=new QTableWidget;ruleTable->setObjectName("assertionsRules");ruleTable->setAccessibleName("F10 九类断言及端口参数配置");
    ruleTable->setColumnCount(8);ruleTable->setHorizontalHeaderLabels({"配置","启用","规则","输出端口","复位值","最小","最大","等待拍"});
    ruleTable->setSelectionBehavior(QAbstractItemView::SelectRows);ruleTable->setSelectionMode(QAbstractItemView::SingleSelection);
    ruleTable->setMinimumHeight(148);ruleTable->setMaximumHeight(245);
    ruleTable->verticalHeader()->hide();ruleTable->setAlternatingRowColors(true);
    ruleTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    l->addWidget(ruleTable);
    row=new QHBoxLayout;addKind=new QComboBox;addKind->setObjectName("assertionsAddKind");addKind->addItems(kinds);row->addWidget(addKind);
    addRule=button(row,"assertionsAddRule","新增规则");removeRule=button(row,"assertionsRemoveRule","移除所选");l->addLayout(row);
    row=new QHBoxLayout;preview=button(row,"assertionsPreview","预览实际差异");apply=button(row,"assertionsApply","确认应用已审阅差异");l->addLayout(row);
    assertProof=label(l,"assertionsProof","未生成审阅摘要");
    assertStatus=label(l,"assertionsStatus","未预览 / 未写入 / 未实仿");
    assertOutput=output(l,"assertionsOutput");
    connect(ruleTable,&QTableWidget::itemChanged,this,[this](QTableWidgetItem*){if(!changing)invalidateAssertions("规则修改，旧审阅摘要已失效");});
    connect(importConfig,&QPushButton::clicked,this,[this]{loadAssertionFile();});
    connect(loadCurrent,&QPushButton::clicked,this,[this]{loadAssertions();});
    connect(configPath,&QLineEdit::textChanged,this,[this](const QString&){if(!changing)invalidateAssertions("外部配置选择已变更；载入后重新预览");});
    connect(addRule,&QPushButton::clicked,this,[this]{appendRule(addKind->currentText(),J{{"kind",addKind->currentText().toStdString()},{"enabled",false}});invalidateAssertions("新增配置，重新预览");});
    connect(removeRule,&QPushButton::clicked,this,[this]{if(ruleTable->currentRow()>=0){ruleTable->removeRow(ruleTable->currentRow());invalidateAssertions("移除 staged 规则，重新预览");}});
    connect(preview,&QPushButton::clicked,this,[this]{preparePreview();});
    connect(apply,&QPushButton::clicked,this,[this]{startApply();});
}
void ValidationToolsPanel::constructScript(){
    auto* l=tabLayout(tabs,"脚本黄金 F11");
    label(l,"scriptHint","外部 Python 脚本以当前用户权限运行（隔离解释器不等于操作系统沙箱）。仅选择可信本地脚本。逐阶段审阅解释器、脚本指纹、精确参数数组、随机种子、请求和 nonce 后，分别批准一次执行；不会自动运行。");
    auto* f=form(l);
    scriptSession=exportPathRow(f,this,"scriptGoldenSession","会话绝对目录","所有文件 (*)");
    scriptSession->setPlaceholderText("新的绝对会话目录；或选择已有会话，仅核验");
    auto* existing=button(l,"scriptExistingSession","选择已有会话（仅核验）");
    connect(existing,&QPushButton::clicked,this,[this]{
        const auto root=project;
        auto p=QFileDialog::getExistingDirectory(this,"选择已有脚本黄金会话",scriptSession->text());
        if(root==project&&!p.isEmpty())scriptSession->setText(p);
    });
    label(l,"scriptInputTitle","1 · 输入脚本 · 生成计划不运行脚本");
    auto* in=form(l);
    scriptInPython=pathRow(in,this,"scriptInputPython","Python 绝对路径",false,"所有文件 (*)");
    scriptInFile=pathRow(in,this,"scriptInputFile","输入脚本",false,"Python (*.py);;所有文件 (*)");
    scriptInArgs=inputRow(in,"scriptInputArgs","输入参数 JSON 数组");scriptInArgs->setPlaceholderText(R"(["arg1", "含空格参数"])");
    scriptInSeed=inputRow(in,"scriptInputSeed","原始 Seed（保留前导零）");
    auto* inputLimits=new QHBoxLayout;
    scriptInTimeout=new QLineEdit;scriptInTimeout->setObjectName("scriptInputTimeout");scriptInTimeout->setAccessibleName("输入脚本超时（秒）");
    scriptInLimit=new QLineEdit;scriptInLimit->setObjectName("scriptInputMaxOutput");scriptInLimit->setAccessibleName("输入脚本输出上限（字节）");
    inputLimits->addWidget(new QLabel("秒"));inputLimits->addWidget(scriptInTimeout,1);
    inputLimits->addWidget(new QLabel("字节"));inputLimits->addWidget(scriptInLimit,1);in->addRow("运行边界",inputLimits);
    scriptPlanInput=button(l,"scriptPlanInput","生成输入计划（不执行）");
    label(l,"scriptCaptureTitle","2 · 真实采集 · 完成后仍为待离线比对");
    auto* cap=form(l);scriptCase=inputRow(cap,"scriptCaptureCase","用例（可选）");
    scriptSimulator=pathRow(cap,this,"scriptCaptureSimulator","外部 harness（可选）",false,"所有文件 (*)");
    scriptSimulator->setPlaceholderText("留空使用当前工程已核验 UVS；外部仅受限验证");
    scriptCapture=button(l,"scriptCapture","开始实际采集");
    label(l,"scriptCompareTitle","3 · 比对脚本 · 独立批准，不向脚本提供实际输出");
    auto* cmp=form(l);
    scriptCmpPython=pathRow(cmp,this,"scriptComparePython","Python 绝对路径",false,"所有文件 (*)");
    scriptCmpFile=pathRow(cmp,this,"scriptCompareFile","比对脚本",false,"Python (*.py);;所有文件 (*)");
    scriptCmpArgs=inputRow(cmp,"scriptCompareArgs","比对参数 JSON 数组");
    auto* compareLimits=new QHBoxLayout;
    scriptCmpTimeout=new QLineEdit;scriptCmpTimeout->setObjectName("scriptCompareTimeout");scriptCmpTimeout->setAccessibleName("比对脚本超时（秒）");
    scriptCmpLimit=new QLineEdit;scriptCmpLimit->setObjectName("scriptCompareMaxOutput");scriptCmpLimit->setAccessibleName("比对脚本输出上限（字节）");
    compareLimits->addWidget(new QLabel("秒"));compareLimits->addWidget(scriptCmpTimeout,1);
    compareLimits->addWidget(new QLabel("字节"));compareLimits->addWidget(scriptCmpLimit,1);cmp->addRow("运行边界",compareLimits);
    scriptPlanCompare=button(l,"scriptPlanCompare","生成比对计划（不执行）");
    scriptProof=label(l,"scriptPlanProof","尚无可审批计划");
    scriptPlanOutput=output(l,"scriptPlanOutput");scriptPlanOutput->setAccessibleName("完整精确原生脚本计划，含 argv、指纹、nonce、请求摘要、运行环境");
    scriptInputApprove=new QCheckBox("已核对上方输入计划，仅批准该脚本本次执行");scriptInputApprove->setObjectName("scriptInputApprove");l->addWidget(scriptInputApprove);
    scriptGenerate=button(l,"scriptGenerate","批准并执行输入脚本（一次）");
    scriptCompareApprove=new QCheckBox("已核对上方比对计划，仅批准该脚本本次执行");scriptCompareApprove->setObjectName("scriptCompareApprove");l->addWidget(scriptCompareApprove);
    scriptCompare=button(l,"scriptCompare","批准并执行比对脚本（一次）");
    scriptVerify=button(l,"scriptVerify","仅核验已保存的会话及当前工程");
    scriptStatus=label(l,"scriptStatus","尚未生成计划 / 未执行");
    scriptRawStatus=label(l,"scriptRawState","原始采集：未运行");
    scriptFinalStatus=label(l,"scriptFinalState","最终比对：未运行 / 未签核");
    scriptOutput=output(l,"scriptOutput");
    for(auto* box:{scriptInputApprove,scriptCompareApprove})connect(box,&QCheckBox::toggled,this,[this,box](bool checked){
        if(changing)return;
        updateEnabled();
        // Make the separately approved action reachable on a short desktop.
        // Checkbox selection still never invokes the process.
        if(checked){
            QPointer<QWidget> action(box==scriptInputApprove?scriptGenerate:scriptCompare);
            QTimer::singleShot(0,this,[action]{
                if(action&&action->isVisible()&&action->isEnabled())
                    for(auto* p=action->parentWidget();p;p=p->parentWidget())
                        if(auto* area=qobject_cast<QScrollArea*>(p))area->ensureWidgetVisible(action,12,12);
            });
        }
    });
    connect(scriptSession,&QLineEdit::textChanged,this,[this]{if(!changing)scriptSessionChanged();});
    for(auto* e:{scriptInPython,scriptInFile,scriptInArgs,scriptInSeed,scriptInTimeout,scriptInLimit,scriptCase,scriptSimulator,
            scriptCmpPython,scriptCmpFile,scriptCmpArgs,scriptCmpTimeout,scriptCmpLimit})
        connect(e,&QLineEdit::textChanged,this,[this]{if(!changing&&scriptApproval)invalidateScriptApproval("字段改变，旧审批已作废；必须重新审阅新计划");});
    const std::pair<QPushButton*,Action> actions[]={{scriptPlanInput,Action::ScriptPlanInput},{scriptGenerate,Action::ScriptGenerate},
        {scriptCapture,Action::ScriptCapture},{scriptPlanCompare,Action::ScriptPlanCompare},{scriptCompare,Action::ScriptCompare},{scriptVerify,Action::ScriptVerify}};
    for(const auto& [b,a]:actions)connect(b,&QPushButton::clicked,this,[this,a]{startScript(a);});
    resetScript();
}
bool ValidationToolsPanel::scriptAction(Action a)const{
    return a==Action::ScriptPlanInput||a==Action::ScriptGenerate||a==Action::ScriptCapture||
           a==Action::ScriptPlanCompare||a==Action::ScriptCompare||a==Action::ScriptVerify;
}
void ValidationToolsPanel::resetScript(){
    QScopedValueRollback<bool> guard(changing,true);
    for(auto* e:{scriptSession,scriptInPython,scriptInFile,scriptInArgs,scriptInSeed,scriptInTimeout,scriptInLimit,
                scriptCase,scriptSimulator,scriptCmpPython,scriptCmpFile,scriptCmpArgs,scriptCmpTimeout,scriptCmpLimit})e->clear();
    for(auto* e:{scriptInArgs,scriptCmpArgs})e->setText("[]");
    for(auto* e:{scriptInTimeout,scriptCmpTimeout})e->setText("30");
    for(auto* e:{scriptInLimit,scriptCmpLimit})e->setText("1048576");
    scriptApproval.reset();scriptStage="idle";scriptBoundSession.clear();
    scriptInputApprove->setChecked(false);scriptCompareApprove->setChecked(false);
    scriptPlanOutput->clear();scriptPlanOutput->hide();scriptOutput->clear();scriptProof->setText("尚无可审批计划");
    scriptStatus->setText("尚未生成计划 / 未执行");scriptRawStatus->setText("原始采集：未运行");
    scriptFinalStatus->setText("最终比对：未运行 / 未签核");
    setProperty("scriptState","idle");setProperty("scriptPlanSha",QString{});
}
void ValidationToolsPanel::invalidateScriptApproval(const QString& reason){
    QScopedValueRollback<bool> guard(changing,true);
    if(scriptStage=="wait_input_approval")scriptStage="idle";
    else if(scriptStage=="wait_compare_approval")scriptStage="captured_pending";
    scriptApproval.reset();scriptInputApprove->setChecked(false);scriptCompareApprove->setChecked(false);
    setProperty("scriptPlanSha",QString{});setProperty("scriptState",scriptStage);
    scriptProof->setText("没有有效审批摘要 · 不可执行脚本");
    scriptPlanOutput->clear();scriptPlanOutput->hide();
    if(!reason.isEmpty())scriptStatus->setText(reason);
    updateEnabled();
}
void ValidationToolsPanel::scriptSessionChanged(){
    // Switching session never silently restores a prior approval. Verify
    // existing sessions is explicitly read-only.
    scriptBoundSession.clear();scriptStage="idle";invalidateScriptApproval("已指定新会话；生成新计划或仅核验已有会话");
    scriptOutput->clear();scriptRawStatus->setText("原始采集：未运行");
    scriptFinalStatus->setText("最终比对：未运行 / 未签核");updateEnabled();
}
QString ValidationToolsPanel::scriptPath(QLineEdit* edit,bool executable){
    const auto path=edit->text();
    const QFileInfo f(path);
    if(path.isEmpty()||path.contains(QChar(0))||!QDir::isAbsolutePath(path)||!f.isFile()||f.canonicalFilePath().isEmpty()||
       (executable&&!f.isExecutable()))bad("请选择真实的绝对"+edit->accessibleName()+"文件");
    // Preserve the user-selected path in actual argv (including a venv
    // interpreter path); identity pins independently resolve physical bytes.
    return QDir::cleanPath(f.absoluteFilePath());
}
void ValidationToolsPanel::reset(){
    ++epoch;obsolete=bool(process);
    if(process&&running&&!exclusive(running->action))process->kill();
    changing=true;
    for(auto* e:{decl,inputs,expectValue,actualValue,fixedBundle,mapping,offlineBundle,vectors,capture,captureRun,captureTask,runDestination,runCase,runSimulator,configPath,fixedExportDestination,offlineExportDestination})e->clear();
    ruleTable->setRowCount(0);tableRoot.clear();tableBase.clear();outputPorts.clear();
    changing=false;
    fixedArtifact={};offlineArtifact={};previewDigest.clear();previewConfig.reset();
    fixedOutput->clear();offlineOutput->clear();assertOutput->clear();
    fixedStatus->setText("新工程 / 尚未计算 · 未签核");offlineStatus->setText("新工程 / 尚未校验");
    rawStatus->setText("原始采集：未运行");finalStatus->setText("最终比对：未运行 / 未签核");
    assertProof->setText("未生成审阅摘要");assertStatus->setText("未预览 / 未写入 / 未实仿");
    setProperty("validationProject",project);setProperty("fixedState","idle");setProperty("offlineState","idle");setProperty("assertionsState","idle");
    resetScript();
    if(!project.isEmpty())loadAssertions();else updateEnabled();
}
void ValidationToolsPanel::refreshRuleBindings(){
    ev02->setPortsAndRows({}, {}, {});
    if(project.isEmpty()||stale||dirty)return;
    try{
        const auto doc=parse(read(project+"/svut.project.json"),"svut.project.json");
        const auto table=parse(read(project+"/svut.table.json"),"svut.table.json");
        table_check::compile(doc,table);
        const auto layout=table_check::layout(doc);
        std::vector<rules::PortSpec> inputs;
        rules::PortSpec output;
        for(const auto& col:layout.columns){
            if(col.name==table.at("input_valid").get<std::string>()||col.name==table.at("output_valid").get<std::string>())continue;
            if(col.bits>63)return;
            rules::PortSpec field{col.name,int(col.bits),col.is_signed};
            if(col.input)inputs.push_back(field);
            else if(output.name.empty())output=field;
            else return;
        }
        std::vector<std::map<std::string,int64_t>> rows;
        for(const auto& row:table.at("rows")){
            if(vector_hex(row.at(table.at("input_valid").get<std::string>()).get<std::string>(),1,false)=="0")continue;
            std::map<std::string,int64_t> sample;
            for(const auto& col:inputs){
                auto hex=vector_hex(row.at(col.name).get<std::string>(),col.width,col.is_signed);
                auto value=std::stoull(hex,nullptr,16);
                if(col.is_signed && (value>>(col.width-1)))value-=1ULL<<col.width;
                sample[col.name]=static_cast<int64_t>(value);
            }
            rows.push_back(std::move(sample));
        }
        if(!inputs.empty()&&!output.name.empty())ev02->setPortsAndRows(inputs,output,rows);
    } catch(const std::exception& e){
        ev02->setToolTip(QString::fromUtf8(e.what()));
    }
}
void ValidationToolsPanel::setContext(const QString& root,const QString& executable,bool busy,bool isDirty,bool isStale){
    const bool switched=root!=project||executable!=cli;
    project=root;cli=executable;
    externalBusy=busy&&!ownBusy;dirty=isDirty;stale=isStale;
    if(switched || ((dirty||stale)&&tabs->currentIndex()==4))refreshRuleBindings();
    if(switched){reset();return;}
    if(dirty||stale){
        if(scriptApproval)invalidateScriptApproval("当前工程草稿/磁盘状态改变，脚本审批已失效");
        if(!previewDigest.isEmpty())invalidateAssertions("工程草稿/磁盘版本发生变化，旧审阅已失效");
        if(fixedArtifact.projectBound)invalidateFixed();
        if(!offlineArtifact.bytes.isEmpty())invalidateOffline();
    }
    updateEnabled();
}
void ValidationToolsPanel::invalidateFixed(){
    fixedArtifact={};fixedStatus->setText("输入已修改 · 需重新计算 / 未签核");fixedOutput->clear();
    setProperty("fixedState","idle");updateEnabled();
}
void ValidationToolsPanel::invalidateOffline(){
    offlineArtifact={};offlineStatus->setText("输入已修改 · 重新核对");
    rawStatus->setText("原始采集：未运行");finalStatus->setText("最终比对：未运行 / 未签核");
    offlineOutput->clear();setProperty("offlineState","idle");updateEnabled();
}
void ValidationToolsPanel::invalidateAssertions(const QString& reason){
    previewDigest.clear();previewConfig.reset();assertProof->setText("未生成有效审阅摘要");
    assertStatus->setText(reason.isEmpty()?"规则尚未审阅 / 未实仿":reason);
    assertOutput->clear();setProperty("assertionsState","idle");updateEnabled();
}
QString ValidationToolsPanel::digestFile(const QString& path){
    // Hash exact independently selected bytes without allocating the
    // full capture. F08 permits larger logs than F07 declaration files.
    const QFileInfo before(path);
    QFile f(path);if(!before.isFile()||before.size()<0||before.size()>128ll*1024*1024||!f.open(QIODevice::ReadOnly))
        bad("输入不存在、超限或不可读："+path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if(!hash.addData(&f)||f.error()!=QFileDevice::NoError)bad("输入摘要读取失败："+path);
    const QFileInfo after(path);
    if(after.size()!=before.size()||after.lastModified()!=before.lastModified()||after.canonicalFilePath()!=before.canonicalFilePath())
        bad("输入读取时已变化："+path);
    return QString::fromLatin1(hash.result().toHex());
}
std::vector<ValidationToolsPanel::FilePin> ValidationToolsPanel::pin(const QStringList& paths){
    std::vector<FilePin> result;
    for(const auto& p:paths){
        if(p.isEmpty())bad("缺少输入");
        const auto canonical=QFileInfo(p).canonicalFilePath();
        if(canonical.isEmpty())bad("输入无法核对："+p);
        result.push_back({canonical,digestFile(canonical).toLatin1()});
    }
    return result;
}
QString ValidationToolsPanel::checkedPath(QLineEdit* e,bool folder){
    if(e->text().trimmed().isEmpty())bad("请选择 "+e->accessibleName());
    const QFileInfo info(e->text().trimmed());
    if((folder?!info.isDir():!info.isFile())||info.canonicalFilePath().isEmpty())
        bad("输入不存在或类型错误："+e->text());
    return info.canonicalFilePath();
}
QStringList ValidationToolsPanel::scenePins(const QString& root)const{
    const QDir d(root);QStringList paths{d.filePath("scenario.stim"),d.filePath("scenario.memh"),d.filePath("scenario.layout.json")};
    if(parse(read(paths.last()),"场景布局").value("schema_minor",0)==1)paths<<d.filePath("scenario.program.memh");
    return paths;
}
QStringList ValidationToolsPanel::projectPins()const{
    const QDir d(project);return {d.filePath(QString::fromLatin1(ir::filename)),d.filePath(".ut-state.json")};
}
void ValidationToolsPanel::loadAssertions(){
    invalidateAssertions("读取当前规则");
    try{
        const auto irFile=QDir(project).filePath(QString::fromLatin1(ir::filename));
        const auto before=digestFile(irFile);const auto doc=parse(read(irFile),"当前 IR");
        ir::validate(doc,"current assertions");
        if(digestFile(irFile)!=before)bad("工程声明读取时变化");
        outputPorts.clear();J configRows=J::array();
        for(const auto& port:doc.at("ports")){
            const auto& width=port.at("width").at("bits");
            if(port.at("direction")=="output"&&width.is_number_unsigned()&&width.get<std::uint64_t>()>=1&&width.get<std::uint64_t>()<=64)
                outputPorts<<txt(port.at("name").get<std::string>());
        }
        for(const auto& r:doc.at("assertions"))if(r.value("managed_rule","")=="F10"){
            J row={{"kind",r.at("kind")},{"enabled",r.at("enabled")}};
            if(r.contains("port_id")){
                bool found=false;
                for(const auto& p:doc.at("ports"))if(p.at("id")==r.at("port_id")){row["port"]=p.at("name");found=true;break;}
                if(!found)bad("既有 F10 规则端口身份不存在");
            }
            for(auto k:{"value","min","max","max_cycles"})if(r.contains(k))row[k]=r.at(k);
            configRows.push_back(std::move(row));
        }
        fillRules(J{{"schema","svut.sva.v1"},{"rules",configRows}},false);
        tableRoot=project;tableBase=before;
        assertStatus->setText("已读取当前 F10 规则 · 编辑后预览 / 未实仿");
    }catch(const std::exception& e){
        changing=true;ruleTable->setRowCount(0);outputPorts.clear();
        for(const auto& k:kinds)appendRule(k);
        changing=false;tableRoot.clear();tableBase.clear();
        assertStatus->setText("当前 IR 无法核对："+QString::fromUtf8(e.what())+"；需完整工程声明");
    }
    updateEnabled();
}
void ValidationToolsPanel::loadAssertionFile(){
    if(process||project.isEmpty())return;
    try{
        // This is staged import, never a write to the chosen file.
        const auto doc=parse(read(checkedPath(configPath)),"F10 声明");
        fillRules(doc,true);invalidateAssertions("声明已载入工作台，尚未写入；预览完整差异");
    }catch(const std::exception& e){fail(Action::Preview,QString::fromUtf8(e.what()));}
}
void ValidationToolsPanel::fillRules(const J& doc,bool markOrigin){
    if(!doc.is_object()||doc.size()!=2||doc.value("schema","")!="svut.sva.v1"||!doc.contains("rules")||
       !doc.at("rules").is_array()||doc.at("rules").size()>256)bad("需要 svut.sva.v1 规则数组（最多 256 项）");
    // Validate shape completely before replacing the staged table. Unknown
    // fields are never silently dropped during the UI round trip.
    for(const auto& r:doc.at("rules")){
        const auto kind=txt(r.at("kind").get<std::string>());
        if(!kinds.contains(kind)||!r.at("enabled").is_boolean())bad("未知规则或启用状态");
        QStringList allowed{"kind","enabled"};
        if(portKind(kind)){
            allowed<<"port";
            if(!r.at("port").is_string())bad("规则缺少输出端口");
        }
        if(resetKind(kind)){allowed<<"value";(void)valueString(r.at("value"));}
        if(kind=="FIFO_LEVEL_RANGE"){allowed<<"min"<<"max";if(r.contains("min"))(void)valueString(r.at("min"));(void)valueString(r.at("max"));}
        if(kind=="RESPONSE_BOUND"){allowed<<"max_cycles";if(r.contains("max_cycles"))(void)valueString(r.at("max_cycles"));}
        for(const auto& [key,v]:r.items())if(!allowed.contains(txt(key)))bad("未知规则字段："+txt(key));
    }
    if(markOrigin){
        const auto irFile=QDir(project).filePath(QString::fromLatin1(ir::filename));
        const auto current=digestFile(irFile);
        if(tableRoot!=project||tableBase!=current){
            // Read fresh port inventory, but never merge/erase staged data
            // covertly. Loading an explicit declaration is user's choice.
            const auto irDoc=parse(read(irFile),"当前 IR");ir::validate(irDoc,"current assertions");
            outputPorts.clear();
            for(const auto& p:irDoc.at("ports")){
                const auto& w=p.at("width").at("bits");
                if(p.at("direction")=="output"&&w.is_number_unsigned()&&w.get<std::uint64_t>()>=1&&w.get<std::uint64_t>()<=64)
                    outputPorts<<txt(p.at("name").get<std::string>());
            }
            if(digestFile(irFile)!=current)bad("IR 已变化，请重新读取");
            tableRoot=project;tableBase=current;
        }
    }
    QScopedValueRollback<bool> guard(changing,true);
    ruleTable->setRowCount(0);QStringList present;
    for(const auto& r:doc.at("rules")){
        auto kind=txt(r.at("kind").get<std::string>());present<<kind;appendRule(kind,r);
    }
    for(const auto& k:kinds)if(!present.contains(k))appendRule(k);
}
void ValidationToolsPanel::appendRule(const QString& kind,const J& row){
    if(ruleTable->rowCount()>=265)return;
    QScopedValueRollback<bool> guard(changing,true);
    const bool present=row.is_object()&&!row.empty();const auto at=ruleTable->rowCount();ruleTable->insertRow(at);
    auto check=[&](int column,bool on){
        auto* item=new QTableWidgetItem;
        item->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsUserCheckable);item->setCheckState(on?Qt::Checked:Qt::Unchecked);
        ruleTable->setItem(at,column,item);
    };
    check(0,present);check(1,present&&row.value("enabled",false));
    auto* name=new QTableWidgetItem(kind);name->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);ruleTable->setItem(at,2,name);
    auto* combo=new QComboBox;combo->setAccessibleName(kind+" 输出端口");combo->addItem("—",QString{});
    for(const auto& p:outputPorts)combo->addItem(p,p);
    if(present&&row.contains("port")){
        auto p=txt(row.at("port").get<std::string>());auto i=combo->findData(p);
        if(i<0){combo->addItem(p+"（当前未解析）",p);i=combo->count()-1;}combo->setCurrentIndex(i);
    }
    combo->setEnabled(portKind(kind));ruleTable->setCellWidget(at,3,combo);
    connect(combo,&QComboBox::currentIndexChanged,this,[this]{if(!changing)invalidateAssertions("端口选择改变，重新预览");});
    const char* names[]{"value","min","max","max_cycles"};
    for(int i=0;i<4;++i){
        const bool needed=i==0?resetKind(kind):(i==1||i==2)?kind=="FIFO_LEVEL_RANGE":kind=="RESPONSE_BOUND";
        auto* item=new QTableWidgetItem(present&&row.contains(names[i])?valueString(row.at(names[i])):QString{});
        item->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable|(needed?Qt::ItemIsEditable:Qt::NoItemFlags));
        if(needed&&i==0&&item->text().isEmpty())item->setText("0");
        ruleTable->setItem(at,i+4,item);
    }
}
J ValidationToolsPanel::config()const{
    J rows=J::array();
    for(int i=0;i<ruleTable->rowCount();++i){
        if(ruleTable->item(i,0)->checkState()!=Qt::Checked)continue;
        const auto k=ruleTable->item(i,2)->text();
        J row={{"kind",k.toStdString()},{"enabled",ruleTable->item(i,1)->checkState()==Qt::Checked}};
        if(portKind(k)){
            const auto* combo=qobject_cast<QComboBox*>(ruleTable->cellWidget(i,3));const auto port=combo?combo->currentData().toString():QString{};
            if(port.isEmpty())bad(k+" 需要指定真实输出端口");
            row["port"]=port.toStdString();
        }
        if(resetKind(k))row["value"]=exactUnsigned(ruleTable->item(i,4)->text());
        if(k=="FIFO_LEVEL_RANGE"){
            const auto low=ruleTable->item(i,5)->text();if(!low.trimmed().isEmpty())row["min"]=exactUnsigned(low);
            row["max"]=exactUnsigned(ruleTable->item(i,6)->text());
        }
        if(k=="RESPONSE_BOUND"){
            const auto cycles=ruleTable->item(i,7)->text();if(!cycles.trimmed().isEmpty())row["max_cycles"]=exactUnsigned(cycles);
        }
        rows.push_back(std::move(row));
    }
    return J{{"schema","svut.sva.v1"},{"rules",rows}};
}
bool ValidationToolsPanel::ready()const{
    return !project.isEmpty()&&!cli.isEmpty()&&!externalBusy&&!dirty&&!stale&&!process&&(!readyHandler||readyHandler());
}
bool ValidationToolsPanel::projectAction(Action a)const{return a!=Action::Evaluate&&a!=Action::Compare&&a!=Action::EmitSv;}
bool ValidationToolsPanel::exclusive(Action a)const{return a==Action::Apply||a==Action::OfflineRun||a==Action::EventRun||(scriptAction(a)&&a!=Action::ScriptVerify);}
QLabel* ValidationToolsPanel::statusFor(Action a)const{
    if(scriptAction(a))return scriptStatus;
    if(a==Action::Evaluate||a==Action::Compare||a==Action::EmitSv||a==Action::FixedGolden)return fixedStatus;
    if(a==Action::Binding||a==Action::Validate||a==Action::CompareCapture||a==Action::OfflineRun||a==Action::EventRun)return offlineStatus;
    return assertStatus;
}
QPlainTextEdit* ValidationToolsPanel::outputFor(Action a)const{
    if(scriptAction(a))return scriptOutput;
    if(statusFor(a)==fixedStatus)return fixedOutput;
    if(statusFor(a)==offlineStatus)return offlineOutput;
    return assertOutput;
}
void ValidationToolsPanel::fail(Action a,const QString& error){
    statusFor(a)->setText("未通过操作检查："+error+" · 未签核");
    if(scriptAction(a)){
        invalidateScriptApproval("未通过操作检查："+error+" · 未签核");
        // A rejected compare plan may be retried from the actual existing
        // capture; never revive a stale execution approval.
        if(a!=Action::ScriptPlanCompare&&a!=Action::ScriptVerify)scriptStage="error";
        if(a==Action::ScriptCapture)scriptRawStatus->setText("原始采集：未取得可核对完整证据");
        scriptFinalStatus->setText("最终比对：未完成 / 未签核");
        setProperty("scriptState","error");
    }
    else if(statusFor(a)==assertStatus){previewDigest.clear();previewConfig.reset();assertProof->setText("审阅摘要无效 / 禁止应用");setProperty("assertionsState","error");}
    else if(statusFor(a)==fixedStatus){fixedArtifact={};setProperty("fixedState","error");}
    else{offlineArtifact={};finalStatus->setText("最终比对：未完成 / 未签核");setProperty("offlineState","error");}
    updateEnabled();
}
void ValidationToolsPanel::updateEnabled(){
    const bool local=!project.isEmpty()&&!process&&!externalBusy&&!cli.isEmpty();
    const bool bound=local&&!dirty&&!stale;
    for(auto* e:{decl,inputs,expectValue,actualValue,fixedBundle,mapping,offlineBundle,vectors,capture,captureRun,captureTask,runDestination,runCase,runSimulator,configPath,fixedExportDestination,offlineExportDestination})e->setEnabled(local);
    for(auto* b:findChildren<QPushButton*>())if(b->objectName().endsWith("Choose"))b->setEnabled(local);
    for(auto* b:{evaluate,compare,emitSv})b->setEnabled(local);
    golden->setEnabled(bound);binding->setEnabled(bound);validate->setEnabled(bound);compareCapture->setEnabled(bound);offlineRun->setEnabled(bound);offlineEventRun->setEnabled(bound);
    fixedExport->setEnabled(local&&!fixedArtifact.bytes.isEmpty()&&(!fixedArtifact.projectBound||bound));offlineExport->setEnabled(bound&&!offlineArtifact.bytes.isEmpty());
    ruleTable->setEnabled(local);addKind->setEnabled(local);addRule->setEnabled(local);removeRule->setEnabled(local);
    importConfig->setEnabled(local);loadCurrent->setEnabled(local);preview->setEnabled(bound&&!tableBase.isEmpty()&&tableRoot==project);
    apply->setEnabled(bound&&bool(previewConfig)&&digest(previewDigest));
    const bool sessionGiven=!scriptSession->text().trimmed().isEmpty();
    scriptSession->setEnabled(local);
    if(auto* b=findChild<QPushButton*>("scriptExistingSession"))b->setEnabled(local);
    for(auto* e:{scriptInPython,scriptInFile,scriptInArgs,scriptInSeed,scriptInTimeout,scriptInLimit,
                scriptCase,scriptSimulator,scriptCmpPython,scriptCmpFile,scriptCmpArgs,scriptCmpTimeout,scriptCmpLimit})e->setEnabled(local);
    const bool canInput=scriptStage=="idle"||scriptStage=="error"||scriptStage=="verified";
    const bool inputReview=bound&&scriptApproval&&scriptApproval->action==Action::ScriptGenerate&&scriptStage=="wait_input_approval";
    const bool compareReview=bound&&scriptApproval&&scriptApproval->action==Action::ScriptCompare&&scriptStage=="wait_compare_approval";
    // Only the exact current review has an approval UI. The unrelated
    // disabled pair consumed scarce vertical space and hid the real action.
    scriptInputApprove->setVisible(inputReview);scriptGenerate->setVisible(inputReview);
    scriptCompareApprove->setVisible(compareReview);scriptCompare->setVisible(compareReview);
    scriptInputApprove->setEnabled(inputReview);scriptCompareApprove->setEnabled(compareReview);
    scriptGenerate->setEnabled(inputReview&&scriptInputApprove->isChecked());
    scriptCompare->setEnabled(compareReview&&scriptCompareApprove->isChecked());
    scriptPlanInput->setEnabled(bound&&sessionGiven&&canInput);
    scriptCapture->setEnabled(bound&&sessionGiven&&scriptStage=="input_ready");
    scriptPlanCompare->setEnabled(bound&&sessionGiven&&scriptStage=="captured_pending");
    scriptVerify->setEnabled(bound&&sessionGiven);
    cancel->setEnabled(process&&running&&!exclusive(running->action));
    setProperty("validationBusy",bool(process));setProperty("validationProject",project);
}
namespace {
QString safeNewFile(const QString& selected,const QString& project){
    if(selected.trimmed().isEmpty())bad("请选择新文件路径");
    QFileInfo file(QDir::cleanPath(QFileInfo(selected.trimmed()).absoluteFilePath()));
    if(file.exists()||file.isSymLink())bad("目标必须是尚不存在的新文件："+file.absoluteFilePath());
    const QFileInfo parent(file.absolutePath());
    if(!parent.isDir()||parent.canonicalFilePath()!=parent.absoluteFilePath())bad("目标父目录必须是真实已存在目录");
    const auto root=QFileInfo(project).canonicalFilePath();
    if(!root.isEmpty()){
        const auto relative=QDir(root).relativeFilePath(file.absoluteFilePath());
        if(!relative.startsWith("../")&&relative!=".."&&!QDir::isAbsolutePath(relative))
            bad("请选择工程之外的新文件；不会写入受管 RTL/TB 文件树");
    }
    return file.absoluteFilePath();
}
QString rendered(const QByteArray& bytes,const QByteArray& errors){
    constexpr qsizetype visibleLimit=512*1024;
    auto result=QString::fromUtf8(bytes.left(visibleLimit));
    if(bytes.size()>visibleLimit)result+="\n…… 显示截断；完整可导出产物仍保留（非签核）";
    if(!errors.isEmpty())result+="\n[stderr]\n"+QString::fromUtf8(errors.left(visibleLimit));
    return result;
}
QString messageOf(const J& j,const char* name,const QString& fallback={}){
    if(!j.contains(name)||j.at(name).is_null())return fallback;
    const auto& value=j.at(name);return value.is_string()?txt(value.get<std::string>()):txt(value.dump());
}
}
void ValidationToolsPanel::finishScript(const std::shared_ptr<Request>& r,const J& report,int code){
    const auto action=r->action;const auto status=messageOf(report,"status");
    if(!report.is_object()||!report.at("formal_signoff").is_boolean()||report.at("formal_signoff")!=false||
       !report.at("golden_match").is_boolean())bad("脚本桥接回执没有明确的受限、非正式终判边界");
    const auto matched=report.at("golden_match").get<bool>();
    if(action!=Action::ScriptCompare&&matched)bad("非比对阶段禁止声称匹配");
    const auto session=QFileInfo(r->destination).canonicalFilePath();
    if(session.isEmpty())bad(errorText(report).isEmpty()?"没有有效脚本会话":errorText(report));
    auto requireSessionFile=[&](const QString& candidate,const QString& filename){
        const auto expected=QDir(session).filePath(filename);
        const QFileInfo a(candidate),b(expected);
        if(!a.isAbsolute()||a.isSymLink()||b.isSymLink()||!a.isFile()||!b.isFile()||
           a.canonicalFilePath()!=b.canonicalFilePath())bad("会话证据路径不匹配："+filename);
        return b.canonicalFilePath();
    };
    if(action==Action::ScriptPlanInput||action==Action::ScriptPlanCompare){
        if(code!=0||status!="WAIT_APPROVAL"||matched)bad(errorText(report).isEmpty()?"原生计划失败":errorText(report));
        const auto proof=messageOf(report,"plan_sha256");
        if(!digest(proof)||!report.at("plan").is_object()||out.size()>1024*1024)
            bad("无完整可审阅的原生计划，禁止批准");
        const auto& p=report.at("plan");const QString phase=action==Action::ScriptPlanInput?"input":"compare";
        if(p.at("schema")!="svut.script-golden.plan.v1"||p.at("phase")!=phase.toStdString()||
           QFileInfo(messageOf(p,"session")).canonicalFilePath()!=session||!digest(messageOf(p,"nonce"))||
           !p.at("environment").is_object()||p.at("timeout")!=r->scriptSeconds||p.at("max_output")!=r->scriptLimit||
           p.at("execution_policy")!="one approved local Python execution; isolated interpreter environment, not an OS security sandbox")
            bad("计划阶段、权限、限制或 nonce 与本次选择不一致");
        const auto original=messageOf(p.at("script"),"path");
        const auto interpreter=messageOf(p.at("interpreter"),"path");
        const auto scriptDigest=messageOf(p.at("script"),"sha256");
        const auto interpreterDigest=messageOf(p.at("interpreter"),"sha256");
        if(!digest(scriptDigest)||!digest(interpreterDigest)||
           QFileInfo(original).canonicalFilePath()!=QFileInfo(r->scriptFile).canonicalFilePath()||
           QFileInfo(interpreter).canonicalFilePath()!=QFileInfo(r->scriptPython).canonicalFilePath()||
           digestFile(original)!=scriptDigest||digestFile(interpreter)!=interpreterDigest)
            bad("脚本 / 解释器计划摘要与实际所选文件不一致");
        const auto stagedRaw=messageOf(p.at("script"),"staged_path"),requestRaw=messageOf(p,"request_path");
        const auto staged=requireSessionFile(stagedRaw,phase+"-script.py"),request=requireSessionFile(requestRaw,phase+"-request.json");
        const auto requestDigest=messageOf(p,"request_sha256");
        if(!digest(requestDigest)||digestFile(staged)!=scriptDigest||digestFile(request)!=requestDigest)
            bad("原始脚本与受管执行副本/原始请求摘要不一致");
        const auto sessionJson=QDir(session).filePath("session.json"),planFile=QDir(session).filePath(phase+"-plan.json");
        if(requireSessionFile(sessionJson,"session.json").isEmpty()||requireSessionFile(planFile,phase+"-plan.json").isEmpty()||
           digestFile(sessionJson)!=messageOf(p,"session_sha256")||digestFile(planFile)!=proof||
           parse(read(planFile,1024*1024),"原始脚本计划")!=p)bad("原始会话/计划摘要与 CLI 回执不一致");
        if(action==Action::ScriptPlanInput&&parse(read(sessionJson),"原始会话").at("seed")!=r->scriptSeed.toStdString())
            bad("会话原始 Seed 不一致");
        // Validate exact ordered argv, including every user arg, not a
        // shell command reconstructed from a quoted text preview.
        QStringList actualArgv{interpreter,"-I","-S","-B",stagedRaw,"--svut-phase",phase,
            "--svut-request",requestRaw,"--svut-request-sha256",requestDigest,"--"};
        actualArgv<<r->scriptArgs;
        J expected=J::array(),user=J::array();
        for(const auto& arg:actualArgv)expected.push_back(arg.toStdString());
        for(const auto& arg:r->scriptArgs)user.push_back(arg.toStdString());
        if(p.at("argv")!=expected||p.at("user_args")!=user)bad("原生计划精确参数数组与本次选择不一致");
        if(!ready())bad("计划完成后工程不再可审批");
        auto approved=std::make_shared<ScriptApproval>();
        approved->action=action==Action::ScriptPlanInput?Action::ScriptGenerate:Action::ScriptCompare;
        approved->root=project;approved->session=session;approved->digest=proof;approved->pins=r->pins;
        const auto evidence=pin({sessionJson,planFile,staged,request});
        approved->pins.insert(approved->pins.end(),evidence.begin(),evidence.end());
        approved->report=out;scriptApproval=std::move(approved);scriptBoundSession=session;
        scriptStage=action==Action::ScriptPlanInput?"wait_input_approval":"wait_compare_approval";
        {QScopedValueRollback<bool> guard(changing,true);scriptInputApprove->setChecked(false);scriptCompareApprove->setChecked(false);}
        setProperty("scriptPlanSha",proof);setProperty("scriptState",scriptStage);
        scriptProof->setText("待独立审批 · 精确计划 SHA256 "+proof);
        scriptPlanOutput->setPlainText(QString::fromUtf8(out)); // full original envelope
        scriptPlanOutput->show();
        scriptStatus->setText("已保存原生 "+phase+" 计划。核对 argv、脚本和解释器 SHA、nonce、请求及限制后，单独审批本次；未执行");
        QPointer<QWidget> safe(scriptPlanOutput);
        QTimer::singleShot(0,this,[safe]{
            if(safe&&safe->isVisible())for(auto* p=safe->parentWidget();p;p=p->parentWidget())
                if(auto* area=qobject_cast<QScrollArea*>(p))area->ensureWidgetVisible(safe,8,8);
        });
        return;
    }
    if(action==Action::ScriptGenerate){
        if(code!=0||status!="INPUT_READY")bad(errorText(report).isEmpty()?"批准的输入脚本未生成有效产物："+status:errorText(report));
        const auto bundle=messageOf(report,"bundle");
        if(QFileInfo(bundle).canonicalFilePath()!=QFileInfo(QDir(session).filePath("bundle")).canonicalFilePath()||
           !QFileInfo(bundle).isDir())bad("没有当前会话完整场景包");
        const auto& execution=report.at("script_execution");
        if(messageOf(execution,"plan_sha256")!=r->digest)bad("实际脚本执行回执未绑定本次已批准摘要");
        (void)pin(scenePins(bundle));
        scriptStage="input_ready";scriptBoundSession=session;
        scriptStatus->setText("INPUT_READY · 本次输入脚本已执行，场景包就绪；尚未采集，未签核");
        scriptRawStatus->setText("原始采集：未运行");scriptFinalStatus->setText("最终比对：PENDING 实际采集 / 未签核");
    }else if(action==Action::ScriptCapture){
        if(code!=0||status!="CAPTURED_PENDING"||report.at("qualification")!="script_golden_pending_limited")
            bad(errorText(report).isEmpty()?"实际采集失败："+status:errorText(report));
        const auto rawFile=messageOf(report,"capture_file"),rawDigest=messageOf(report,"capture_sha256");
        const auto raw=requireSessionFile(QDir::isAbsolutePath(rawFile)?rawFile:QDir(session).filePath(rawFile),"capture.json.f08.log");
        if(!digest(rawDigest)||digestFile(raw)!=rawDigest||report.at("raw_audit").at("verdict")!="INCOMPLETE"||
           parse(read(QDir(session).filePath("capture.json"),outputLimit),"实际采集回执")!=report)
            bad("原始实际采集身份、摘要或 PENDING 终判不一致");
        scriptStage="captured_pending";scriptStatus->setText("CAPTURED_PENDING · 真实采集已完成，只能继续独立计划与审批。");
        scriptRawStatus->setText("原始采集：INCOMPLETE（比对未执行）· SHA 已核验 "+rawDigest);
        scriptFinalStatus->setText("最终比对：PENDING 独立离线比对 / 未签核");
    }else if(action==Action::ScriptCompare){
        if(status!="COMPLETE"&&status!="FAIL"&&status!="INCOMPLETE"&&status!="INVALID")
            bad(errorText(report).isEmpty()?"批准的比对脚本未给出有效终判："+status:errorText(report));
        if(!report.contains("f08")||!report.at("f08").is_object()||report.at("qualification")!="script_golden_limited")
            bad(errorText(report).isEmpty()?"没有独立原始采集/离线终判证据":errorText(report));
        const auto& f08=report.at("f08");const auto& execution=report.at("script_execution");
        if(messageOf(execution,"plan_sha256")!=r->digest||f08.at("audit")!=status.toStdString()||f08.at("formal_signoff")!=false||
           f08.at("judgment").at("formal_pass")!=false||matched!=(status=="COMPLETE"&&code==0)||
           (matched&&(!f08.at("checked").is_number_unsigned()||f08.at("checked").get<std::uint64_t>()==0)))
            bad("独立终判、审批摘要与签核边界不一致");
        const auto rawDigest=messageOf(report,"capture_sha256");
        if(!digest(rawDigest)||digestFile(QDir(session).filePath("capture.json.f08.log"))!=rawDigest||
           parse(read(QDir(session).filePath("compare-result.json"),outputLimit),"比对回执")!=report)
            bad("原始采集或最终比对回执与实际保存内容不一致");
        scriptRawStatus->setText("原始采集：INCOMPLETE · 原始 SHA 已核验 "+rawDigest);
        scriptStage=matched?"complete":"refused";
        scriptStatus->setText("独立脚本比对终判已返回 · LIMITED 受限验证，非正式签核");
        scriptFinalStatus->setText("最终比对："+status+" · checked "+messageOf(f08,"checked","0")+" / required "+
            messageOf(f08,"required","0")+" · LIMITED / 未签核");
    }else{
        if(code!=0||status!="VERIFIED"||!report.at("differences").is_array()||!report.at("differences").empty())
            bad(errorText(report).isEmpty()?"会话核验出现差异":errorText(report));
        if(scriptBoundSession!=session)scriptStage="verified";
        scriptStatus->setText("已核验原会话一致性；原始终判："+messageOf(report,"original_status","未声明")+" · 不恢复审批 / 未签核");
        if(scriptStage=="verified")scriptFinalStatus->setText("终判为原有档案，仅核验身份和摘要，不是新签核");
        setProperty("scriptState","verified");return;
    }
    setProperty("scriptState",scriptStage);
}
void ValidationToolsPanel::startScript(Action action){
    if(process)return;
    try{
        if(!scriptAction(action)||!ready())bad("当前工程未就绪；请先处理草稿、过期、未应用配置或正在运行的任务");
        const auto raw=scriptSession->text().trimmed();
        if(raw.isEmpty()||!QDir::isAbsolutePath(raw))bad("必须明确指定新建/已有会话的绝对目录");
        auto r=std::make_shared<Request>();r->action=action;r->root=project;r->cli=cli;r->epoch=epoch;
        const bool newSession=action==Action::ScriptPlanInput;
        QString session;
        if(newSession)session=safeNewFile(raw,project);
        else{
            const QFileInfo selected(QDir::cleanPath(raw));
            if(!selected.isDir()||selected.isSymLink()||selected.canonicalFilePath().isEmpty())bad("已有会话必须是真实目录");
            session=selected.canonicalFilePath();
        }
        r->destination=session;
        QStringList paths=projectPins();
        if(action==Action::ScriptPlanInput||action==Action::ScriptPlanCompare){
            if(action==Action::ScriptPlanCompare&&(scriptStage!="captured_pending"||scriptBoundSession!=session))
                bad("必须先在本会话完成真实采集，原始采集不是终判");
            if(action==Action::ScriptPlanInput&&scriptStage!="idle"&&scriptStage!="error"&&scriptStage!="verified")
                bad("输入计划应在尚不存在的新会话中创建");
            const auto input=action==Action::ScriptPlanInput;
            r->scriptPython=scriptPath(input?scriptInPython:scriptCmpPython,true);
            r->scriptFile=scriptPath(input?scriptInFile:scriptCmpFile);
            const auto encoded=(input?scriptInArgs:scriptCmpArgs)->text().toUtf8();
            const auto array=parse(encoded,"Python 精确参数 JSON 数组");
            if(!array.is_array()||array.size()>256)bad("参数需要 JSON 字符串数组（最多 256 项）");
            for(const auto& a:array){
                if(!a.is_string())bad("Python 参数数组每项都必须是字符串");
                auto value=txt(a.get<std::string>());
                if(value.contains(QChar(0)))bad("参数不允许 NUL");
                r->scriptArgs<<value;
            }
            r->scriptSeconds=exactUnsigned((input?scriptInTimeout:scriptCmpTimeout)->text());
            r->scriptLimit=exactUnsigned((input?scriptInLimit:scriptCmpLimit)->text());
            if(r->scriptSeconds<1||r->scriptSeconds>600||r->scriptLimit<1024||r->scriptLimit>(input?16ull*1024*1024:64ull*1024*1024))
                bad("超时需 1..600 秒；输出上限为 1024 到输入 16MiB / 比对 64MiB 的字节数");
            paths<<r->scriptPython<<r->scriptFile;
            invalidateScriptApproval("生成真实脚本计划中：不会运行用户脚本");
            if(input){
                r->scriptSeed=scriptInSeed->text();
                if(!QRegularExpression("^[0-9]+$").match(r->scriptSeed).hasMatch())bad("Seed 需要原始十进制数字串（保留前导零）");
                r->argv={"script-golden","plan-input",project,"--session",session,"--python",r->scriptPython,"--script",r->scriptFile,
                         "--args",txt(array.dump()),"--seed",r->scriptSeed};
            }else r->argv={"script-golden","plan-compare",session,"--python",r->scriptPython,"--script",r->scriptFile,"--args",txt(array.dump())};
            r->argv<<"--timeout"<<QString::number(qulonglong(r->scriptSeconds))<<"--max-output"<<QString::number(qulonglong(r->scriptLimit));
        }else if(action==Action::ScriptGenerate||action==Action::ScriptCompare){
            const auto approval=scriptApproval;
            const auto checked=action==Action::ScriptGenerate?scriptInputApprove->isChecked():scriptCompareApprove->isChecked();
            if(!approval||!checked||approval->action!=action||approval->root!=project||approval->session!=session||
               scriptBoundSession!=session||!digest(approval->digest))bad("缺少本会话本阶段的明确一次性审批");
            // Consume local approval *before* launching anything. On
            // identify/start failure the user must explicitly re-review a
            // new valid core plan rather than accidentally run it twice.
            r->digest=approval->digest;r->pins=approval->pins;
            invalidateScriptApproval("本次一次性审批已消耗；正在核对原计划身份");
            QStringList approvedFiles;for(const auto& pin:approval->pins)approvedFiles<<pin.path;
            if(pin(approvedFiles)!=approval->pins)bad("已审批文件的精确指纹发生变化，禁止执行");
            r->argv={"script-golden",action==Action::ScriptGenerate?"generate":"compare",session,"--approve",r->digest};
            launch(std::move(r));return;
        }else if(action==Action::ScriptCapture){
            if(scriptStage!="input_ready"||scriptBoundSession!=session)bad("必须先有本会话已验证的输入产物");
            r->argv={"script-golden","capture",session};
            if(!scriptCase->text().trimmed().isEmpty())r->argv<<"--case"<<scriptCase->text().trimmed();
            if(!scriptSimulator->text().trimmed().isEmpty()){
                const auto sim=scriptPath(scriptSimulator,true);
                paths<<sim;r->argv<<"--sim"<<sim;
            }
        }else{
            invalidateScriptApproval("只读核验会话；不会自动恢复旧审批");
            r->argv={"script-golden","verify",session,project};
        }
        r->pins=pin(paths);launch(std::move(r));
    }catch(const std::exception& e){fail(action,QString::fromUtf8(e.what()));}
}
void ValidationToolsPanel::start(Action action){
    if(process)return;
    if(statusFor(action)==fixedStatus){fixedArtifact={};fixedOutput->clear();}
    if(statusFor(action)==offlineStatus){
        offlineArtifact={};offlineOutput->clear();rawStatus->setText("原始采集：未运行");
        finalStatus->setText("最终比对：未运行 / 未签核");
    }
    try{
        if(project.isEmpty()||externalBusy||cli.isEmpty()||(projectAction(action)&&!ready()))
            bad("当前工程未就绪；请先处理未应用配置、草稿、过期或运行任务");
        auto r=std::make_shared<Request>();r->action=action;r->root=project;r->cli=cli;r->epoch=epoch;
        QStringList inputFiles;
        if(action==Action::Evaluate||action==Action::Compare||action==Action::EmitSv||action==Action::FixedGolden){
            const auto declaration=checkedPath(decl);inputFiles<<declaration;
            if(action==Action::Evaluate){
                const auto i=checkedPath(inputs);inputFiles<<i;r->argv={"fixed-point","evaluate",declaration,i};
            }else if(action==Action::Compare){
                if(expectValue->text().trimmed().isEmpty()||actualValue->text().trimmed().isEmpty())bad("需要期望/实际原始位串");
                r->argv={"fixed-point","compare",declaration,expectValue->text().trimmed(),actualValue->text().trimmed()};
            }else if(action==Action::EmitSv)r->argv={"fixed-point","sv",declaration};
            else{
                const auto b=checkedPath(fixedBundle,true),m=checkedPath(mapping);
                inputFiles<<projectPins()<<scenePins(b)<<m;
                r->argv={"fixed-point","golden",project,b,declaration,m};
            }
        }else if(action==Action::EventRun){
            const auto bundle=checkedPath(offlineBundle,true);
            if(parse(read(QDir(bundle).filePath("scenario.layout.json")),"场景布局").value("schema_minor",0)!=1)
                bad("请选择已编译的动态事件计划；静态计划使用离线黄金对比");
            inputFiles<<projectPins()<<scenePins(bundle);
            r->destination=safeNewFile(runDestination->text(),project);
            const QFileInfo raw(r->destination+".s05.log");if(raw.exists()||raw.isSymLink())bad("对应 .s05.log 已存在，不覆盖");
            r->argv={"scenario","run",project,bundle,"--audit",r->destination};
            if(!runCase->text().trimmed().isEmpty())r->argv<<"--case"<<runCase->text().trimmed();
            if(!runSimulator->text().trimmed().isEmpty()){
                const auto sim=checkedPath(runSimulator);if(!QFileInfo(sim).isExecutable())bad("显式外部 harness 不可执行");
                inputFiles<<sim;r->argv<<"--sim"<<sim;
            }
        }else if(action==Action::Binding||action==Action::Validate||action==Action::CompareCapture||action==Action::OfflineRun){
            const auto bundle=checkedPath(offlineBundle,true);inputFiles<<projectPins()<<scenePins(bundle);
            if(action==Action::Binding)r->argv={"golden","binding",project,bundle};
            else{
                const auto vec=checkedPath(vectors);inputFiles<<vec;
                if(action==Action::Validate)r->argv={"golden","validate",project,bundle,vec};
                else if(action==Action::CompareCapture){
                    const auto log=checkedPath(capture);
                    if(captureRun->text().trimmed().isEmpty()||captureTask->text().trimmed().isEmpty())bad("需要原始运行 ID 与任务 ID（不从文件名猜测）");
                    inputFiles<<log;r->argv={"golden","compare-log",project,bundle,vec,log,"--run",captureRun->text().trimmed(),"--task",captureTask->text().trimmed()};
                }else{
                    r->destination=safeNewFile(runDestination->text(),project);
                    const QFileInfo raw(r->destination+".f08.log");if(raw.exists()||raw.isSymLink())bad("对应 .f08.log 已存在，不覆盖");
                    r->argv={"scenario","run",project,bundle,"--golden",vec,"--audit",r->destination};
                    if(!runCase->text().trimmed().isEmpty())r->argv<<"--case"<<runCase->text().trimmed();
                    if(!runSimulator->text().trimmed().isEmpty()){
                        const auto sim=checkedPath(runSimulator);
                        if(!QFileInfo(sim).isExecutable())bad("显式外部 harness 不可执行");
                        inputFiles<<sim;r->argv<<"--sim"<<sim;
                    }
                }
            }
        }else bad("无效验证工具动作");
        r->pins=pin(inputFiles);launch(std::move(r));
    }catch(const std::exception& e){fail(action,QString::fromUtf8(e.what()));}
}
void ValidationToolsPanel::preparePreview(){
    if(process)return;
    invalidateAssertions("正在准备审阅");
    try{
        if(!ready())bad("工程存在草稿、未应用输入或运行中，先核对当前版本");
        const auto irFile=QDir(project).filePath(QString::fromLatin1(ir::filename));
        if(tableRoot!=project||tableBase.isEmpty()||digestFile(irFile)!=tableBase)
            bad("工程 IR 已变化；先读取工程当前规则或重新载入声明");
        auto temp=std::make_shared<QTemporaryFile>(QDir::temp().filePath("svut-f10-XXXXXX.json"));
        temp->setAutoRemove(true);
        const auto bytes=QByteArray::fromStdString(config().dump(2)+"\n");
        if(!temp->open()||temp->write(bytes)!=bytes.size()||!temp->flush())bad("无法创建独立临时声明");
        const auto path=temp->fileName();temp->close();
        auto r=std::make_shared<Request>();r->action=Action::Preview;r->root=project;r->cli=cli;r->epoch=epoch;
        r->config=temp;r->argv={"project-ir","assertions",project,path};r->pins=pin(projectPins()+QStringList{path});
        launch(std::move(r));
    }catch(const std::exception& e){fail(Action::Preview,QString::fromUtf8(e.what()));}
}
void ValidationToolsPanel::startApply(){
    if(process)return;
    try{
        if(!ready()||!previewConfig||!digest(previewDigest)||tableRoot!=project)bad("需要同一干净工程和有效审阅摘要");
        const auto path=previewConfig->fileName();
        const auto frozen=parse(read(path),"已审阅声明");
        if(frozen!=config())bad("工作台声明与审阅输入不同，重新预览");
        auto r=std::make_shared<Request>();r->action=Action::Recheck;r->root=project;r->cli=cli;r->epoch=epoch;
        r->config=previewConfig;r->digest=previewDigest;r->argv={"project-ir","assertions",project,path};
        r->pins=pin(projectPins()+QStringList{path});
        // User explicitly clicked Apply. Perform a read-only recomputation
        // first, then use the original reviewed digest, never the new digest.
        launch(std::move(r));
    }catch(const std::exception& e){fail(Action::Recheck,QString::fromUtf8(e.what()));}
}
void ValidationToolsPanel::launch(std::shared_ptr<Request> r){
    if(process||!r||r->epoch!=epoch||r->root!=project||r->cli!=cli)bad("运行上下文已变化");
    if(!QFileInfo(r->cli).isFile()||!QFileInfo(r->cli).isExecutable())bad("找不到同目录原生 svut 可执行文件");
    if(projectAction(r->action)&&!ready())bad("启动前工程已变化，拒绝运行");
    QStringList paths;for(const auto& p:r->pins)paths<<p.path;
    if(pin(paths)!=r->pins)bad("输入在启动前变化");
    running=r;out.clear();err.clear();overflow=false;obsolete=false;
    auto* p=new QProcess(this);process=p;p->setProcessChannelMode(QProcess::SeparateChannels);
    p->setProcessEnvironment(studioRunEnvironment());p->setWorkingDirectory(r->root);
    if(exclusive(r->action)){ownBusy=true;if(busyHandler)busyHandler(true);}
    statusFor(r->action)->setText(r->action==Action::Apply?"按已确认摘要原子应用…":
        r->action==Action::Recheck?"重新核对原摘要，不写入…":"正在执行真实原生 CLI…");
    if(r->action==Action::OfflineRun||r->action==Action::EventRun){
        setProperty("offlineState","running");
        rawStatus->setText("原始采集：运行中 / 待完成");
        finalStatus->setText("最终比对：PENDING 原始采集，禁止签核");
    }else if(scriptAction(r->action)){
        setProperty("scriptState","running");
        if(r->action==Action::ScriptCapture){
            scriptRawStatus->setText("原始采集：真实运行中");
            scriptFinalStatus->setText("最终比对：PENDING · 禁止签核");
        }else if(r->action==Action::ScriptCompare){
            scriptFinalStatus->setText("最终比对：已明确批准本次脚本，正在独立比对 · 未签核");
        }else if(r->action==Action::ScriptGenerate)scriptStatus->setText("执行已明确批准的本次输入脚本…");
        else if(r->action==Action::ScriptPlanInput||r->action==Action::ScriptPlanCompare)scriptStatus->setText("生成可审阅计划，不运行脚本…");
    }else if(statusFor(r->action)==fixedStatus)setProperty("fixedState","running");
    else if(statusFor(r->action)==offlineStatus)setProperty("offlineState","running");
    else setProperty("assertionsState","running");
    updateEnabled();
    connect(p,&QProcess::readyReadStandardOutput,this,[this,p]{if(process==p)drain();});
    connect(p,&QProcess::readyReadStandardError,this,[this,p]{if(process==p)drain();});
    connect(p,&QProcess::errorOccurred,this,[this,p](QProcess::ProcessError error){
        if(process==p&&error==QProcess::FailedToStart)finish(-1,false,p->errorString());
    });
    connect(p,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this,p](int code,QProcess::ExitStatus status){
        if(process==p)finish(code,status==QProcess::NormalExit);
    });
    if(!exclusive(r->action))timeout->start(120000);
    p->start(r->cli,r->argv);
}
void ValidationToolsPanel::drain(){
    if(!process)return;
    auto stdoutBytes=process->readAllStandardOutput(),stderrBytes=process->readAllStandardError();
    if(overflow)return;
    if(stdoutBytes.size()+stderrBytes.size()>outputLimit-out.size()-err.size()){
        overflow=true;
        // Do not interrupt an explicit transactional apply or an actual
        // simulator run to enforce only a UI display budget.
        if(running&&!exclusive(running->action))process->kill();
        return;
    }
    out+=stdoutBytes;err+=stderrBytes;
}
void ValidationToolsPanel::finish(int code,bool normal,const QString& processError){
    drain();timeout->stop();
    auto r=running;auto* p=process;process=nullptr;running.reset();if(p)p->deleteLater();
    const bool locked=ownBusy;ownBusy=false;if(locked&&busyHandler)busyHandler(false);
    if(!r||obsolete||r->root!=project||r->cli!=cli||r->epoch!=epoch){updateEnabled();return;}
    const auto action=r->action;auto* display=outputFor(action);
    display->setPlainText(rendered(out,err));
    try{
        if(overflow)bad(action==Action::Apply?"应用输出超限，写入状态无法核验；请重新读取工程":"原生输出超限，未取得可核对证据");
        if(!normal)bad(processError.isEmpty()?"进程异常结束或已取消":processError);
        if(action!=Action::Apply){
            QStringList paths;for(const auto& x:r->pins)paths<<x.path;
            if(pin(paths)!=r->pins)bad("输入在运行期间变化，旧输出不可用");
        }
        if(action==Action::EmitSv){
            if(code!=0||!out.contains("package svut_fixed_point_pkg;"))bad("未获得原生 SV 定点黄金声明");
            fixedArtifact={out,project,r->pins,"svut_fixed_point_pkg.sv"};
            fixedStatus->setText("已生成明确规则的 SV 源码；未编译 / 未实仿 / 未签核");
            setProperty("fixedState","generated");
        }else{
            const auto j=parse(out,"原生 CLI 输出");
            if(scriptAction(action)){
                finishScript(r,j,code);
            }else if(action==Action::Evaluate){
                if(j.value("schema","")!="svut.fixed-point.result.v1"||!j.contains("status"))bad(errorText(j).isEmpty()?"计算结果格式无效":errorText(j));
                const auto state=messageOf(j,"status");
                if(state=="OK"&&code==0&&j.at("expected").is_string()){
                    fixedStatus->setText("定点期望 "+messageOf(j,"expected")+" · 仅数学计算 / 未签核");setProperty("fixedState","evaluated");
                }else if(state!="OK"&&code!=0&&j.at("expected").is_null()){
                    fixedStatus->setText("定点计算拒绝："+state+" · 未产生有效期望 / 未签核");setProperty("fixedState","refused");
                }else bad("计算退出状态与证据不一致");
            }else if(action==Action::Compare){
                if(j.value("schema","")!="svut.fixed-point.compare.v1"||!j.at("known").is_boolean()||!j.at("match").is_boolean())bad(errorText(j).isEmpty()?"比较结果无效":errorText(j));
                const auto match=j.at("match").get<bool>();
                if((code==0)!=match||(match&&!j.at("known").get<bool>()))bad("比较退出状态与证据不一致");
                fixedStatus->setText((match?"容差内：":"比较不成立：")+messageOf(j,"status")+" · 未签核");
                setProperty("fixedState",match?"matched":"refused");
            }else if(action==Action::FixedGolden){
                if(code!=0||j.value("schema","")!="svut.golden.v1"||!j.at("rows").is_array()||j.at("rows").empty())
                    bad(errorText(j).isEmpty()?"未生成有效场景绑定黄金":errorText(j));
                fixedArtifact={out,project,r->pins,"svut-fixed-golden.json",true};
                fixedStatus->setText("已生成 "+QString::number(qulonglong(j.at("rows").size()))+" 项场景绑定期望；尚未实际比对 / 未签核");
                setProperty("fixedState","golden");
            }else if(action==Action::Binding){
                if(code!=0||j.value("schema","")!="svut.golden.v1"||!j.at("ports").is_array())bad("绑定结果不完整");
                offlineArtifact={out,project,r->pins,"svut-golden-binding-reference.json",true};
                offlineStatus->setText("已核对绑定；可导出字段身份参考（不是独立黄金值或正式签核）");setProperty("offlineState","bound");
            }else if(action==Action::Validate){
                if(code!=0||j.value("schema","")!="svut.golden.validation.v1"||j.at("formal_signoff")!=false)
                    bad("向量校验失败；见原生错误");
                offlineStatus->setText("向量结构与场景身份校验通过；未实施实际比对 / 未签核");setProperty("offlineState","validated");
            }else if(action==Action::EventRun){
                if(j.value("schema","")!="svut.scenario.run.v2"||j.at("formal_signoff")!=false||j.at("judgment").at("formal_pass")!=false)
                    bad("动态运行审计结构无效或越权签核");
                if(parse(read(r->destination,outputLimit),"动态运行审计")!=j)bad("动态运行审计和原生输出不一致");
                const auto captureSha=messageOf(j,"capture_sha256");
                if(!digest(captureSha)||digestFile(r->destination+".s05.log")!=captureSha)bad("动态采集日志摘要不一致");
                const auto& schedule=j.at("schedule");const auto& judgment=j.at("judgment");
                const auto state=messageOf(schedule,"status"),audit=messageOf(judgment,"audit");
                const bool prefix=schedule.at("prefix_verified").get<bool>();
                const bool complete=prefix&&state=="COMPLETE"&&audit=="COMPLETE"&&code==0;
                if(code==0&&!complete)bad("动态运行退出状态与调度/审计证据不一致");
                rawStatus->setText("原始采集：SHA 已核验 · "+(prefix?QString("物理前缀已核验"):QString("物理前缀未核验")));
                offlineStatus->setText("动态调度："+state+" · "+messageOf(schedule,"reason")+" · 非正式签核");
                finalStatus->setText("最终审计："+audit+" · drive "+messageOf(schedule,"drive","0")+" / accept "+messageOf(schedule,"accept","0")+
                    " / complete "+messageOf(schedule,"complete","0")+" / cancel "+messageOf(schedule,"cancel","0")+" · "+messageOf(judgment,"qualification")+" · 未签核");
                setProperty("offlineState",complete?"event_complete":"event_refused");
            }else if(action==Action::CompareCapture||action==Action::OfflineRun){
                const J* comparison=&j;
                if(action==Action::OfflineRun){
                    if(!j.at("f08").is_object()||!j.at("golden_match").is_boolean())bad("缺少实际离线比对终判");
                    comparison=&j.at("f08");
                    const auto archived=parse(read(r->destination,outputLimit),"实际审计文件");
                    if(archived!=j)bad("实际审计文件与原生输出不一致");
                    const auto captureSha=messageOf(*comparison,"raw_capture_sha256");
                    if(!digest(captureSha)||digestFile(r->destination+".f08.log")!=captureSha)bad("原始实际采集文件摘要不一致");
                    const auto& raw=comparison->at("raw_audit");
                    if(!raw.is_object())bad("没有原始三维判定证据");
                    rawStatus->setText("原始采集：已保留并核验 SHA · "+messageOf(raw,"verdict","未声明"));
                }else{
                    if(j.value("schema","")!="svut.golden.capture-result.v1")bad("不是原始采集对比报告");
                    rawStatus->setText(j.value("capture_complete",false)?"原始采集：诊断日志边界完整":"原始采集：不完整");
                }
                const auto& report=*comparison;
                if(report.at("formal_signoff")!=false)bad("该入口不得声称正式签核");
                const auto audit=messageOf(report,"audit");
                if(audit!="COMPLETE"&&audit!="FAIL"&&audit!="INCOMPLETE"&&audit!="INVALID")bad("未知离线审计状态");
                const bool matched=audit=="COMPLETE"&&code==0;
                if(action==Action::OfflineRun&&(j.at("golden_match").get<bool>()!=matched))bad("离线匹配布尔值和退出/审计矛盾");
                if(matched&&(!report.at("checked").is_number_unsigned()||report.at("checked").get<std::uint64_t>()==0))
                    bad("不允许零义务通过");
                offlineStatus->setText(action==Action::OfflineRun?"实际采集与离线终判已返回 · 非正式签核":"已有日志诊断比对完成 · 非正式签核");
                finalStatus->setText("最终比对："+audit+" · checked "+messageOf(report,"checked","0")+
                    " / required "+messageOf(report,"required","0")+" · "+messageOf(report,"qualification","诊断/受限验证")+" · 未签核");
                setProperty("offlineState",matched?"matched":"refused");
            }else if(action==Action::Preview||action==Action::Recheck||action==Action::Apply){
                const auto actualDigest=messageOf(j,"review_digest");
                if(code!=0||!digest(actualDigest)||!j.at("files").is_array()||!j.at("diff").is_string()||
                   !j.at("document").is_object()||!j.at("committed").is_boolean())bad(errorText(j).isEmpty()?"审阅回执无效":errorText(j));
                const auto committed=j.at("committed").get<bool>();
                const auto diff=txt(j.at("diff").get<std::string>());
                if(action!=Action::Apply&&committed)bad("只读预览不得写入");
                if(action!=Action::Apply&&diff.size()>1024*1024)bad("差异过大，无法在界面完整审阅，禁止应用");
                const auto proofText="审阅摘要 "+actualDigest;
                if(action==Action::Preview){
                    if(!ready())bad("预览结束时工程不再处于可应用状态");
                    previewDigest=actualDigest;previewConfig=r->config;
                    assertProof->setText(proofText);assertStatus->setText("只读预览已生成 · 尚未写入 / 未实仿");
                    assertOutput->setPlainText(proofText+"\n"+txt(j.at("files").dump(2))+"\n"+diff);
                    setProperty("assertionsState","previewed");
                }else if(action==Action::Recheck){
                    if(actualDigest!=r->digest||r->digest!=previewDigest||!ready()||
                       config()!=parse(read(r->config->fileName()),"已审阅规则"))
                        bad("审阅摘要或当前状态已变化，拒绝应用；重新预览");
                    // Recompute matched exactly. The CLI independently
                    // rechecks digest once more inside its transaction.
                    r->action=Action::Apply;r->argv<<"--accept"<<r->digest;
                    launch(r);return;
                }else{
                    if(actualDigest!=r->digest||!committed)bad("未确认所审阅的事务已提交，请重新读取工程");
                    previewDigest.clear();previewConfig.reset();
                    loadAssertions();
                    assertProof->setText(proofText+" · 已应用");
                    assertStatus->setText("已应用经审阅的 F10 配置 · 仍须实际仿真验证 / 未签核");
                    assertOutput->setPlainText(proofText+"\n"+txt(j.at("files").dump(2))+"\n"+diff);
                    setProperty("assertionsState","applied");
                    if(reloadHandler)reloadHandler();
                }
            }
        }
    }catch(const std::exception& e){fail(action,QString::fromUtf8(e.what()));}
    updateEnabled();
}
void ValidationToolsPanel::saveArtifact(const Export& artifact){
    try{
        if(process||artifact.bytes.isEmpty()||artifact.root!=project)bad("没有当前有效产物");
        const auto chosen=artifact; // modal save chooser can process a project switch
        const auto verify=[&]{
            if(process||project!=chosen.root||artifact.bytes!=chosen.bytes||artifact.pins!=chosen.pins||
               (chosen.projectBound&&!ready()))bad("导出期间工程或输入已变化，重新生成");
            QStringList paths;for(const auto& p:chosen.pins)paths<<p.path;
            if(pin(paths)!=chosen.pins)bad("原始输入已变化，重新生成后导出");
        };
        verify();
        auto* destination=&artifact==&fixedArtifact?fixedExportDestination:offlineExportDestination;
        auto selected=destination->text().trimmed();
        if(selected.isEmpty()){
            // Optional conventional chooser remains available. Most users
            // can type or paste the absolute destination in the inline
            // field and perform the same single explicit Export click.
            selected=QFileDialog::getSaveFileName(this,"导出新文件",QDir::home().filePath(chosen.name),
                chosen.name.endsWith(".sv")?"SystemVerilog (*.sv);;所有文件 (*)":"JSON (*.json);;所有文件 (*)");
            if(selected.isEmpty())return;
        }else if(!QDir::isAbsolutePath(selected))bad("请填写新文件的绝对路径，或选择新路径");
        verify();const auto path=safeNewFile(selected,project);
        QFile file(path);if(!file.open(QIODevice::WriteOnly|QIODevice::NewOnly))bad("拒绝覆盖已有文件或无法创建");
        const bool written=file.write(chosen.bytes)==chosen.bytes.size()&&file.flush();
        file.close();if(!written){QFile::remove(path);bad("新文件写入不完整，已删除本次不完整产物");}
        auto* status=&artifact==&fixedArtifact?fixedStatus:offlineStatus;
        status->setText("已导出新文件："+path+" · 非正式签核");
    }catch(const std::exception& e){
        if(&artifact==&fixedArtifact)fail(Action::EmitSv,QString::fromUtf8(e.what()));
        else fail(Action::Binding,QString::fromUtf8(e.what()));
    }
}
}
