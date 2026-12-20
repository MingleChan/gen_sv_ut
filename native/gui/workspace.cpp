#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/quick_values.hpp"
#include "gui/studio.hpp"
#include <QtWidgets>
#include <algorithm>

namespace svut::desktop {
namespace {
bool darkTheme(int theme) {
    return theme==1 || (theme==2 && qApp->palette().color(QPalette::Window).lightness()<128);
}
}
void Window::appearance() {
    themeButton->setText(theme==0?"◐    浅色主题":theme==1?"◑    深色主题":"◯    跟随系统");
    themeButton->setToolTip("点击切换浅色、深色和系统主题");
    styleStudio(this,nav,darkTheme(theme),fontSize);
    updateVersion();
    updateLayout();
}
void Window::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
    updateLayout();
}
void Window::updateLayout() {
    const bool small=width()<1050;
    const bool shortScreen=height()<610;
    path->setVisible(!shortScreen);
    pageLayout->setContentsMargins(shortScreen?QMargins(14,5,14,6):QMargins(20,16,20,15));
    pageLayout->setSpacing(shortScreen?4:10);
    timing->setMinimumHeight(shortScreen?166:185);
    sidebar->setFixedWidth(width()<1250?168:192);
    sidebar->setVisible(!collapsed);
    for(auto w:sidebar->findChildren<QWidget*>())
        if(w->property("fileLink").toBool() || w->property("fileHeading").toBool())
            w->setVisible(height()>735 && fontSize<17);
    inspector->setFixedWidth(width()<1250?242:282);
    // A changing selection must not relayout the whole window on every keystroke.
    objectNameLabel->setFixedWidth(inspector->contentsRect().marginsRemoved(inspector->layout()->contentsMargins()).width());
    inspector->setVisible(!hideInfo && (!small || collapsed));
    if(auto b=findChild<QPushButton*>("toggleInfo")) b->setEnabled(!small || collapsed);
}
void Window::updateVersion() {
    const bool dark=darkTheme(theme);
    if (stale) {
        version->setStyleSheet(dark?"color:#ff999f":"color:#ac2939");
        version->setText("●  磁盘有变化");
        version->setToolTip("先复制当前配置，再按 F5 核对磁盘版本。未保存的内容仍在窗口中。");
        return;
    }
    version->setStyleSheet(!history->isClean() || document.value("gui")["draft"].toBool()?
        (dark?"color:#ffca74":"color:#b55a0b"):(dark?"color:#68d8b8":"color:#087459"));
    version->setText(root.isEmpty()?"":!history->isClean()?"●  未保存":
        document.value("gui")["draft"].toBool()?"●  草稿待回写":"✓  已同步");
    version->setToolTip("仿真使用磁盘上的 SV，保存草稿不会更新 SV");
}
void Window::followSelection() {
    auto idx=table->currentIndex();
    const int page=currentPage();
    if (page==Overview) return preview->click();
    if (page==Issues) return reload->click();
    if (page==Regression) return findChild<QPushButton*>("simulate")->click();
    const auto target=idx.siblingAtColumn(page==Cases?1:0).data().toString();
    selectPage(page==Instructions?Cases:page==Cases?Instructions:page==Ports?Stimulus:Ports);
    if (page==Parameters) return;
    auto m=table->model();
    for (int r=0;r<m->rowCount();++r) {
        auto match=m->index(r,page==Instructions?1:0);
        if (!target.isEmpty() && match.data().toString()==target) {
            table->selectRow(r);
            table->scrollTo(match);
            return;
        }
    }
    table->setCurrentIndex({});
    report("没有对应记录    "+target);
}
namespace {
QString asSampling(QString expr,const QSet<QString>& pins) {
    static const QRegularExpression member(R"(\bbeat\s*\.\s*([a-zA-Z_]\w*))");
    static const QRegularExpression literals(R"((?:\d[\d_]*)?'[sS]?[bBoOdDhH]\s*[0-9a-fA-FxXzZ?_]+|'[01xXzZ])");
    static const QRegularExpression token(R"([a-zA-Z_][\w$]*)");
    static const QRegularExpression forbidden(R"([."$;#@\\\x60]|//|/\*|::)");
    auto members=member.globalMatch(expr);
    while (members.hasNext()) {
        auto name=members.next().captured(1);
        if (!pins.contains(name) || name=="beat_valid") return {};
    }
    expr.replace(member,"\\1");
    auto check=expr;
    check.replace(literals," ");
    if (check.contains(forbidden)) return {};
    auto ids=token.globalMatch(check);
    while (ids.hasNext()) {
        const auto name=ids.next().captured();
        if (!pins.contains(name) && name!="inside") return {};
    }
    return expr;
}
}
void Window::sampleSelection() {
    if (currentPage()!=Ports || root.isEmpty() || busy) return;
    const auto names=portNames(document.value("dut").toObject(),true);
    const QSet<QString> inputs(names.begin(),names.end());
    QStringList selected;
    for (const auto& index:table->selectionModel()->selectedRows()) {
        const auto name=index.data().toString();
        if (!inputs.contains(name)) return report("请选择数据或控制输入，不含时钟和复位");
        selected<<name;
    }
    if (selected.isEmpty()) return report("请先选择输入信号");
    signalsMenu(false,selected);
}

void Window::signalsMenu(bool firstBeat,const QStringList& fromPorts) {
    if (root.isEmpty() || busy) return;
    QDialog dialog(this);
    dialog.setWindowTitle("条件编辑器");
    sizeForScreen(dialog,690,500);
    auto layout=new QVBoxLayout(&dialog);
    const auto dut=document.value("dut").toObject();
    auto target=new QComboBox;
    target->setObjectName("conditionTarget");
    target->addItem("全局输入采样条件");
    const QPersistentModelIndex current=currentPage()==Instructions?
        table->currentIndex().siblingAtColumn(3):QModelIndex{};
    if (current.isValid()) target->addItem("当前指令首拍条件");
    if (firstBeat && !current.isValid()) return report("请先选择要配置首拍条件的指令");
    layout->addWidget(target);
    const auto oldSample=sample->text();
    auto expr=new QLineEdit(oldSample);
    expr->setObjectName("expression");
    expr->setAccessibleName("条件表达式");
    layout->addWidget(expr);
    auto op=new QHBoxLayout;
    layout->addLayout(op);
    auto insert=[expr](const QString& text){expr->insert(text);expr->setFocus();};
    for (QString symbol:{"&&","||","!","(",")","==","===","!=","!=="}) {
        auto b=new QPushButton(QString(symbol).replace("&","&&"));
        b->setAutoDefault(false);
        op->addWidget(b);
        connect(b,&QPushButton::clicked,&dialog,[symbol,insert]{
            insert(symbol=="!" || symbol=="(" || symbol==")"?symbol:" "+symbol+" ");
        });
    }
    auto clear=new QPushButton("清空");
    clear->setObjectName("conditionClear");
    clear->setAutoDefault(false);
    op->addWidget(clear);
    connect(clear,&QPushButton::clicked,&dialog,[expr]{expr->clear();expr->setFocus();});
    auto search=new QLineEdit;
    search->setObjectName("conditionSearch");
    search->setPlaceholderText("筛选引脚，双击插入名称");
    layout->addWidget(search);
    auto pins=portNames(dut,false);
    if (dut["has_clk_port"].toBool()) pins.removeAll(dut["clk_name"].toString());
    if (dut["has_rst_port"].toBool()) pins.removeAll(dut["rst_name"].toString());
    const auto inputs=portNames(dut,true);
    auto ranked=[](QStringList names){
        static const QRegularExpression preferred("vld|valid|opcode|enable|ready|cmd",
                                                   QRegularExpression::CaseInsensitiveOption);
        std::stable_partition(names.begin(),names.end(),[](const QString& n){return n.contains(preferred);});
        return names;
    };
    auto list=new QListView;
    list->setObjectName("conditionPins");
    list->setAccessibleName("可用于条件的信号");
    auto model=new QStringListModel(ranked(fromPorts.isEmpty()?pins:fromPorts),list);
    auto proxy=new QSortFilterProxyModel(list);
    proxy->setSourceModel(model);
    proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    list->setModel(proxy);
    list->setUniformItemSizes(true);
    layout->addWidget(list,1);
    connect(search,&QLineEdit::textChanged,&dialog,[=](const QString& text){
        proxy->setFilterFixedString(text);
        list->setCurrentIndex(proxy->index(0,0));
    });
    connect(list,&QListView::activated,&dialog,[insert](QModelIndex i){insert(i.data().toString());});

    auto presets=new QHBoxLayout;
    layout->addLayout(presets);
    auto widthLabel=new QLabel;
    widthLabel->setMinimumWidth(54);
    widthLabel->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    presets->addWidget(widthLabel,1);
    QList<QPushButton*> presetButtons;
    auto preset=[&](const QString& label,const char* id,std::function<void()> apply){
        auto b=new QPushButton(label);
        b->setObjectName(id);
        b->setAutoDefault(false);
        b->setToolTip("插入到光标位置，可替换已选择的内容");
        presets->addWidget(b);
        presetButtons<<b;
        connect(b,&QPushButton::clicked,&dialog,std::move(apply));
    };
    auto chosen=[=](){return list->currentIndex().data().toString();};
    auto error=new QLabel;
    error->setObjectName("conditionError");
    error->setWordWrap(true);
    error->hide();
    auto writeValue=[&](const QString& value){
        const auto name=chosen();
        if (name.isEmpty()) return;
        const int width=signalWidth(dut,name);
        if (const auto literal=portValue(value,width)) {
            error->hide();
            insert(comparePort(name,width,*literal));
        } else {
            error->setText("数值超出信号位宽，或不是有效的单行表达式");
            error->show();
        }
    };
    preset("插入名称","conditionInsert",[&]{if (!chosen().isEmpty()) insert(chosen());});
    preset("= 0","conditionZero",[&]{writeValue("0");});
    preset("= 1","conditionOne",[&]{writeValue("1");});
    preset("全 1","conditionAllOnes",[&]{writeValue("'1");});
    preset("指定值…","conditionCustom",[&]{
        const auto name=chosen();
        if (name.isEmpty()) return;
        bool ok=false;
        const auto value=QInputDialog::getText(&dialog,"指定比较值",name+" · 十进制数或 SV 表达式",
                                              QLineEdit::Normal,{},&ok);
        if (ok) writeValue(value);
    });
    auto updateSelection=[&]{
        const auto name=chosen();
        const int width=signalWidth(dut,name);
        const auto tag=width?QString("%1  ·  %2 bit").arg(name).arg(width):name+"  ·  位宽未知";
        widthLabel->setText(name.isEmpty()?"请选择信号":widthLabel->fontMetrics().elidedText(tag,Qt::ElideMiddle,165));
        widthLabel->setToolTip(name.isEmpty()?QString():tag);
        for (auto b:presetButtons) b->setEnabled(!name.isEmpty());
    };
    connect(list->selectionModel(),&QItemSelectionModel::currentChanged,&dialog,updateSelection);

    auto merge=new QHBoxLayout;
    layout->addLayout(merge);
    auto group=new QComboBox;
    group->setObjectName("conditionGroup");
    group->addItems(fromPorts.isEmpty()?QStringList{"任一首拍成立","所有首拍成立"}:
                                        QStringList{"任一信号满足","全部信号满足"});
    auto method=new QComboBox;
    method->setObjectName("conditionMergeMode");
    method->addItems({"替换","与原条件相或","与原条件相与"});
    auto previewMerge=new QPushButton("合并首拍条件",&dialog);
    previewMerge->setObjectName("merge");
    previewMerge->setAutoDefault(false);
    merge->addWidget(group);
    merge->addWidget(method);
    auto combine=[&](QStringList parts){
        parts.removeDuplicates();
        if (parts.isEmpty()) return false;
        auto result=parts.size()==1?parts.first():"("+parts.join(group->currentIndex()?") && (":") || (")+")";
        if (method->currentIndex() && !oldSample.trimmed().isEmpty() && result!=oldSample.trimmed())
            result="("+oldSample.trimmed()+(method->currentIndex()==1?") || (":") && (")+result+")";
        expr->setText(result);
        error->hide();
        return true;
    };
    int lastGroupPreset=-1;
    if (fromPorts.isEmpty()) {
        merge->addWidget(previewMerge);
    } else {
        previewMerge->hide();
        auto setGroup=[&](int n){
            lastGroupPreset=n;
            QStringList parts;
            for (const auto& pin:fromPorts) {
                const int width=signalWidth(dut,pin);
                parts<<comparePort(pin,width,*portValue(QString::number(n),width));
            }
            combine(parts);
        };
        for (const int n:{0,1}) {
            auto b=new QPushButton(QString("全部置 %1").arg(n));
            b->setObjectName(n?"samplingGroupOne":"samplingGroupZero");
            b->setAutoDefault(false);
            merge->addWidget(b);
            connect(b,&QPushButton::clicked,&dialog,[setGroup,n]{setGroup(n);});
        }
        connect(group,&QComboBox::currentIndexChanged,&dialog,[&,setGroup]{if (lastGroupPreset>=0) setGroup(lastGroupPreset);});
        connect(method,&QComboBox::currentIndexChanged,&dialog,[&,setGroup]{if (lastGroupPreset>=0) setGroup(lastGroupPreset);});
        connect(expr,&QLineEdit::textEdited,&dialog,[&lastGroupPreset]{lastGroupPreset=-1;});
    }
    QStringList drafts{oldSample,current.data().toString()};
    int previous=0;
    connect(target,&QComboBox::currentIndexChanged,&dialog,[&](int i){
        drafts[previous]=expr->text();
        previous=i;
        model->setStringList(ranked(i?inputs:(fromPorts.isEmpty()?pins:fromPorts)));
        list->setCurrentIndex(proxy->index(0,0));
        expr->setText(drafts.at(i));
        expr->selectAll();
        for (auto w:{static_cast<QWidget*>(group),static_cast<QWidget*>(method),static_cast<QWidget*>(previewMerge)})
            w->setVisible(!i);
        error->hide();
    });
    connect(previewMerge,&QPushButton::clicked,&dialog,[&]{
        const QSet<QString> known(inputs.begin(),inputs.end());
        QStringList parts;
        const auto selected=table->selectionModel()->selectedRows();
        if (selected.isEmpty()) {
            error->setText("请先选择要合并的指令");
            error->show();
            return;
        }
        for (const auto& row:selected) {
            const auto cond=row.siblingAtColumn(3).data().toString().trimmed();
            if (cond.isEmpty()) continue;
            const auto term=asSampling(cond,known);
            if (term.isEmpty()) {
                error->setText("含未确认的引脚或事务上下文，请手动填写");
                error->show();
                return;
            }
            parts<<term;
        }
        if (!combine(parts)) {
            error->setText("所选指令没有非空首拍条件");
            error->show();
        }
    });
    layout->addWidget(error);
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("应用");
    layout->addWidget(buttons);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    list->setCurrentIndex(proxy->index(0,0));
    updateSelection();
    if (firstBeat) target->setCurrentIndex(1);
    expr->setFocus();
    expr->selectAll();
    if (dialog.exec()!=QDialog::Accepted) return;
    const auto value=expr->text().trimmed();
    if (target->currentIndex() && current.isValid()) table->model()->setData(current,value);
    else if (!target->currentIndex()) change(Instructions,"in_cond",value);
}
}
