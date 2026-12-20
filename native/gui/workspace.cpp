#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/studio.hpp"
#include <QtWidgets>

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
    const int page=nav->currentRow();
    if (page==Overview) return preview->click();
    if (page==Issues) return reload->click();
    if (page==Regression) return findChild<QPushButton*>("simulate")->click();
    const auto target=idx.siblingAtColumn(page==Cases?1:0).data().toString();
    nav->setCurrentRow(page==Instructions?Cases:page==Cases?Instructions:page==Ports?Stimulus:Ports);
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
void Window::signalsMenu() {
    QDialog dialog(this);
    dialog.setWindowTitle("条件编辑器");
    sizeForScreen(dialog,660,480);
    auto layout=new QVBoxLayout(&dialog);
    auto target=new QComboBox;
    target->addItem("全局输入采样条件");
    const auto current=table->currentIndex().siblingAtColumn(3);
    if (current.isValid()) target->addItem("当前指令首拍条件");
    layout->addWidget(target);
    auto expr=new QLineEdit(sample->text());
    expr->setObjectName("expression");
    layout->addWidget(expr);
    auto op=new QHBoxLayout;
    layout->addLayout(op);
    for (QString symbol:{"&&","||","!","(",")","==","===","!=","!=="}) {
        auto b=new QPushButton(QString(symbol).replace("&","&&"));
        op->addWidget(b);
        connect(b,&QPushButton::clicked,&dialog,[expr,symbol]{expr->insert(symbol);expr->setFocus();});
    }
    auto search=new QLineEdit;
    search->setPlaceholderText("筛选引脚，双击插入表达式");
    layout->addWidget(search);
    auto pins=portNames(document.value("dut").toObject(),false);
    auto list=new QListView;
    auto model=new QStringListModel(pins,list);
    auto proxy=new QSortFilterProxyModel(list);
    proxy->setSourceModel(model);
    proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    list->setModel(proxy);
    list->setUniformItemSizes(true);
    layout->addWidget(list);
    connect(search,&QLineEdit::textChanged,proxy,&QSortFilterProxyModel::setFilterFixedString);
    connect(list,&QListView::activated,&dialog,[expr](QModelIndex i){
        expr->insert(i.data().toString());expr->setFocus();
    });
    auto merge=new QHBoxLayout;
    layout->addLayout(merge);
    auto group=new QComboBox;
    group->addItems({"任一首拍成立","所有首拍成立"});
    auto method=new QComboBox;
    method->addItems({"替换","与原条件相或","与原条件相与"});
    auto previewMerge=new QPushButton("合并首拍条件");
    previewMerge->setObjectName("merge");
    merge->addWidget(group);
    merge->addWidget(method);
    merge->addWidget(previewMerge);
    connect(target,&QComboBox::currentIndexChanged,&dialog,[&](int i){
        model->setStringList(i?delegate->inputs:pins);
        expr->setText(i?current.data().toString():sample->text());
        previewMerge->setEnabled(!i);
    });
    connect(previewMerge,&QPushButton::clicked,&dialog,[&]{
        QSet<QString> known(pins.begin(),pins.end());
        QStringList parts;
        for (QJsonValue row:document.value("gui")["instrs"].toArray()) {
            auto cond=row["cond"].toString().trimmed();
            if (cond.isEmpty()) continue;
            auto term=asSampling(cond,known);
            if (term.isEmpty()) {
                QMessageBox::warning(&dialog,"无法合并","含未确认的引脚或事务上下文，请手动填写。");
                return;
            }
            parts<<term;
        }
        parts.removeDuplicates();
        if (parts.empty()) {
            QMessageBox::information(&dialog,"无法合并","没有非空首拍条件");
            return;
        }
        auto result=parts.size()==1?parts.first():"("+parts.join(group->currentIndex()?") && (":") || (")+")";
        if (method->currentIndex() && !sample->text().isEmpty() && result!=sample->text())
            result="("+sample->text()+(method->currentIndex()==1?") || (":") && (")+result+")";
        expr->setText(result);
    });
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if (dialog.exec()!=QDialog::Accepted) return;
    if (target->currentIndex()) table->model()->setData(current,expr->text());
    else change(Instructions,"in_cond",expr->text().trimmed());
}
}
