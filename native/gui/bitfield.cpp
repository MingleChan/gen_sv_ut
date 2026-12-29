#include "gui/bitfield.hpp"
#include "sim/trust_identity.hpp"
#include "core/project.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include <QtWidgets>
#include <QFileSystemWatcher>
#include <QScopedValueRollback>
#include <QClipboard>
#include <QRegularExpression>
#include <QFileInfo>
#include <QDir>
#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>
namespace svut::desktop {
namespace {
using namespace bitfield;
using J=nlohmann::json;
using std::string;
QString txt(const string& v){return QString::fromStdString(v);}
QString stateLabel(State s){
    switch(s){case State::ready:return "可解码";case State::invalid:return "无效";case State::unresolved:return "未求值";case State::unsupported:return "未支持";}
    return "无效";
}
string read(const QString& path,qint64 limit){
    QFile f(path);if(!f.open(QIODevice::ReadOnly)||f.size()>limit)throw std::runtime_error("missing or oversized source");
    auto b=f.read(limit+1);
    if(b.size()>limit||f.error()!=QFileDevice::NoError)throw std::runtime_error("source read failed");
    return b.toStdString();
}
std::optional<std::int64_t> integer(string raw){
    const auto first=raw.find_first_not_of(" \t\r\n");
    if(first==raw.npos)return {};
    raw.erase(0,first);const auto last=raw.find_last_not_of(" \t\r\n;");
    if(last==raw.npos)return {};raw.erase(last+1);
    if(raw.starts_with("+"))raw.erase(0,1);
    std::int64_t result=0;
    auto r=std::from_chars(raw.data(),raw.data()+raw.size(),result);
    if(r.ec!=std::errc()||r.ptr!=raw.data()+raw.size()||result<-1'000'000'000||result>1'000'000'000)return {};
    return result;
}
struct Bound {
    bitfield::Context context;
    QString scope,warning;
    bool canonical=false;
};
Bound binding(const QString& root,const J& proof,const QString& run,const event_values::Analysis& e,
              const string& raw,const string& full,const QString& userParams,bool automatic){
    Bound b;
    auto& c=b.context;
    // An explicit user interpretation is pinned to the actual selected
    // event identity. No reuse based solely on a matching bus width/name.
    const auto& id=e.source;
    J key=J::array({id.run,id.task,id.domain,id.channel,id.field,e.width.value_or(0)});
    if(!root.isEmpty()){
        std::error_code ec;
        const auto p=std::filesystem::weakly_canonical(svut::sv::path_from_utf8(root.toStdString()),ec).generic_u8string();
        key.push_back(ec?QDir(root).absolutePath().toStdString():std::string(p.begin(),p.end()));
    }
    c.owner=sha256(key.dump());
    c.parameter_identity="session";
    b.scope="本任务用户解释 · 未声明为 RTL 类型证据";
    const auto put=[&](const string& name,std::int64_t value){
        if(name.empty()||!c.parameters.emplace(name,value).second)throw std::runtime_error("duplicate or empty parameter");
    };
    if(userParams.size()>16384)throw std::runtime_error("parameter text too large");
    const auto input=userParams.split(QRegularExpression("[,，;\\s]+"),Qt::SkipEmptyParts);
    for(const auto& part:input){
        const auto eq=part.indexOf('=');
        if(eq<=0)throw std::runtime_error("parameter syntax NAME=value");
        auto n=integer(part.mid(eq+1).toStdString());if(!n)throw std::runtime_error("parameter must be an exact bounded decimal integer");
        put(part.left(eq).toStdString(),*n);
    }
    const auto bindSpan=[&]{
        if(automatic&&raw!=full){
            auto offset=full.find(raw);
            if(raw.empty()||offset==string::npos||full.find(raw,offset+1)!=string::npos)throw std::runtime_error("selected declaration cannot be uniquely tied to exact source bytes");
            c.parameter_identity=sha256(J::array({c.parameter_identity,sha256(full),offset,raw.size()}).dump());
            b.scope+=QString(" · 原文 SHA %1，字节 %2+%3").arg(txt(sha256(full).substr(0,12))).arg(qulonglong(offset)).arg(qulonglong(raw.size()));
        }
    };
    if(root.isEmpty()){bindSpan();return b;}
    // Fingerprint current IR/state even for session-only interpretations:
    // parameter edits cannot silently reuse a previously exported mapping.
    string irBytes,stateBytes;
    try{
        irBytes=read(QDir(root).filePath(QString::fromLatin1(ir::filename)),16*1024*1024);
        stateBytes=read(QDir(root).filePath(".ut-state.json"),16*1024*1024);
    }catch(...){b.warning="工程 IR/生成状态未采集；仅本任务用户解释";bindSpan();return b;}
    c.parameter_identity=sha256(J::array({sha256(irBytes),sha256(stateBytes)}).dump());
    try{
        if(run.toStdString()!=id.run||!trust::valid_run(proof,id.run))throw std::runtime_error("missing matching launch proof");
        const auto& origin=proof.at("origin");
        const auto canonical=std::filesystem::canonical(svut::sv::path_from_utf8(root.toStdString())).generic_u8string();
        if(origin.at("project_key")!=sha256(std::string(canonical.begin(),canonical.end())))
            throw std::runtime_error("project path differs from original run");
        if(!origin.at("problems").empty()||!proof.at("finish_reasons").empty())
            throw std::runtime_error("launch inputs not independently pinned");
        const auto doc=ir::parse(irBytes,"bitfield IR");
        ir::validate(doc,"bitfield IR");
        const auto generated=ir::parse(stateBytes,"bitfield generation state").at("dut").at("params");
        const auto projectId=doc.at("project_id").get<string>(),setId=doc.at("dut").at("parameter_set_id").get<string>();
        if(origin.at("project_id")!=projectId||origin.at("parameter_id")!=setId||
           origin.at("categories").at("ir")!=sha256(J{{"document",sha256(irBytes)}}.dump()))
            throw std::runtime_error("project/IR identity differs from original run");
        J active;
        for(const auto& set:doc.at("parameter_sets"))if(set.at("id")==setId)active=set;
        if(!active.is_object())throw std::runtime_error("current parameter set unavailable");
        const auto parameterId=sha256(J{{"generated",generated},{"definitions",doc.at("parameters")},{"active",active}}.dump());
        if(origin.at("categories").at("parameters")!=parameterId)throw std::runtime_error("parameter identity differs from original run");
        // For automatic source interpretation, only the exact source
        // bytes of an E06 external RTL/header may use the run's parameters;
        // user-pasted fragments stay explicitly user interpretations.
        if(automatic){
            bool pinned=false;const auto digest=sha256(full);
            for(const auto& s:doc.at("sources")){
                if((s.at("kind")=="rtl"||s.at("kind")=="header")&&s.at("sha256")==digest&&
                   doc.at("ownership").at(s.at("id").get<string>()).at("kind")=="external"){
                    auto path=txt(s.at("path").get<string>());
                    if(!QFileInfo(path).isAbsolute())path=QDir(root).filePath(path);
                    if(sha256(read(path,source_limit))==digest){pinned=true;break;}
                }
            }
            if(!pinned)throw std::runtime_error("selected type bytes not in original E06 source inventory");
        }
        if(!userParams.trimmed().isEmpty())throw std::runtime_error("explicit user parameter override, not original project binding");
        std::map<string,std::int64_t> values;
        // E06 generation state contains effective numeric declarations.
        // For unknown or non-integer parameters do not infer a value from
        // a possibly different type declaration; auto type binding falls
        // back to explicitly marked user context.
        if(automatic){
            for(const auto& item:generated){
                const auto name=item.at("name").get<string>(),decl=item.at("text").get<string>();
                const auto eq=decl.find('=');
                if(eq==string::npos)throw std::runtime_error("unresolved generated parameter");
                // Require signed int/integer/implicit integer declaration,
                // since smaller or unsigned arithmetic needs elaboration.
                const auto lhs=decl.substr(0,eq);
                if(lhs.find("unsigned")!=string::npos||lhs.find('[')!=string::npos||
                   lhs.find("byte ")!=string::npos||lhs.find("shortint ")!=string::npos)
                    throw std::runtime_error("parameter type requires external elaboration");
                auto value=integer(decl.substr(eq+1));
                if(!value)throw std::runtime_error("symbolic generated parameter");
                if(!values.emplace(name,*value).second)throw std::runtime_error("duplicate generated parameter");
            }
            for(const auto& [name,value]:active.at("values").items()){
                auto number=integer(value.is_string()?value.get<string>():value.dump());
                if(!number||!values.contains(name)||values.at(name)!=*number)throw std::runtime_error("effective parameter value not established");
            }
        }
        c.parameters=std::move(values);
        c.parameter_identity=parameterId;
        c.owner=sha256(J::array({projectId,setId,id.domain,id.channel,id.field,e.width.value_or(0),sha256(irBytes)}).dump());
        b.canonical=true;b.scope="原运行 E06 参数/IR 已核对 · 用户选择的字段解释";
    }catch(const std::exception& ex){
        b.warning="原运行参数/类型未核对："+QString::fromUtf8(ex.what())+"；仅本任务用户解释";
    }
    bindSpan();return b;
}
std::vector<ManualField> manual(const QString& input){
    std::vector<ManualField> result;
    for(const auto& line:input.split('\n')){
        if(line.trimmed().isEmpty())continue;
        const auto parts=line.split(QRegularExpression("[,，]"));
        if(parts.size()!=4)throw std::runtime_error("manual line: name,msb,lsb,signed|unsigned");
        bool ok1=false,ok2=false;
        const auto high=parts[1].trimmed().toUInt(&ok1),low=parts[2].trimmed().toUInt(&ok2);
        const auto sign=parts[3].trimmed();
        if(!ok1||!ok2||(sign!="signed"&&sign!="unsigned"))throw std::runtime_error("invalid bit range or signedness");
        result.push_back({parts[0].trimmed().toStdString(),high,low,sign=="signed"});
    }
    return result;
}
QString value(const event_values::Analysis& a,event_values::Operand op){
    const auto raw=event_values::format(a,op,event_values::Format::binary);
    return raw.state==event_values::FormatState::available?txt(raw.text):QString("— 未采集");
}
QString numeric(const DecodedField& d,event_values::Operand op){
    const auto n=event_values::format(d.analysis,op,d.field.is_signed?event_values::Format::signed_decimal:event_values::Format::unsigned_decimal);
    if(n.state==event_values::FormatState::available)return txt(n.text);
    if(n.state==event_values::FormatState::unknown_value)return "含 X/Z，数值未知";
    return "未采集/不可用";
}
QString summary(const event_values::Counts& c){
    return QString("已知差异 %1 · X/Z %2（原始 %3） · 屏蔽 %4 · 缺失 %5")
        .arg(c.known_difference).arg(c.unknown).arg(c.raw_unknown).arg(c.masked).arg(c.missing+c.mask_missing);
}
}
BitfieldPanel::BitfieldPanel(QWidget* parent):QWidget(parent){
    setObjectName("bitfieldPanel");setAccessibleName("原宽具名位域解码");
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
    auto* row=new QHBoxLayout;
    mode=new QComboBox;mode->setObjectName("bitfieldMode");mode->addItems({"SV packed 类型","手工位段"});
    type=new QLineEdit;type->setObjectName("bitfieldType");type->setPlaceholderText("类型名，如 pkg::packet_t");
    openSource=new QPushButton("载入源文本");openSource->setObjectName("bitfieldOpen");
    row->addWidget(mode);row->addWidget(type,1);row->addWidget(openSource);layout->addLayout(row);
    row=new QHBoxLayout;
    projectSource=new QComboBox;projectSource->setObjectName("bitfieldProjectSource");
    projectSource->setAccessibleName("E06 已登记的类型源文件");
    pickProjectSource=new QPushButton("载入工程源");pickProjectSource->setObjectName("bitfieldLoadProjectSource");
    pickProjectSource->setAutoDefault(false);row->addWidget(projectSource,1);row->addWidget(pickProjectSource);layout->addLayout(row);
    row=new QHBoxLayout;
    selectedSpan=new QCheckBox("仅解析选中声明");selectedSpan->setObjectName("bitfieldSourceSpan");
    selectedSpan->setToolTip("明确选中原文件连续声明；仍固定完整源文件摘要和准确字节范围。未支持的完整 HDL 不猜测。");
    discover=new QPushButton("发现类型");discover->setObjectName("bitfieldDiscoverTypes");discover->setAutoDefault(false);
    typeList=new QComboBox;typeList->setObjectName("bitfieldTypeCandidates");
    row->addWidget(selectedSpan);row->addWidget(discover);row->addWidget(typeList,1);layout->addLayout(row);
    parameters=new QLineEdit;parameters->setObjectName("bitfieldParameters");
    parameters->setPlaceholderText("可选：显式用户参数 N=9, W=64（非运行证据）");layout->addWidget(parameters);
    source=new QPlainTextEdit;source->setObjectName("bitfieldSource");
    source->setAccessibleName("原始 SV 声明或手工位段");source->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    source->setMinimumHeight(84);source->setMaximumHeight(120);layout->addWidget(source);
    row=new QHBoxLayout;apply=new QPushButton("校验并解码");apply->setObjectName("bitfieldApply");
    exportButton=new QPushButton("导出描述符");exportButton->setObjectName("bitfieldExport");
    loadDescription=new QPushButton("载入描述符");loadDescription->setObjectName("bitfieldLoadDescriptor");
    importButton=new QPushButton("校验导入");importButton->setObjectName("bitfieldImport");
    saveDescription=new QPushButton("保存描述符");saveDescription->setObjectName("bitfieldSaveDescriptor");
    for(auto* button:{apply,exportButton,loadDescription,importButton,saveDescription}){button->setAutoDefault(false);row->addWidget(button);}
    row->addStretch();layout->addLayout(row);
    exchange=new QPlainTextEdit;exchange->setObjectName("bitfieldDescriptor");
    exchange->setAccessibleName("固定类型与参数身份的描述符文本");
    exchange->setPlaceholderText("粘贴导入描述符，或在导出后复制/保存；SV 导入须同时提供当前原始类型");
    exchange->setMaximumHeight(70);layout->addWidget(exchange);
    scope=new QLabel;scope->setObjectName("bitfieldScope");scope->setWordWrap(true);scope->setTextFormat(Qt::PlainText);layout->addWidget(scope);
    status=new QLabel;status->setObjectName("bitfieldStatus");status->setWordWrap(true);status->setTextFormat(Qt::PlainText);layout->addWidget(status);
    fields=new QTableWidget;fields->setObjectName("bitfieldFields");
    fields->setAccessibleName("具名字段、物理位、原始四态与比较掩码");
    fields->setColumnCount(8);
    fields->setHorizontalHeaderLabels({"字段","总线位","声明位","类型","期望 BIN","实际 BIN","掩码 BIN","比较依据"});
    fields->setSelectionBehavior(QAbstractItemView::SelectRows);fields->setSelectionMode(QAbstractItemView::SingleSelection);
    fields->setEditTriggers(QAbstractItemView::NoEditTriggers);
    fields->setAlternatingRowColors(true);fields->setMinimumHeight(115);fields->setMaximumHeight(220);
    fields->verticalHeader()->hide();fields->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    layout->addWidget(fields);
    selectedValue=new QLabel;selectedValue->setObjectName("bitfieldSelectedValue");selectedValue->setAccessibleName("当前具名字段按声明符号的精确数值");
    selectedValue->setTextFormat(Qt::PlainText);selectedValue->setWordWrap(true);selectedValue->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(selectedValue);
    watch=new QFileSystemWatcher(this);
    connect(watch,&QFileSystemWatcher::fileChanged,this,[this](const QString&){invalidate("工程来源/参数已变化；旧映射失效");refreshWatch();});
    connect(watch,&QFileSystemWatcher::directoryChanged,this,[this](const QString&){invalidate("工程目录已变化；请重新核对映射");refreshWatch();});
    connect(mode,&QComboBox::currentIndexChanged,this,[this]{
        type->setEnabled(mode->currentIndex()==0);
        discover->setEnabled(mode->currentIndex()==0);typeList->setEnabled(mode->currentIndex()==0);
        selectedSpan->setEnabled(mode->currentIndex()==0);
        source->setPlaceholderText(mode->currentIndex()==0?"typedef struct packed { ... } packet_t;":"每行：name,msb,lsb,signed|unsigned；完整覆盖原始总线");
        if(!filling){typeList->clear();invalidate("映射方式变化，请重新校验");}
    });
    connect(source,&QPlainTextEdit::textChanged,this,[this]{if(!filling){exactSource.clear();sourcePath.clear();typeList->clear();invalidate("源文本已修改，请重新校验");refreshWatch();}});
    connect(type,&QLineEdit::textChanged,this,[this]{if(!filling)invalidate("类型已修改，请重新校验");});
    connect(parameters,&QLineEdit::textChanged,this,[this]{if(!filling)invalidate("参数已修改，旧映射失效");});
    connect(openSource,&QPushButton::clicked,this,[this]{openFile(false);});
    connect(pickProjectSource,&QPushButton::clicked,this,[this]{loadProjectSource();});
    connect(projectSource,&QComboBox::currentIndexChanged,this,[this]{pickProjectSource->setEnabled(projectSource->currentIndex()>0);});
    connect(discover,&QPushButton::clicked,this,[this]{discoverTypes();});
    connect(typeList,&QComboBox::currentIndexChanged,this,[this]{if(!filling&&typeList->currentIndex()>0)type->setText(typeList->currentText());});
    connect(selectedSpan,&QCheckBox::toggled,this,[this]{if(!filling){typeList->clear();invalidate("声明范围变化，请重新校验");}});
    connect(source,&QPlainTextEdit::selectionChanged,this,[this]{if(!filling&&selectedSpan->isChecked())invalidate("所选声明变化，请重新校验");});
    connect(loadDescription,&QPushButton::clicked,this,[this]{openFile(true);});
    connect(apply,&QPushButton::clicked,this,[this]{applyMapping(false);});
    connect(importButton,&QPushButton::clicked,this,[this]{applyMapping(true);});
    connect(exportButton,&QPushButton::clicked,this,[this]{
        try{auto bytes=txt(export_descriptor(descriptor));exchange->setPlainText(bytes);QApplication::clipboard()->setText(bytes);status->setText("描述符已导出到文本及剪贴板");}
        catch(const std::exception& e){status->setText(QString::fromUtf8(e.what()));}
    });
    connect(saveDescription,&QPushButton::clicked,this,[this]{
        try{const auto bytes=QByteArray::fromStdString(export_descriptor(descriptor));const auto path=QFileDialog::getSaveFileName(this,"保存位域描述符",{},"JSON (*.json)");
            if(path.isEmpty())return;QSaveFile f(path);if(!f.open(QIODevice::WriteOnly)||f.write(bytes)!=bytes.size()||!f.commit())throw std::runtime_error("descriptor save failed");
            status->setText("描述符已保存");
        }catch(const std::exception& e){status->setText(QString::fromUtf8(e.what()));}
    });
    connect(fields,&QTableWidget::currentCellChanged,this,[this](int r,int,int,int){if(!filling)selectField(r,true);});
    mode->setCurrentIndex(1);mode->setCurrentIndex(0);
    refreshSources();reset();
}
void BitfieldPanel::refreshWatch(){
    if(!watch->files().isEmpty())watch->removePaths(watch->files());
    if(!watch->directories().isEmpty())watch->removePaths(watch->directories());
    if(!sourcePath.isEmpty()&&QFileInfo(sourcePath).isFile())watch->addPath(sourcePath);
    if(root.isEmpty()||!QFileInfo(root).isDir())return;
    watch->addPath(root);
    for(const auto& n:{QString::fromLatin1(ir::filename),QString(".ut-state.json")}){
        const auto p=QDir(root).filePath(n);if(QFileInfo(p).isFile())watch->addPath(p);
    }
}
void BitfieldPanel::setContext(const QString& projectRoot,const J& runProof,const QString& expectedRun){
    if(root==projectRoot&&run==expectedRun&&proof==runProof)return;
    root=projectRoot;proof=runProof;run=expectedRun;
    invalidate("运行来源已切换，请校验当前位域映射");refreshWatch();refreshSources();
}
void BitfieldPanel::invalidate(const QString& reason){
    QScopedValueRollback<bool> guard(filling,true);
    descriptor={};decoded={};fields->setRowCount(0);selectedValue->setText("未选择位域");
    status->setText(reason);setProperty("bitfieldState","unbound");
    setProperty("bitfieldTypeDigest",QVariant());setProperty("bitfieldParameterDigest",QVariant());fields->setProperty("selectedField",QVariant());
    exportButton->setEnabled(false);saveDescription->setEnabled(false);
    if(highlight)highlight({},false);
}
void BitfieldPanel::reset(){
    original={};
    QScopedValueRollback<bool> guard(filling,true);
    source->clear();type->clear();parameters->clear();exchange->clear();exactSource.clear();exactText.clear();sourcePath.clear();typeList->clear();selectedSpan->setChecked(false);refreshWatch();
    scope->setText("未选择原始事件");apply->setEnabled(false);importButton->setEnabled(false);
    invalidate("未选择可用原始值");
}
void BitfieldPanel::setAnalysis(const event_values::Analysis& a){
    const auto& old=original.source;const auto& now=a.source;
    const bool same=old.run==now.run&&old.task==now.task&&old.domain==now.domain&&old.channel==now.channel&&old.field==now.field&&original.width==a.width&&a.state==event_values::State::ready;
    if(!same)reset();
    original=a;
    if(!run.isEmpty()&&run.toStdString()!=now.run){root.clear();run.clear();proof={};refreshWatch();refreshSources();}
    const bool available=a.state==event_values::State::ready;
    apply->setEnabled(available);importButton->setEnabled(available);
    if(!available){scope->setText("无可用原宽四态证据");return;}
    if(same&&descriptor.state==State::ready){applyMapping(false);return;}
    scope->setText(QString("事件 #%1 · 原宽 %2 位，校验后才显示字段解释").arg(qulonglong(now.seq)).arg(qulonglong(*a.width)));
    status->setText("请载入类型或输入完整手工映射");
}
QString BitfieldPanel::rawSource()const{return source->toPlainText();}
std::string BitfieldPanel::fullSourceBytes()const{return !exactSource.isEmpty()&&exactText==rawSource()?exactSource.toStdString():rawSource().toStdString();}
std::string BitfieldPanel::sourceBytes()const{
    const auto full=fullSourceBytes();
    if(full.size()>source_limit)throw std::runtime_error("type source exceeds 1 MiB");
    if(mode->currentIndex()!=0||!selectedSpan->isChecked())return full;
    auto selected=source->textCursor().selectedText().replace(QChar(0x2029),QChar('\n'));
    if(selected.isEmpty())throw std::runtime_error("select an exact declaration span first");
    auto bytes=selected.toStdString();
    if(full.find(bytes)==std::string::npos){selected.replace("\n","\r\n");bytes=selected.toStdString();}
    const auto offset=full.find(bytes);
    if(offset==std::string::npos||full.find(bytes,offset+1)!=std::string::npos)
        throw std::runtime_error("selected span not unique in exact raw source");
    return bytes;
}
void BitfieldPanel::refreshSources(){
    QSignalBlocker quiet(projectSource);projectSource->clear();projectSource->addItem("从 E06 源文件选择…");
    if(!root.isEmpty())try{
        const auto doc=ir::parse(read(QDir(root).filePath(QString::fromLatin1(ir::filename)),16*1024*1024),"bitfield source discovery");
        ir::validate(doc,"bitfield source discovery");
        for(const auto& item:doc.at("sources")){
            if((item.at("kind")!="rtl"&&item.at("kind")!="header")||!item.at("sha256").is_string()||
               doc.at("ownership").at(item.at("id").get<string>()).at("kind")!="external")continue;
            auto path=txt(item.at("path").get<string>());
            if(!QFileInfo(path).isAbsolute())path=QDir(root).filePath(path);
            if(!QFileInfo(path).isFile())continue;
            projectSource->addItem(QFileInfo(path).fileName()+" · "+QDir(root).relativeFilePath(path),path);
            projectSource->setItemData(projectSource->count()-1,txt(item.at("sha256").get<string>()),Qt::UserRole+1);
        }
    }catch(...){}
    pickProjectSource->setEnabled(projectSource->currentIndex()>0);
}
void BitfieldPanel::setSource(const QByteArray& bytes,const QString& path){
    const auto text=QString::fromUtf8(bytes);
    if(text.toUtf8()!=bytes)throw std::runtime_error("non-UTF8 source, raw file unchanged");
    QScopedValueRollback<bool> guard(filling,true);
    source->setPlainText(text);exactSource=bytes;exactText=source->toPlainText();sourcePath=path;
    selectedSpan->setChecked(false);typeList->clear();
    invalidate("原始文本已载入；请发现或校验映射");refreshWatch();
}
void BitfieldPanel::loadProjectSource(){
    if(projectSource->currentIndex()<=0)return;
    try{
        auto path=projectSource->currentData().toString();auto bytes=read(path,source_limit);
        if(txt(sha256(bytes))!=projectSource->currentData(Qt::UserRole+1).toString())
            throw std::runtime_error("source digest changed from E06 inventory");
        setSource(QByteArray::fromStdString(bytes),path);
        mode->setCurrentIndex(0);
        discoverTypes();
    }catch(const std::exception& e){invalidate(QString::fromUtf8(e.what())+"；不猜测类型");refreshSources();}
}
void BitfieldPanel::discoverTypes(){
    if(original.state!=event_values::State::ready||mode->currentIndex()!=0)return;
    try{
        const auto raw=sourceBytes();
        const auto bound=binding(root,proof,run,original,raw,fullSourceBytes(),parameters->text(),true);
        scope->setText(bound.scope+(bound.warning.isEmpty()?QString{}:"\n"+bound.warning));
        const auto inventory=sv_types(raw,bound.context);
        QSignalBlocker quiet(typeList);typeList->clear();typeList->addItem("选择已解析类型…");
        if(inventory.state!=State::ready)throw std::runtime_error(inventory.reason);
        for(const auto& n:inventory.names)typeList->addItem(txt(n));
        status->setText("发现 "+QString::number(typeList->count()-1)+" 个已解析 typedef；选择目标并校验");
    }catch(const std::exception& e){invalidate(QString::fromUtf8(e.what())+"；原文保留，可明确选择支持的声明片段");}
}
void BitfieldPanel::openFile(bool description){
    const auto path=QFileDialog::getOpenFileName(this,description?"载入位域描述符":"载入原始类型/映射文本",{},description?"JSON (*.json);;所有文件 (*)":"SV/文本 (*.sv *.svh *.txt);;所有文件 (*)");
    if(path.isEmpty())return;
    try{
        auto bytes=QByteArray::fromStdString(read(path,description?descriptor_limit:source_limit));
        const auto t=QString::fromUtf8(bytes);
        if(t.toUtf8()!=bytes)throw std::runtime_error("non-UTF8 source, raw file unchanged");
        if(description)exchange->setPlainText(t);
        else setSource(bytes,path);
    }catch(const std::exception& e){status->setText(QString::fromUtf8(e.what()));}
}
void BitfieldPanel::applyMapping(bool importing){
    if(original.state!=event_values::State::ready)return;
    invalidate("正在校验映射");
    try{
        bool automatic=mode->currentIndex()==0;
        if(importing){
            const auto bytes=exchange->toPlainText().toStdString();
            if(bytes.size()>descriptor_limit)throw std::runtime_error("descriptor exceeds 2 MiB");
            const auto json=ir::parse(bytes,"bitfield descriptor import");
            automatic=json.at("mode")=="sv";
        }
        const auto raw=sourceBytes();
        const auto bound=binding(root,proof,run,original,raw,fullSourceBytes(),parameters->text(),automatic);
        scope->setText(bound.scope+(bound.warning.isEmpty()?QString{}:"\n"+bound.warning));
        descriptor=importing?import_descriptor(exchange->toPlainText().toStdString(),bound.context,raw)
            :automatic?parse_sv(raw,type->text().trimmed().toStdString(),bound.context):manual_descriptor(unsigned(*original.width),manual(rawSource()),bound.context);
        if(descriptor.state!=State::ready)throw std::runtime_error((stateLabel(descriptor.state)+" · "+txt(descriptor.reason)+"；原文保留").toStdString());
        decoded=decode(descriptor,original);
        if(decoded.state!=State::ready)throw std::runtime_error(decoded.reason);
        if(importing){
            QScopedValueRollback<bool> guard(filling,true);
            mode->setCurrentIndex(automatic?0:1);
            if(automatic)type->setText(txt(descriptor.target));
            else{
                QStringList lines;
                for(const auto& f:descriptor.fields)lines<<QString("%1,%2,%3,%4").arg(txt(f.name)).arg(f.msb).arg(f.lsb).arg(f.is_signed?"signed":"unsigned");
                source->setPlainText(lines.join('\n'));exactSource.clear();
            }
        }
        setProperty("bitfieldState","ready");setProperty("bitfieldTypeDigest",txt(descriptor.type_digest));
        setProperty("bitfieldParameterDigest",txt(descriptor.parameter_digest));
        status->setText(QString("已解码 %1 个字段 · 原始 %2 位 · 类型 %3 · 参数 %4").arg(qulonglong(descriptor.fields.size())).arg(descriptor.width)
            .arg(txt(descriptor.type_digest.substr(0,12)),txt(descriptor.parameter_digest.substr(0,12))));
        showDecoded();exportButton->setEnabled(true);saveDescription->setEnabled(true);
    }catch(const std::exception& e){
        invalidate(QString::fromUtf8(e.what())+"；不生成猜测字段");setProperty("bitfieldState","invalid");
        setProperty("bitfieldTypeDigest",QVariant());setProperty("bitfieldParameterDigest",QVariant());
    }
}
void BitfieldPanel::showDecoded(){
    QScopedValueRollback<bool> guard(filling,true);
    fields->setRowCount(int(decoded.fields.size()));
    for(int row=0;row<fields->rowCount();++row){
        const auto& d=decoded.fields[std::size_t(row)];const auto& f=d.field;
        const QStringList values{txt(f.name),QString("[%1:%2]").arg(f.msb).arg(f.lsb),QString("[%1:%2]").arg(qlonglong(f.decl_left)).arg(qlonglong(f.decl_right)),
            txt(f.type)+(f.is_signed?" · signed":" · unsigned"),value(d.analysis,event_values::Operand::expected),
            value(d.analysis,event_values::Operand::actual),value(d.analysis,event_values::Operand::mask),summary(d.analysis.counts)};
        for(int col=0;col<values.size();++col){
            auto* item=new QTableWidgetItem(values[col]);item->setToolTip(values[col]);
            item->setData(Qt::UserRole,int(f.msb));item->setData(Qt::UserRole+1,int(f.lsb));
            item->setData(Qt::AccessibleTextRole,values.join(" · "));
            fields->setItem(row,col,item);
        }
    }
    fields->clearSelection();
}
void BitfieldPanel::selectField(int row,bool jump){
    if(row<0||row>=int(decoded.fields.size())){selectedValue->setText("未选择位域");if(highlight)highlight({},false);return;}
    const auto& d=decoded.fields[std::size_t(row)];
    const auto& f=d.field;
    selectedValue->setText(QString("%1 · %2十进制 · 期望 %3 · 实际 %4（未应用比较掩码）")
        .arg(txt(f.name),f.is_signed?"有符号":"无符号",numeric(d,event_values::Operand::expected),numeric(d,event_values::Operand::actual)));
    if(highlight)highlight(Range{f.msb,f.lsb,txt(f.name)},jump);
    fields->setProperty("selectedField",txt(f.name));
}
void BitfieldPanel::selectBit(unsigned position){
    if(filling||decoded.state!=State::ready)return;
    for(int row=0;row<int(decoded.fields.size());++row){
        const auto& f=decoded.fields[std::size_t(row)].field;
        if(position>=f.lsb&&position<=f.msb){
            QScopedValueRollback<bool> guard(filling,true);
            fields->setCurrentCell(row,0);fields->selectRow(row);
            fields->scrollToItem(fields->item(row,0),QAbstractItemView::PositionAtCenter);
            selectField(row,false);return;
        }
    }
}
}
