#pragma once
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>
#include <QWidget>

namespace svut::desktop {
// Local tool selection, not an authorization, installed dependency or verdict.
// Rechecking uses the actual isolated backend command; never edits global PATH.
class IcarusToolsPane final : public QWidget {
public:
    QLineEdit *compiler=nullptr,*runtime=nullptr;
    QPushButton* recheck=nullptr;
    explicit IcarusToolsPane(const QString& prefix,QWidget* parent=nullptr):QWidget(parent){
        setObjectName(prefix+"ToolsPane");
        auto* box=new QVBoxLayout(this);box->setContentsMargins(0,0,0,0);box->setSpacing(4);
        auto* title=new QLabel("开源工具路径 · 只核对当前选择，不安装或切换后端");
        title->setWordWrap(true);box->addWidget(title);
        auto row=[&](const QString& name,const QString& id,const QString& initial){
            auto* h=new QHBoxLayout;auto* label=new QLabel(name);
            auto* edit=new QLineEdit(initial);edit->setObjectName(prefix+id);
            edit->setAccessibleName(name+" 可执行文件路径");label->setBuddy(edit);
            auto* browse=new QPushButton("选择文件");browse->setObjectName(prefix+id+"Browse");
            browse->setAutoDefault(false);
            connect(browse,&QPushButton::clicked,this,[this,edit]{
                const auto path=QFileDialog::getOpenFileName(this,"选择本机工具可执行文件",edit->text());
                if(!path.isEmpty())edit->setText(path);
            });
            h->addWidget(label);h->addWidget(edit,1);h->addWidget(browse);box->addLayout(h);return edit;
        };
        compiler=row("Icarus 编译器","Compiler","iverilog");
        runtime=row("vvp 运行器","Runtime","vvp");
        recheck=new QPushButton("重新核对工具");recheck->setObjectName(prefix+"RecheckTools");recheck->setAutoDefault(false);
        box->addWidget(recheck,0,Qt::AlignLeft);
    }
    QStringList arguments()const {return {"--iverilog",compiler->text().trimmed(),"--vvp",runtime->text().trimmed(),"--require","L1"};}
};
}
