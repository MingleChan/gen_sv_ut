#include "gui/ai_assist_panel.hpp"
#include <QtWidgets>

namespace svut::desktop {
AiAssistPanel::AiAssistPanel(QWidget* parent):QWidget(parent),localTabs(new QTabWidget(this)){
    setObjectName("aiAssistPanel");
    setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
    auto* layout=new QVBoxLayout(this);
    layout->setContentsMargins(6,6,6,6);
    auto* header=new QHBoxLayout;
    auto* label=new QLabel("本地诊断、规格草稿与覆盖建议");
    label->setStyleSheet("font-weight:600");
    header->addWidget(label,1);
    auto* close=new QPushButton("收起");
    header->addWidget(close);
    connect(close,&QPushButton::clicked,this,&QWidget::hide);
    layout->addLayout(header);
    localTabs->setObjectName("aiAssistTabs");
    localTabs->setDocumentMode(true);
    layout->addWidget(localTabs);
}
}
