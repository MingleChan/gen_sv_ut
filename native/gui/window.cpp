#include <optional>
#include <stdexcept>
#include "gui/diagnostics.hpp"
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/quick_values.hpp"
#include "core/workbench.hpp"
#include <QtWidgets>
#include "gui/studio.hpp"

namespace svut::desktop {
namespace {
const QStringList pages{"DUT 端口","指令时序","随机激励","测试用例","回归管理","工程概览","问题定位","模块参数"};

// Section headings belong to the space above the first page in each group.
// They are never rows, so the list has exactly eight keyboard stops.
struct NavEntry { Page page; const char* section=nullptr; };
constexpr NavEntry navigationOrder[]{
    {Ports,"工程"},{Overview},{Parameters},
    {Instructions,"验证配置"},{Stimulus},{Cases},
    {Regression,"运行分析"},{Issues}
};
enum NavRole { SectionRole=Qt::UserRole+1, CountRole };

int sectionHeight(const QModelIndex& index,const QFontMetrics& metrics) {
    if (!index.data(SectionRole).isValid()) return 0;
    return metrics.height()+(index.row()==0?5:13);
}

class NavigationDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& opt,const QModelIndex& index) const override {
        auto size=QStyledItemDelegate::sizeHint(opt,index);
        size.rheight()+=sectionHeight(index,opt.fontMetrics);
        return size;
    }
    void paint(QPainter* p,const QStyleOptionViewItem& opt,const QModelIndex& index) const override {
        auto row=opt;
        const int header=sectionHeight(index,opt.fontMetrics);
        if (header) {
            row.rect.adjust(0,header,0,0);
            p->save();
            auto font=opt.font;
            font.setPixelSize(qMax(11,font.pixelSize()-1));
            font.setWeight(QFont::Medium);
            p->setFont(font);
            p->setPen(opt.palette.windowText().color());
            const auto area=opt.rect.adjusted(9,0,0,-row.rect.height()-4);
            p->drawText(area,Qt::AlignLeft|Qt::AlignBottom,index.data(SectionRole).toString());
            p->restore();
        }
        QStyledItemDelegate::paint(p,row,index);
        const auto count=index.data(CountRole).toString();
        if (count.isEmpty()) return;
        p->save();
        auto font=opt.font;
        font.setPixelSize(qMax(11,font.pixelSize()-2));
        p->setFont(font);
        p->setPen((opt.state & QStyle::State_Selected)?opt.palette.highlightedText().color():opt.palette.windowText().color());
        const auto area=row.rect.adjusted(40+opt.fontMetrics.horizontalAdvance(index.data().toString()),0,-10,0);
        if (area.width()>=p->fontMetrics().horizontalAdvance(count))
            p->drawText(area,Qt::AlignRight|Qt::AlignVCenter,count);
        p->restore();
    }
};

class Navigation final : public QListWidget {
    bool viewportEvent(QEvent* event) override {
        if (event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseButtonRelease ||
            event->type()==QEvent::MouseButtonDblClick) {
            const auto pos=static_cast<QMouseEvent*>(event)->position().toPoint();
            const auto index=indexAt(pos);
            if (index.isValid() && pos.y()<visualRect(index).top()+sectionHeight(index,fontMetrics()))
                return true;
        }
        return QListWidget::viewportEvent(event);
    }
    void resizeEvent(QResizeEvent* event) override {
        QListWidget::resizeEvent(event);
        if (currentItem()) scrollToItem(currentItem());
    }
public:
    Navigation() {
        setObjectName("navigation");
        setItemDelegate(new NavigationDelegate(this));
        setVerticalScrollMode(ScrollPerPixel);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setIconSize(QSize(20,20));
        setAccessibleName("工作区导航");
        QString section;
        for (const auto [page,heading]:navigationOrder) {
            auto item=new QListWidgetItem(pages.at(page),this);
            item->setData(Qt::UserRole,int(page));
            if (heading) {
                section=heading;
                item->setData(SectionRole,section);
            }
            item->setData(Qt::AccessibleDescriptionRole,section);
            if (page==Issues) item->setToolTip("仅统计本次读取工程时的同步提示");
        }
    }
};

// These viewports use solid backgrounds. Paint even the area beyond the
// last cell/line, so a filter change need not repaint ancestor widgets.
template<class View>
class SolidViewport : public View {
public:
    template<class... Args>
    explicit SolidViewport(Args&&... args):View(std::forward<Args>(args)...) {
        this->viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    }
protected:
    void paintEvent(QPaintEvent* event) override {
        auto area=this->viewport();
        {
            QPainter painter(area);
            painter.fillRect(event->rect(),area->palette().base());
        }
        View::paintEvent(event);
    }
};

// The square inspector owns its entire background, including the margins
// around its children. Opaque widgets must explicitly paint the stylesheet.
class Inspector final : public QFrame {
    void paintEvent(QPaintEvent*) override {
        QStyleOption opt;
        opt.initFrom(this);
        QPainter painter(this);
        style()->drawPrimitive(QStyle::PE_Widget,&opt,&painter,this);
    }
};

// Fit once per page or actual resize. Header stretch otherwise schedules a
// second full viewport paint as the filtered scrollbar appears/disappears.
class Grid final : public SolidViewport<QTableView> {
    int lastWidth=-1;
    void paintEvent(QPaintEvent* event) override {
        // Ports have no editors, spans or per-cell styles. Resolve the common
        // style once and draw only exposed cells with our normal delegate.
        auto delegate=dynamic_cast<Delegate*>(itemDelegate());
        if (!delegate || delegate->page!=Ports || !isEnabled() || isRightToLeft())
            return SolidViewport::paintEvent(event);
        QPainter painter(viewport());
        const auto dirty=event->rect();
        painter.fillRect(dirty,viewport()->palette().base());
        QStyleOptionViewItem opt;
        initViewItemOption(&opt);
        const auto current=currentIndex();
        const bool focus=hasFocus();
        const int rows=model()->rowCount(),columns=model()->columnCount();
        for (int row=rowAt(dirty.top());row>=0 && row<rows;++row) {
            const int top=rowViewportPosition(row);
            if (top>dirty.bottom()) break;
            opt.features.setFlag(QStyleOptionViewItem::Alternate,row%2);
            for (int col=0;col<columns;++col) {
                opt.rect=QRect(columnViewportPosition(col),top,columnWidth(col),rowHeight(row));
                if (!dirty.intersects(opt.rect)) continue;
                const auto index=model()->index(row,col);
                opt.state.setFlag(QStyle::State_Selected,selectionModel()->isSelected(index));
                opt.state.setFlag(QStyle::State_HasFocus,focus && current==index);
                delegate->paint(&painter,opt,index);
            }
        }
    }
    void resizeEvent(QResizeEvent* event) override {
        QTableView::resizeEvent(event);
        if (width()!=lastWidth) fit();
    }
public:
    void fit() {
        if (!model() || model()->columnCount()<2) return;
        lastWidth=width();
        const int last=model()->columnCount()-1;
        int available=width()-2*frameWidth()-verticalScrollBar()->sizeHint().width()-2;
        for (int i=0;i<last;++i) available-=columnWidth(i);
        setColumnWidth(last,qMax(135,available));
    }
};

struct Row {
    QStringList cells;
    QString detail;
    QString search=cells.join(' ').toCaseFolded();
};

Row caseRow(const QJsonObject& item) {
    const auto meta=item["meta"].toObject();
    const auto custom=caseSummary(item);
    auto code=item["rm_code"].toString();
    if (code.isEmpty()) code="未配置自定义 RM 代码";
    return {{item["name"].toString(),item["kind"].toString(),meta["origin"]=="external"?"手写":"托管",
             QString(custom).replace("\n",", ")},
            QStringList{meta["source_file"].toString(),meta["rm_file"].toString(),
                        custom,code}.join("\n").trimmed()};
}
QLabel* label(const QString& name) {
    auto w=new QLabel;
    w->setObjectName(name);
    w->setTextFormat(Qt::PlainText);
    w->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return w;
}
}

class Change final : public QUndoCommand {
    std::function<void(bool)> apply;
public:
    explicit Change(std::function<void(bool)> fn):apply(std::move(fn)) {}
    void undo() override { apply(false); }
    void redo() override { apply(true); }
};

class Rows final : public QAbstractTableModel {
    QStringList headers;
    QList<Row> items;
public:
    using QAbstractTableModel::QAbstractTableModel;
    std::function<bool(int,int)> editable;
    std::function<void(int,int,QString)> commit;
    Qt::ItemFlags flags(const QModelIndex& index) const override {
        auto flags=QAbstractTableModel::flags(index);
        if (index.isValid() && editable && editable(index.row(),index.column())) flags|=Qt::ItemIsEditable;
        return flags;
    }
    bool setData(const QModelIndex& index,const QVariant& value,int role) override {
        if (role!=Qt::EditRole || !(flags(index)&Qt::ItemIsEditable)) return false;
        commit(index.row(),index.column(),value.toString().trimmed());
        return true;
    }
    bool matches(int row,const QStringMatcher& needle) const {
        return needle.indexIn(items.at(row).search)>=0;
    }
    void updateRow(int row,Row item) {
        items[row]=std::move(item);
        if (items[row].detail.isEmpty()) for (int i=0;i<headers.size();++i)
            items[row].detail+=headers.at(i)+"    "+items.at(row).cells.value(i)+"\n";
        emit dataChanged(index(row,0),index(row,headers.size()-1));
    }
    int rowCount(const QModelIndex& p={}) const override { return p.isValid()?0:items.size(); }
    int columnCount(const QModelIndex& p={}) const override { return p.isValid()?0:headers.size(); }
    QVariant headerData(int i,Qt::Orientation o,int role) const override {
        if (o==Qt::Horizontal && role==Qt::DisplayRole) return headers.value(i);
        return QAbstractTableModel::headerData(i,o,role);
    }
    QVariant data(const QModelIndex& index,int role) const override {
        if (!index.isValid()) return {};
        const auto& item=items.at(index.row());
        if (role==Qt::DisplayRole || role==Qt::EditRole) return item.cells.value(index.column());
        if (role==Qt::UserRole) return item.detail;
        return {};
    }
    void replace(QStringList columns,QList<Row> values) {
        beginResetModel();
        headers=std::move(columns);
        items=std::move(values);
        endResetModel();
    }
};

// Cache one folded string per row to avoid converting every cell to a
// QVariant and running a regular expression on each keystroke.
class Search final : public QSortFilterProxyModel {
    QStringMatcher needle;
    bool active=false;
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    void search(const QString& text) {
        active=!text.isEmpty();
        needle.setPattern(text.toCaseFolded());
        invalidateRowsFilter();
    }
    bool filterAcceptsRow(int row,const QModelIndex&) const override {
        return !active || static_cast<Rows*>(sourceModel())->matches(row,needle);
    }
};

Window::Window() {
    setWindowTitle("gen_sv_ut  ·  验证工作台[*]");
    setMinimumSize(780,460);
    sizeForScreen(*this,1180,810);
    auto shell=new QWidget;
    setCentralWidget(shell);
    auto outer=new QVBoxLayout(shell);
    outer->setContentsMargins(0,0,0,0);
    outer->setSpacing(0);
    auto bar=new QHBoxLayout;
    bar->setContentsMargins(16,8,16,8);
    bar->setSpacing(8);
    outer->addLayout(bar);
    auto mark=label("mark");
    mark->setFixedSize(34,34);
    QPixmap wave(60,60);
    wave.fill(Qt::transparent);
    QPainter painter(&wave);
    painter.setPen(QPen(Qt::white,5));
    painter.drawPolyline(QPolygon{{5,34},{17,34},{17,14},{30,14},{30,46},{43,46},{43,24},{55,24}});
    painter.end();
    wave.setDevicePixelRatio(2);
    mark->setPixmap(wave);
    mark->setAlignment(Qt::AlignCenter);
    bar->addWidget(mark);
    auto logo=label("brand");
    logo->setText("SVUT");
    bar->addWidget(logo);
    auto fold=new QPushButton("☰");
    fold->setToolTip("切换导航栏   Ctrl+B");
    fold->setShortcut(QKeySequence("Ctrl+B"));
    fold->setAccessibleName("切换导航栏");
    bar->addWidget(fold);
    connect(fold,&QPushButton::clicked,this,[this]{collapsed=!collapsed;updateLayout();});
    open=new QPushButton("打开工程");
    open->setObjectName("open");
    open->setShortcut(QKeySequence::Open);
    bar->addWidget(open);
    module=label("module");
    module->setText("验证工作台");
    module->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bar->addWidget(module,1);
    version=label("version");
    bar->addWidget(version);
    save=new QPushButton("保存草稿");
    save->setObjectName("draft");
    preview=new QPushButton("预览回写");
    preview->setObjectName("preview");
    bar->addWidget(save);
    bar->addWidget(preview);
    auto simulateButton=new QPushButton("▷  仿真与回归");
    simulateButton->setObjectName("simulate");
    bar->addWidget(simulateButton);
    simulateButton->setShortcut(QKeySequence("Ctrl+J"));
    failureLink=new QPushButton;
    failureLink->setObjectName("failureLink");
    auto openRun=[this](bool failuresOnly){
        if (busy || root.isEmpty()) return;
        if (auto w=focusWidget()) w->clearFocus();
        if (!lastRun) lastRun=std::make_shared<RunRecord>();
        busy=true;
        ++generation;
        const auto jump=simulate(this,root,document,!history->isClean(),lastRun,stale,failuresOnly);
        busy=false;
        updateFailureLink();
        if (currentPage()!=Issues) summary->hide();
        if (jump.target==Jump::Preview) return preview->click();
        if (!lastRun->state.isEmpty()) report(lastRun->state);
        if (jump.target==Jump::None) return;
        selectPage(Cases);
        filter->clear();
        for (int r=0;r<proxy->rowCount();++r) {
            const auto idx=proxy->index(r,0);
            auto name=idx.data().toString();
            if (idx.siblingAtColumn(2).data().toString()=="托管") {
                name=name.toLower();
                if (!name.startsWith("tc_")) name.prepend("tc_");
            }
            if (name!=jump.testcase) continue;
            table->setCurrentIndex(idx);
            table->selectRow(r);
            table->scrollTo(idx);
            if (jump.target==Jump::Timing) followSelection();
            if (!jump.context.isEmpty()) {
                summary->setText(jump.context);
                summary->setToolTip(jump.context.toHtmlEscaped());
                summary->show();
            }
            return;
        }
        table->setCurrentIndex({});
        report("当前配置找不到对应的用例    "+jump.testcase);
    };
    connect(simulateButton,&QPushButton::clicked,this,[openRun]{openRun(false);});
    connect(failureLink,&QPushButton::clicked,this,[openRun]{openRun(true);});
    auto rule=new QFrame;
    rule->setFixedHeight(1);
    rule->setStyleSheet("background:#447284a2");
    outer->addWidget(rule);
    auto layout=new QHBoxLayout;
    layout->setSpacing(0);
    outer->addLayout(layout,1);
    sidebar=new QFrame;
    sidebar->setObjectName("side");
    layout->addWidget(sidebar);
    auto rail=new QVBoxLayout(sidebar);
    rail->setContentsMargins(10,16,10,12);
    rail->setSpacing(8);
    nav=new Navigation;
    rail->addWidget(nav,1);
    auto files=label("group");
    files->setText("工程文件");
    files->setProperty("fileHeading",true);
    rail->addWidget(files);
    auto projectTools=new QPushButton("工程工具    ···");
    projectTools->setObjectName("projectTools");
    rail->addWidget(projectTools);
    reload=new QPushButton("重新加载    F5");
    reload->setShortcut(QKeySequence::Refresh);
    reload->setEnabled(false);
    rail->addWidget(reload);
    themeButton=new QPushButton;
    themeButton->setObjectName("theme");
    rail->addWidget(themeButton);
    auto body=pageLayout=new QVBoxLayout;
    body->setContentsMargins(20,16,20,15);
    body->setSpacing(10);
    layout->addLayout(body,1);
    path=label("path");
    path->setText("选择已有工程，或通过工程工具从 DUT 新建");
    path->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    body->addWidget(path);
    auto tools=new QHBoxLayout;
    tools->setSpacing(8);
    body->addLayout(tools);
    heading=label("heading");
    tools->addWidget(heading);
    count=label("count");
    count->setFixedHeight(30);
    count->setAlignment(Qt::AlignCenter);
    count->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    tools->addWidget(count);
    tools->addStretch();
    tools->addWidget(failureLink);
    filter=new QLineEdit;
    filter->setObjectName("filter");
    // A standard trailing action clears the query without an opacity
    // animation invalidating the input on subsequent keystrokes.
    auto clearQuery=filter->addAction(style()->standardIcon(QStyle::SP_LineEditClearButton),QLineEdit::TrailingPosition);
    clearQuery->setText("清除筛选");
    // Keep the icon in the layout so first input only changes its enabled state.
    clearQuery->setEnabled(false);
    connect(clearQuery,&QAction::triggered,filter,&QLineEdit::clear);
    connect(filter,&QLineEdit::textChanged,clearQuery,[clearQuery](const QString& text){
        clearQuery->setEnabled(!text.isEmpty());
    });
    filter->setPlaceholderText("筛选当前表格   Ctrl+F");
    filter->setAccessibleName("筛选当前表格");
    filter->setMinimumWidth(125);
    filter->setMaximumWidth(215);
    tools->addWidget(filter);
    auto toggle=new QPushButton("属性");
    toggle->setObjectName("toggleInfo");
    toggle->setToolTip("切换属性栏");
    tools->addWidget(toggle);
    connect(toggle,&QPushButton::clicked,this,[this]{hideInfo=!hideInfo;updateLayout();});
    summary=label("summary");
    summary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    summary->setMaximumHeight(55);
    summary->setWordWrap(true);
    body->addWidget(summary);
    auto split=new QSplitter(Qt::Vertical);
    body->addWidget(split,1);
    table=new Grid;
    auto header=new SolidViewport<QHeaderView>(Qt::Horizontal,table);
    header->setSectionsClickable(true);
    // Whole-row selection always spans every column. Keep the header stable.
    header->setHighlightSections(false);
    table->setHorizontalHeader(header);
    rows=new Rows(this);
    proxy=new Search(this);
    proxy->setSourceModel(rows);
    table->setModel(proxy);
    table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setAlternatingRowColors(true);
    table->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    table->setShowGrid(false);
    table->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    table->setWordWrap(false);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(38);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->horizontalHeader()->setMinimumSectionSize(100);
    table->horizontalHeader()->setDefaultSectionSize(128);
    table->horizontalHeader()->setSortIndicator(-1,Qt::AscendingOrder);
    table->horizontalHeader()->setSortIndicatorClearable(true);
    table->setSortingEnabled(true);
    split->addWidget(table);
    status=label("status");
    initEditing(body);
    timing=new TimingView;
    split->addWidget(timing);
    codeBox=new QWidget;
    auto codeLayout=new QVBoxLayout(codeBox);
    codeLayout->setContentsMargins(0,5,0,0);
    caption=label("inspectorTitle");
    caption->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    codeLayout->addWidget(caption);
    split->addWidget(codeBox);
    split->setChildrenCollapsible(false);
    split->setHandleWidth(9);
    table->setMinimumHeight(92);
    inspector=new Inspector;
    inspector->setObjectName("inspector");
    inspector->setAttribute(Qt::WA_OpaquePaintEvent);
    layout->addWidget(inspector);
    auto right=new QVBoxLayout(inspector);
    right->setContentsMargins(16,20,16,14);
    right->setSpacing(15);
    context=label("inspectorTitle");
    right->addWidget(context);
    objectNameLabel=label("object");
    objectNameLabel->setFixedHeight(46);
    objectNameLabel->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    right->addWidget(objectNameLabel);
    details=new SolidViewport<QPlainTextEdit>;
    details->setObjectName("rowDetails");
    details->setReadOnly(true);
    details->setUndoRedoEnabled(false);
    details->setAccessibleName("行详情");
    details->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    details->setMinimumWidth(50);
    details->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
    right->addWidget(details,1);
    details->setMaximumHeight(320);
    info=label("hint");
    info->setWordWrap(true);
    right->addWidget(info);
    follow=new QPushButton;
    follow->setObjectName("follow");
    right->addWidget(follow);
    right->addStretch(0);
    connect(follow,&QPushButton::clicked,this,&Window::followSelection);
    code=new QPlainTextEdit;
    code->setObjectName("caseCode");
    code->setReadOnly(true);
    code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    code->setAccessibleName("参考模型预览");
    highlightSv(code);
    codeLayout->addWidget(code,1);
    split->setSizes({125,370,370});
    auto footer=new QFrame;
    footer->setObjectName("footer");
    outer->addWidget(footer);
    auto bottom=new QHBoxLayout(footer);
    bottom->setContentsMargins(0,0,0,0);
    status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bottom->addWidget(status,1);
    auto density=new QPushButton("紧凑行高");
    density->setObjectName("density");
    density->setShortcut(QKeySequence("Ctrl+Shift+D"));
    density->setToolTip("切换表格密度    Ctrl+Shift+D");
    bottom->addWidget(density);
    QSettings settings("SVUT","Studio");
    theme=qBound(0,settings.value("theme",0).toInt(),2);
    fontSize=qBound(12,settings.value("font",14).toInt(),20);
    compact=settings.value("compact",false).toBool();
    auto densityChanged=[this,density]{
        density->setText(compact?"标准行高":"紧凑行高");
        table->verticalHeader()->setDefaultSectionSize(qMax(fontMetrics().height()+6,compact?29:38));
    };
    connect(density,&QPushButton::clicked,this,[this,densityChanged]{
        compact=!compact;
        QSettings("SVUT","Studio").setValue("compact",compact);
        densityChanged();
    });
    connect(themeButton,&QPushButton::clicked,this,[this]{
        theme=(theme+1)%3;
        QSettings("SVUT","Studio").setValue("theme",theme);
        appearance();
    });
    for (int delta:{-1,0,1}) {
        auto key=delta==0?"Ctrl+0":delta<0?"Ctrl+-":"Ctrl+=";
        connect(new QShortcut(QKeySequence(key),this),&QShortcut::activated,this,[this,delta,densityChanged]{
            fontSize=delta?qBound(12,fontSize+delta,20):14;
            QSettings("SVUT","Studio").setValue("font",fontSize);
            appearance();
            densityChanged();
        });
    }
    initProjectMenu(projectTools);
    appearance();
    densityChanged();
    connect(reload,&QPushButton::clicked,this,[this]{ openProject(root); });
    connect(nav,&QListWidget::currentRowChanged,this,[this]{showPage(currentPage());});
    connect(new QShortcut(QKeySequence::Find,this),&QShortcut::activated,this,[this]{
        filter->setFocus(); filter->selectAll();
    });
    connect(filter,&QLineEdit::textChanged,this,[this](const QString& text){
        filtering=true;
        proxy->search(text);
        table->selectRow(0);
        filtering=false;
        const auto page=currentPage();
        if (page>=Instructions && page<=Cases) updateActions();
        refreshDetails();
    });
    connect(table->selectionModel(),&QItemSelectionModel::currentRowChanged,this,[this]{
        if (currentPage()!=Issues) summary->hide();
        refreshDetails();
    });
    connect(table->selectionModel(),&QItemSelectionModel::selectionChanged,this,&Window::updateActions);
    selectPage(Ports);
}

int Window::currentPage() const {
    const auto row=nav->currentRow();
    return row<0 ? -1 : navigationOrder[row].page;
}

void Window::selectPage(int page) {
    for (int row=0;row<nav->count();++row) {
        if (navigationOrder[row].page==page) {
            nav->setCurrentRow(row);
            return;
        }
    }
}

void Window::updateFailureLink() {
    failureLink->setVisible(currentPage()==Issues && !root.isEmpty());
    if (failureLink->isHidden()) return;
    const auto n=lastRun?lastRun->regression.unpassed():0;
    failureLink->setText(lastRun && lastRun->regression.completed ?
                         QString("最近运行 · %1 未通过").arg(n) : "暂无回归结果");
    failureLink->setEnabled(n>0);
}

void Window::showPage(int page) {
    if (page<0) return;
    delegate->page=page;
    auto toolbar=findChild<QToolBar*>("editorTools");
    for (auto action:toolbar->actions()) {
        const auto widget=toolbar->widgetForAction(action);
        if (widget==add || widget==remove || widget==paste) action->setVisible(page>=Instructions && page<=Cases);
        else if (widget==edit) action->setVisible(page==Cases);
        else if (widget && widget->objectName()=="batch") action->setVisible(page==Stimulus || page==Ports);
        else if (widget && widget->objectName()=="sampleSelection") action->setVisible(page==Ports);
    }
    findChild<QPushButton*>("batch")->setEnabled(!root.isEmpty());
    findChild<QPushButton*>("sampleSelection")->setEnabled(!root.isEmpty());
    findChild<QWidget*>("stimQuick")->setVisible(page==Stimulus && !root.isEmpty());
    for(auto b:sidebar->findChildren<QPushButton*>())
        if (b->property("fileLink").toBool()) b->setEnabled(!root.isEmpty());
    heading->setText(pages.at(page));
    table->setAccessibleName(heading->text());
    filter->clear();
    table->sortByColumn(-1,Qt::AscendingOrder);
    QStringList columns;
    QList<Row> values;
    QString hint;
    const auto dut=document["dut"].toObject(), gui=document["gui"].toObject();
    const auto meta=document["sync_meta"].toObject();
    // Reuse the unfiltered sizes backing each page. No model walks or disk reads.
    if (!root.isEmpty()) {
        for (int row=0;row<nav->count();++row) {
            qsizetype total;
            switch (navigationOrder[row].page) {
            case Ports: total=dut["ports"].toArray().size(); break;
            case Parameters: total=dut["params"].toArray().size(); break;
            case Instructions: total=gui["instrs"].toArray().size(); break;
            case Stimulus: total=gui["stim"].toArray().size(); break;
            case Cases: total=meta["builtin_cases"].toArray().size()+gui["cases"].toArray().size(); break;
            case Issues: total=warnings.size(); break;
            default: continue;
            }
            nav->item(row)->setData(CountRole,QString::number(total));
        }
    }
    const auto sampling=gui["in_cond"].toString();
    sampleBox->setVisible(page==Instructions && !root.isEmpty());
    timing->setVisible(page==Instructions && !root.isEmpty());
    codeBox->setVisible(page==Cases && !root.isEmpty());
    details->setMaximumHeight(page==Cases?470:320);
    context->setText(pages.at(page)+"  /  属性");
    updateVersion();
    sample->setText(sampling);
    delegate->kinds.clear();
    for (QJsonValue v : gui["instrs"].toArray()) delegate->kinds<<v["name"].toString();
    const auto add=[&](QStringList cells,QString detail={}) {
        if (detail.isEmpty()) {
            for (int i=0;i<cells.size();++i)
                detail+=columns.value(i)+"    "+cells.at(i)+"\n";
        }
        values.push_back({std::move(cells),std::move(detail)});
    };
    switch (page) {
    case Ports:
        columns={"端口名称","方向","角色","SystemVerilog 声明"};
        hint="选择端口查看完整声明";
        for (QJsonValue p : dut["ports"].toArray()) {
            const auto name=p["name"].toString();
            const auto role=dut["has_clk_port"].toBool() && name==dut["clk_name"].toString()?"时钟":
                dut["has_rst_port"].toBool() && name==dut["rst_name"].toString()?"复位":"信号";
            add({name,p["direction"].toString(),role,p["text"].toString()},p["text"].toString());
        }
        break;
    case Parameters:
        columns={"参数","类型","声明"};
        for (QJsonValue p : dut["params"].toArray())
            add({p["name"].toString(),p["kind"].toString(),p["text"].toString()});
        break;
    case Instructions:
        columns={"指令","输入拍数","输出延迟","首拍条件"};
        hint="多输出延迟用空格分隔，条件中直接使用输入信号名";
        for (QJsonValue v : gui["instrs"].toArray())
            add({v["name"].toString(),v["beats"].toString(),v["lat"].toString(),v["cond"].toString()});
        break;
    case Stimulus:
        hint="类型可填 fixed、rand、inside 或 dist，例如 (0:10,1:90)";
        columns={"信号","约束类型","取值"};
        for (QJsonValue v : gui["stim"].toArray())
            add({v["sig"].toString(),v["typ"].toString(),v["val"].toString()});
        break;
    case Cases:
        columns={"用例","指令","来源","自定义信号"};
        hint="选择用例查看参考模型代码和信号覆盖";
        for (QJsonValue name : meta["builtin_cases"].toArray())
            add({name.toString(),"","内置",""});
        for (QJsonValue v : gui["cases"].toArray()) values.append(caseRow(v.toObject()));
        break;
    case Regression:
        columns={"用例","种子","事务数"};
        hint="编辑默认运行设置，点击顶部“仿真与回归”启动 make";
        if (!root.isEmpty()) {
            const auto run=gui["run"].toObject();
            add({run["case"].toString(),run["seed"].toString(),run["txn_num"].toString()});
        }
        break;
    case Overview:
        columns={"项目","内容"};
        if (!root.isEmpty()) {
            add({"顶层模块",dut["module"].toString()});
            add({"RTL 文件",dut["dut_file"].toString()});
            add({"端口数量",QString::number(dut["ports"].toArray().size())});
            add({"参数数量",QString::number(dut["params"].toArray().size())});
            add({"输入采样",sampling.isEmpty()?QString("默认采样条件"):sampling});
            add({"配置状态",gui["draft"].toBool()?"草稿":"已同步"});
        }
        break;
    case Issues:
        columns={"来源","提示"};
        hint="本次读取工程时的同步提示";
        for (const auto& message : warnings) add({"SV 同步",message},message);
        break;
    }
    updateFailureLink();
    summary->setText(hint);
    summary->setToolTip(hint.toHtmlEscaped());
    summary->setVisible(page==Issues && !hint.isEmpty() && !root.isEmpty());
    heading->setToolTip(hint);
    rows->replace(std::move(columns),std::move(values));
    for (int i=0;i<proxy->columnCount();++i) table->setColumnWidth(i,128);
    static_cast<Grid*>(table)->fit();
    const auto maxCount=QString::number(rows->rowCount());
    const auto sampleCount=page==Issues?QString("同步 %1 / %1"):QString("%1 / %1");
    count->setFixedWidth(count->fontMetrics().horizontalAdvance(sampleCount.arg(maxCount))+24);
    table->selectRow(0);
    refreshDetails();
    updateActions();
    updateValidation();
}

void Window::refreshDetails() {
    if (filtering) return;
    const auto countText=QString(currentPage()==Issues?"同步 %1 / %2":"%1 / %2").arg(proxy->rowCount()).arg(rows->rowCount());
    if (count->text()!=countText) count->setText(countText);
    const auto current=table->currentIndex();
    const int page=currentPage();
    auto value=[&](int c){return current.siblingAtColumn(c).data().toString();};
    const auto name=value(0);
    const auto displayName=name.isEmpty()?QString("未选择"):objectNameLabel->fontMetrics()
        .elidedText(name,Qt::ElideMiddle,inspector->width()-60);
    if (displayName!=objectNameLabel->text()) objectNameLabel->setText(displayName);
    if (objectNameLabel->toolTip()!=name) objectNameLabel->setToolTip(name);
    if (current.isValid()) {
        auto content=current.data(Qt::UserRole).toString();
        if (page==Ports) {
            const auto declaration=value(3);
            const int bits=packedWidth(declaration,document.value("dut").toObject());
            content="方向      "+value(1)+"\n角色      "+value(2)+"\n位宽      "+
                (bits?QString::number(bits)+" bit":"以声明为准")+"\n\n完整声明\n"+content;
        }
        if (page==Cases) {
            const auto item=document.value("gui")["cases"].toArray().at(proxy->mapToSource(current).row()-offset());
            const auto meta=item["meta"];
            auto key=name;
            if (value(2)=="托管") {
                key=key.toLower();
                if (!key.startsWith("tc_")) key.prepend("tc_");
            }
            const auto identity=caseIdentities.value(key).toObject();
            auto identityText=[&](const char* id,const char* file) {
                const auto text=identity.value(id).toString(), path=identity.value(file).toString();
                return (text.isEmpty()?QString("未识别"):text)+"\n"+(path.isEmpty()?QString("文件未识别"):path);
            };
            content="完整用例名  ·  磁盘 SV\n"+identityText("name","source_file")+
                    "\n\nRM 基类\n"+identityText("base","base_file")+
                    "\n\nRM 实现类\n"+identityText("implementation","rm_file");
            if (identity.contains("inherited_from"))
                content+="\n\n计算方法继承自\n"+identityText("inherited_from","method_file");
            const auto coverage=caseSummary(item.toObject());
            content+="\n\n绑定指令    "+(value(1).isEmpty()?QString("未识别"):value(1))+
                     "\n来源        "+value(2)+"\n\n信号覆盖\n"+(coverage.isEmpty()?QString("—"):coverage);
            const auto source=item["rm_code"].toString();
            static const QRegularExpression check(R"(\bcheck_(\w+)\s*=\s*(?:1'b)?1\s*;)");
            auto matches=check.globalMatch(source);
            QStringList enabled;
            while (matches.hasNext()) enabled<<matches.next().captured(1);
            enabled.removeDuplicates();
            content+="\n\n检查赋值线索\n"+(enabled.empty()?"请核对实现":enabled.join(", "));
            if (meta["rm_shared"].toBool()) content+="\n\n共享 RM · 需再次确认";
            caption->setText("参考模型    /    "+name);
            code->setPlainText(item["rm_code"].toString());
            code->setPlaceholderText("使用默认实现或外部参考模型");
        }
        if (page!=Instructions) {
            const auto previous=details->toPlainText();
            const auto split=content.lastIndexOf('\n')+1;
            // Often only the final declaration changes. Keep the identical
            // blocks laid out, but reset selection and scroll like setPlainText.
            if (content!=previous && page==Ports && split>0 && details->document()->lastBlock().position()==split &&
                QStringView(content).left(split)==QStringView(previous).left(split)) {
                QTextCursor cursor(details->document()->lastBlock());
                cursor.movePosition(QTextCursor::End,QTextCursor::KeepAnchor);
                cursor.insertText(content.mid(split));
                details->setTextCursor(QTextCursor(details->document()));
                details->verticalScrollBar()->setValue(0);
            } else if (content!=previous) details->setPlainText(content);
        }
    }
    else if (root.isEmpty()) details->setPlainText("打开工程后可浏览 DUT 端口、指令、激励和测试用例。");
    else if (page==Issues && !rows->rowCount()) details->setPlainText("暂无同步提示。仿真失败项可从上方的最近运行查看。");
    else details->setPlainText(rows->rowCount()?"没有匹配的记录":"当前工程没有此类记录");
    if (page==Instructions) {
        timing->configure(name,value(1),value(2));
        if (current.isValid()) {
            QStringList names;
            for (QJsonValue item:document.value("gui")["cases"].toArray())
                if (!name.isEmpty() && item["kind"].toString()==name) names<<item["name"].toString();
            details->setPlainText("输入拍数     "+value(1)+"\n输出延迟     "+value(2)+
                "\n\n首拍条件\n"+value(3)+"\n\n关联用例\n"+(names.empty()?"暂无":names.join(", "))+
                "\n\n写入位置\ndut_protocol.sv");
        }
    }
    if (page==Cases && !current.isValid()) { code->clear(); caption->setText("参考模型"); }
    static const QStringList hints{
        "完整端口声明可选择复制。通过信号名筛选激励配置。",
        "采样条件作用于所有输入。首拍条件用于识别当前指令。输出延迟相对首拍计算。",
        "先应用通用约束，再叠加用例级信号覆盖。",
        "编辑信号覆盖和参考模型前，请核对用例来源及共享范围。",
        "默认参数供单次运行使用。仿真读取磁盘上的 SV 文件。",
        "保存草稿只更新配置，预览回写后确认才更新 SV。",
        "同步提示描述工程读取结果。仿真结论请查看运行报告。",
        "参数值可能参与位宽表达式。请以完整 RTL 声明为准。"};
    static const QStringList links{"查看激励","查看关联用例","查看端口","查看指令时序","仿真与回归","预览回写","重新加载","查看端口"};
    if(page>=0 && info->text()!=hints[page]) {info->setText(hints[page]); follow->setText(links[page]);}
    follow->setEnabled(current.isValid() || (!root.isEmpty() && page==Issues));
}

void Window::initEditing(QVBoxLayout* body) {
    history=new QUndoStack(this);
    history->setUndoLimit(80);
    delegate=new Delegate(table);
    table->setItemDelegate(delegate);
    auto tools=new QToolBar;
    tools->setObjectName("editorTools");
    body->insertWidget(3,tools);
    auto button=[&](QString title,QString name) {
        auto b=new QPushButton(title);
        b->setObjectName(name);
        tools->addWidget(b);
        return b;
    };
    add=button("新增","add");
    remove=button("删除","remove");
    auto copy=button("复制","copy");
    paste=button("粘贴","paste");
    edit=button("信号 / RM","editCase");
    auto batch=button("约束助手","batch");
    auto samplingSelection=button("设采样","sampleSelection");
    samplingSelection->setToolTip("用选中的输入信号配置采样条件");
    connect(samplingSelection,&QPushButton::clicked,this,&Window::sampleSelection);
    connect(batch,&QPushButton::clicked,this,[this]{
        const int page=currentPage();
        if (page!=Ports && page!=Stimulus) return;
        const auto selected=table->selectionModel()->selectedRows();
        if (selected.isEmpty()) return report("请先选择输入信号");
        auto data=document.value("gui")["stim"].toArray();
        QList<int> indices;
        if (page==Ports) {
            QSet<QString> allowed(delegate->inputs.begin(),delegate->inputs.end());
            QHash<QString,int> lookup;
            for (int i=0;i<data.size();++i) lookup.insert(data.at(i)["sig"].toString(),i);
            for (const auto& idx:selected) {
                const auto pin=idx.data().toString();
                if (!allowed.contains(pin)) return report("仅可为数据或控制输入设置约束");
                if (!lookup.contains(pin)) {
                    lookup.insert(pin,data.size());
                    data.append(QJsonObject{{"sig",pin}});
                }
                indices<<lookup.value(pin);
            }
        } else for (const auto& idx:selected) indices<<proxy->mapToSource(idx).row();
        QDialog dialog(this);
        dialog.setWindowTitle(QString("设置 %1 个信号的约束").arg(indices.size()));
        auto layout=new QFormLayout(&dialog);
        auto kind=new QComboBox;
        kind->setObjectName("constraintKind");
        kind->addItems({"rand","fixed","inside","dist"});
        kind->setCurrentText(data.at(indices.first())["typ"].toString());
        layout->addRow("约束类型",kind);
        auto value=new QLineEdit(data.at(indices.first())["val"].toString());
        value->setObjectName("constraintValue");
        layout->addRow("取值",value);
        value->setMinimumWidth(330);
        const auto dut=document.value("dut").toObject();
        QHash<QString,QString> declarations;
        for (QJsonValue port:dut["ports"].toArray())
            declarations.insert(port["name"].toString(),port["text"].toString());
        int width=-1;
        for (int i:indices) {
            int bits=packedWidth(declarations.value(data.at(i)["sig"].toString()),dut);
            if (width>=0 && width!=bits) { width=0; break; }
            width=bits;
        }
        auto presets=new QComboBox;
        const auto values=[&]{
            QList<ValuePreset> result{{"置 0","fixed","0"},{"置 1","fixed","1"},
                                      {"全 0","fixed","'0"},{"随机","rand",""}};
            result.append(stimulusPresets(width));
            return result;
        }();
        presets->setObjectName("constraintPresets");
        presets->addItem("自定义");
        for (const auto& preset:values) presets->addItem(preset.title);
        layout->addRow("快捷设置",presets);
        auto constraintPreview=new QPlainTextEdit;
        constraintPreview->setObjectName("constraintPreview");
        constraintPreview->setAccessibleName("写回约束预览");
        constraintPreview->setReadOnly(true);
        constraintPreview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        constraintPreview->setMinimumHeight(72);
        constraintPreview->setMaximumHeight(116);
        layout->addRow("约束预览",constraintPreview);
        auto error=new QLabel;
        error->setObjectName("constraintError");
        error->setTextFormat(Qt::PlainText);
        error->setWordWrap(true);
        error->hide();
        layout->addRow(error);
        auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Ok)->setText("应用到选中行");
        layout->addRow(buttons);
        const QSet<QString> allowed(delegate->inputs.begin(),delegate->inputs.end());
        auto normalized=[&](int index){
            auto item=data.at(index).toObject();
            const auto pin=item["sig"].toString();
            if (!allowed.contains(pin)) throw std::runtime_error("请先选择有效的输入信号");
            const auto type=kind->currentText();
            auto val=type=="rand"?QString():value->text().trimmed();
            if (type=="fixed" && val.startsWith("0x",Qt::CaseInsensitive)) {
                static const QRegularExpression hex("^0[xX][0-9a-fA-F]+$");
                if (!hex.match(val).hasMatch()) throw std::runtime_error("请检查十六进制取值");
                val="'h"+val.mid(2);
            }
            if (type=="fixed") {
                const auto bits=packedWidth(declarations.value(pin),dut);
                const auto formatted=portValue(val,bits);
                if (!formatted) throw std::runtime_error("指定值为空或超出信号位宽");
                val=*formatted;
            }
            const auto rendered=preview_stimulus(pin.toStdString(),type.toStdString(),val.toStdString());
            item["typ"]=type;
            item["val"]=val;
            return std::pair{item,QString::fromStdString(rendered)};
        };
        auto update=[&]{
            value->setEnabled(kind->currentText()!="rand");
            value->setPlaceholderText(QStringList{"","例如 16'h2a","例如 0,1,2","例如 0:90,1:10"}.at(kind->currentIndex()));
            QStringList lines;
            try {
                const auto limit=qMin(qsizetype(4),indices.size());
                for (qsizetype i=0;i<limit;++i) lines<<normalized(indices.at(i)).second;
                if (indices.size()>limit) lines<<QString("// 另有 %1 行，应用时逐项校验").arg(indices.size()-limit);
                constraintPreview->setPlainText(lines.join(u'\n'));
                error->hide();
                buttons->button(QDialogButtonBox::Ok)->setEnabled(true);
            } catch (const std::exception& e) {
                constraintPreview->clear();
                error->setText(QString::fromUtf8(e.what()));
                error->show();
                buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
            }
        };
        connect(kind,&QComboBox::currentIndexChanged,&dialog,update);
        connect(value,&QLineEdit::textChanged,&dialog,update);
        update();
        connect(presets,&QComboBox::activated,&dialog,[=](int n){
            if (n<1 || n>values.size()) return;
            const auto preset=values.at(n-1);
            kind->setCurrentText(preset.type);
            value->setText(preset.value);
        });
        connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
            auto next=data;
            try {
                for (int i:indices) next[i]=normalized(i).first;
            } catch (const std::exception& e) {
                error->setText(QString::fromUtf8(e.what()));
                error->show();
                return;
            }
            data=std::move(next);
            dialog.accept();
        });
        if (dialog.exec()==QDialog::Accepted) change(Stimulus,"stim",data);
    });


    auto quick=new QWidget;
    quick->setObjectName("stimQuick");
    quick->setVisible(false);
    auto quickLayout=new QHBoxLayout(quick);
    quickLayout->setContentsMargins(0,0,0,0);
    quickLayout->setSpacing(6);
    auto quickLabel=label("hint");
    quickLabel->setText("选中激励");
    quickLayout->addWidget(quickLabel);
    auto applyQuick=[this](const QString& type,const QString& value){
        if (currentPage()!=Stimulus || root.isEmpty() || busy) return;
        const auto selected=table->selectionModel()->selectedRows();
        if (selected.isEmpty()) return report("请先选择激励行");
        const auto dut=document.value("dut").toObject();
        const QSet<QString> allowed(delegate->inputs.begin(),delegate->inputs.end());
        auto data=document.value("gui")["stim"].toArray();
        QList<int> indices;
        for (const auto& row:selected) {
            const int index=proxy->mapToSource(row).row();
            auto item=data.at(index).toObject();
            const auto name=item["sig"].toString();
            if (!allowed.contains(name)) return report("请先为所有选中行选择有效输入信号");
            const auto formatted=type=="fixed"?portValue(value,signalWidth(dut,name)):std::optional<QString>(value);
            if (!formatted) return report("指定值为空或超出信号位宽");
            item["typ"]=type;
            item["val"]=*formatted;
            if (!validConstraint(item)) return report("请检查约束类型和取值");
            data[index]=item;
            indices<<index;
        }
        if (indices.size()==1) return change(Stimulus,"stim",data.at(indices.first()),indices.first());
        change(Stimulus,"stim",data);
        table->selectionModel()->clearSelection();
        for (const int i:indices) {
            const auto index=proxy->mapFromSource(rows->index(i,0));
            if (index.isValid()) table->selectionModel()->select(index,QItemSelectionModel::Select|QItemSelectionModel::Rows);
        }
    };
    auto addQuick=[&](const QString& title,const char* name){
        auto b=new QPushButton(title);
        b->setObjectName(name);
        quickLayout->addWidget(b);
        return b;
    };
    auto zero=addQuick("置 0","stimZero"),one=addQuick("置 1","stimOne");
    auto random=addQuick("随机","stimRandom"),more=addQuick("更多…","stimMore");
    quickLayout->addStretch();
    connect(zero,&QPushButton::clicked,this,[applyQuick]{applyQuick("fixed","0");});
    connect(one,&QPushButton::clicked,this,[applyQuick]{applyQuick("fixed","1");});
    connect(random,&QPushButton::clicked,this,[applyQuick]{applyQuick("rand","");});
    auto quickMenu=new QMenu(more);
    more->setMenu(quickMenu);
    connect(quickMenu,&QMenu::aboutToShow,this,[this,quickMenu,batch,applyQuick]{
        quickMenu->clear();
        const auto selected=table->selectionModel()->selectedRows();
        if (selected.isEmpty()) return;
        const auto dut=document.value("dut").toObject();
        int width=-1;
        for (const auto& row:selected) {
            const auto name=row.data().toString();
            if (!delegate->inputs.contains(name)) return;
            const auto bits=signalWidth(dut,name);
            if (width>=0 && width!=bits) { width=0; break; }
            width=bits;
        }
        for (const auto& preset:stimulusPresets(width)) {
            auto action=quickMenu->addAction(preset.title,[applyQuick,preset]{applyQuick(preset.type,preset.value);});
            action->setData(preset.value);
            action->setToolTip(preset.value);
        }
        quickMenu->addSeparator();
        quickMenu->addAction("指定值…",[this,applyQuick]{
            bool ok=false;
            const auto value=QInputDialog::getText(this,"设置固定值","十进制数或 SV 表达式",
                                                 QLineEdit::Normal,{},&ok);
            if (ok) applyQuick("fixed",value);
        });
        quickMenu->addAction("高级约束…",batch,&QPushButton::click);
    });
    body->insertWidget(4,quick);
    tools->addSeparator();
    auto undo=history->createUndoAction(this,"撤销");
    auto redo=history->createRedoAction(this,"重做");
    undo->setShortcuts(QKeySequence::Undo);
    redo->setShortcuts(QKeySequence::Redo);
    tools->addAction(undo);
    tools->addAction(redo);
    tools->addSeparator();
    save->setShortcut(QKeySequence::Save);
    preview->setShortcut(QKeySequence("Ctrl+Return"));
    auto snapshot=button("复制配置","copyConfig");
    snapshot->setToolTip("复制完整 JSON 文档，便于在冲突时保留本地编辑");
    connect(snapshot,&QPushButton::clicked,this,[this]{
        if (!root.isEmpty()) {
            QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(document).toJson()));
            report("工程配置已复制到剪贴板");
        }
    });
    sample=new QLineEdit;
    sample->setObjectName("sampling");
    sample->setPlaceholderText("输入采样条件    留空使用默认条件");
    sampleBox=new QWidget;
    auto expression=new QHBoxLayout(sampleBox);
    expression->setContentsMargins(0,0,0,0);
    expression->setSpacing(8);
    expression->addWidget(new QLabel("输入采样条件"));
    sample->setAccessibleName("输入采样条件");
    expression->addWidget(sample,1);
    auto pick=new QPushButton("选择信号 / 合并");
    pick->setObjectName("signals");
    expression->addWidget(pick);
    connect(pick,&QPushButton::clicked,this,[this]{signalsMenu();});
    auto firstBeat=new QPushButton("首拍条件");
    firstBeat->setObjectName("firstBeatPresets");
    expression->addWidget(firstBeat);
    connect(firstBeat,&QPushButton::clicked,this,[this]{signalsMenu(true);});
    body->insertWidget(4,sampleBox);
    validation=label("validation");

    body->insertWidget(5,validation);

    // The stack emits cleanChanged during destruction, after the central
    // widget may be gone. Tie the callback to the status label's lifetime.
    connect(history,&QUndoStack::cleanChanged,status,[this](bool clean){
        setWindowModified(!clean);
        updateVersion();
        report(clean?"无未保存的编辑":"有未保存的编辑    Ctrl+S 保存草稿    Ctrl+Enter 预览回写");
    });
    connect(sample,&QLineEdit::editingFinished,this,[this]{
        if (currentPage()==Instructions) change(Instructions,"in_cond",sample->text().trimmed());
    });
    connect(add,&QPushButton::clicked,this,[this]{ alterRows(false,false); });
    connect(remove,&QPushButton::clicked,this,[this]{ alterRows(true,false); });
    connect(paste,&QPushButton::clicked,this,[this]{ alterRows(false,true); });
    connect(copy,&QPushButton::clicked,this,&Window::copyRows);
    connect(edit,&QPushButton::clicked,this,&Window::caseEditor);
    auto shortcut=[this](const QKeySequence& key,QPushButton* button) {
        auto action=new QShortcut(key,table);
        action->setContext(Qt::WidgetShortcut);
        connect(action,&QShortcut::activated,button,&QPushButton::click);
    };
    shortcut(QKeySequence::Delete,remove);
    shortcut(QKeySequence(Qt::Key_Insert),add);
    shortcut(QKeySequence::Paste,paste);
    shortcut(QKeySequence::Copy,copy);
    connect(save,&QPushButton::clicked,this,[this]{
        save->setFocus();
        perform(Operation::Draft,root);
    });
    connect(preview,&QPushButton::clicked,this,[this]{
        preview->setFocus();
        if (validation->text().isEmpty()) perform(Operation::Preview,root);
    });

    rows->editable=[this](int row,int col) {
        const int page=currentPage(), i=row-offset();
        if (busy || root.isEmpty() || i<0 || col>=fields(page).size()) return false;
        if (page!=Cases) return true;
        const QJsonValue item=document.value("gui")["cases"].toArray().at(i);
        const auto m=item["meta"].toObject();
        return m["origin"]!="external" || (col==1 && !m["multi_kind"].toBool() &&
               !m["multi_rm"].toBool() && !m["rm_inherited_from_tc"].toBool());
    };
    rows->commit=[this](int r,int c,const QString& text){ editCell(r,c,text); };
    watcher=new QFileSystemWatcher(this);
    debounce=new QTimer(this);
    debounce->setSingleShot(true);
    auto schedule=[this]{ debounce->start(350); };
    connect(watcher,&QFileSystemWatcher::fileChanged,this,schedule);
    connect(watcher,&QFileSystemWatcher::directoryChanged,this,schedule);
    auto timer=new QTimer(this);
    timer->start(15000);
    for (auto t : {timer,debounce})
        connect(t,&QTimer::timeout,this,[this]{ perform(Operation::Poll,root); });
}

int Window::offset() const {
    return currentPage()==Cases?document.value("sync_meta")["builtin_cases"].toArray().size():0;
}

void Window::updateActions() {
    if (filtering) return;
    const int page=currentPage();
    const bool active=!root.isEmpty();
    const bool canAdd=active && page>=Instructions && page<=Cases;
    add->setEnabled(canAdd);
    paste->setEnabled(canAdd);
    const auto selection=canAdd?table->selectionModel()->selectedRows():QModelIndexList{};
    findChild<QPushButton*>("firstBeatPresets")->setEnabled(active && page==Instructions && table->currentIndex().isValid());
    findChild<QWidget*>("stimQuick")->setEnabled(active && page==Stimulus && !selection.isEmpty());
    bool deletable=canAdd && !selection.isEmpty();
    bool configurable=false;
    if (page==Cases) {
        const auto cases=document.value("gui")["cases"].toArray();
        for (const auto& index : selection) {
            const int i=proxy->mapToSource(index).row()-offset();
            configurable=selection.size()==1 && i>=0 && i<cases.size();
            if (i<0 || i>=cases.size() || cases.at(i)["meta"]["origin"]=="external") deletable=false;
        }
    }
    edit->setEnabled(configurable);
    remove->setEnabled(deletable);
    save->setEnabled(active);
    findChild<QPushButton*>("simulate")->setEnabled(active);
    findChild<QPushButton*>("copyConfig")->setEnabled(active);
}

void Window::updateValidation() {
    const auto message=validate(document.value("gui").toObject(),delegate->inputs);
    validation->setText(message);
    validation->setVisible(!message.isEmpty());
    preview->setEnabled(!root.isEmpty() && message.isEmpty());
}

void Window::change(int page,const QString& key,const QJsonValue& next,int changedRow) {
    // A stimulus cell edit stores just the affected row in the undo stack.
    // Whole-page operations still own their complete before/after arrays.
    const bool single=page==Stimulus && changedRow>=0;
    const auto before=single?document.value("gui")[key].toArray().at(changedRow):document.value("gui")[key];
    if (before==next) return;
    history->push(new Change([this,page,key,before,next,changedRow,single](bool forward){
        const auto value=forward?next:before;
        auto gui=document.take("gui").toObject();
        if (single) {
            // Release the document's reference before updating the array.
            // Qt still detaches if a worker or a batch edit owns a snapshot.
            auto data=gui.take(key).toArray();
            data[changedRow]=value;
            gui[key]=data;
        } else gui[key]=value;
        document["gui"]=gui;
        if (key=="in_cond") {
            sample->setText(value.toString());
            if (currentPage()==Overview) {showPage(Overview);return;}
        } else if (currentPage()!=page) selectPage(page);
        else if (changedRow>=0) {
            const auto item=page==Regression || single?value.toObject():value.toArray().at(changedRow).toObject();
            QStringList cells;
            for (const auto& k : fields(page)) cells<<item[k].toString();
            rows->updateRow(changedRow+offset(),page==Cases?caseRow(item):Row{cells,{}});
            refreshDetails();
        } else {
            showPage(page);
            return;
        }
        // With a valid previous document, changing just the constraint on
        // an unchanged pin cannot affect uniqueness or the other pages.
        if (single && validation->text().isEmpty() && before["sig"]==next["sig"] &&
            validConstraint(value.toObject())) return;
        updateValidation();
    }));
}

void Window::editCell(int row,int col,const QString& text) {
    const auto page=currentPage();
    const auto key=fieldKey(page), field=fields(page).at(col);
    if (page==Stimulus) {
        auto item=document.value("gui")[key].toArray().at(row).toObject();
        item[field]=text;
        if (field=="typ" && text=="rand") item["val"]="";
        return change(page,key,item,row);
    }
    const auto old=document.value("gui")[key];
    if (page==Regression) {
        auto data=old.toObject();
        data[field]=text;
        change(page,key,data,row);
    } else {
        const int i=row-offset();
        auto data=old.toArray();
        auto item=data.at(i).toObject();
        item[field]=text;
        data[i]=item;
        change(page,key,data,i);
    }
}

void Window::copyRows() {
    auto selection=table->selectionModel()->selectedRows();
    std::sort(selection.begin(),selection.end(),[](const auto& a,const auto& b){return a.row()<b.row();});
    QStringList lines;
    QJsonArray copies;
    const int page=currentPage();
    for (const auto& index : selection) {
        QStringList cells;
        const int n=page==Cases?2:proxy->columnCount();
        for (int c=0;c<n;++c) cells<<index.siblingAtColumn(c).data().toString();
        lines<<cells.join('\t');
        if (page==Cases) {
            const int i=proxy->mapToSource(index).row()-offset();
            if (i<0) continue;
            auto data=document.value("gui")["cases"].toArray().at(i).toObject();
            data.remove("meta");
            copies.append(data);
        }
    }
    if (lines.isEmpty()) return;
    auto mime=new QMimeData;
    mime->setText(lines.join('\n'));
    if (copies.size()==lines.size()) mime->setData("application/x-svut-cases",QJsonDocument(copies).toJson());
    QApplication::clipboard()->setMimeData(mime);
}

void Window::alterRows(bool erase,bool fromClipboard) {
    const int page=currentPage();
    const auto key=fieldKey(page);
    const auto keys=fields(page);
    auto data=document.value("gui")[key].toArray();
    int target=data.size();
    if (erase) {
        QList<int> indices;
        for (const auto& index : table->selectionModel()->selectedRows()) {
            const int i=proxy->mapToSource(index).row()-offset();
            if (i<0 || data.at(i)["meta"]["origin"]=="external") return;
            indices<<i;
        }
        if (indices.empty()) return;
        std::sort(indices.begin(),indices.end(),std::greater<int>());
        target=indices.last();
        for (auto i : indices) data.removeAt(i);
    } else if (fromClipboard) {
        const auto mime=QApplication::clipboard()->mimeData();
        if (!mime) return;
        const auto copied=QJsonDocument::fromJson(mime->data("application/x-svut-cases")).array();
        if (page==Cases && !copied.isEmpty()) {
            for (QJsonValue row : copied) {
                auto item=row.toObject();
                item.remove("meta");
                data.append(item);
            }
        } else {
            for (const auto& line : mime->text().split('\n',Qt::SkipEmptyParts)) {
                if (line.trimmed().isEmpty()) continue;
                const auto parts=line.split('\t');
                if (parts.size()>keys.size()) { report("粘贴失败，请按表格列顺序使用制表符分隔"); return; }
                QJsonObject item;
                for (int i=0;i<keys.size();++i) item[keys[i]]=parts.value(i).trimmed();
                if (page==Cases) { item["custom"]=QJsonArray{}; item["rm_code"]=""; }
                data.append(item);
            }
        }
    } else {
        QJsonObject item;
        for (const auto& k : keys) item[k]="";
        if (page==Instructions) { item["beats"]="1"; item["lat"]="0"; }
        if (page==Stimulus) item["typ"]="rand";
        if (page==Cases) { item["custom"]=QJsonArray{}; item["rm_code"]=""; }
        data.append(item);
    }
    change(page,key,data);
    if (rows->rowCount()) {
        const auto index=proxy->index(std::min<int>(target+offset(),rows->rowCount()-1),0);
        table->selectRow(index.row());
        table->scrollTo(index);
        if (!erase && !fromClipboard) table->edit(index);
    }
}

void Window::caseEditor() {
    const auto selected=table->selectionModel()->selectedRows();
    if (selected.size()!=1) return;
    const int i=proxy->mapToSource(selected.first()).row()-offset();
    auto data=document.value("gui")["cases"].toArray();
    if (i<0 || i>=data.size()) return;
    auto item=data.at(i).toObject();
    if (editCase(this,item,document)) {
        data[i]=item;
        change(Cases,"cases",data,i);
    }
}
} // namespace svut::desktop
