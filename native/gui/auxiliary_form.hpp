#pragma once
#include <QtWidgets>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
namespace svut::desktop {
// Explicit review before canonical create. Copies the reviewed bytes into
// a temporary config at submit, never executes a command from the document.
class AuxiliaryForm final : public QWidget {
    QToolButton* toggle;
    QWidget* details;
    QLineEdit *csr,*responders,*burst;
    QPlainTextEdit* preview;
    QByteArray reviewed_csr,reviewed_responders,reviewed_burst;
    QString error;
    static QByteArray bytes(const QString& path){
        if(path.isEmpty())return {};
        QFileInfo info(path);QFile file(path);
        if(!info.isAbsolute()||!info.isFile()||info.size()>16*1024*1024||!file.open(QIODevice::ReadOnly))return {};
        auto b=file.readAll();
        return file.error()==QFile::NoError&&b.size()<=16*1024*1024?b:QByteArray{};
    }
    void review(){
        reviewed_csr.clear();reviewed_responders.clear();reviewed_burst.clear();error.clear();QStringList views,raw;
        auto read=[&](QLineEdit* path,const QString& schema,QByteArray& selected,const QString& title){
            if(path->text().trimmed().isEmpty())return;
            auto b=bytes(path->text().trimmed());QJsonParseError e;auto doc=QJsonDocument::fromJson(b,&e);
            if(b.isEmpty()||e.error!=QJsonParseError::NoError||!doc.isObject()||doc.object().value("schema").toString()!=schema){
                error=title+"：请选择可读、匹配版本的 JSON 配置。";return;
            }
            selected=b;const auto obj=doc.object();
            if(schema=="svut.csr.v1"){
                views<<QString("控制面：%1 | %2 个寄存器 / %3 个阶段 / %4 个模型").arg(obj.value("protocol").toString()).arg(obj.value("registers").toArray().size()).arg(obj.value("phases").toArray().size()).arg(obj.value("models").toArray().size());
                if(obj.contains("behavior_template")){
                    const auto behavior=obj.value("behavior_template").toObject();
                    if(behavior.value("schema").toString()!="svut.csr.behavior.v1"||
                       !behavior.value("registers").isArray()||!behavior.value("illegal").isArray()||
                       !behavior.value("data").isArray()){
                        selected.clear();error="S11 寄存器行为模板：版本、寄存器、非法访问及数据声明不完整。";
                        return;
                    }
                    QStringList regs,illegal;
                    for(const auto& v:behavior.value("registers").toArray())
                        regs<<v.toString().left(64);
                    for(const auto& v:behavior.value("illegal").toArray()){
                        const auto row=v.toObject();
                        illegal<<QString("%1 %2 → %3").arg(row.value("op").toString().left(8),
                            row.value("address").toString().left(18),row.value("response").toString().left(8));
                    }
                    views<<QString("S11 寄存器行为模板（待统一 IR 校验）：%1").arg(regs.join("、"))
                         <<"将在既有 P09 阶段之后追加复位阶段，检查复位值、字节选通、W1C、读清零及保留位。"
                         <<"指定非法访问与预期响应："+illegal.join("；")
                         <<"实际生成、命令分母和数据联动由新建工程的统一 IR 校验；此处仅审阅原始字节，不执行。";
                }
            }else if(schema=="svut.axi_write_burst.v1"){
                if(obj.value("kind").toString()!="axi4_write_incr"||!obj.value("bursts").isArray()||
                   obj.value("bursts").toArray().isEmpty()||!obj.value("plan_seed").isString()){
                    selected.clear();error="AXI4 写突发模板：版本、INCR 子集、突发列表或原始 Seed 不完整。";return;
                }
                const auto bursts=obj.value("bursts").toArray();qint64 beats=0;QStringList rows;
                for(const auto& v:bursts){const auto item=v.toObject();const int count=item.value("beats").toInt();
                    if(count<1||count>256){selected.clear();error="AXI4 单次突发须为 1～256 拍。";return;}
                    beats+=count;
                    if(rows.size()<16)rows<<QString("ID %1 · 0x%2 · %3 拍 · AW/W/B 停顿 %4/%5/%6")
                        .arg(item.value("id_bits").toString().left(64),item.value("address_hex").toString().left(16))
                        .arg(count).arg(item.value("aw_gap").toInt()).arg(item.value("w_gap").toInt()).arg(item.value("b_stall").toInt());
                }
                views<<QString("S12 AXI4 写突发 INCR：%1 次 / %2 拍，原始 Seed %3，4 KiB 边界、LAST、WSTRB，按 ID 有序。")
                    .arg(bursts.size()).arg(beats).arg(obj.value("plan_seed").toString().left(128))
                    <<rows.join("\n")<<"仅写通道 / 对齐、全数据宽度 INCR；不代表完整 AXI 或读通道。引脚、地址和全部原始字节由统一 IR 校验。";
            }else{
                QStringList entries;for(const auto& v:obj.value("responders").toArray())entries<<v.toObject().value("name").toString()+" · "+v.toObject().value("kind").toString();
                views<<"外设响应器："+entries.join("；");
            }
            // Limit the visual projection, not the reviewed original bytes.
            raw<<QString::fromUtf8(doc.toJson(QJsonDocument::Indented).left(64*1024));
        };
        read(csr,"svut.csr.v1",reviewed_csr,"CSR");read(responders,"svut.responders.v1",reviewed_responders,"外设响应器");
        read(burst,"svut.axi_write_burst.v1",reviewed_burst,"AXI4 写突发");
        if(!error.isEmpty())views.prepend(error);
        views.append(raw);
        preview->setPlainText(views.isEmpty()?QString("可选：直接输入 JSON 文件路径，或选择文件。未设置时不改变普通生成流程。"):views.join("\n"));
    }
public:
    explicit AuxiliaryForm(QWidget* parent=nullptr):QWidget(parent){
        auto* outer=new QVBoxLayout(this);outer->setContentsMargins(0,0,0,0);
        toggle=new QToolButton;toggle->setObjectName("auxiliaryToggle");toggle->setText("高级验证配置 · CSR / 外设 / AXI 写突发");toggle->setCheckable(true);toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);toggle->setArrowType(Qt::RightArrow);
        outer->addWidget(toggle);
        details=new QWidget;auto* grid=new QGridLayout(details);grid->setContentsMargins(0,0,0,0);grid->setHorizontalSpacing(8);grid->setVerticalSpacing(6);
        int gridRow=0;
        auto addGridRow=[&](const QString& labelText,QWidget* w){
            if(labelText.isEmpty()){grid->addWidget(w,gridRow++,0,1,2);}
            else{auto* lbl=new QLabel(labelText,details);grid->addWidget(lbl,gridRow,0);grid->addWidget(w,gridRow,1);++gridRow;}
        };
        auto field=[&](const QString& title,const QString& name){
            auto* row=new QWidget;auto* lay=new QHBoxLayout(row);lay->setContentsMargins(0,0,0,0);
            auto* edit=new QLineEdit;edit->setObjectName(name);edit->setPlaceholderText("可选 · JSON 绝对路径");lay->addWidget(edit,1);
            auto* choose=new QPushButton("选择");lay->addWidget(choose);
            connect(choose,&QPushButton::clicked,this,[this,edit,title]{const auto p=QFileDialog::getOpenFileName(this,title,{}, "JSON (*.json)");if(!p.isEmpty())edit->setText(p);});
            addGridRow(title,row);return edit;
        };
        csr=field("CSR 控制面","auxiliaryCsrPath");responders=field("外设响应器","auxiliaryRespondersPath");
        burst=field("AXI4 写突发计划","auxiliaryBurstPath");
        auto* reload=new QPushButton("重新读取并审阅");reload->setObjectName("auxiliaryReview");addGridRow({},reload);
        preview=new QPlainTextEdit;preview->setObjectName("auxiliaryPreview");preview->setReadOnly(true);preview->setMaximumHeight(115);preview->setMinimumHeight(85);addGridRow("配置预览",preview);
        auto* note=new QLabel("S11 可在 CSR 声明中启用 behavior_template。配置将由统一 IR 严格校验；物理引脚不得与数据面或其他外设重复。AXI4 写突发计划须使用多 ID 无见证协议；不会执行 JSON 中的命令。");note->setWordWrap(true);addGridRow({},note);
        outer->addWidget(details);details->hide();
        connect(toggle,&QToolButton::toggled,this,[this](bool active){toggle->setArrowType(active?Qt::DownArrow:Qt::RightArrow);details->setVisible(active);});
        connect(csr,&QLineEdit::textChanged,this,[this]{review();});connect(responders,&QLineEdit::textChanged,this,[this]{review();});connect(burst,&QLineEdit::textChanged,this,[this]{review();});
        connect(reload,&QPushButton::clicked,this,[this]{review();});review();
    }
    void canonical(bool enabled){
        if(!enabled){csr->clear();responders->clear();burst->clear();toggle->setChecked(false);}
        toggle->setEnabled(enabled);
    }
    QStringList summary() const {
        // Do not re-read user files merely because a disclosure was opened
        // or closed; submit still rechecks their exact reviewed bytes.
        QStringList fields;
        const std::pair<const char*,QLineEdit*> paths[]={{"CSR",csr},{"外设",responders},{"AXI4 写突发",burst}};
        for(const auto& [label,edit]:paths)if(!edit->text().trimmed().isEmpty())
            fields<<QString("%1：%2").arg(QString::fromUtf8(label),QDir::toNativeSeparators(edit->text().trimmed()));
        if(!error.isEmpty())fields<<error;
        return fields;
    }
    QString problem(bool elastic,bool idOrdered=false,bool witness=false) const {
        if(!error.isEmpty())return error;
        if(!reviewed_csr.isEmpty()&&!elastic)return "CSR 需要启用并完整配置主数据面弹性握手协议。";
        if(bytes(csr->text().trimmed())!=reviewed_csr||bytes(responders->text().trimmed())!=reviewed_responders||bytes(burst->text().trimmed())!=reviewed_burst)
            return "配置文件已变化，请重新读取并审阅。";
        if(!reviewed_burst.isEmpty()&&(!idOrdered||witness))return "AXI4 写突发需使用多 ID 有序（无四线身份见证）协议。";
        return {};
    }
    QByteArray csrBytes()const{return reviewed_csr;}
    QByteArray respondersBytes()const{return reviewed_responders;}
    QByteArray burstBytes()const{return reviewed_burst;}
};
}
