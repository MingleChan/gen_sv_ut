#pragma once
#include <QtWidgets>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>

namespace svut::desktop {
// A creation-only adapter. Canonical CLI validates signal direction, widths,
// stable identity and duplicate bindings before any source file is written.
class ElasticForm final : public QWidget {
    QComboBox* mode;
    QWidget* fields;
    QMap<QString,QLineEdit*> pins;
    QMap<QString,QLabel*> pinLabels;
    QMap<QString,QSpinBox*> limits;
    QLabel* note;
    QLabel *idReuseLabel=nullptr, *idDepthLabel=nullptr;
    QCheckBox* idWitness;
    QComboBox* idReuse;
    QSpinBox* idDepth;
    QStringList witnessRoles{"request_epoch","request_seq","response_epoch","response_seq"};
    QStringList killRoles{"kill","kill_epoch","kill_seq"};
    QStringList idRoles{"request_id","response_id"};
    QStringList required{"request_valid","request_ready","response_valid","response_ready","request_payload","response_payload"};
public:
    explicit ElasticForm(QWidget* parent=nullptr):QWidget(parent){
        auto* outer=new QVBoxLayout(this);outer->setContentsMargins(0,0,0,0);
        mode=new QComboBox;mode->setObjectName("newProjectProtocolMode");
        mode->addItem("固定延迟","fixed_latency");mode->addItem("弹性握手 · 无标签有序","ordered_untagged");
        mode->addItem("弹性握手 · 带标签有序","ordered_tagged");
        mode->addItem("弹性握手 · 多 ID 同 ID 保序","id_ordered");outer->addWidget(mode);
        fields=new QWidget;auto* fieldGrid=new QGridLayout(fields);
        fieldGrid->setContentsMargins(2,2,2,2);fieldGrid->setColumnStretch(1,1);
        int rowIdx=0;
        auto add=[&](const QString& key,const QString& title,const QString& example){
            auto* lbl=new QLabel(title,fields);
            auto* e=new QLineEdit(fields);e->setObjectName("p08_"+key);e->setPlaceholderText(example);
            pins[key]=e;pinLabels[key]=lbl;
            fieldGrid->addWidget(lbl,rowIdx,0);fieldGrid->addWidget(e,rowIdx,1);++rowIdx;
        };
        add("request_valid","请求 valid · 输入","req_valid");
        add("request_ready","请求 ready · 输出","req_ready");
        add("response_valid","响应 valid · 输出","rsp_valid");
        add("response_ready","响应 ready · 输入","rsp_ready");
        add("request_payload","请求数据 · 输入","req_data, …");
        add("response_payload","响应数据 · 输出","rsp_data, …");
        add("flush","冲刷（可选）· 输入","flush");
        add("request_id","请求 ID · 输入","req_id");
        add("response_id","响应 ID · 输出","rsp_id");
        pins["request_id"]->setObjectName("p06_request_id");
        pins["response_id"]->setObjectName("p06_response_id");
        idReuseLabel=new QLabel("ID 重用",fields);
        idReuse=new QComboBox(fields);idReuse->setObjectName("p06_reuse");
        idReuse->addItem("允许在途同 ID（按序）","ordered_reuse");
        idReuse->addItem("单笔独占 ID","exclusive");
        fieldGrid->addWidget(idReuseLabel,rowIdx,0);fieldGrid->addWidget(idReuse,rowIdx,1);++rowIdx;
        idDepthLabel=new QLabel("同 ID 最大在途",fields);
        idDepth=new QSpinBox(fields);idDepth->setObjectName("p06_same_id_depth");
        idDepth->setRange(1,4096);idDepth->setValue(2);idDepth->setSuffix(" 笔");
        fieldGrid->addWidget(idDepthLabel,rowIdx,0);fieldGrid->addWidget(idDepth,rowIdx,1);++rowIdx;
        idWitness=new QCheckBox("绑定真实代次/序号（四个端口必须完整）",fields);
        idWitness->setObjectName("p06_witness");
        // The checkbox hit target is its indicator/label, not an empty
        // stretched form row. Keep that actual target compact.
        idWitness->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Preferred);
        fieldGrid->addWidget(idWitness,rowIdx,0,1,2,Qt::AlignLeft);++rowIdx;
        add("request_epoch","请求代次 · 输入","req_epoch");
        add("request_seq","请求序号 · 输入","req_seq");
        add("response_epoch","返回代次 · 输出","rsp_epoch");
        add("response_seq","返回序号 · 输出","rsp_seq");
        add("kill","撤销指示（可选）· 输入","kill");
        add("kill_epoch","撤销代次 · 输入","kill_epoch");
        add("kill_seq","撤销序号 · 输入","kill_seq");
        auto limit=[&](const QString& key,const QString& title,int lo,int hi,int value){
            auto* lbl=new QLabel(title,fields);
            auto* spin=new QSpinBox(fields);spin->setObjectName("p08_"+key);
            spin->setRange(lo,hi);spin->setValue(value);spin->setSuffix(" 拍");
            if(key=="capacity")spin->setSuffix(" 笔");
            limits[key]=spin;fieldGrid->addWidget(lbl,rowIdx,0);fieldGrid->addWidget(spin,rowIdx,1);++rowIdx;
        };
        limit("capacity","最多在途",1,4096,64);
        limit("wait_ready","等待请求 ready",0,1000000,128);
        limit("wait_available","接受到响应可用",0,1000000,256);
        limit("wait_consume","响应可用到消费",0,1000000,128);
        note=new QLabel(fields);note->setObjectName("p08_identity_note");
        note->setTextFormat(Qt::PlainText);note->setWordWrap(true);
        fieldGrid->addWidget(note,rowIdx,0,1,2);++rowIdx;
        auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);
        scroll->setWidget(fields);scroll->setMinimumHeight(245);scroll->setMaximumHeight(320);
        outer->addWidget(scroll);
        auto refresh=[=,this] {
            const bool active=enabled(),ids=isIdOrdered(),hasWitness=usesWitness();
            scroll->setVisible(active);
            auto visible=[&](const QStringList& roles,bool show){for(const auto& key:roles){
                pins[key]->setVisible(show);pinLabels[key]->setVisible(show);
            }};
            visible(witnessRoles,hasWitness);visible(killRoles,isTagged());visible(idRoles,ids);
            idReuse->setVisible(ids);idReuseLabel->setVisible(ids);
            idDepth->setVisible(ids);idDepthLabel->setVisible(ids);
            idWitness->setVisible(ids);
            idDepth->setMaximum(limits["capacity"]->value());
            const bool exclusive=idReuse->currentData().toString()=="exclusive";
            if(exclusive)idDepth->setValue(1);
            idDepth->setEnabled(!exclusive);
            if(ids)note->setText(hasWitness?
                "不同 ID 可乱序；同 ID 只匹配实际队首，四个物理代次/序号必须完全一致。超时包含边界。":
                "不同 ID 可乱序，同 ID 按序比较；相同载荷或复用旧返回不能证明唯一身份。超时包含边界。");
            else note->setText(isTagged()?"使用 DUT 实际回传的代次与序号；超时包含边界。":"只校验有序数量、数据及真实握手；相同载荷不能证明唯一身份。超时包含边界。");
        };
        QObject::connect(mode,&QComboBox::currentIndexChanged,this,[=]{refresh();});
        QObject::connect(idWitness,&QCheckBox::toggled,this,[=]{refresh();});
        QObject::connect(idReuse,&QComboBox::currentIndexChanged,this,[=]{refresh();});
        QObject::connect(limits["capacity"],&QSpinBox::valueChanged,this,[=]{refresh();});
        refresh();
    }
    void canonical(bool active){
        if(!active)mode->setCurrentIndex(0);
        mode->setEnabled(active);
    }
    bool enabled() const {return mode->currentIndex()!=0;}
    bool isTagged() const {return mode->currentData().toString()=="ordered_tagged";}
    bool isIdOrdered() const {return mode->currentData().toString()=="id_ordered";}
    bool usesWitness() const {return isTagged()||(isIdOrdered()&&idWitness->isChecked());}
    QStringList summary() const {
        if(!enabled())return {};
        QStringList lines{mode->currentText()};
        const auto values=declaration();
        // Short projection of non-default bindings and limits; the full
        // protocol remains editable on expansion. Preserve identity caveats.
        if(!values.value("request_valid").toString().isEmpty()||!values.value("response_valid").toString().isEmpty())
            lines<<QString("请求 / 响应 valid：%1 / %2").arg(values.value("request_valid").toString(),values.value("response_valid").toString());
        const std::pair<const char*,int> defaults[]={{"capacity",64},{"wait_ready",128},{"wait_available",256},{"wait_consume",128}};
        for(const auto& [key,baseline]:defaults)if(values.value(key).toInt()!=baseline)
            lines<<QString("%1=%2").arg(QString::fromLatin1(key)).arg(values.value(key).toInt());
        if(isIdOrdered())lines<<QString("同 ID 深度 %1，%2").arg(idDepth->value()).arg(idReuse->currentText());
        lines<<note->text();
        if(const auto missing=problem();!missing.isEmpty())lines<<missing;
        return lines;
    }
    QString problem() const {
        if(!enabled())return {};
        for(auto& key:required)if(pins[key]->text().trimmed().isEmpty())
            return "弹性握手需绑定："+key;
        if(isIdOrdered()){
            for(const auto& key:idRoles)if(pins[key]->text().trimmed().isEmpty())return "多 ID 模式需绑定："+key;
        }
        if(usesWitness()){
            for(const auto& key:witnessRoles)
                if(pins[key]->text().trimmed().isEmpty())return "实际代次/序号需完整绑定："+key;
        }
        if(isTagged()){
            const bool kill=!pins["kill"]->text().trimmed().isEmpty();
            if(kill!=( !pins["kill_epoch"]->text().trimmed().isEmpty()) ||
               kill!=( !pins["kill_seq"]->text().trimmed().isEmpty()))
                return "撤销信号和两个撤销标签必须同时绑定。";
        }
        return {};
    }
    QJsonObject declaration() const {
        QJsonObject out;out["mode"]=mode->currentData().toString();
        for(auto it=pins.constBegin();it!=pins.constEnd();++it){
            const auto key=it.key();
            if((!usesWitness()&&witnessRoles.contains(key))||(!isTagged()&&killRoles.contains(key))||
               (!isIdOrdered()&&idRoles.contains(key)))continue;
            const auto value=it.value()->text().trimmed();
            if(value.isEmpty()){
                // Explicit witness opt-in must never silently become an
                // ID-only declaration even if a caller bypasses problem().
                if(isIdOrdered()&&usesWitness()&&witnessRoles.contains(key))out[key]=QString{};
                continue;
            }
            if(key=="request_payload"||key=="response_payload"){
                QJsonArray list;
                for(const auto& port:value.split(QRegularExpression(QString::fromUtf8(R"([,，\s]+)")),Qt::SkipEmptyParts))list.append(port);
                out[key]=list;
            }else out[key]=value;
        }
        for(auto it=limits.constBegin();it!=limits.constEnd();++it)out[it.key()]=it.value()->value();
        if(isIdOrdered()){
            out["same_id_depth"]=idDepth->value();out["reuse"]=idReuse->currentData().toString();
        }
        return out;
    }
};
}
