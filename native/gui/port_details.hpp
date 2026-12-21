#pragma once
#include <QtWidgets>
#include <array>

namespace svut::desktop {
inline QLabel* studioLabel(const QString& id,const QString& value={}) {
    auto l=new QLabel(value);
    l->setObjectName(id);
    l->setTextFormat(Qt::PlainText);
    return l;
}

class PortDetails final : public QWidget {
    QLabel *title,*name,*declaration,*basisBadge,*rtlPath;
    QWidget *fields,*rtlRow,*labelRow;
    std::array<QLabel*,4> values{};
public:
    QPushButton *viewRtl,*editPurpose;
    PortDetails() {
        setObjectName("portDetails");
        auto box=new QVBoxLayout(this);
        box->setContentsMargins(0,0,0,0);
        box->setSpacing(0);
        labelRow=new QWidget;
        auto top=new QHBoxLayout(labelRow); top->setContentsMargins(0,0,0,0); top->setSpacing(10);
        title=studioLabel("cardTitle","端口详情");
        top->addWidget(title);
        basisBadge=studioLabel("portPurposeBadge");
        top->addWidget(basisBadge);
        top->addStretch();
        editPurpose=new QPushButton("修改用途标注");
        editPurpose->setObjectName("studioLink");
        top->addWidget(editPurpose);
        box->addWidget(labelRow);
        box->addSpacing(10);
        name=studioLabel("portDetailName");
        name->setWordWrap(true);
        name->setTextInteractionFlags(Qt::TextSelectableByMouse);
        box->addWidget(name);
        fields=new QWidget;
        auto form=new QVBoxLayout(fields); form->setSpacing(0); form->setContentsMargins(0,13,0,14);
        const QStringList names{"方向","位宽","用途","来源"};
        for(int i=0;i<4;++i){
            auto row=new QFrame;
            if(i<3) row->setObjectName("studioPropertyRow");
            auto line=new QHBoxLayout(row); line->setContentsMargins(0,0,0,0);
            row->setFixedHeight(45);
            line->addWidget(studioLabel("studioMuted",names.at(i)));
            line->addStretch(1);
            values[i]=studioLabel(i==2?"portPurposeBadge":"portValue");
            line->addWidget(values[i]);
            form->addWidget(row);
        }
        form->addWidget(studioLabel("portDeclarationLabel","原始声明"));
        box->addWidget(fields);
        declaration=studioLabel("portDeclaration");
        declaration->setTextInteractionFlags(Qt::TextSelectableByMouse);
        declaration->setWordWrap(true);
        declaration->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        box->addWidget(declaration);
        rtlRow=new QWidget;
        auto rtl=new QHBoxLayout(rtlRow); rtl->setContentsMargins(0,7,0,10); rtl->setSpacing(7);
        rtl->addWidget(studioLabel("studioMuted","源文件"));
        rtlPath=studioLabel("studioMuted");
        rtlPath->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        rtl->addWidget(rtlPath,1);
        viewRtl=new QPushButton("查看 RTL");
        viewRtl->setObjectName("studioLink");
        rtl->addWidget(viewRtl);
        box->addWidget(rtlRow);
        box->addStretch();
    }
    void setPort(QString pin,const QStringList& value,const QString& decl,const QString& source,bool narrow,bool editable) {
        const bool hasPort=!pin.isEmpty();
        title->setText("端口详情");
        name->setText(hasPort?pin:QString("请选择一个端口"));
        name->setVisible(!narrow || !hasPort);
        fields->setVisible(hasPort && !narrow);
        basisBadge->setVisible(narrow && hasPort);
        basisBadge->setText(value.value(3));
        for(int i=0;i<4;++i) values[i]->setText(value.value(i)+(i==1 && value.value(i).toInt()>0?" bit":""));
        declaration->setVisible(hasPort); declaration->setText(decl);
        rtlPath->setVisible(hasPort);
        rtlPath->setToolTip(source);
        rtlPath->setText(source);
        viewRtl->setEnabled(hasPort);
        editPurpose->setVisible(editable);
        if (declaration->property("narrowDeclaration").toBool()!=narrow) {
            declaration->setProperty("narrowDeclaration",narrow);
            declaration->style()->unpolish(declaration);
            declaration->style()->polish(declaration);
        }
    }
};
}
