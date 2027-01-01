#pragma once
#include <QtWidgets>

namespace svut::desktop {

// Keep the draft local until Apply. Reordering moves the whole row, including
// the protocol selector and optional byte enables.
class ProtocolPlan final : public QDialog {
    QTableWidget *interfaces,*steps;
    QCheckBox* planOnly;
    QStringList types;
    const QStringList operations={"send","stall","flush","cancel","program","read","write",
                                  "wait","reset","fill","drain","exercise","parallel"};
    const QStringList labels={"发送一笔","反压后接收","在途冲刷","在途复位","写配置并读回","APB 读","APB 写",
                              "等待","复位","填满 FIFO","排空 FIFO","运行接口","运行全部接口"};
    const QStringList fields={"op","index","value","cycles","address","lanes"};
    const QStringList ports={"type","prefix","suffix"};

    QJsonArray values(QTableWidget* table) const {
        const auto& keys=table==interfaces?ports:fields;
        QJsonArray result;
        for(int row=0;row<table->rowCount();++row){
            auto* choice=qobject_cast<QComboBox*>(table->cellWidget(row,0));
            QJsonObject item{{keys[0],choice->currentData().toString()}};
            for(int col=1;col<keys.size();++col){
                auto text=table->item(row,col)->text().trimmed();
                if(!text.isEmpty())item[keys[col]]=text;
            }
            result.append(item);
        }
        return result;
    }
    void append(QTableWidget* table,const QJsonObject& row){
        const auto& keys=table==interfaces?ports:fields;
        const auto& choices=table==interfaces?types:operations;
        int n=table->rowCount();
        table->insertRow(n);
        auto* box=new QComboBox;
        for(int k=0;k<choices.size();++k)
            box->addItem(table==interfaces?choices[k]:labels[k],choices[k]);
        if(row.contains(keys[0]))box->setCurrentIndex(box->findData(row[keys[0]].toString()));
        table->setCellWidget(n,0,box);
        for(int k=1;k<keys.size();++k){
            QString text=row[keys[k]].toVariant().toString();
            if(table==steps&&k==1&&text.isEmpty())text="0";
            table->setItem(n,k,new QTableWidgetItem(text));
        }
        table->setVerticalHeaderItem(n,new QTableWidgetItem(QString::number(n)));
        table->selectRow(n);
    }
    void populate(QTableWidget* table,const QJsonArray& rows){
        table->setRowCount(0);
        for(auto row:rows)append(table,row.toObject());
    }
    QTableWidget* grid(QVBoxLayout* layout,const QString& name,const QStringList& headers){
        auto* table=new QTableWidget(0,headers.size());
        table->setObjectName(name);
        table->setHorizontalHeaderLabels(headers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
        table->setAlternatingRowColors(true);
        auto* line=new QHBoxLayout;
        line->addWidget(new QLabel(name=="interfaces"?"接口实例（共用时钟和复位）":"按行执行的事务"));
        line->addStretch();
        auto button=[&](const QString& caption,const QString& id,auto slot){
            auto* b=new QPushButton(caption);
            b->setObjectName(id+name);b->setAutoDefault(false);line->addWidget(b);
            connect(b,&QPushButton::clicked,this,slot);
        };
        button("添加","add",[this,table]{append(table,{});});
        button("删除","remove",[this,table]{
            auto rows=values(table);
            if(table->currentRow()<0)return;
            if(table==interfaces){
                auto removed=table->currentRow();
                for(int i=0;i<steps->rowCount();++i){
                    auto* cell=steps->item(i,1);
                    bool valid=false;
                    int id=cell->text().toInt(&valid,0);
                    if(!valid)continue;
                    if(id==removed){
                        steps->selectRow(i);
                        QMessageBox::information(this,"事务仍在使用此接口",
                            QString("请先修改或移除第 %1 行事务，再删除接口。").arg(i+1));
                        return;
                    }
                }
                for(int i=0;i<steps->rowCount();++i){
                    auto* cell=steps->item(i,1);
                    int id=cell->text().toInt(nullptr,0);
                    if(id>removed)cell->setText(QString::number(id-1));
                }
            }
            rows.removeAt(table->currentRow());
            populate(table,rows);
        });
        if(name=="steps")for(int offset:{-1,1})
            button(offset<0?"上移":"下移",offset<0?"up":"down",[this,table,offset]{
                int index=table->currentRow(),dest=index+offset;
                if(index<0||dest<0||dest>=table->rowCount())return;
                auto rows=values(table);
                auto value=rows.takeAt(index);
                rows.insert(dest,value);
                populate(table,rows);table->selectRow(dest);
            });
        layout->addLayout(line);
        layout->addWidget(table,name=="interfaces"?1:2);
        return table;
    }
public:
    ProtocolPlan(QWidget* parent,const QStringList& catalog,const QJsonArray& parts,
                 const QJsonArray& transactions,bool only):QDialog(parent),types(catalog){
        setObjectName("protocolPlan");
        setWindowTitle("接口组合与事务编排");
        resize(840,590);
        auto* layout=new QVBoxLayout(this);
        auto* hint=new QLabel("留空接口表可使用当前模板。组合时用前后缀区分实例，如 a_s_data 和 s_data_b。应用后可改绑端口。");
        hint->setWordWrap(true);layout->addWidget(hint);
        interfaces=grid(layout,"interfaces",{"接口模板","信号前缀","信号后缀"});
        steps=grid(layout,"steps",{"动作","接口序号","数据","拍数","地址","字节选通"});
        auto* help=new QLabel("接口从 0 编号。数值可用十进制或 0x 十六进制。配置动作访问起始地址，APB 读写使用行内地址。空选通表示全写。");
        help->setWordWrap(true);layout->addWidget(help);
        planOnly=new QCheckBox("仅运行表中事务（默认随后执行完整回归）");
        planOnly->setObjectName("planOnly");planOnly->setChecked(only);
        layout->addWidget(planOnly);
        populate(interfaces,parts);
        populate(steps,transactions);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Ok)->setText("应用并核对绑定");
        buttons->button(QDialogButtonBox::Ok)->setObjectName("applyPlan");
        buttons->button(QDialogButtonBox::Cancel)->setText("取消");
        connect(buttons,&QDialogButtonBox::accepted,this,&QDialog::accept);
        connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
        layout->addWidget(buttons);
    }
    QJsonArray components() const {return values(interfaces);}
    QJsonArray transactions() const {return values(steps);}
    bool only() const {return planOnly->isChecked();}
};
}
