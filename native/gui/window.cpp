#include "gui/project_warnings.hpp"
#include "gui/case_identity.hpp"
#include "gui/table_widths.hpp"
#include "gui/workspace_split.hpp"
#include <optional>
#include <algorithm>
#include <stdexcept>
#include "gui/diagnostics.hpp"
#include "gui/run_history.hpp"
#include "gui/window.hpp"
#include "gui/scenario_editor.hpp"
#include "gui/editor.hpp"
#include "gui/case_form.hpp"
#include "gui/quick_values.hpp"
#include "gui/pages/conditions.hpp"
#include "gui/pages/stimulus.hpp"
#include "core/workbench.hpp"
#include <QtWidgets>
#include "gui/studio.hpp"
#include "gui/review.hpp"
#include "gui/overview_pane.hpp"
#include "gui/port_details.hpp"
#include "gui/view_state.hpp"

namespace svut::desktop {
namespace {
const QStringList pages{"DUT 端口","指令与采样","随机激励","测试用例","运行与结果","工程概览","参数","回归历史","回写审阅"};
QString pageKey(int page) {
    static const QStringList keys{"ports","instructions","stimulus","cases","run","overview","parameters","history","review"};
    return keys.value(page);
}
QStringList columnKeys(int page) {
    switch(page) {
    case Ports:return {"name","direction","width","purpose","basis"};
    case Parameters:return {"name","kind","value","ports","references"};
    case Instructions:return {"name","beats","latency","condition","select"};
    case Stimulus:return {"name","type","value","width"};
    case Cases:return {"name","instruction","origin","custom","selected"};
    case Regression:return {"name","seed","transactions"};
    case Overview:return {"name","content"};
    case History:return {"name"};
    default:return {};
    }
}
QString rowKey(const QModelIndex& row,int) {
    return row.isValid()?row.siblingAtColumn(0).data().toString():QString{};
}
bool editableTable(int page) {
    return page==Instructions || page==Stimulus || page==Cases;
}

// Headers are real disabled items. The view's selection model skips them
// without a pixel hit-test or synthetic page entry.
struct NavEntry { Page page; const char* section=nullptr; };
constexpr NavEntry navigationOrder[]{
    {Overview},{Ports,"工程"},{Parameters},
    {Instructions,"验证配置"},{Stimulus},{Cases},{Review},
    {Regression,"运行分析"},{History}
};
enum NavRole { SectionRole=Qt::UserRole+1, CountRole, PendingReviewRole };

class TableFilter final : public QLineEdit {
public:
    std::function<void()> escape;
protected:
    void keyPressEvent(QKeyEvent* event) override {
        if (event->key()==Qt::Key_Escape && !event->modifiers() && escape) {
            event->accept();
            escape();
            return;
        }
        QLineEdit::keyPressEvent(event);
    }
};

class NavigationDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& opt,const QModelIndex& index) const override {
        auto size=QStyledItemDelegate::sizeHint(opt,index);
        size.rheight()=index.data(SectionRole).toBool()?32:42;
        return size;
    }
    void paint(QPainter* p,const QStyleOptionViewItem& opt,const QModelIndex& index) const override {
        if (index.data(SectionRole).toBool()) {
            p->save();
            auto font=opt.font;
            font.setPixelSize(12);
            font.setWeight(QFont::Medium);
            p->setFont(font);
            p->setPen(opt.palette.windowText().color());
            p->drawText(opt.rect.adjusted(11,0,0,-9),Qt::AlignLeft|Qt::AlignBottom,index.data().toString());
            p->restore();
            return;
        }
        const bool on=opt.state.testFlag(QStyle::State_Selected);
        const auto palette=opt.palette;
        const auto rect=opt.rect.adjusted(0,2,0,-2);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (on || opt.state.testFlag(QStyle::State_MouseOver)) {
            p->setPen(Qt::NoPen);
            p->setBrush(on?palette.highlight():palette.alternateBase());
            p->drawRoundedRect(rect,7,7);
            if (on) {
                p->save(); p->setClipRect(rect.adjusted(0,0,-rect.width()+3,0));
                p->setBrush(palette.highlightedText()); p->drawRoundedRect(rect,7,7); p->restore();
            }
        }
        const QIcon icon=qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        icon.paint(p,QRect(rect.x()+12,rect.center().y()-9,18,18),Qt::AlignCenter,on?QIcon::Selected:QIcon::Normal);
        auto textFont=opt.font; textFont.setPixelSize(15); textFont.setBold(on); p->setFont(textFont);
        p->setPen(on?palette.highlightedText().color():palette.windowText().color());
        const bool pending=index.data(PendingReviewRole).toBool();
        const auto title=index.data().toString();
        p->drawText(rect.adjusted(38,0,pending?-39:-3,0),Qt::AlignLeft|Qt::AlignVCenter,title);
        const auto count=index.data(CountRole).toString();
        if (!count.isEmpty() && !pending) {
            const auto space=rect.width()-46-p->fontMetrics().horizontalAdvance(title);
            textFont.setPixelSize(12);
            textFont.setBold(false);
            p->setFont(textFont);
            if (space>p->fontMetrics().horizontalAdvance(count)+5)
                p->drawText(rect.adjusted(0,0,-9,0),Qt::AlignRight|Qt::AlignVCenter,count);
        }
        if (pending) {
            const bool dark=opt.widget && opt.widget->window()->property("studioDark").toBool();
            textFont.setPixelSize(10);
            textFont.setBold(true);
            p->setFont(textFont);
            const QString tag="待审阅";
            const int tw=p->fontMetrics().horizontalAdvance(tag)+12;
            const QRect pill(rect.right()-tw-6,rect.center().y()-9,tw,18);
            p->setPen(QPen(QColor(dark?"#5A4119":"#FDE68A"),1));
            p->setBrush(QColor(dark?"#2E2411":"#FFFBEB"));
            p->drawRoundedRect(pill,9,9);
            p->setPen(QColor(dark?"#FBBF24":"#B45309"));
            p->drawText(pill,Qt::AlignCenter,tag);
        }
        p->restore();

    }
};

class Navigation final : public QListWidget {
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
            if (heading) {
                section=heading;
                auto* header=new QListWidgetItem(section,this);
                header->setData(Qt::UserRole,-1);
                header->setData(SectionRole,true);
                header->setFlags(Qt::NoItemFlags);
            }
            auto item=new QListWidgetItem(pages.at(page),this);
            item->setData(Qt::UserRole,int(page));
            item->setData(Qt::AccessibleDescriptionRole,section);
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
public:
    bool editing() const { return state()==EditingState; }
private:
    void keyPressEvent(QKeyEvent* event) override {
        if (event->key()==Qt::Key_Space && currentIndex().column()==4) {
            if (property("configTable")=="instruction") {
                selectionModel()->select(currentIndex(),QItemSelectionModel::Toggle|QItemSelectionModel::Rows);
                event->accept();
                return;
            }
            if (currentIndex().flags().testFlag(Qt::ItemIsUserCheckable) &&
                currentIndex().data(Qt::CheckStateRole).isValid()) {
                const auto next=currentIndex().data(Qt::CheckStateRole).toInt()==Qt::Checked?Qt::Unchecked:Qt::Checked;
                model()->setData(currentIndex(),next,Qt::CheckStateRole);
                event->accept();
                return;
            }
        }
        QTableView::keyPressEvent(event);
    }
    void mousePressEvent(QMouseEvent* event) override {
        const auto index=indexAt(event->position().toPoint());
        if (event->button()==Qt::LeftButton && index.isValid() && index.column()==4) {
            if (property("configTable")=="instruction") {
                selectionModel()->setCurrentIndex(index,QItemSelectionModel::NoUpdate);
                selectionModel()->select(index,QItemSelectionModel::Toggle|QItemSelectionModel::Rows);
                event->accept();
                return;
            }
            if (index.flags().testFlag(Qt::ItemIsUserCheckable) &&
                index.data(Qt::CheckStateRole).isValid()) {
                const auto next=index.data(Qt::CheckStateRole).toInt()==Qt::Checked?Qt::Unchecked:Qt::Checked;
                model()->setData(index,next,Qt::CheckStateRole);
                event->accept();
                return;
            }
        }
        QTableView::mousePressEvent(event);
    }
    void paintEvent(QPaintEvent* event) override {
        // Ports have no editors, spans or per-cell styles. Resolve the common
        // style once and draw only exposed cells with our normal delegate.
        auto delegate=dynamic_cast<Delegate*>(itemDelegate());
        if (!delegate || delegate->page!=Ports || !isEnabled() || isRightToLeft())
            return SolidViewport::paintEvent(event);
        QPainter painter(viewport());
        painter.setRenderHint(QPainter::Antialiasing);
        const auto dirty=event->rect();
        painter.fillRect(dirty,viewport()->palette().base());
        QStyleOptionViewItem opt;
        initViewItemOption(&opt);
        auto signalFont=QFontDatabase::systemFont(QFontDatabase::FixedFont);
        signalFont.setPixelSize(opt.font.pixelSize()>0?opt.font.pixelSize()-1:13);
        const QFontMetrics signalMetrics(signalFont);
        const bool dark=window()->property("studioDark").toBool();
        const QColor line=dark?QColor("#1E2C42"):QColor("#E2E7F0");
        const int rows=model()->rowCount(),columns=model()->columnCount();
        for (int row=rowAt(dirty.top());row>=0 && row<rows;++row) {
            const int top=rowViewportPosition(row);
            if (top>dirty.bottom()) break;
            opt.features.setFlag(QStyleOptionViewItem::Alternate,row%2);
            // Keep the row strip continuous without stretching a manually
            // sized column (including when the viewport has unused space).
            const bool selected=selectionModel()->isRowSelected(row,{});
            if (selected)
                painter.fillRect(QRect(0,top,viewport()->width(),rowHeight(row)).intersected(dirty),opt.palette.highlight());
            for (int col=0;col<columns;++col) {
                if (isColumnHidden(col)) continue;
                opt.rect=QRect(columnViewportPosition(col),top,columnWidth(col),rowHeight(row));
                if (!dirty.intersects(opt.rect)) continue;
                const auto index=model()->index(row,col);
                const auto value=index.data().toString();
                const auto textRect=opt.rect.adjusted(10,0,-8,0);
                painter.setFont(col==0?signalFont:opt.font);
                const auto badgeWidth=opt.fontMetrics.horizontalAdvance(value)+14;
                if (col==1 && textRect.width()>=badgeWidth) {
                    const bool input=value=="输入",output=value=="输出";
                    const auto ink=input?QColor(dark?"#34D399":"#047857"):
                        output?QColor(dark?"#60A5FA":"#1D4ED8"):opt.palette.windowText().color();
                    const auto fill=input?QColor(dark?"#0D2C26":"#ECFDF5"):
                        output?QColor(dark?"#182B4B":"#EBF2FF"):QColor(dark?"#19253A":"#F1F5F9");
                    const QRect badge(textRect.left(),textRect.center().y()-opt.fontMetrics.height()/2-1,badgeWidth,opt.fontMetrics.height()+2);
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(fill);
                    painter.drawRoundedRect(badge,6,6);
                    painter.setPen(ink);
                    painter.drawText(badge,Qt::AlignCenter,value);
                    continue;
                }
                painter.setPen(col==4?opt.palette.windowText().color():opt.palette.text().color());
                painter.drawText(textRect,Qt::AlignLeft|Qt::AlignVCenter,
                    (col==0?signalMetrics:opt.fontMetrics).elidedText(value,col==0?Qt::ElideMiddle:Qt::ElideRight,textRect.width()));
            }
            painter.fillRect(QRect(0,top+rowHeight(row)-1,viewport()->width(),1),line);
            if (selected) painter.fillRect(QRect(0,top,3,rowHeight(row)-1),opt.palette.highlightedText());
        }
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
    return {{item["name"].toString(),item["kind"].toString(),meta["origin"]=="external"?"手写定义":"本工程生成（v4）",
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
    QSet<QString> eligiblePorts;
    using QAbstractTableModel::QAbstractTableModel;
    std::function<bool(int,int)> editable;
    std::function<void(int,int,QString)> commit;
    std::function<QVariant(const QModelIndex&)> checkState;
    std::function<bool(int)> selectionCheckboxColumn;
    std::function<bool(const QModelIndex&,bool)> changeCheck;
    Qt::ItemFlags flags(const QModelIndex& index) const override {
        auto flags=QAbstractTableModel::flags(index);
        if (index.isValid() && editable && editable(index.row(),index.column())) flags|=Qt::ItemIsEditable;
        if (index.isValid() &&
            ((selectionCheckboxColumn && selectionCheckboxColumn(index.column())) ||
             (checkState && checkState(index).isValid())))
            flags|=Qt::ItemIsUserCheckable;
        return flags;
    }
    bool setData(const QModelIndex& index,const QVariant& value,int role) override {
        if (role==Qt::CheckStateRole && index.isValid() && changeCheck &&
            (value.toInt()==Qt::Checked || value.toInt()==Qt::Unchecked)) {
            if(!changeCheck(index,value.toInt()==Qt::Checked)) return false;
            emit dataChanged(index,index,{Qt::CheckStateRole});
            return true;
        }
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
        if (!index.isValid() || index.row()>=items.size()) return {};
        if (role==Qt::CheckStateRole && checkState) return checkState(index);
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
    QString direction, purpose;
    bool active=false;
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    void search(const QString& text,const QString& dir={},const QString& role={}) {
        const auto folded=text.toCaseFolded();
        if (direction==dir && purpose==role && needle.pattern()==folded) return;
        active=!folded.isEmpty();
        direction=dir; purpose=role;
        needle.setPattern(folded);
        invalidateRowsFilter();
    }
    bool filterAcceptsRow(int row,const QModelIndex&) const override {
        const auto m=sourceModel();
        if (!direction.isEmpty() && m->index(row,1).data().toString()!=direction) return false;
        if (!purpose.isEmpty()) {
            const auto value=m->index(row,3).data().toString();
            const bool opcode=purpose=="操作码" && value=="指令选择";
            if (!opcode && !value.startsWith(purpose)) return false;
        }
        return !active || static_cast<Rows*>(m)->matches(row,needle);
    }
};

Window::Window() {
    setWindowTitle("SVUT Studio  ·  验证工作台[*]");
    setMinimumSize(780,460);
    sizeForScreen(*this,1760,1020);
    auto shell=new QWidget;
    setCentralWidget(shell);
    auto outer=new QVBoxLayout(shell);
    outer->setContentsMargins(0,0,0,0);
    outer->setSpacing(0);
    auto titlebar=new QWidget;
    titlebar->setObjectName("studioTopBar");
    titlebar->setFixedHeight(48);
    auto bar=new QHBoxLayout(titlebar);
    bar->setContentsMargins(16,0,12,0);
    bar->setSpacing(8);
    outer->addWidget(titlebar);
    auto mark=label("mark");
    mark->setFixedSize(26,26);
    QPixmap wave(60,60);
    wave.fill(Qt::transparent);
    QPainter painter(&wave);
    painter.setPen(QPen(Qt::white,5));
    painter.drawPolyline(QPolygon{{5,34},{17,34},{17,14},{30,14},{30,46},{43,46},{43,24},{55,24}});
    painter.end();
    wave.setDevicePixelRatio(2.7);
    mark->setPixmap(wave);
    mark->setAlignment(Qt::AlignCenter);
    bar->addWidget(mark);
    auto logo=label("brand");
    brand=logo;
    logo->setText("SVUT Studio");
    auto brandFont=logo->font();
    brandFont.setLetterSpacing(QFont::AbsoluteSpacing,-0.4);
    logo->setFont(brandFont);
    bar->addWidget(logo);
    auto verPill=label("brandVersion");
    verPill->setText("v4");
    bar->addWidget(verPill,0,Qt::AlignVCenter);
    auto fold=foldNav=new QPushButton("☰");
    fold->setObjectName("navFold");
    fold->setFixedSize(28,30);
    fold->setToolTip("切换导航栏   Ctrl+B");
    fold->setAccessibleName("切换导航栏");
    bar->insertWidget(0,fold);
    auto divider=new QFrame;
    divider->setObjectName("topDivider"); divider->setFixedSize(1,22);
    bar->addSpacing(4); bar->addWidget(divider);
    const auto foldRail=[this]{
        if (width()<1050) narrowNavOpen=!narrowNavOpen;
        else collapsed=!collapsed;
        updateLayout();
    };
    connect(fold,&QPushButton::clicked,this,foldRail);
    connect(new QShortcut(QKeySequence("Ctrl+B"),this),&QShortcut::activated,this,foldRail);
    auto menus=new QMenuBar;
    menus->setObjectName("studioMenu");
    menus->setNativeMenuBar(false);
    auto fileMenu=menus->addMenu("文件");
    fileMenu->setObjectName("fileMenu");
    editMenu=menus->addMenu("编辑");
    editMenu->setObjectName("editMenu");
    auto projectMenu=menus->addMenu("工程");
    projectMenu->setObjectName("projectMenu");
    auto verifyMenu=menus->addMenu("验证");
    auto viewMenu=menus->addMenu("视图");
    auto helpMenu=menus->addMenu("帮助");
    helpMenu->setObjectName("studioHelpMenu");
    bar->addWidget(menus,0,Qt::AlignVCenter);
    open=new QPushButton("打开工程");
    open->setObjectName("open");
    open->setProperty("compactTop",true);
    module=label("railModule");
    module->setText("未打开工程");
    module->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bar->addStretch(1);
    cmdTrigger=new QPushButton("⌘  搜索端口、指令、用例或命令…   Ctrl+K");
    cmdTrigger->setObjectName("cmdTrigger");
    cmdTrigger->setToolTip("命令面板   Ctrl+K");
    cmdTrigger->setAccessibleName("命令面板");
    cmdTrigger->setCursor(Qt::PointingHandCursor);
    connect(cmdTrigger,&QPushButton::clicked,this,&Window::openCommandPalette);
    connect(new QShortcut(QKeySequence("Ctrl+K"),this),&QShortcut::activated,this,&Window::openCommandPalette);
    bar->addWidget(cmdTrigger,0,Qt::AlignVCenter);
    bar->addSpacing(4);
    topUndo=new QPushButton("↩");
    topUndo->setObjectName("topUndo");
    topUndo->setFixedSize(28,28);
    topUndo->setToolTip("撤销   Ctrl+Z");
    topUndo->setAccessibleName("撤销");
    topUndo->setEnabled(false);
    topRedo=new QPushButton("↪");
    topRedo->setObjectName("topRedo");
    topRedo->setFixedSize(28,28);
    topRedo->setToolTip("重做   Ctrl+Y");
    topRedo->setAccessibleName("重做");
    topRedo->setEnabled(false);
    bar->addWidget(topUndo,0,Qt::AlignVCenter);
    bar->addWidget(topRedo,0,Qt::AlignVCenter);
    version=label("version");
    bar->addWidget(version,0,Qt::AlignVCenter);
    preview=new QPushButton("审阅回写");
    preview->setObjectName("preview");
    preview->setMinimumWidth(82);
    preview->setProperty("compactTop",true);
    bar->addWidget(preview);
    auto simulateButton=new QPushButton("运行与结果");
    simulateButton->setObjectName("simulate");
    simulateButton->setProperty("compactTop",true);
    connect(simulateButton,&QPushButton::clicked,this,[this]{
        if (root.isEmpty()) return;
        if (currentPage()!=Regression) selectPage(Regression);
        else showRunSurface(Regression);
    });
    auto layout=new WorkspaceSplit("workspaceNavigationSplit");
    layout->setHandleWidth(7);
    outer->addWidget(layout,1);
    sidebar=new QFrame;
    sidebar->setObjectName("side");
    layout->addWidget(sidebar);
    auto rail=new QVBoxLayout(sidebar);
    rail->setContentsMargins(10,10,10,10);
    rail->setSpacing(0);
    auto railInfo=new QFrame;
    railInfo->setObjectName("railProjectCard");
    railInfo->setFixedHeight(66);
    auto railFields=new QVBoxLayout(railInfo);
    railFields->setContentsMargins(11,9,11,9); railFields->setSpacing(2);
    railProject=label("railProject"); railProject->setText("验证工作台");
    railProject->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    railFields->addWidget(railProject); railFields->addWidget(module);
    rail->addWidget(railInfo); rail->addSpacing(8);
    nav=new Navigation;
    rail->addWidget(nav,1);
    quickFilesDock=new QFrame;
    quickFilesDock->setObjectName("quickFilesDock");
    auto dockLayout=new QVBoxLayout(quickFilesDock);
    dockLayout->setContentsMargins(8,7,8,8);
    dockLayout->setSpacing(6);
    auto dockHead=new QHBoxLayout;
    dockHead->setContentsMargins(2,0,2,0);
    auto dockTitle=new QLabel("工程直写文件");
    dockTitle->setObjectName("quickFilesTitle");
    auto dockTag=new QLabel("免审阅");
    dockTag->setObjectName("quickFilesTag");
    dockHead->addWidget(dockTitle,1);
    dockHead->addWidget(dockTag);
    dockLayout->addLayout(dockHead);
    auto dockBtns=new QHBoxLayout;
    dockBtns->setContentsMargins(0,0,0,0);
    dockBtns->setSpacing(6);
    editRtlfBtn=new QPushButton("rtl.f");
    editRtlfBtn->setObjectName("quickEditRtlf");
    editRtlfBtn->setToolTip("直接编辑 rtl/rtl.f 并保存落盘（不进入回写审阅）");
    editRtlfBtn->setAccessibleName("编辑 rtl.f");
    editRtlfBtn->setEnabled(false);
    connect(editRtlfBtn,&QPushButton::clicked,this,[this]{ editProjectFileDirect("rtl/rtl.f"); });
    editMakefileBtn=new QPushButton("Makefile");
    editMakefileBtn->setObjectName("quickEditMakefile");
    editMakefileBtn->setToolTip("直接编辑 sim/Makefile 并保存落盘（不进入回写审阅）");
    editMakefileBtn->setAccessibleName("编辑 Makefile");
    editMakefileBtn->setEnabled(false);
    connect(editMakefileBtn,&QPushButton::clicked,this,[this]{ editProjectFileDirect("sim/Makefile"); });
    dockBtns->addWidget(editRtlfBtn,1);
    dockBtns->addWidget(editMakefileBtn,1);
    dockLayout->addLayout(dockBtns);
    rail->addSpacing(6);
    rail->addWidget(quickFilesDock);
    railDensity=new QPushButton("紧凑行高");
    railDensity->setObjectName("density");
    railDensity->setProperty("studioSubtle",true);
    railDensity->setToolTip("切换表格密度   Ctrl+Shift+D");
    rail->addSpacing(6);
    rail->addWidget(railDensity);
    reload=new QPushButton("刷新");
    reload->setObjectName("reload");
    reload->setEnabled(false);
    shortcutsBtn=new QPushButton("?");
    shortcutsBtn->setObjectName("shortcutsHelp");
    shortcutsBtn->setFixedSize(28,28);
    shortcutsBtn->setToolTip("快捷键速查");
    shortcutsBtn->setAccessibleName("快捷键速查");
    connect(shortcutsBtn,&QPushButton::clicked,this,&Window::showShortcutsDialog);
    bar->addWidget(shortcutsBtn);
    themeButton=new QPushButton;
    themeButton->setObjectName("theme");
    themeButton->setFixedSize(28,28);
    bar->addWidget(themeButton);
    auto mainPane=new QWidget;
    mainPane->setObjectName("workspacePane");
    mainPane->setMinimumWidth(590);
    layout->addWidget(mainPane);
    layout->setStretchFactor(0,0);
    layout->setStretchFactor(1,1);
    auto body=pageLayout=new QVBoxLayout(mainPane);
    body->setContentsMargins(20,16,20,15);
    body->setSpacing(10);
    auto tools=new QHBoxLayout;
    tools->setObjectName("workspaceHeadingRow");
    tools->setSpacing(10);
    body->addLayout(tools);
    heading=label("heading");
    heading->setMinimumHeight(35);
    tools->addWidget(heading);
    overviewCrumb=label("overviewCrumb"); tools->addWidget(overviewCrumb);
    count=label("count");
    count->setFixedHeight(30);
    count->setAlignment(Qt::AlignVCenter|Qt::AlignLeft);
    count->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    tools->addWidget(count);
    tools->addStretch();
    tools->addWidget(open);
    tools->addWidget(simulateButton);
    auto parameterSearch=new QPushButton("搜索源文件");
    parameterSearch->setObjectName("parameterSearch");
    parameterSearch->setIcon(studioGlyph(-6,QColor("#536981"),devicePixelRatioF()));
    tools->addWidget(parameterSearch);
    parameterSearch->hide();
    connect(parameterSearch,&QPushButton::clicked,this,[this]{
        if (auto command=findChild<QAction*>("searchProjectSource")) command->trigger();
    });
    auto* queryField=new TableFilter;
    filter=queryField;
    filter->setObjectName("filter");
    // A standard trailing action clears the query without an opacity
    // animation invalidating the input on subsequent keystrokes.
    auto clearQuery=filter->addAction(studioGlyph(-9,QColor("#172B45"),devicePixelRatioF()),QLineEdit::TrailingPosition);
    clearQuery->setText("清除筛选");
    // Keep the icon in the layout so first input only changes its enabled state.
    clearQuery->setEnabled(false);
    connect(clearQuery,&QAction::triggered,this,[this,clearQuery]{
        if (currentPage()==Ports) {
            {
                const QSignalBlocker d(portDirection),p(portPurpose),q(filter);
                portDirection->setCurrentIndex(0);
                portPurpose->setCurrentIndex(0);
                filter->clear();
            }
            updateFilter();
            clearQuery->setEnabled(false);
        } else filter->clear();
        filter->setFocus();
    });

    filter->setPlaceholderText("筛选当前表格   Ctrl+F");
    filter->setAccessibleName("筛选当前表格");
    filter->setToolTip("Ctrl+F 搜索，Esc 清除筛选");
    filter->setMinimumWidth(180);
    filter->setMinimumHeight(38);
    auto searchIcon=filter->addAction(studioGlyph(-6,QColor("#536981"),devicePixelRatioF()),QLineEdit::LeadingPosition);
    searchIcon->setText("按名称、用途或声明搜索");
    auto searchRow=new QWidget;
    searchRow->setObjectName("sharedSearch");
    auto searchLayout=new QGridLayout(searchRow);
    searchLayout->setContentsMargins(0,0,0,0);
    searchLayout->setSpacing(10);
    searchLayout->addWidget(filter,0,0);
    searchLayout->setColumnStretch(0,1);
    portFilters=new QWidget;
    auto portFilterRow=new QHBoxLayout(portFilters);
    portFilterRow->setContentsMargins(0,0,0,0);
    portFilterRow->setSpacing(10);
    portDirection=new QComboBox;
    portDirection->setObjectName("portDirectionFilter");
    portDirection->setAccessibleName("端口方向");
    portDirection->addItem("全部方向");
    portDirection->addItem("输入","输入");
    portDirection->addItem("输出","输出");
    portDirection->addItem("双向","双向");
    portPurpose=new QComboBox;
    portPurpose->setObjectName("portPurposeFilter");
    portPurpose->setAccessibleName("端口用途");
    portPurpose->addItem("全部用途");
    for(const QString& purpose:QStringList{"时钟","复位","握手","请求","应答","操作码","使能","地址","数据","掩码","状态","追踪标记","其他"})
        portPurpose->addItem(purpose,purpose);
    auto visibleCols=new QPushButton("显示列");
    visibleCols->setObjectName("portColumns");
    auto dutColumns=new QMenu(visibleCols);
    visibleCols->setMenu(dutColumns);
    portFilterRow->addWidget(portDirection);
    portFilterRow->addWidget(portPurpose);
    portFilterRow->addWidget(visibleCols);
    const auto updateClear=[this,clearQuery]{
        const bool selected=currentPage()==Ports && (portDirection->currentIndex()>0 || portPurpose->currentIndex()>0);
        clearQuery->setEnabled(selected || !filter->text().isEmpty());
        clearQuery->setToolTip(selected?"清除搜索、方向和用途":"清除搜索");
    };
    connect(filter,&QLineEdit::textChanged,this,updateClear);
    connect(portDirection,&QComboBox::currentIndexChanged,this,updateClear);
    connect(portPurpose,&QComboBox::currentIndexChanged,this,updateClear);
    searchLayout->addWidget(portFilters,0,1);
    auto searchToggle=new QPushButton("筛选");
    searchToggle->setObjectName("showTableFilter");
    searchToggle->setToolTip("筛选当前表格   Ctrl+F");
    searchToggle->setIcon(studioGlyph(-6,QColor("#536981"),devicePixelRatioF()));
    tools->addWidget(searchToggle);
    connect(searchToggle,&QPushButton::clicked,this,[this,searchRow]{
        if (searchRow->isVisible() && filter->text().isEmpty()) {
            searchRow->hide();
            table->setFocus();
        } else {
            searchRow->show();
            filter->setFocus();
            filter->selectAll();
        }
    });
    auto toggle=new QPushButton("属性");
    toggle->setObjectName("toggleInfo");
    toggle->setToolTip("切换端口详情");
    tools->addWidget(toggle);
    connect(toggle,&QPushButton::clicked,this,[this]{hideInfo=!hideInfo;updateLayout();});
    auto portSample=new QPushButton("设置采样条件");
    portSample->setObjectName("portSample");
    tools->addWidget(portSample);
    tools->addWidget(reload);
    reload->setProperty("workspaceRefresh",true);
    connect(portSample,&QPushButton::clicked,this,&Window::sampleSelection);
    auto portStimulus=new QPushButton("配置随机激励");
    portStimulus->setObjectName("portStimulus");
    tools->addWidget(portStimulus);
    connect(portStimulus,&QPushButton::clicked,this,[this]{
        if (busy || currentPage()!=Ports) return;
        const auto names=table->selectionModel()->selectedRows();
        if (names.size()==1) configurePortStimulus(names.first().data().toString());
        else if (auto batch=findChild<QPushButton*>("batch")) batch->click();
    });
    summary=label("summary");
    summary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    summary->setMaximumHeight(55);
    summary->setWordWrap(true);
    body->addWidget(summary);
    auto split=tableSplit=new WorkspaceSplit("studioMainSplit");
    split->setOrientation(Qt::Vertical);
    auto workTablePane=new QWidget;
    workTablePane->setObjectName("workspaceTablePane");
    auto tableLayout=new QVBoxLayout(workTablePane);
    tableLayout->setContentsMargins(0,0,0,0); tableLayout->setSpacing(0);
    auto parameterHeader=new QWidget;
    parameterHeader->setObjectName("parameterHeader");
    parameterHeader->setFixedHeight(53);
    auto paramTitleRow=new QHBoxLayout(parameterHeader);
    paramTitleRow->setContentsMargins(18,0,18,0);
    paramTitleRow->addWidget(studioLabel("studioSectionTitle","顶层参数"),1);
    paramTitleRow->addWidget(studioLabel("studioMuted","来自 RTL，只读"));
    tableLayout->addWidget(parameterHeader);
    parameterHeader->hide();
    tableLayout->addWidget(split,1);
    contentSplit=new WorkspaceSplit("workspaceContentSplit");
    contentSplit->setChildrenCollapsible(false); contentSplit->setHandleWidth(16);
    body->addWidget(contentSplit,1);
    contentSplit->addWidget(workTablePane);
    auto paramCard=new QFrame;
    paramCard->setObjectName("parameterSourceCard");
    auto paramBody=new QVBoxLayout(paramCard);
    paramBody->setContentsMargins(18,12,18,14);
    paramBody->setSpacing(12);
    auto paramActions=new QHBoxLayout;
    paramActions->addWidget(studioLabel("studioSectionTitle","RTL 声明"));
    paramActions->addWidget(studioLabel("studioMuted","只读"));
    paramActions->addStretch();
    auto sourceLink=new QPushButton("打开源文件");
    sourceLink->setObjectName("studioLink");
    connect(sourceLink,&QPushButton::clicked,this,&Window::showDutSource);
    paramActions->addWidget(sourceLink);
    paramBody->addLayout(paramActions);
    auto paramPath=studioLabel("parameterRtlPath",{});
    paramPath->setFixedHeight(43);
    paramBody->addWidget(paramPath);
    auto paramCode=new RmCodeView;
    paramCode->setObjectName("parameterRtlCode");
    paramCode->useEditor(false);
    paramCode->setMinimumHeight(160);
    paramCode->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    paramBody->addWidget(paramCode,1);
    auto paramFooter=new QHBoxLayout;
    auto note=studioLabel("studioMuted","位宽依据当前解析的参数值。未解析时保留原始表达式。");
    note->setWordWrap(true);
    paramFooter->addWidget(note,1);
    auto returnPorts=new QPushButton("←  返回 DUT 端口");
    connect(returnPorts,&QPushButton::clicked,this,[this]{selectPage(Ports);});
    paramFooter->addWidget(returnPorts);
    paramBody->addLayout(paramFooter);
    auto paramPane=new QScrollArea;
    paramPane->setObjectName("parameterSourcePane");
    paramPane->setFrameShape(QFrame::NoFrame);
    paramPane->setWidgetResizable(true);
    paramPane->setWidget(paramCard);
    body->addWidget(paramPane,1);
    paramPane->hide();

    overview=new OverviewPane;
    body->addWidget(overview,1);
    table=new Grid;
    auto header=new SolidViewport<QHeaderView>(Qt::Horizontal,table);
    header->setSectionsClickable(true);
    // Whole-row selection always spans every column. Keep the header stable.
    header->setHighlightSections(false);
    table->setHorizontalHeader(header);
    table->setObjectName("workingTable");
    header->setSectionsMovable(true);
    header->setStretchLastSection(false);
    rows=new Rows(this);
    proxy=new Search(this);
    proxy->setSourceModel(rows);
    table->setModel(proxy);
    auto* blank=studioLabel("emptyTableHint");
    blank->setParent(table->viewport());
    blank->setAttribute(Qt::WA_TransparentForMouseEvents);
    blank->setAlignment(Qt::AlignCenter);
    blank->setWordWrap(true);
    blank->hide();
    auto* emptyLayout=new QVBoxLayout(table->viewport());
    emptyLayout->setContentsMargins(6,0,6,0);
    emptyLayout->addWidget(blank);
    auto* widths=TableWidths::attach(table,header,true);
    table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setAlternatingRowColors(false);
    table->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setShowGrid(false);
    // Allow Chinese labels to use the application face; the DUT name column
    // uses the fixed font in the delegate rather than forcing every cell mono.
    table->setWordWrap(false);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(45);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->horizontalHeader()->setMinimumSectionSize(42);
    table->horizontalHeader()->setDefaultSectionSize(128);
    table->horizontalHeader()->setSortIndicator(-1,Qt::AscendingOrder);
    table->horizontalHeader()->setSortIndicatorClearable(true);
    table->setSortingEnabled(true);
    split->addWidget(table);
    status=label("status");
    initEditing(body);
    body->insertWidget(2,searchRow);
    timing=new TimingView;
    split->addWidget(timing);
    codeBox=new QWidget;
    auto codeLayout=new QVBoxLayout(codeBox);
    codeLayout->setContentsMargins(0,5,0,0);
    split->addWidget(codeBox);
    split->setChildrenCollapsible(false);
    split->setHandleWidth(9);
    table->setMinimumHeight(92);
    inspector=new Inspector;
    inspector->setObjectName("inspector");
    contentSplit->addWidget(inspector);
    contentSplit->setStretchFactor(0,1);
    contentSplit->setStretchFactor(1,0);
    auto right=new QVBoxLayout(inspector);
    right->setContentsMargins(16,20,16,14);
    right->setSpacing(15);
    portDetails=new PortDetails; right->addWidget(portDetails,1);
    connect(portDetails->viewRtl,&QPushButton::clicked,this,&Window::showDutSource);
    connect(portDetails->editPurpose,&QPushButton::clicked,this,[this]{
        const auto pin=table->currentIndex().siblingAtColumn(0).data().toString();
        showPortPurposeMenu(pin,portDetails->editPurpose->mapToGlobal(portDetails->editPurpose->rect().bottomLeft()));
    });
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
    initCaseModelPane(codeLayout);
    initConfigSurface(body,tools);
    connect(layout,&QSplitter::splitterMoved,this,[this]{
        if (currentPage()==Instructions) updateConfigSurface();
    });
    deleteShortcut=new QPushButton;
    deleteShortcut->setObjectName("deleteSelected");
    deleteShortcut->hide();
    tools->addWidget(deleteShortcut);
    deleteSelection=new QAction(this);
    deleteSelection->setObjectName("deleteSelectionCommand");
    connect(deleteSelection,&QAction::triggered,this,&Window::requestDelete);
    connect(deleteShortcut,&QPushButton::clicked,deleteSelection,&QAction::trigger);
    deleteImpact=new QFrame;
    deleteImpact->setObjectName("deleteImpact");
    auto impact=new QHBoxLayout(deleteImpact);
    impact->setContentsMargins(10,5,10,5);
    deleteTargets=label("deleteTargets");
    deleteTargets->setWordWrap(true);
    impact->addWidget(deleteTargets,1);
    auto noDelete=new QPushButton("取消");
    noDelete->setObjectName("cancelDeletion");
    auto yesDelete=new QPushButton("从草稿删除");
    yesDelete->setObjectName("confirmDeletion");
    impact->addWidget(noDelete);
    impact->addWidget(yesDelete);
    body->insertWidget(3,deleteImpact);
    deleteImpact->hide();
    connect(noDelete,&QPushButton::clicked,this,&Window::clearDeletion);
    connect(yesDelete,&QPushButton::clicked,this,[this]{
        // Release the stored plan before performing it so repeat events cannot
        // execute it twice. Validation in the captured plan precedes mutation.
        auto action=std::move(confirmDeletion);
        clearDeletion();
        if (action) action();
    });
    split->setSizes({125,370,370});
    auto footer=new QFrame;
    footer->setObjectName("footer");
    outer->addWidget(footer);
    footer->setFixedHeight(32);
    auto bottom=new QHBoxLayout(footer);
    bottom->setContentsMargins(19,0,19,0); bottom->setSpacing(14);
    footerPath=label("footerPath");
    bottom->addWidget(footerPath);
    status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bottom->addWidget(status,1);
    connect(new QShortcut(QKeySequence("Ctrl+Shift+D"),this),&QShortcut::activated,railDensity,&QPushButton::click);
    footerNote=label("footerNote");
    footerNote->setText("仿真读取磁盘 SV");
    bottom->addWidget(footerNote);
    viewState=new ViewStateStore(this);
    viewSaveTimer=new QTimer(this);
    viewSaveTimer->setSingleShot(true);
    viewSaveTimer->setInterval(250);
    connect(viewSaveTimer,&QTimer::timeout,this,[this]{viewState->flush();});
    const auto changedView=[this]{
        if (!restoringView && viewPage>=0) rememberView(true);
    };
    connect(header,&QHeaderView::sectionMoved,this,changedView);
    connect(header,&QHeaderView::sectionResized,this,[widths,changedView]{
        if (!widths->adjusting()) changedView();
    });
    connect(header,&QHeaderView::sortIndicatorChanged,this,changedView);
    QSettings settings("SVUT","Studio");
    theme=qBound(0,settings.value("theme",0).toInt(),2);
    fontSize=qBound(12,settings.value("font",14).toInt(),20);
    compact=settings.value("compact",false).toBool();
    auto densityChanged=[this]{
        if (railDensity) railDensity->setText(compact?"表格密度：紧凑":"表格密度：标准");
        table->verticalHeader()->setDefaultSectionSize(qMax(fontMetrics().height()+6,
            compact?32:(width()<1050 && currentPage()==Ports)?40:45));
    };
    connect(railDensity,&QPushButton::clicked,this,[this,densityChanged]{
        compact=!compact;
        QSettings("SVUT","Studio").setValue("compact",compact);
        densityChanged();
        updateConfigSurface();
    });
    connect(themeButton,&QPushButton::clicked,this,[this]{
        theme=(theme+1)%3;
        QSettings("SVUT","Studio").setValue("theme",theme);
        appearance();
        report(theme==0?"已切换为浅色主题":theme==1?"已切换为深色主题":"已切换为跟随系统主题");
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
    initProjectMenu(fileMenu,projectMenu,editMenu);
    const auto fileAction=[&](QString name,QPushButton* button,const QKeySequence& shortcut={}){
        auto action=fileMenu->addAction(name,button,&QPushButton::click);
        if (!shortcut.isEmpty()) action->setShortcut(shortcut);
        connect(fileMenu,&QMenu::aboutToShow,action,[action,button]{
            action->setEnabled(button->isEnabled());
        });
        return action;
    };
    fileAction("审阅回写…",preview,QKeySequence("Ctrl+Return"));
    auto refresh=projectMenu->addAction("重新读取工程",reload,&QPushButton::click);
    refresh->setShortcut(QKeySequence::Refresh);
    connect(projectMenu,&QMenu::aboutToShow,refresh,[this,refresh]{refresh->setEnabled(reload->isEnabled());});
    auto runAction=verifyMenu->addAction("运行与结果",simulateButton,&QPushButton::click);
    runAction->setShortcut(QKeySequence("Ctrl+J"));
    auto scenarioAction=verifyMenu->addAction("场景编辑器…",this,[this]{
        if (!busy) showScenarioEditor(this,root);
    });
    scenarioAction->setObjectName("scenarioEditor");
    scenarioAction->setStatusTip("编辑逐拍激励，预览和导出 MEMH 向量");
    auto sampleAction=verifyMenu->addAction("为所选输入设置采样",this,&Window::sampleSelection);
    auto stimAction=verifyMenu->addAction("为所选输入配置激励",this,[this,portStimulus]{
        if (currentPage()==Ports) portStimulus->click();
        else if (auto batch=findChild<QPushButton*>("batch")) batch->click();
    });
    connect(verifyMenu,&QMenu::aboutToShow,this,[this,runAction,sampleAction,stimAction,portSample,portStimulus,scenarioAction]{
        scenarioAction->setEnabled(!busy);
        runAction->setEnabled(!root.isEmpty());
        sampleAction->setEnabled(!root.isEmpty() && !busy && currentPage()==Ports && portSample->isEnabled());
        const bool stimBatch=currentPage()==Stimulus && !root.isEmpty() && !busy &&
                             !table->selectionModel()->selectedRows().isEmpty();
        stimAction->setEnabled((!root.isEmpty() && !busy && currentPage()==Ports && portStimulus->isEnabled()) || stimBatch);
    });
    viewMenu->addAction("切换导航",fold,&QPushButton::click);
    viewMenu->addAction("切换主题",themeButton,&QPushButton::click);
    viewMenu->addAction("切换行高",railDensity,&QPushButton::click);
    auto togglePropAction=viewMenu->addAction("切换属性",toggle,&QPushButton::click);
    columnsMenu=viewMenu->addMenu("显示列");
    columnsMenu->setObjectName("viewColumns");
    auto populateColumns=[this](QMenu* menu){
        menu->clear();
        if (currentPage()==Overview || table->isHidden()) return;
        const auto keys=columnKeys(currentPage());
        auto header=table->horizontalHeader();
        for (int c=0;c<proxy->columnCount() && c<keys.size();++c) {
            auto action=menu->addAction(proxy->headerData(c,Qt::Horizontal).toString());
            action->setCheckable(true);
            action->setChecked(!header->isSectionHidden(c));
            action->setEnabled(c!=0);
            connect(action,&QAction::toggled,this,[this,header,c](bool shown){
                header->setSectionHidden(c,!shown);
                if (auto* policy=TableWidths::lookup(table)) policy->refresh();
                rememberView(true);
            });
        }
        menu->addSeparator();
        menu->addAction("重置当前表格布局",this,&Window::resetCurrentView);
    };
    connect(columnsMenu,&QMenu::aboutToShow,this,[populateColumns,menu=columnsMenu]{populateColumns(menu);});
    connect(dutColumns,&QMenu::aboutToShow,this,[populateColumns,dutColumns]{populateColumns(dutColumns);});
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header,&QHeaderView::customContextMenuRequested,this,[this,header,populateColumns](const QPoint& pos){
        auto menu=new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        if (auto* policy=TableWidths::lookup(table)) policy->addSizeActions(menu,header->logicalIndexAt(pos));
        auto* shown=menu->addMenu("显示列");
        populateColumns(shown);
        menu->addAction("恢复默认",this,&Window::resetCurrentView);
        menu->popup(header->mapToGlobal(pos));
    });
    auto resetLayoutAction=viewMenu->addAction("重置当前表格布局",this,&Window::resetCurrentView);
    connect(viewMenu,&QMenu::aboutToShow,this,[this,togglePropAction,resetLayoutAction]{
        const int p=currentPage();
        const bool hasTable=!root.isEmpty() && (p==Ports || p==Parameters || p==Instructions || p==Stimulus || p==Cases);
        togglePropAction->setEnabled(p==Ports);
        columnsMenu->setEnabled(hasTable);
        resetLayoutAction->setEnabled(hasTable);
    });
    helpMenu->addAction("快捷键速查…",this,&Window::showShortcutsDialog);
    helpMenu->addAction("验证工作台说明",this,[this]{
        report("打开工程 → 配置端口、指令和激励 → 选择用例 → 运行与结果。GUI 修改自动暂存，审阅回写确认后更新磁盘 SV。");
    });
    const std::array<Page,4> pagesToOpen{Ports,Instructions,Stimulus,Cases};
    for (int i=0;i<4;++i) connect(overview->step(i),&QPushButton::clicked,this,[this,page=pagesToOpen[i]]{selectPage(page);});
    connect(overview->primaryAction(),&QPushButton::clicked,this,&Window::activateOverviewPrimary);
    connect(overview->openButton,&QPushButton::clicked,open,&QPushButton::click);
    connect(overview->historyAction(),&QPushButton::clicked,this,[this]{ selectPage(History); });
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table,&QTableView::customContextMenuRequested,this,&Window::showTableMenu);
    const auto parameterReferences=[this](const QModelIndex& cell){
        if (busy || root.isEmpty() || currentPage()!=Parameters || cell.column()!=4 ||
            cell.data().toString().isEmpty()) return;
        const auto refs=cell.siblingAtColumn(3).data().toString().split(", ",Qt::SkipEmptyParts);
        if (refs.isEmpty()) return;
        const QSet<QString> pins(refs.begin(),refs.end());
        selectPage(Ports);
        portDirection->setCurrentIndex(0);
        portPurpose->setCurrentIndex(0);
        filter->clear();
        QItemSelection matching;
        QModelIndex first;
        const auto model=table->model();
        for (int row=0;row<model->rowCount();++row) {
            const auto index=model->index(row,0);
            if (!pins.contains(index.data().toString())) continue;
            if (!first.isValid()) first=index;
            matching.select(index,index.siblingAtColumn(model->columnCount()-1));
        }
        table->selectionModel()->select(matching,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
        if (first.isValid()) {
            table->selectionModel()->setCurrentIndex(first,QItemSelectionModel::NoUpdate);
            table->scrollTo(first);
        }
    };
    connect(table,&QTableView::clicked,this,parameterReferences);
    connect(table,&QTableView::activated,this,parameterReferences);
    appearance();
    densityChanged();
    connect(reload,&QPushButton::clicked,this,[this]{ openProject(root); });
    initReviewPane(pageLayout);
    connect(nav,&QListWidget::currentRowChanged,this,[this]{showPage(currentPage());});
    auto findTable=viewMenu->addAction("搜索当前表格",this,[this]{
        const int page=currentPage();
        if (page==Regression && runPage) {
            if (auto* search=runPage->findChild<QLineEdit*>("consoleSearch")) {
                search->setFocus();
                search->selectAll();
                return;
            }
        }
        if (page==Instructions && !rmOpen) {
            auto* pins=conditionPanel->findChild<QTableView*>("conditionPins");
            auto* query=conditionPanel->findChild<QLineEdit*>("conditionSearch");
            if (query && (query->hasFocus() || (pins && pins->hasFocus()))) {
                query->setFocus();
                query->selectAll();
                return;
            }
        }
        if (page==Cases) {
            caseSearchExpanded=true;
            fitCasePane();
        } else if (page==Instructions || page==Stimulus || page==Parameters) {
            if (auto search=findChild<QWidget*>("sharedSearch")) search->show();
        }
        if (page!=Ports && page!=Cases && page!=Instructions && page!=Stimulus && page!=Parameters) return;
        if (filter->isVisible()) {filter->setFocus(); filter->selectAll();}
    });
    findTable->setShortcut(QKeySequence::Find);
    queryField->escape=[this,clearQuery,searchRow]{
        if (clearQuery->isEnabled()) {clearQuery->trigger();return;}
        if (currentPage()!=Ports) searchRow->hide();
        if (currentPage()==Cases) caseSearchExpanded=false;
        table->setFocus();
    };
    connect(filter,&QLineEdit::textChanged,this,&Window::updateFilter);
    connect(portDirection,&QComboBox::currentIndexChanged,this,&Window::updateFilter);
    connect(portPurpose,&QComboBox::currentIndexChanged,this,&Window::updateFilter);
    connect(table->selectionModel(),&QItemSelectionModel::currentRowChanged,this,[this]{
        summary->hide();
        refreshDetails();
    });
    connect(table,&QTableView::doubleClicked,this,[this](const QModelIndex& index){
        if (currentPage()==Stimulus && index.isValid() && table->currentIndex().row()==index.row())
            focusStimulusEditor();
    });
    auto* editStimulus=new QShortcut(QKeySequence(Qt::Key_F2),table);
    editStimulus->setContext(Qt::WidgetShortcut);
    connect(editStimulus,&QShortcut::activated,this,[this]{
        if (currentPage()==Stimulus) focusStimulusEditor();
        else if (table->currentIndex().flags().testFlag(Qt::ItemIsEditable)) table->edit(table->currentIndex());
    });
    connect(table->selectionModel(),&QItemSelectionModel::selectionChanged,this,&Window::updateActions);
    viewNarrow=width()<1050;
    selectPage(Overview);
}

int Window::currentPage() const {
    const auto row=nav->currentRow();
    return row<0 || !nav->currentItem() ? -1 : nav->currentItem()->data(Qt::UserRole).toInt();
}

void Window::selectPage(int page) {
    for (int row=0;row<nav->count();++row) {
        if (nav->item(row)->data(Qt::UserRole).toInt()==page) {
            nav->setCurrentRow(row);
            return;
        }
    }
}

void Window::selectPageKey(const QString& key) {
    // Old view/layout data stays on disk. An obsolete route must not become
    // the page whose numeric ordinal happened to follow it.
    if (key=="issues") return selectPage(Overview);
    for (const auto& entry:navigationOrder) if (pageKey(entry.page)==key) return selectPage(entry.page);
    selectPage(Overview);
}

void Window::jumpFromRun(const Jump& jump) {
    if (jump.target==Jump::TrialRun) {
        if (busy || root.isEmpty()) return;
        if (pendingCaseInput() || configPanelEditing())
            return report("请先应用页面编辑，再准备草稿副本。");
        if (stale) return report("工程已外部变更，请先重新载入。");
        if (autoDraftInFlight) return report("正在保存草稿，请待保存完成后试跑。");
        if (autoDraftTimer) autoDraftTimer->stop();
        busy=true;
        const auto message=showDraftTrial(this,root,document,lastRun.get());
        busy=false;
        if (autoDraftDirty) scheduleAutoDraft();
        report(message);
        return;
    }
    if (jump.target==Jump::Preview) return preview->click();
    if (jump.target==Jump::RunHistory) return selectPage(History);
    if (jump.target==Jump::CaseList) return selectPage(Cases);
    if (jump.target==Jump::None) return;
    selectPage(Cases);
    filter->clear();
    for (int r=0;r<proxy->rowCount();++r) {
        const auto idx=proxy->index(r,0);
        auto name=idx.data().toString();
        if (idx.siblingAtColumn(2).data().toString()=="本工程生成（v4）") {
            name=name.toLower();
            if (!name.startsWith("tc_")) name.prepend("tc_");
        }
        if (name!=jump.testcase) continue;
        auto* selection=table->selectionModel();
        selection->select(idx,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
        selection->setCurrentIndex(idx,QItemSelectionModel::NoUpdate);
        table->scrollTo(idx);
        if (jump.target==Jump::Timing) {
            followSelection();
            if (currentPage()==Instructions && table->currentIndex().isValid()) {
                rmOpen=false;
                configTimingOpen=true;
                switchInstructionMode(false);
                QTimer::singleShot(0,this,[this]{
                    if (currentPage()!=Instructions || rmOpen || !configTimingOpen) return;
                    ensureInstructionVisible(timing);
                    timing->setFocus(Qt::OtherFocusReason);
                });
            }
        }
        if (!jump.context.isEmpty()) {
            summary->setText(jump.context);
            summary->setToolTip(jump.context.toHtmlEscaped());
            summary->show();
        }
        return;
    }
    table->setCurrentIndex({});
    report("当前配置找不到对应的用例    "+jump.testcase);
}

void Window::restoreRunSurface() {
    if (runPage) runPage->hide();
    if (runHistory) runHistory->hide();
    for (const auto& w:hiddenForRun) if (w) w->show();
    hiddenForRun.clear();
}

namespace {
QString historyKind(RunKind kind) {
    switch (kind) {
    case RunKind::Single: return "单次仿真";
    case RunKind::Regression: return "回归";
    case RunKind::Replay: return "重试 / 调试";
    case RunKind::Tool: return "工具操作";
    }
    return "未识别";
}

QString historyTaskState(TaskState state) {
    switch (state) {
    case TaskState::Passed: return "通过";
    case TaskState::Failed: return "失败";
    case TaskState::Error: return "执行异常";
    case TaskState::Timeout: return "超时";
    case TaskState::Unchecked: return "未校验";
    default: return taskStateLabel(state);
    }
}

QString historyResult(const RunHistoryEntry& entry) {
    const auto& sum=entry.summary;
    if (!sum.counts.applicable)
        return entry.state.isEmpty()?"工具操作 · 不适用":entry.state+" · 不适用";
    if (!sum.counts.collected) return "未采集";
    if (sum.counts.running || sum.counts.queued) return "运行中";
    const auto& counts=sum.counts;
    if (sum.process==ProcessDisposition::Stopped) return "已停止";
    if (sum.process==ProcessDisposition::CompileFailed) return "编译失败";
    if (sum.process==ProcessDisposition::Crashed || sum.process==ProcessDisposition::LaunchFailed) return "执行异常";
    if (counts.unpassed>0) return "未通过";
    if (counts.unknown>0) return "证据不足";
    if (counts.tasks>0 && counts.passed==counts.tasks) return "通过";
    return entry.state.isEmpty()?"未采集":entry.state;
}

QStringList historyCells(const RunHistoryEntry& entry) {
    const auto& sum=entry.summary;
    const auto& req=sum.request;
    const auto& c=sum.counts;
    const auto count=[&](int value){return !c.applicable?QString("不适用"):c.collected?QString::number(value):QString("未采集");};
    QSet<QString> cases,seenSeed;
    QStringList seeds;
    auto collect=[&](const RunPair& pair) {
        if (!pair.first.isEmpty() && pair.first.compare("all",Qt::CaseInsensitive)!=0) cases.insert(pair.first);
        if (!pair.second.isEmpty() && !seenSeed.contains(pair.second)) {
            seenSeed.insert(pair.second);
            seeds.append(pair.second);
        }
    };
    collect({req.testcase,req.seed});
    for (const auto& pair:req.pairs) collect(pair);
    for (const auto& item:sum.tasks) collect(item.pair);
    const auto local=QDateTime::fromString(entry.at,Qt::ISODateWithMs).toLocalTime();
    const auto when=local.isValid()?local.toString("yyyy-MM-dd HH:mm:ss"):QString("未采集");
    const auto elapsed=sum.elapsedMs>=0 && (sum.elapsedMs>0 || sum.process!=ProcessDisposition::Pending)?
        QString::number(sum.elapsedMs/1000.0,'f',3)+" s":QString("未采集");
    auto kind=historyKind(req.kind);
    if (entry.sessionOnly) kind+="（仅本次会话）";
    // Number of requested tasks can be proven independently of outcomes;
    // in particular an old single-run snapshot kept one exact TC / seed.
    const auto knownTasks=c.tasks>0 || !req.pairs.isEmpty() || c.collected;
    const auto taskTotal=knownTasks?QString::number(qMax<qsizetype>(c.tasks,req.pairs.size())):QString("未采集");
    auto seedCell=seeds.isEmpty()?QString("未采集"):seeds.join(' ');
    if (seeds.size()>4) seedCell=seeds.mid(0,3).join(' ')+QString(" 等 %1 个").arg(seeds.size());
    return {kind,when,historyResult(entry),
        c.applicable?(cases.isEmpty()?"未采集":QString::number(cases.size())):"不适用",
        c.applicable?taskTotal:"不适用",c.applicable?seedCell:"不适用",
        count(c.passed),count(c.unpassed),count(c.stopped),count(c.cancelled),count(c.unknown),
        elapsed,count(c.running),count(c.queued)};
}

class RunHistoryBoard final : public QWidget {
public:
    RunHistoryBoard(QWidget* parent,QString project,std::function<void(Jump)> jump,
                    std::function<void(HistoryIntent)> stageRetry,std::function<void()> backToRun)
        : QWidget(parent),project(std::move(project)),navigate(std::move(jump)),stage(std::move(stageRetry)) {
        setObjectName("runHistory");
        setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
        auto* layout=new QVBoxLayout(this);
        layout->setContentsMargins(0,0,0,0);
        layout->setSpacing(10);
        auto* head=new QHBoxLayout;
        head->addWidget(label("回归历史","heading"));
        head->addWidget(count=label({},"summary"),1);
        count->setObjectName("runHistoryCount");
        auto back=button("返回运行与结果","runHistoryBack");
        head->addWidget(back);
        layout->addLayout(head);
        connect(back,&QPushButton::clicked,this,std::move(backToRun));
        split=new WorkspaceSplit("historyCards");
        split->setHandleWidth(14);
        layout->addWidget(split,1);

        auto* top=card();
        auto* tools=new QHBoxLayout;
        tools->addWidget(label("运行记录","module"),1);
        previousPage=button("加载更早记录","runHistoryMore");
        auto refresh=button("刷新","runHistoryRefresh");
        tools->addWidget(previousPage);
        tools->addWidget(refresh);
        top->addLayout(tools);
        scope=label({},"summary");
        scope->setObjectName("runHistoryScope");
        top->addWidget(scope);
        table=grid("runHistoryList",{"类型","运行时间","最终状态","用例数","任务数","原始种子","通过","未通过","停止","取消","未知","耗时","运行中","排队"},
            {"kind","time","verdict","cases","tasks","seeds","passed","failed","stopped","cancelled","unknown","elapsed","running","queued"});
        table->setMinimumHeight(100);
        top->addWidget(table,1);
        table->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(table,&QTreeWidget::customContextMenuRequested,this,[this](QPoint pos) {
            if (auto* row=table->itemAt(pos)) table->setCurrentItem(row);
            else return;
            auto* menu=new QMenu(table);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->addAction("复制运行标识",this,[this]{
                if (auto* e=entry()) QApplication::clipboard()->setText(e->summary.request.runId);
            });
            menu->popup(table->viewport()->mapToGlobal(pos));
        });

        auto* detail=card();
        detailCard=detail->parentWidget();
        auto* detailHeader=new QHBoxLayout;
        detailHeader->addWidget(label("运行详情","module"));
        detailHeader->addWidget(identity=label({},"summary"),1);
        identity->setObjectName("runHistoryIdentity");
        identity->setWordWrap(false);
        identity->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        detail->addLayout(detailHeader);
        compareNotice=label("没有可比较的上次回归","summary");
        compareNotice->setObjectName("runHistoryCompareStatus");
        compareNotice->setWordWrap(false);
        compareNotice->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        detail->addWidget(compareNotice);
        tabs=new QTabWidget;
        tabs->setObjectName("runHistoryTabs");
        detail->addWidget(tabs,1);

        auto detailPage=new QWidget;
        auto taskLayout=new QVBoxLayout(detailPage);
        taskLayout->setContentsMargins(0,4,0,0);
        taskLayout->setSpacing(4);
        auto* taskBar=new QWidget;
        taskBar->setFixedHeight(32);
        auto taskTools=new QHBoxLayout(taskBar);
        taskTools->setContentsMargins(0,0,0,0);
        taskTools->addWidget(taskCount=label({},"summary"),1);
        taskCount->setObjectName("runHistoryTaskCount");
        taskCount->setWordWrap(false);
        moreTasks=button("加载更多任务","runHistoryMoreTasks");
        nextFailure=button("定位未通过","runHistoryNextFailure");
        nextFailure->setToolTip("从当前任务向后查找未通过项，包含尚未展开的任务");
        nextFailure->setAccessibleName("定位下一个未通过的任务");
        taskTools->addWidget(nextFailure);
        taskTools->addWidget(moreTasks);
        taskLayout->addWidget(taskBar);
        auto evidenceSplit=new WorkspaceSplit("historyTaskEvidence");
        evidenceSplit->setHandleWidth(12);
        // The navigation actions stay reachable even if a short window
        // needs to scroll the task list and evidence together.
        auto* taskScroll=new QScrollArea;
        taskScroll->setObjectName("runHistoryTaskScroll");
        taskScroll->setFrameShape(QFrame::NoFrame);
        taskScroll->setWidgetResizable(true);
        taskLayout->addWidget(taskScroll,1);
        tasks=grid("runHistoryTasks",{"原始用例","原始种子","任务状态","采集来源"},
            {"name","seed","status","source"});
        tasks->setMinimumSize(200,90);
        evidenceSplit->addWidget(tasks);
        auto evidencePanel=new QWidget;
        auto eBox=new QVBoxLayout(evidencePanel);
        eBox->setContentsMargins(0,0,0,0);
        eBox->setSpacing(4);
        taskIdentity=label({},"summary");
        taskIdentity->setObjectName("runHistoryTaskIdentity");
        eBox->addWidget(taskIdentity);
        auto actions=new QHBoxLayout;
        locateCase=button("用例","runHistoryLocateCase");
        locateCase->setToolTip("定位当前工程中的同名注册用例。");
        retry=button("当前重跑","runHistoryStageRetry");
        retry->setToolTip("准备在当前磁盘工程重跑，不自动启动。");
        exact=button("原样复现","runHistoryStageExact");
        openLog=button("原日志","runHistoryOpenLog");
        wave=button("波形路径","runHistoryWave");
        for (auto* b:{locateCase,retry,exact,openLog,wave}) actions->addWidget(b);
        eBox->addLayout(actions);
        evidenceNote=label({},"summary");
        evidenceNote->setObjectName("runHistoryEvidenceStatus");
        evidenceNote->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Minimum);
        eBox->addWidget(evidenceNote);
        evidence=terminal("runHistoryEvidence");
        evidence->setMinimumHeight(62);
        eBox->addWidget(evidence,1);
        evidenceSplit->addWidget(evidencePanel);
        this->evidenceSplit=evidenceSplit;
        taskScroll->setWidget(evidenceSplit);
        tabs->addTab(detailPage,"任务与证据");

        auto comparePage=new QWidget;
        auto compareLayout=new QVBoxLayout(comparePage);
        compareLayout->setContentsMargins(0,8,0,0);
        compareLayout->setSpacing(7);
        comparePicker=new QWidget;
        auto compareTools=new QHBoxLayout(comparePicker);
        compareTools->setContentsMargins(0,0,0,0);
        compareTools->addWidget(baselineLabel=label("比较基准","summary"));
        baseline=new QComboBox;
        baseline->setObjectName("runHistoryBaseline");
        baseline->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        compareTools->addWidget(baseline,1);
        moreCompare=button("加载更多比较项","runHistoryMoreCompare");
        compareTools->addWidget(moreCompare);
        compareLayout->addWidget(comparePicker);
        compareSummary=label({},"summary");
        compareSummary->setObjectName("runHistoryCompareSummary");
        compareLayout->addWidget(compareSummary);
        comparison=grid("historyComparison",{"原始用例","原始种子","基准状态","当前状态","变化"},
            {"name","seed","prior","current","evidence"});
        compareLayout->addWidget(comparison,1);
        auto* compareScroll=new QScrollArea;
        compareScroll->setObjectName("runHistoryCompareScroll");
        compareScroll->setFrameShape(QFrame::NoFrame);
        compareScroll->setWidgetResizable(true);
        compareScroll->setWidget(comparePage);
        tabs->addTab(compareScroll,"运行对比");

        auto excerptPage=new QWidget;
        auto excerptLayout=new QVBoxLayout(excerptPage);
        excerptLayout->setContentsMargins(0,8,0,0);
        excerptLayout->addWidget(label("终端摘录仅供回看，不代表已验证的原始日志，也不能用来推断失败拍。","summary"));
        excerpt=terminal("runHistoryLog");
        excerptLayout->addWidget(excerpt,1);
        tabs->addTab(excerptPage,"终端摘录");

        const auto revealTask=[this,taskScroll]{
            QTimer::singleShot(0,taskScroll,[this,taskScroll]{
                if (!tasks->isVisible() || !tasks->currentItem()) return;
                const auto rect=tasks->visualItemRect(tasks->currentItem());
                const auto pt=tasks->viewport()->mapTo(taskScroll->widget(),rect.center());
                taskScroll->ensureVisible(pt.x(),pt.y(),0,rect.height()/2+2);
            });
        };
        connect(nextFailure,&QPushButton::clicked,this,[this,revealTask]{
            const auto* current=entry();
            if (!current || !current->summary.counts.collected) return;
            if (tabs && tabs->currentIndex()!=0) tabs->setCurrentIndex(0);
            const auto& list=current->summary.tasks;
            QList<int> failIndices;
            for (int i=0;i<list.size();++i)
                if (isRetryableVerdict(list.at(i).state)) failIndices<<i;
            if (failIndices.isEmpty()) return;
            const int currentIdx=tasks->indexOfTopLevelItem(tasks->currentItem());
            if (failIndices.size()==1 && currentIdx==failIndices.first()) {
                auto* row=tasks->topLevelItem(currentIdx);
                if (row) {
                    tasks->scrollToItem(row,QAbstractItemView::PositionAtCenter);
                    revealTask();
                }
                if (!failureLines.isEmpty() && jumpToFailureLine(failureLineIndex+1)) {
                    const auto note=QString("已定位未通过（第 1/1 项 · 错误点 %1/%2，第 %3 行）")
                        .arg(failureLineIndex+1).arg(failureLines.size()).arg(failureLines.at(failureLineIndex)+1);
                    evidenceNote->setText(note);
                    evidenceNote->setToolTip(note.toHtmlEscaped());
                } else {
                    const auto note=QString("已定位未通过任务（第 1/1 项）");
                    evidenceNote->setText(note);
                    evidenceNote->setToolTip(note.toHtmlEscaped());
                }
                return;
            }
            int nextOrder=0;
            for (int k=0;k<failIndices.size();++k) {
                if (failIndices.at(k)>currentIdx) {nextOrder=k;break;}
            }
            const int i=failIndices.at(nextOrder);
            if (i>=tasks->topLevelItemCount()) {
                taskLimit=(i/2000+1)*2000;
                appendTasks();
            }
            auto* row=tasks->topLevelItem(i);
            if (row==tasks->currentItem()) taskSelected();
            else tasks->setCurrentItem(row);
            tasks->scrollToItem(row,QAbstractItemView::PositionAtCenter);
            tasks->setFocus();
            revealTask();
            QString note=QString("已定位未通过（第 %1/%2 项").arg(nextOrder+1).arg(failIndices.size());
            if (!failureLines.isEmpty() && jumpToFailureLine(0)) {
                note+=QString(" · 第 %1 行").arg(failureLines.at(0)+1);
            }
            note+="）";
            evidenceNote->setText(note);
            evidenceNote->setToolTip(note.toHtmlEscaped());
        });
        connect(tabs,&QTabWidget::currentChanged,this,[this](int index){
            if (index==1 && comparisonPending) renderComparison();
        });
        connect(previousPage,&QPushButton::clicked,this,[this]{pageSize+=32;reload();});
        connect(refresh,&QPushButton::clicked,this,[this]{reload();});
        connect(table,&QTreeWidget::currentItemChanged,this,[this]{runSelected();});
        connect(tasks,&QTreeWidget::currentItemChanged,this,[this]{taskSelected();});
        connect(moreTasks,&QPushButton::clicked,this,[this]{taskLimit+=2000;appendTasks();});
        connect(baseline,&QComboBox::currentIndexChanged,this,[this]{compareLimit=2000;renderComparison();});
        connect(moreCompare,&QPushButton::clicked,this,[this]{compareLimit+=2000;renderComparison();});
        connect(locateCase,&QPushButton::clicked,this,[this] {
            if (const auto pair=selectedPair();!pair.first.isEmpty() && navigate)
                navigate({Jump::Case,pair.first,"历史用例 · 原始 seed "+pair.second});
        });
        for (auto* action:{retry,exact}) connect(action,&QPushButton::clicked,this,[this,action]{
            const auto* e=entry();
            if (!e || !stage || !retryable(*e)) return;
            const auto& request=e->summary.request;
            if (action==exact && !sourceChange(*e).isEmpty()) {
                taskSelected();
                return;
            }
            stage({request.runId,request.transactions,selectedPair(),e->source,action==exact});
        });
        connect(openLog,&QPushButton::clicked,this,[this]{taskSelected();});
        connect(wave,&QPushButton::clicked,this,[this]{
            const auto pair=selectedPair();
            if (auto* e=entry();e && !pair.first.isEmpty()) {
                const auto proof=verifyHistoryEvidence(this->project,*e,pair,true);
                if (!proof.wavePath.isEmpty() && proof.waveProblem.isEmpty()) {
                    QApplication::clipboard()->setText(proof.wavePath);
                    const auto note=QString("已复制波形路径：%1").arg(proof.wavePath);
                    evidenceNote->setText(note);
                    evidenceNote->setToolTip(note.toHtmlEscaped());
                } else taskSelected();
            }
        });
        clearEvidence();
    }

    void reload() {
        const auto id=entry()?entry()->summary.request.runId:QString{};
        const auto pair=selectedPair();
        const auto oldBaseline=baseline->currentText();
        {
            const QSignalBlocker block(table);
            table->clear();
            data=readRunHistory(project,pageSize);
            QTreeWidgetItem* retained=nullptr;
            for (int i=0;i<data.entries.size();++i) {
                const auto& e=data.entries.at(i);
                auto* row=makeRow(table,historyCells(e));
                row->setData(0,Qt::UserRole,i);
                row->setToolTip(0,e.summary.request.runId+"  ·  "+e.summary.request.target);
                if (!id.isEmpty() && e.summary.request.runId==id) retained=row;
            }
            if (retained || table->topLevelItemCount())
                table->setCurrentItem(retained?retained:table->topLevelItem(0));
        }
        count->setText(QString("已显示 %1 / %2 条").arg(data.entries.size()).arg(data.total));
        QString description=data.entries.isEmpty()?
            "此项目没有已保存的本机运行记录。只读取当前工程的历史，不扫描工程日志。":
            "只读记录 · 当前工程本机历史";
        if (data.skipped) description+=QString("  ·  跳过 %1 条：%2").arg(data.skipped).arg(data.skipReasons.join("； "));
        scope->setVisible(data.entries.isEmpty() || data.skipped>0);
        scope->setText(description);
        scope->setToolTip(description.toHtmlEscaped());
        previousPage->setVisible(data.entries.size()<data.total);
        detailCard->setVisible(!data.entries.isEmpty());
        preservePair=pair;
        preserveBaseline=oldBaseline;
        runSelected();
    }

protected:
    void resizeEvent(QResizeEvent* e) override {
        QWidget::resizeEvent(e);
        split->configure("history/list-details",Qt::Vertical,width()<900,3600);
        const bool narrow=width()<780;
        evidenceSplit->configure("history/tasks-evidence",narrow?Qt::Vertical:Qt::Horizontal,narrow,4300);
    }
private:
    QString project;
    std::function<void(Jump)> navigate;
    std::function<void(HistoryIntent)> stage;
    RunHistoryPage data;
    QTabWidget* tabs=nullptr;
    QPushButton* nextFailure=nullptr;
    bool comparisonPending=false;
    QWidget *detailCard=nullptr,*comparePicker=nullptr;
    QTreeWidget *table=nullptr,*tasks=nullptr,*comparison=nullptr;
    QLabel *count=nullptr,*scope=nullptr,*identity=nullptr,*compareNotice=nullptr,*taskCount=nullptr,
           *taskIdentity=nullptr,*evidenceNote=nullptr,*compareSummary=nullptr,*baselineLabel=nullptr;
    QPushButton *previousPage=nullptr,*moreTasks=nullptr,*moreCompare=nullptr,*locateCase=nullptr,
                *openLog=nullptr,*wave=nullptr,*retry=nullptr,*exact=nullptr;
    QComboBox* baseline=nullptr;
    QPlainTextEdit *excerpt=nullptr,*evidence=nullptr;
    WorkspaceSplit *split=nullptr,*evidenceSplit=nullptr;
    RunPair preservePair;
    QString preserveBaseline;
    int pageSize=32, taskLimit=2000, compareLimit=2000;
    QList<int> failureLines;
    int failureLineIndex=-1;

    static QLabel* label(const QString& text,const char* name) {
        auto* result=new QLabel(text);
        result->setTextFormat(Qt::PlainText);
        result->setObjectName(name);
        result->setWordWrap(true);
        return result;
    }
    static QPlainTextEdit* terminal(const char* name) {
        auto* result=new QPlainTextEdit;
        result->setObjectName(name);
        result->setReadOnly(true);
        result->setLineWrapMode(QPlainTextEdit::NoWrap);
        result->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        result->setMinimumHeight(82);
        return result;
    }
    static QPushButton* button(const QString& title,const char* name) {
        auto* result=new QPushButton(title);
        result->setObjectName(name);
        result->setAutoDefault(false);
        return result;
    }
    QVBoxLayout* card() {
        auto* frame=new QFrame;
        frame->setObjectName("runCard");
        auto* box=new QVBoxLayout(frame);
        box->setContentsMargins(14,12,14,12);
        box->setSpacing(8);
        split->addWidget(frame);
        return box;
    }
    static QTreeWidget* grid(const char* name,const QStringList& headers,const QStringList& keys) {
        auto* result=new QTreeWidget;
        result->setObjectName(name);
        result->setHeaderLabels(headers);
        result->setRootIsDecorated(false);
        result->setUniformRowHeights(true);
        result->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        result->setSelectionBehavior(QAbstractItemView::SelectRows);
        result->setSelectionMode(QAbstractItemView::SingleSelection);
        result->setTextElideMode(Qt::ElideRight);
        result->header()->setSectionsMovable(false);
        result->header()->setStretchLastSection(false);
        TableWidths::attach(result,result->header())->configure(QString::fromLatin1(name),keys,false);
        return result;
    }
    static QTreeWidgetItem* makeRow(QTreeWidget* into,const QStringList& cells) {
        auto* result=new QTreeWidgetItem(into,cells);
        for (int col=0;col<cells.size();++col) result->setToolTip(col,cells.at(col).toHtmlEscaped());
        return result;
    }
    const RunHistoryEntry* entry() const {
        auto* row=table->currentItem();
        const auto i=row?row->data(0,Qt::UserRole).toInt():-1;
        return i>=0 && i<data.entries.size()?&data.entries.at(i):nullptr;
    }
    RunPair selectedPair() const {
        auto* row=tasks->currentItem();
        return row?RunPair{row->text(0),row->text(1)}:RunPair{};
    }
    static bool comparable(const RunHistoryEntry& e) {
        return e.summary.request.kind==RunKind::Regression && !e.summary.tasks.isEmpty() &&
            e.summary.counts.collected;
    }
    void runSelected() {
        auto* e=entry();
        taskLimit=compareLimit=2000;
        nextFailure->setVisible(e && e->summary.counts.collected &&
            std::any_of(e->summary.tasks.cbegin(),e->summary.tasks.cend(),
                        [](const RunTask& task){return isRetryableVerdict(task.state);}));
        tasks->clear();
        comparison->clear();
        clearEvidence();
        if (e) {
            const auto& req=e->summary.request;
            identity->setText(req.runId+(req.parentRun.isEmpty()?QString():"  ·  父运行 "+req.parentRun)+
                (e->retryMode.isEmpty()?QString():"  ·  "+e->retryMode)+
                (e->retryDifference.isEmpty()?QString():"  ·  "+e->retryDifference)+
                (req.transactions.isEmpty()?QString():"  ·  事务数 "+req.transactions)+
                (req.requestedJobs>0?QString("  ·  并行请求 %1 / 实际 %2").arg(req.requestedJobs).arg(req.effectiveJobs):QString())+
                (e->summary.reason.isEmpty()?QString():"  ·  "+e->summary.reason));
            identity->setToolTip(identity->text().toHtmlEscaped());
            excerpt->setPlainText(e->tail.isEmpty()?"终端摘录未采集。":e->tail);
        } else {
            identity->clear();
            excerpt->setPlainText("本项目没有已保留的运行记录。");
        }
        if (!preservePair.first.isEmpty() && e) {
            const auto& saved=e->summary.tasks;
            const auto found=std::find_if(saved.begin(),saved.end(),[&](const RunTask& t){return t.pair==preservePair;});
            if (found!=saved.end()) taskLimit=qMax(2000,(int(std::distance(saved.begin(),found))/2000+1)*2000);
        }
        appendTasks();
        if (!preservePair.first.isEmpty() && e) {
            for (int i=0;i<tasks->topLevelItemCount();++i) {
                auto* row=tasks->topLevelItem(i);
                if (RunPair{row->text(0),row->text(1)}==preservePair) {tasks->setCurrentItem(row);break;}
            }
        }
        preservePair={};
        {
            QSignalBlocker block(baseline);
            baseline->clear();
            if (e && comparable(*e)) {
                const auto selected=table->indexOfTopLevelItem(table->currentItem());
                for (int i=selected+1;i<data.entries.size();++i) {
                    const auto& other=data.entries.at(i);
                    if (comparable(other))
                        baseline->addItem(other.summary.request.runId,i);
                }
                const auto keep=baseline->findText(preserveBaseline);
                if (keep>=0) baseline->setCurrentIndex(keep);
            }
        }
        preserveBaseline.clear();
        comparisonPending=tabs->currentIndex()!=1;
        // Keep compareNotice visible with fixed single-line height so tabs and
        // inner table headers never shift vertically when switching records.
        compareNotice->setVisible(true);
        compareNotice->setText(!e?QString("选择运行记录查看详情"):
                               baseline->count()?QString("可与更早回归进行对比（共 %1 条可比基准）").arg(baseline->count()):
                               QString("没有可比较的上次回归"));
        if (!comparisonPending) renderComparison();
    }
    void appendTasks() {
        auto* e=entry();
        const auto actual=e?e->summary.tasks.size():0;
        const auto total=e?qMax<qsizetype>(actual,e->summary.counts.tasks):0;
        if (e) for (qsizetype i=tasks->topLevelItemCount();i<actual && i<taskLimit;++i) {
            const auto& task=e->summary.tasks.at(i);
            const auto state=e->summary.counts.collected?historyTaskState(task.state):QString("未采集");
            QStringList sources;
            if (task.evidenceSources&1) sources<<"任务结束事件";
            if (task.evidenceSources&2) sources<<"回归汇总";
            if (task.evidenceSources&4) sources<<"单次仿真证据";
            makeRow(tasks,{task.pair.first,task.pair.second,state,
                           sources.isEmpty()?QString("未标注"):sources.join(" + ")});
        }
        taskCount->setText(actual?QString("已显示 %1 / %2 项").arg(tasks->topLevelItemCount()).arg(total):
            total?QString("有 %1 个请求；任务明细未采集").arg(total):QString("无可查看任务"));
        if (actual && total>actual)
            taskCount->setText(taskCount->text()+QString("  ·  %1 项未采集明细").arg(total-actual));
        moreTasks->setVisible(tasks->topLevelItemCount()<actual);
        tasks->setVisible(actual>0);
    }
    static QList<int> findFailureLines(const QString& text) {
        static const QRegularExpression failRe(
            R"re(\[SCB MISMATCH\]|\[DIFF\]|\[SVUT_FAIL_V1\]|\[FAIL\]|\[ERROR\]|\[FATAL\]|\bUVM_(?:ERROR|FATAL)\b|\bSIMULATION FAIL\b|\bWATCHDOG TIMEOUT\b|\bDRAIN TIMEOUT\b|\bTEST_FAIL\b|\bassert on\b|\b(?:Error|ERROR|FATAL)\s*:)re");
        static const QRegularExpression zeroSummaryRe(
            R"re(\b(?:UVM_ERROR|UVM_FATAL|Errors|FAIL)\s*[:=]\s*0\b)re");
        QList<int> lines;
        int lineNo=0;
        qsizetype pos=0;
        const qsizetype len=text.size();
        while (pos<=len) {
            qsizetype nl=text.indexOf(u'\n',pos);
            if (nl<0) nl=len;
            const auto line=text.mid(pos,nl-pos);
            if (!line.isEmpty() && failRe.match(line).hasMatch() && !zeroSummaryRe.match(line).hasMatch())
                lines<<lineNo;
            if (nl==len) break;
            pos=nl+1;
            ++lineNo;
        }
        return lines;
    }
    bool jumpToFailureLine(int matchIdx) {
        if (failureLines.isEmpty()) {
            evidence->setExtraSelections({});
            failureLineIndex=-1;
            return false;
        }
        const int n=int(failureLines.size());
        const int idx=((matchIdx%n)+n)%n;
        const int lineNo=failureLines.at(idx);
        const auto block=evidence->document()->findBlockByNumber(lineNo);
        if (!block.isValid()) return false;
        QTextCursor cursor(block);
        evidence->setTextCursor(cursor);
        evidence->centerCursor();
        QTextEdit::ExtraSelection hi;
        const bool dark=palette().color(QPalette::Window).lightness()<128;
        hi.format.setBackground(dark?QColor("#4C1D24"):QColor("#FEE2E2"));
        hi.format.setProperty(QTextFormat::FullWidthSelection,true);
        hi.cursor=cursor;
        hi.cursor.clearSelection();
        evidence->setExtraSelections({hi});
        failureLineIndex=idx;
        return true;
    }
    void clearEvidence() {
        failureLines.clear();
        failureLineIndex=-1;
        taskIdentity->setText("选择一个具体任务查看原始证据");
        evidence->setExtraSelections({});
        evidence->clear();
        evidenceNote->setText("未选择任务。终端摘录不能当作本任务的原始证据。");
        for (auto* b:{locateCase,retry,exact,openLog,wave}) b->setEnabled(false);
    }
    bool retryable(const RunHistoryEntry& e) const {
        const auto i=tasks->currentItem()?tasks->indexOfTopLevelItem(tasks->currentItem()):-1;
        return e.summary.counts.collected && i>=0 && i<e.summary.tasks.size() &&
            isRetryableVerdict(e.summary.tasks.at(i).state);
    }
    QString sourceChange(const RunHistoryEntry& e) const {
        if (e.summary.request.transactions.isEmpty()) return "未记录原始事务数";
        if (!e.source.usable()) return e.source.difference({});
        return e.source.difference(captureSource(project,e.source.profile));
    }
    void taskSelected() {
        clearEvidence(); // A new selection can never retain the previous file or evidence.
        auto* e=entry();
        const auto pair=selectedPair();
        if (!e || pair.first.isEmpty() || pair.second.isEmpty()) return;
        taskIdentity->setText(pair.first+"  ·  原始种子 "+pair.second);
        locateCase->setEnabled(true);
        retry->setEnabled(retryable(*e));
        if (retry->isEnabled()) {
            const auto change=sourceChange(*e);
            exact->setEnabled(change.isEmpty());
            exact->setToolTip(change.isEmpty()?"输入已核对，仅带入原配置，启动前再次校验。":change.toHtmlEscaped());
            taskIdentity->setText(taskIdentity->text()+"  ·  "+(change.isEmpty()?"输入已核对":"仅当前工程可重跑  "+change));
        }
        const auto proof=verifyHistoryEvidence(project,*e,pair,true);
        const bool haveLog=!proof.logPath.isEmpty() && proof.logProblem.isEmpty();
        const bool haveWave=!proof.wavePath.isEmpty() && proof.waveProblem.isEmpty();
        openLog->setEnabled(haveLog);
        openLog->setToolTip(haveLog?proof.logPath.toHtmlEscaped():proof.logProblem.toHtmlEscaped());
        wave->setEnabled(haveWave);
        wave->setToolTip(haveWave?("复制已核对的波形路径："+proof.wavePath).toHtmlEscaped():
                                             proof.waveProblem.toHtmlEscaped());
        if (haveLog) {
            const auto text=QString::fromUtf8(proof.bytes).replace("\r\n","\n").replace('\r','\n');
            evidence->setPlainText(text);
            failureLines=findFailureLines(text);
        }
        const auto logText=haveLog?QString("原日志已核对"):proof.logProblem.contains("已变化")?
                               QString("原日志缺失或已变化"):QString("原日志未采集");
        const auto waveText=haveWave?QString("波形已核对"):proof.waveProblem.contains("已经变化")?
                                QString("波形已变化"):QString("波形未采集");
        evidenceNote->setText(QStringList{logText,waveText}.join("  ·  "));
        evidenceNote->setToolTip(QStringList{haveLog?logText:proof.logProblem,
                                            haveWave?waveText:proof.waveProblem}.join("  ·  ").toHtmlEscaped());
    }
    void renderComparison() {
        comparisonPending=false;
        comparison->clear();
        auto* now=entry();
        const auto idx=baseline->currentData().toInt();
        const bool can=now && baseline->currentIndex()>=0 && idx>=0 && idx<data.entries.size();
        baseline->setEnabled(can);
        const bool chooseBaseline=can && baseline->count()>1;
        baseline->setVisible(chooseBaseline);
        baselineLabel->setVisible(chooseBaseline);
        comparePicker->hide();
        moreCompare->hide();
        comparison->setVisible(can);
        if (!can) {
            compareSummary->setText("需要同工程两次采集到任务明细的回归；没有用例或种子信息时不会猜测。");
            return;
        }
        const auto& prior=data.entries.at(idx);
        const auto& curr=now->summary;
        QMap<RunPair,TaskState> previous;
        for (const auto& t:prior.summary.tasks) previous.insert(t.pair,t.state);
        int total=0, added=0, missing=0, changed=0;
        for (const auto& t:curr.tasks) {
            const auto found=previous.find(t.pair);
            if (found==previous.end()) {
                ++added;
                if (total++<compareLimit)
                    makeRow(comparison,{t.pair.first,t.pair.second,"不适用",historyTaskState(t.state),"新增"});
                continue;
            }
            const auto old=*found;
            previous.erase(found);
            if (old!=t.state) ++changed;
            if (total++<compareLimit)
                makeRow(comparison,{t.pair.first,t.pair.second,historyTaskState(old),historyTaskState(t.state),
                                    old==t.state?"一致":"状态变化"});
        }
        for (auto i=previous.cbegin();i!=previous.cend();++i) {
            ++missing;
            if (total++<compareLimit)
                makeRow(comparison,{i.key().first,i.key().second,historyTaskState(i.value()),"不适用","缺失"});
        }
        comparison->setToolTip("仅按相同注册名和原始种子配对");
        compareSummary->setText(QString("基准 %1  →  当前 %2\n已显示 %3 / %4 项  ·  变化 %5  ·  新增 %6  ·  缺失 %7。改名、换绑需人工核对。")
            .arg(prior.summary.request.runId,curr.request.runId).arg(comparison->topLevelItemCount())
            .arg(total).arg(changed).arg(added).arg(missing));
        moreCompare->setVisible(total>compareLimit);
        comparePicker->setVisible(chooseBaseline || total>compareLimit);
    }
};
} // namespace

void Window::showRunSurface(int page) {
    if (page!=Regression && page!=History) return;
    if (root.isEmpty()) return;
    if (runRoot!=root || !runPage) {
        delete runPage;
        runPage=nullptr;
        delete runHistory;
        runHistory=nullptr;
        runRoot=root;
        if (!lastRun) lastRun=std::make_shared<RunRecord>();
        auto snapshot=[this]{return RunSnapshot{document,!history->isClean() || configPanelEditing() || pendingCaseInput(),stale};};
        runPage=createRunPage(this,root,lastRun,snapshot,[this](Jump jump){jumpFromRun(jump);},
            [this](bool active){
                busy=active;
                ++generation;
                refreshReviewActions();
                if (!active) updateOverview();
                if (lastRun && !lastRun->state.isEmpty() && !active) report(lastRun->state);
            });
        pageLayout->addWidget(runPage,1);
        runPage->hide();
    }
    if (page==History && !runHistory) {
        runHistory=new RunHistoryBoard(this,root,[this](Jump jump){jumpFromRun(jump);},
            [this](const HistoryIntent& intent) {
                if (busy || intent.pair.first.isEmpty() || intent.pair.second.isEmpty()) return;
                dispatchRun({intent.pair.first},false,false);
                if (currentPage()!=Regression || !runPage) return;
                stageHistoryRun(runPage,intent);
                report(intent.exact?"已带入原始配置，尚未启动。":"已带入用例与种子，将按当前工程运行，尚未启动。");
            },[this]{selectPage(Regression);});
        pageLayout->addWidget(runHistory,1);
    }
    // Hide the generic editor pane and actions on these pages. Remember only
    // controls we hide, so editor-specific visibility can be recomputed on exit.
    auto hideWidget=[this](QWidget* widget){
        if (widget && widget!=runPage && widget!=runHistory && !widget->isHidden()) {
            hiddenForRun.append(widget);
            widget->hide();
        }
    };
    std::function<void(QLayout*)> hideLayout=[&](QLayout* layout){
        for (int i=0;i<layout->count();++i) {
            const auto item=layout->itemAt(i);
            if (auto* widget=item->widget()) hideWidget(widget);
            else if (auto* nested=item->layout()) hideLayout(nested);
        }
    };
    hideLayout(pageLayout);
    inspector->hide();
    runPage->setVisible(page==Regression);
    if (runHistory) runHistory->setVisible(page==History);
    if (page==History) static_cast<RunHistoryBoard*>(runHistory)->reload();
    else refreshRunPage(runPage,{document,!history->isClean() || configPanelEditing() || pendingCaseInput(),stale});
    updateLayout();
}

void Window::dispatchRun(const QStringList& registeredNames,bool regression,bool launch) {
    if (busy || root.isEmpty() || registeredNames.empty()) return;
    if (auto widget=focusWidget()) widget->clearFocus();
    selectPage(Regression);
    if (!runPage || runRoot!=root) showRunSurface(Regression);
    dispatchRunPage(runPage,registeredNames,regression,launch);
}

void Window::showPage(int page) {
    if (page<0) return;
    clearDeletion();
    restoreRunSurface();
    rememberView();
    viewState->flush();
    if (viewRoot!=root) viewState->resetSession();
    viewRoot=root;
    viewPage=page;
    restoringView=true;
    filtering=true;
    delegate->page=page;
    auto toolbar=findChild<QToolBar*>("editorTools");
    for (auto action:toolbar->actions()) {
        const auto widget=toolbar->widgetForAction(action);
        if (widget==add || widget==remove || widget==paste) action->setVisible(editableTable(page));
        else if (widget==edit) action->setVisible(page==Cases);
        else if (widget && widget->objectName()=="copy") action->setVisible(editableTable(page));
        else if (widget && widget->objectName()=="batch") action->setVisible(page==Stimulus);
    }
    findChild<QPushButton*>("batch")->setEnabled(!root.isEmpty());

    for(auto b:sidebar->findChildren<QPushButton*>())
        if (b->property("fileLink").toBool()) b->setEnabled(!root.isEmpty());
    const bool landing=page==Overview;
    const bool config=page==Instructions || page==Stimulus;
    const bool review=page==Review;
    overview->setVisible(landing);
    if (reviewPane) reviewPane->setVisible(review);
    heading->setVisible(!review);
    contentSplit->setVisible(!landing && !config && !review);
    tableSplit->setVisible(!landing && !review);
    findChild<QWidget*>("sharedSearch")->setVisible(!landing && !config && !review && page!=Parameters);
    findChild<QPushButton*>("showTableFilter")->setVisible(config || page==Parameters);
    filter->setPlaceholderText(page==Ports?"搜索信号名、用途或声明    Ctrl+F":
        page==Instructions?"搜索指令名或首拍条件":page==Stimulus?"搜索信号名、类型或取值":
        page==Cases?"搜索用例、指令或自定义信号":"搜索参数名、声明值或引用端口");
    portFilters->setVisible(page==Ports);
    findChild<QPushButton*>("portSample")->setVisible(page==Ports);
    findChild<QPushButton*>("portStimulus")->setVisible(page==Ports);
    count->setVisible(!landing && !config && !review && page!=Parameters);
    toolbar->setVisible(editableTable(page) && !config);
    if (auto b=findChild<QPushButton*>("toggleInfo")) b->setVisible(!landing && !config && !review);
    swapConfigSurface(page);
    heading->setText(pages.at(page));
    table->setAccessibleName(heading->text());

    QStringList columns;
    QList<Row> values;
    QString hint;
    const auto dut=document["dut"].toObject(), gui=document["gui"].toObject();
    const auto meta=document["sync_meta"].toObject();
    // Reuse the unfiltered sizes backing each page. No model walks or disk reads.
    if (!root.isEmpty()) {
        for (int row=0;row<nav->count();++row) {
            qsizetype total;
            switch (nav->item(row)->data(Qt::UserRole).toInt()) {
            case Ports: total=dut["ports"].toArray().size(); break;
            case Parameters: total=dut["params"].toArray().size(); break;
            case Instructions: total=gui["instrs"].toArray().size(); break;
            case Stimulus: total=gui["stim"].toArray().size(); break;
            case Cases: total=meta["builtin_cases"].toArray().size()+gui["cases"].toArray().size(); break;
            default: continue;
            }
            auto item=nav->item(row);
            item->setData(CountRole,QString::number(total));
            const auto countText=QString("%1 · %2 条").arg(item->text()).arg(total);
            item->setToolTip(countText);
        }
    }
    const auto sampling=gui["in_cond"].toString();
    sampleBox->setVisible(page==Instructions && !root.isEmpty());
    timing->setVisible(page==Instructions && !root.isEmpty() && configTimingOpen);
    // Case/RM pane visibility is resolved after the new row model is installed.
    details->setMaximumHeight(page==Cases?470:320);
    context->setText(pages.at(page)+"  /  属性");
    updateVersion();

    delegate->kinds.clear();
    for (QJsonValue v : gui["instrs"].toArray()) delegate->kinds<<v["name"].toString();
    const auto add=[&](QStringList cells,QString detail={}) {
        if (detail.isEmpty()) {
            for (int i=0;i<cells.size();++i)
                detail+=columns.value(i)+"    "+cells.at(i)+"\n";
        }
        Row item{std::move(cells),std::move(detail)};
        if (page==Ports) item.search+=u' '+item.detail.toCaseFolded();
        values.push_back(std::move(item));
    };
    switch (page) {
    case Ports: {
        columns={"信号名称","方向","位宽","用途","依据"};
        hint="原始声明在详情中只读显示；用途标注只保存在本机，不会改写 SV。";
        rows->eligiblePorts=QSet<QString>(delegate->inputs.cbegin(),delegate->inputs.cend());
        const auto localPurposes=ViewStateStore::purposes(root);
        const auto paramValues=parseParamValues(dut);
        for (QJsonValue p : dut["ports"].toArray()) {
            const auto port=p.toObject();
            const auto name=port["name"].toString();
            const auto declaration=port["text"].toString();
            auto inferred=portRole(dut,port);
            const QString inferenceSuffix="（推断）";
            if (inferred.endsWith(inferenceSuffix)) inferred.chop(inferenceSuffix.size());
            const auto own=localPurposes.value(name).toString();
            const bool actual=(dut["has_clk_port"].toBool()&&name==dut["clk_name"].toString()) ||
                (dut["has_rst_port"].toBool()&&name==dut["rst_name"].toString());
            const auto purpose=actual || own.isEmpty()?inferred:own;
            const auto basis=actual?"工程指定":own.isEmpty()?"名称推断":"用户标注";
            const int bits=packedWidth(QStringView(declaration),paramValues);
            const auto dir=port["direction"].toString();
            const QString display=dir=="input"?"输入":dir=="output"?"输出":dir=="inout"?"双向":dir;
            add({name,display,bits?QString::number(bits):"未解析",purpose,basis},declaration);
        }
        break;
    }
    case Parameters: {
        columns={"参数名称","类型","声明值","引用端口","操作"};
        hint="从 RTL 声明读取，不会在此修改参数。位宽无法求值时保留原始表达式。";
        const auto source=dut["dut_file"].toString();
        auto pathLabel=findChild<QLabel*>("parameterRtlPath");
        auto sourceCode=findChild<QPlainTextEdit*>("parameterRtlCode");
        const auto relative=QDir(root).relativeFilePath(source);
        pathLabel->setText(source.isEmpty()?QString("未选择 RTL") :
                           relative.startsWith("..") ? QFileInfo(source).fileName() : relative);
        struct RtlSnippetCache {
            QString path;
            qint64 size=-1;
            qint64 mtimeMs=-1;
            QString snippet;
        };
        static RtlSnippetCache rtlCache;
        QString snippet;
        qint64 curSize=-1, curMtime=-1;
        if (!source.isEmpty()) {
            const QFileInfo info(source);
            if (info.isFile()) {
                curSize=info.size();
                curMtime=info.lastModified().toMSecsSinceEpoch();
                if (rtlCache.path==source && rtlCache.size==curSize && rtlCache.mtimeMs==curMtime) {
                    snippet=rtlCache.snippet;
                } else {
                    QFile sourceFile(source);
                    if (sourceFile.open(QIODevice::ReadOnly)) {
                        const auto bytes=sourceFile.read(32768);
                        const auto normalized=QString::fromUtf8(bytes).split(u'\n');
                        QStringList visible;
                        visible.reserve(32);
                        bool foundModule=false;
                        for (const auto& line:normalized) {
                            if (visible.size()>=32) break;
                            if (line.trimmed().startsWith("module ")) foundModule=true;
                            visible.push_back(line);
                            if (foundModule && line.trimmed().endsWith(");")) break;
                        }
                        snippet=visible.join(u'\n');
                        rtlCache={source,curSize,curMtime,snippet};
                    }
                }
            }
        }
        const auto cacheKey=QString("%1|%2|%3|%4").arg(source).arg(curSize).arg(curMtime).arg(snippet.isEmpty()?0:1);
        if (sourceCode->property("loadedRtlKey").toString()!=cacheKey) {
            sourceCode->setProperty("loadedRtlKey",cacheKey);
            static_cast<RmCodeView*>(sourceCode)->loadText(
                snippet.isEmpty()?QString("无法读取 RTL 源文件，参数表仍显示上次解析结果。"):snippet);
        }
        const auto paramsArr=dut["params"].toArray();
        const auto portsArr=dut["ports"].toArray();
        auto isIdentChar=[](QChar c){
            const auto u=c.unicode();
            return (u>=u'a' && u<=u'z') || (u>=u'A' && u<=u'Z') ||
                   (u>=u'0' && u<=u'9') || u==u'_' || u==u'$';
        };
        QHash<QString,QStringList> refsByParam;
        refsByParam.reserve(paramsArr.size());
        QSet<QString> exoticParams;
        for (const QJsonValue& p:paramsArr) {
            const auto name=p["name"].toString();
            if (name.isEmpty()) continue;
            bool plain=true;
            for (QChar c:name) if (!isIdentChar(c)) {plain=false;break;}
            if (plain) refsByParam.insert(name,{});
            else exoticParams.insert(name);
        }
        if (!refsByParam.isEmpty()) {
            for (const QJsonValue& port:portsArr) {
                const auto text=port["text"].toString();
                const auto portName=port["name"].toString();
                const qsizetype len=text.size();
                QSet<QString> seenInPort;
                for (qsizetype i=0;i<len;) {
                    if (!isIdentChar(text[i])) {++i;continue;}
                    const qsizetype s=i++;
                    while (i<len && isIdentChar(text[i])) ++i;
                    const auto tok=text.mid(s,i-s);
                    auto it=refsByParam.find(tok);
                    if (it!=refsByParam.end() && !seenInPort.contains(tok)) {
                        seenInPort.insert(tok);
                        it->append(portName);
                    }
                }
            }
        }
        for (QJsonValue p : paramsArr) {
            const auto name=p["name"].toString();
            auto declaration=p["text"].toString();
            const int eq=declaration.indexOf(u'=');
            QStringList refs;
            if (!name.isEmpty()) {
                if (exoticParams.contains(name)) {
                    const QRegularExpression token("(?<![A-Za-z0-9_$])"+QRegularExpression::escape(name)+"(?![A-Za-z0-9_$])");
                    for (QJsonValue port:portsArr)
                        if (token.match(port["text"].toString()).hasMatch()) refs<<port["name"].toString();
                } else {
                    refs=refsByParam.value(name);
                }
            }
            add({name,p["kind"].toString(),eq<0?"未声明":declaration.mid(eq+1).trimmed(),
                 refs.empty()?"—":refs.join(", "),refs.empty()?QString{}:QString("查看引用")},declaration);
        }
        break;
    }
    case Instructions:
        columns={"指令","拍数","延迟","首拍条件","选择"};
        hint="多输出延迟用空格分隔，条件中直接使用输入信号名";
        for (QJsonValue v : gui["instrs"].toArray())
            add({v["name"].toString(),v["beats"].toString(),v["lat"].toString(),v["cond"].toString(),{}});
        break;
    case Stimulus: {
        SignalWidths widths;
        if (!gui["stim"].toArray().isEmpty()) widths.reset(dut);
        hint="类型可填 fixed、rand、inside 或 dist，例如 (0:10,1:90)";
        columns={"信号","类型","现有取值","位宽"};
        for (QJsonValue v : gui["stim"].toArray()) {
            const auto pin=v["sig"].toString();
            const int bits=widths.width(pin);
            add({pin,v["typ"].toString(),v["val"].toString(),bits?QString::number(bits):"—"});
        }
        break;
    }
    case Cases:
        columns={"用例","指令","来源","自定义信号","回归"};
        hint="选择用例查看自定义信号和参考模型。RM 只能在指令页编辑。";
        for (QJsonValue name : meta["builtin_cases"].toArray())
            add({name.toString(),"","模板示例 · 只读",""});
        for (QJsonValue v : gui["cases"].toArray()) values.append(caseRow(v.toObject()));
        break;
    case Regression:
        columns={"用例","种子","事务数"};
        hint="编辑默认运行设置，切换到“运行与结果”启动 make";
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
    case History:
        columns={"批次"};
        break;
    }
    updateOverview();
    summary->setText(hint);
    summary->setToolTip(hint.toHtmlEscaped());
    summary->hide();
    heading->setToolTip(hint);
    rows->replace(std::move(columns),std::move(values));
    // Put the inspector on the correct axis before applying per-profile
    // sizes. A late orientation switch would otherwise erase the restore.
    updateLayout();
    restoreView(page);
    if ((config || page==Parameters) && !filter->text().isEmpty())
        if (auto search=findChild<QWidget*>("sharedSearch")) search->show();
    updateConfigColumns();
    if (page==Cases && proxy->columnCount()>4) {
        auto header=table->horizontalHeader();
        const int visual=header->visualIndex(4);
        if (visual>0) header->moveSection(visual,0);
        table->setColumnHidden(4,false);
        const auto minimum=header->fontMetrics().horizontalAdvance(QStringLiteral("回归"))+20;
        table->setColumnWidth(4,qMax(minimum,table->columnWidth(4)));
    }
    restoringView=false;
    filtering=false;
    const auto maxCount=QString::number(rows->rowCount());
    const auto sampleCount=page==Ports?QString("匹配 %1 / %1"):QString("%1 / %1");
    count->setFixedWidth(count->fontMetrics().horizontalAdvance(sampleCount.arg(maxCount))+24);
    refreshDetails();
    updateActions();
    updateValidation();
    updateLayout();
    if (page==Regression || page==History) showRunSurface(page);
    if (review) {
        const auto state=reviewSession.state;
        const bool autoGen=state==ReviewState::Idle || state==ReviewState::Done ||
                           state==ReviewState::Cancelled || state==ReviewState::Empty ||
                           ((state==ReviewState::Stale || state==ReviewState::Error) &&
                            reviewSession.request==Operation::Preview);
        if (autoGen && !root.isEmpty()) beginReview(Operation::Preview,root);
    }
    refreshReviewActions();
}

void Window::refreshDetails() {
    if (filtering) return;
    const int activePage=currentPage();
    const auto countText=activePage==Ports
        ? (proxy->rowCount()==rows->rowCount()?QString("%1 个端口").arg(rows->rowCount())
           :QString("匹配 %1 / %2").arg(proxy->rowCount()).arg(rows->rowCount()))
        : QString("%1 / %2").arg(proxy->rowCount()).arg(rows->rowCount());
    if (count->text()!=countText) count->setText(countText);
    if (auto* blank=table->viewport()->findChild<QLabel*>("emptyTableHint",Qt::FindDirectChildrenOnly)) {
        const bool empty=proxy->rowCount()==0;
        if (empty) {
            const auto message=root.isEmpty()?"请先在工程概览打开或新建工程":
                rows->rowCount()?"没有匹配项，清除筛选后重试":
                activePage==Instructions?"暂无指令，点击「新增指令」开始配置":
                activePage==Stimulus?"暂无配置，点击「新增信号配置」选择输入":
                activePage==Parameters?"当前模块没有顶层参数":
                activePage==Cases?"点击「新增用例」关联指令":"当前模块没有端口";
            blank->setText(message);
        }
        blank->setVisible(empty);
    }
    const auto current=table->currentIndex();
    const int page=currentPage();
    updateConfigContext();
    auto value=[&](int c){return current.siblingAtColumn(c).data().toString();};
    const auto name=value(0);
    const auto displayName=name.isEmpty()?QString("未选择"):objectNameLabel->fontMetrics()
        .elidedText(name,Qt::ElideMiddle,inspector->width()-60);
    if (displayName!=objectNameLabel->text()) objectNameLabel->setText(displayName);
    if (objectNameLabel->toolTip()!=name) objectNameLabel->setToolTip(name);
    if (current.isValid()) {
        auto content=current.data(Qt::UserRole).toString();
        if (page==Ports) {
            content="方向      "+value(1)+"\n位宽      "+value(2)+"\n用途      "+value(3)+
                "\n依据      "+value(4)+"\n\n完整声明\n"+content;
        }
        if (page==Cases) {
            const auto item=document.value("gui")["cases"].toArray().at(proxy->mapToSource(current).row()-offset());
            const auto meta=item["meta"];
            auto key=name;
            if (!item.isUndefined() && item["meta"]["origin"]!="external") {
                key=key.toLower();
                if (!key.startsWith("tc_")) key.prepend("tc_");
            }
            const auto identity=scannedIdentity(caseIdentities,key);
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
                     "\n来源        "+value(2)+"\n\n自定义信号\n"+(coverage.isEmpty()?QString("—"):coverage);
            const auto source=item["rm_code"].toString();
            static const QRegularExpression check(R"(\bcheck_(\w+)\s*=\s*(?:1'b)?1\s*;)");
            auto matches=check.globalMatch(source);
            QStringList enabled;
            while (matches.hasNext()) enabled<<matches.next().captured(1);
            enabled.removeDuplicates();
            content+="\n\n检查赋值线索\n"+(enabled.empty()?"请核对实现":enabled.join(", "));
            if (meta["rm_shared"].toBool()) content+="\n\n共享 RM · 需再次确认";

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
    else details->setPlainText(rows->rowCount()?"没有匹配的记录":"当前工程没有此类记录");
    if (page==Instructions) {
        syncConditionPanel();
        timing->configure(name,value(1),value(2),value(3));
        if (current.isValid()) {
            QStringList names;
            for (QJsonValue item:document.value("gui")["cases"].toArray())
                if (!name.isEmpty() && item["kind"].toString()==name) names<<item["name"].toString();
            details->setPlainText("输入拍数     "+value(1)+"\n输出延迟     "+value(2)+
                "\n\n首拍条件\n"+value(3)+"\n\n关联用例\n"+(names.empty()?"暂无":names.join(", "))+
                "\n\n写入位置\ndut_protocol.sv");
        }
    }
    refreshCasePane();
    if (page==Ports) refreshPortDetails();
    if (page==Stimulus) syncStimulusPanel();
    static const QStringList hints{
        "完整端口声明可选择复制。通过信号名筛选激励配置。",
        "采样条件作用于所有输入。首拍条件用于识别当前指令。输出延迟相对首拍计算。",
        "先应用通用约束，再叠加用例级信号覆盖。",
        "自定义信号在用例页设置；参考模型仅在指令页编辑。",
        "默认参数供单次运行使用。仿真读取磁盘上的 SV 文件。",
        "GUI 修改自动暂存，审阅回写确认后才会更新 SV。",
        "参数值可能参与位宽表达式。请以完整 RTL 声明为准。",
        "回归历史保留原始日志和实际运行的用例、种子。"};
    static const QStringList links{"查看激励","查看关联用例","查看端口","查看指令首拍","运行与结果","审阅回写","查看端口","运行与结果"};
    if(page>=0 && info->text()!=hints.value(page)) {info->setText(hints.value(page)); follow->setText(links.value(page));}
    follow->setEnabled(current.isValid());
}

void Window::initEditing(QVBoxLayout* body) {
    history=new QUndoStack(this);
    history->setUndoLimit(80);
    if (topUndo) {
        connect(topUndo,&QPushButton::clicked,history,&QUndoStack::undo);
        connect(history,&QUndoStack::canUndoChanged,topUndo,&QWidget::setEnabled);
        topUndo->setEnabled(history->canUndo());
    }
    if (topRedo) {
        connect(topRedo,&QPushButton::clicked,history,&QUndoStack::redo);
        connect(history,&QUndoStack::canRedoChanged,topRedo,&QWidget::setEnabled);
        topRedo->setEnabled(history->canRedo());
    }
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
    edit=button("配置用例","editCase");
    initCaseControls();
    caseRunHandler=[this](const QStringList& names,bool regression){dispatchRun(names,regression);};
    auto batch=button("批量设置","batch");
    connect(batch,&QPushButton::clicked,this,[this,batch]{
        const int page=currentPage();
        if (page!=Ports && page!=Stimulus) return;
        const auto project=root;
        const auto selected=table->selectionModel()->selectedRows();
        QSet<QString> keys;
        for (const auto& row:selected) keys.insert(row.data().toString());
        if (resolveStimulusEdit([this,batch,page,project,keys]{
            if (project!=root) return;
            if (currentPage()!=page) selectPage(page);
            QSet<QString> live;
            for (const auto& row:table->selectionModel()->selectedRows()) live.insert(row.data().toString());
            if (live!=keys) {report("所选对象已变化，请重新选择后进入批量设置。");return;}
            batch->click();
        })) return;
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
        const auto paramValues=parseParamValues(dut);
        QHash<QString,QString> declarations;
        for (QJsonValue port:dut["ports"].toArray())
            declarations.insert(port["name"].toString(),port["text"].toString());
        int width=-1;
        for (int i:indices) {
            int bits=packedWidth(QStringView(declarations.value(data.at(i)["sig"].toString())),paramValues);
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
        QStringList protectedPins;
        for (auto item:document.value("sync_meta")["stim_external"].toArray()) protectedPins<<item.toString();
        auto normalized=[&](int index){
            auto item=data.at(index).toObject();
            const auto pin=item["sig"].toString();
            if (!allowed.contains(pin)) throw std::runtime_error("请先选择有效的输入信号");
            if (protectedPins.contains(pin)) throw std::runtime_error("手写约束不可批量覆盖，请直接修改 SV");
            const auto type=kind->currentText();
            auto val=type=="rand"?QString():value->text().trimmed();
            if (type=="fixed" && val.startsWith("0x",Qt::CaseInsensitive)) {
                static const QRegularExpression hex("^0[xX][0-9a-fA-F]+$");
                if (!hex.match(val).hasMatch()) throw std::runtime_error("请检查十六进制取值");
                val="'h"+val.mid(2);
            }
            if (type=="fixed") {
                const auto bits=packedWidth(QStringView(declarations.value(pin)),paramValues);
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


    initStimulusPanel(body);
    tools->addSeparator();
    auto undo=history->createUndoAction(this,"撤销");
    auto redo=history->createRedoAction(this,"重做");
    undo->setShortcuts(QKeySequence::Undo);
    redo->setShortcuts(QKeySequence::Redo);
    undo->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    redo->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    table->addAction(undo);
    table->addAction(redo);
    editMenu->addAction(undo);
    editMenu->addAction(redo);
    tools->addSeparator();
    copyConfigAction=editMenu->addAction("复制当前配置",this,[this]{
        if (!root.isEmpty()) {
            QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(document).toJson()));
            report("工程配置已复制到剪贴板");
        }
    });
    copyConfigAction->setObjectName("copyConfig");
    copyConfigAction->setToolTip("复制完整 JSON 文档，便于在冲突时保留本地编辑");
    copyViewAction=editMenu->addAction("复制所选行",copy,&QPushButton::click);
    auto pasteAction=editMenu->addAction("粘贴表格配置",paste,&QPushButton::click);
    connect(editMenu,&QMenu::aboutToShow,this,[this,pasteAction]{
        const int p=currentPage();
        const bool hasTable=!root.isEmpty() && (p==Ports || p==Parameters || p==Instructions || p==Stimulus || p==Cases);
        copyConfigAction->setEnabled(!root.isEmpty() && !busy);
        copyViewAction->setEnabled(hasTable && !busy && table->currentIndex().isValid());
        pasteAction->setEnabled(hasTable && !busy && paste->isEnabled());
    });
    initConditionPanel(body);
    validation=label("validation");

    body->insertWidget(5,validation);

    // The stack emits cleanChanged during destruction, after the central
    // widget may be gone. Tie the callback to the status label's lifetime.
    connect(history,&QUndoStack::cleanChanged,status,[this](bool clean){
        setWindowModified(!clean || document.value("gui")["draft"].toBool());
        updateVersion();
        if (!clean) report("已自动暂存修改    Ctrl+Enter 审阅回写");
        else if (!document.value("gui")["draft"].toBool()) report("当前配置已与磁盘 SV 同步");
    });
    connect(add,&QPushButton::clicked,this,[this]{
        if (currentPage()==Stimulus && stimulusPanel) stimulusPanel->addSignal();
        else alterRows(false,false);
    });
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
    connect(preview,&QPushButton::clicked,this,&Window::requestReview);

    rows->editable=[this](int row,int col) {
        const int page=currentPage(), i=row-offset();
        if (busy || root.isEmpty() || i<0 || col>=fields(page).size()) return false;
        if (page==Stimulus) return false;
        if (page!=Cases) return true;
        const QJsonValue item=document.value("gui")["cases"].toArray().at(i);
        const auto m=item["meta"].toObject();
        return col==0 && m["origin"]!="external";
    };
    rows->commit=[this](int r,int c,const QString& text){ editCell(r,c,text); };
    // isRowSelected consults flags. For view-backed instruction checkboxes
    // determine the flag without calling the check-state callback again.
    rows->selectionCheckboxColumn=[this](int column){return currentPage()==Instructions && column==4;};
    rows->checkState=[this](const QModelIndex& source)->QVariant {
        if (currentPage()==Instructions && source.column()==4) {
            const auto index=proxy->mapFromSource(source);
            return index.isValid() && table->selectionModel()->isRowSelected(index.row(),{})?Qt::Checked:Qt::Unchecked;
        }
        if (currentPage()!=Cases || source.column()!=4) return {};
        const auto index=proxy->mapFromSource(source);
        const auto key=caseKey(index);
        if (!index.isValid() || key.isEmpty() || !caseRowRegistered(index)) return {};
        return checkedCases.contains(key)?Qt::Checked:Qt::Unchecked;
    };
    rows->changeCheck=[this](const QModelIndex& source,bool checked) {
        if (busy || caseFormBlocking() || currentPage()!=Cases || source.column()!=4) return false;
        const auto index=proxy->mapFromSource(source);
        const auto key=caseKey(index);
        if (key.isEmpty() || !caseRowRegistered(index)) return false;
        if (checked) checkedCases.insert(key); else checkedCases.remove(key);
        updateCaseControls();
        return true;
    };
    watcher=new QFileSystemWatcher(this);
    debounce=new QTimer(this);
    debounce->setSingleShot(true);
    auto schedule=[this]{ debounce->start(350); };
    connect(watcher,&QFileSystemWatcher::fileChanged,this,schedule);
    connect(watcher,&QFileSystemWatcher::directoryChanged,this,schedule);
    auto timer=new QTimer(this);
    timer->start(15000);
    for (auto t : {timer,debounce})
        connect(t,&QTimer::timeout,this,[this]{verifyReview();perform(Operation::Poll,root);});
}

void Window::initConditionPanel(QVBoxLayout* body) {
    conditionPanel=new ConditionsPage;
    // The common configuration surface owns scrolling. A second scroll
    // area here would retain stale compact-height constraints on resize.
    sampleBox=conditionPanel;
    sample=conditionPanel->sampling();
    sampleBox->hide();
    body->insertWidget(4,sampleBox);
    conditionPanel->undoEdit=[this]{if(!busy && history->canUndo()) history->undo();};
    // The banner can undo only the condition edit just applied. Any later
    // document action (including menu undo/redo) invalidates that shortcut.
    connect(history,&QUndoStack::indexChanged,conditionPanel,[this]{conditionPanel->clearNotice();});
    conditionPanel->applyCondition=[this](const ConditionsPage::EditBase& base,const QString& next){
        if (busy || stale || root.isEmpty() || root!=base.project || currentPage()!=Instructions ||
            document.value("_revision")!=base.revision) return false;
        const auto gui=document.value("gui").toObject();
        if (base.instruction.isEmpty()) {
            if (gui.value("in_cond").toString()!=base.original) return false;
            change(Instructions,"in_cond",next);
            return true;
        }
        // The instruction name is unique for valid v4 edits, independent of
        // proxy ordering and column geometry. Never apply a draft to a
        // currently visible row unless its identity and original value agree.
        auto instructions=gui.value("instrs").toArray();
        int position=-1;
        for (int i=0;i<instructions.size();++i) {
            const auto item=instructions.at(i).toObject();
            if (item.value("name").toString()!=base.instruction) continue;
            if (position>=0 || item.value("cond").toString()!=base.original) return false;
            position=i;
        }
        if (position<0) return false;
        auto item=instructions.at(position).toObject();
        item["cond"]=next;
        instructions[position]=item;
        change(Instructions,"instrs",instructions,position);
        return true;
    };
    conditionPanel->selectedConditions=[this]{
        QList<QPair<QString,QString>> selected;
        if (currentPage()!=Instructions) return selected;
        auto indices=table->selectionModel()->selectedRows();
        std::stable_sort(indices.begin(),indices.end(),[this](const auto& a,const auto& b){
            return proxy->mapToSource(a).row()<proxy->mapToSource(b).row();
        });
        for (const auto& index:indices)
            selected.push_back({index.data().toString(),index.siblingAtColumn(3).data().toString()});
        return selected;
    };
}
void Window::syncConditionPanel() {
    updateConfigContext();
    if (conditionPanel && currentPage()==Instructions)
        conditionPanel->sync(root,document,table->selectionModel()->hasSelection()?
                             table->currentIndex().siblingAtColumn(3):QModelIndex{});
}
void Window::signalsMenu(bool firstBeat,const QStringList& fromPorts) {
    if (busy || root.isEmpty()) return;
    if (currentPage()!=Instructions) selectPage(Instructions);
    if (firstBeat && rmOpen) switchInstructionMode(false);
    syncConditionPanel();
    conditionPanel->focusEditor(firstBeat,fromPorts);
    if (auto* field=firstBeat?conditionPanel->findChild<QLineEdit*>("expression"):sample)
        ensureInstructionVisible(field);
}
void Window::sampleSelection() {
    if (currentPage()!=Ports || root.isEmpty() || busy) return;
    const auto inputs=portNames(document.value("dut").toObject(),true);
    QStringList selected;
    for (const auto& index:table->selectionModel()->selectedRows()) {
        const auto pin=index.data().toString();
        if (!inputs.contains(pin)) return report("请选择数据或控制输入，不含时钟和复位");
        selected<<pin;
    }
    if (selected.isEmpty()) return report("请先选择输入信号");
    signalsMenu(false,selected);
}

void Window::initStimulusPanel(QVBoxLayout* body) {
    stimulusPanel=new StimulusPage;
    stimulusPanel->hide();
    body->addWidget(stimulusPanel);
    stimulusPanel->enteredNew=[this]{
        if (currentPage()!=Stimulus) return;
        const QSignalBlocker blocked(table->selectionModel());
        table->selectionModel()->clear();
        stimulusSelectionRoot=root;
        stimulusSelectionPin.clear();
        updateActions();
    };
    stimulusPanel->apply=[this](int row,const QJsonObject& original,const QJsonObject& item){
        if (busy || stale || root.isEmpty() || currentPage()!=Stimulus ||
            stimulusPanel->sourceProject()!=root || stimulusPanel->sourceRevision()!=document.value("_revision")) {
            report("激励草稿对应的工程或版本已变化，未写入。");
            return false;
        }
        auto data=document.value("gui")["stim"].toArray();
        const auto protectedPins=document.value("sync_meta")["stim_external"].toArray();
        if (row>=0 && (row>=data.size() || data.at(row).toObject()!=original)) {
            report("激励配置已有变化，未写入；请核对当前编辑。");
            return false;
        }
        const auto name=item.value("sig").toString();
        if (!eligibleInput(document.value("dut").toObject(),name) || protectedPins.contains(name) ||
            (row>=0 && protectedPins.contains(original.value("sig")))) {
            report("只允许修改合法且未受保护的输入信号。");
            return false;
        }
        for (qsizetype i=0;i<data.size();++i) if (i!=row && data.at(i)["sig"]==name) {
            report("该信号已有配置。");
            return false;
        }
        const auto prior=restoringStimulusSelection;
        restoringStimulusSelection=true;
        if (row>=0) change(Stimulus,"stim",item,row);
        else {data.append(item);change(Stimulus,"stim",data);}
        for (int i=0;i<proxy->rowCount();++i) {
            const auto index=proxy->index(i,0);
            if (index.data().toString()!=name) continue;
            table->selectRow(i);
            table->scrollTo(index);
            break;
        }
        restoringStimulusSelection=prior;
        const auto project=root;
        QTimer::singleShot(0,this,[this,project]{
            if (root==project && currentPage()==Stimulus) {syncStimulusPanel();updateActions();}
        });
        report("已应用到工作区，尚未回写 SV。");
        return true;
    };
}
void Window::syncStimulusPanel() {
    if (!stimulusPanel || currentPage()!=Stimulus || restoringStimulusSelection) return;
    const auto current=table->currentIndex().siblingAtColumn(0);
    const auto target=current.data().toString();
    const auto row=proxy->mapToSource(current).row();
    if (stimulusPanel->sync(root,document,row)) {
        stimulusSelectionRoot=root;
        stimulusSelectionPin=target;
        return;
    }
    if (stimulusSelectionRoot!=root || target==stimulusSelectionPin) return;
    const auto project=root;
    auto selectSignal=[this](const QString& name) {
        if (!name.isEmpty()) for (int i=0;i<proxy->rowCount();++i) {
            const auto index=proxy->index(i,0);
            if (index.data().toString()!=name) continue;
            table->selectionModel()->setCurrentIndex(index,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
            table->scrollTo(index);
            return;
        }
        table->selectionModel()->clear();
    };
    const auto owner=stimulusPanel->sourceSignal();
    auto restoreOwner=[this,project,owner,selectSignal] {
        if (project!=root || currentPage()!=Stimulus || !stimulusPanel->editing() ||
            stimulusPanel->sourceSignal()!=owner) return;
        restoringStimulusSelection=true;
        {
            const QSignalBlocker blocked(table->selectionModel());
            selectSignal(owner);
        }
        restoringStimulusSelection=false;
        updateActions();
    };
    restoreOwner();
    // Qt can finish the original mouse selection after emitting currentRowChanged.
    // Reconcile the painted selected row after that event, not just currentIndex.
    QTimer::singleShot(0,this,restoreOwner);
    stimulusPanel->requestTransition([this,project,target,selectSignal]{
        if (project!=root || currentPage()!=Stimulus) return;
        selectSignal(target);
        syncStimulusPanel();
        updateActions();
    });
}
void Window::focusStimulusEditor() {
    if (stimulusPanel) stimulusPanel->focusEditor();
}
bool Window::resolveStimulusEdit(std::function<void()> continuation) {
    if (!stimulusPanel || !stimulusPanel->editing()) return false;
    if (currentPage()!=Stimulus) selectPage(Stimulus);
    stimulusPanel->requestTransition(std::move(continuation));
    return true;
}
void Window::configurePortStimulus(const QString& pin) {
    if (busy || root.isEmpty() || !eligibleInput(document.value("dut").toObject(),pin)) return;
    const auto project=root;
    if (resolveStimulusEdit([this,project,pin]{if (root==project) configurePortStimulus(pin);})) return;
    selectPage(Stimulus);
    syncStimulusPanel();
    for (int i=0;i<table->model()->rowCount();++i) {
        const auto index=table->model()->index(i,0);
        if (index.data().toString()==pin) {table->selectRow(i);table->scrollTo(index);break;}
    }
    if (!stimulusPanel->configureSignal(pin)) report("该输入有手写约束，请在原始 SV 中修改");
}
bool Window::configPanelEditing() const {
    return (conditionPanel && conditionPanel->editing()) || (stimulusPanel && stimulusPanel->editing());
}

int Window::offset() const {
    return currentPage()==Cases?document.value("sync_meta")["builtin_cases"].toArray().size():0;
}

void Window::updateActions() {
    if (filtering) return;
    const int page=currentPage();
    const bool active=!root.isEmpty();
    const bool canAdd=active && editableTable(page);
    add->setEnabled(canAdd);
    paste->setEnabled(canAdd && page!=Stimulus);
    const auto selection=canAdd?table->selectionModel()->selectedRows():QModelIndexList{};
    if (page==Instructions) syncConditionPanel();
    if (stimulusPanel) stimulusPanel->setEnabled(active && page==Stimulus);
    updateConfigContext();
    const auto block=deleteBlocker(selection);
    const bool deletable=block.isEmpty();
    bool configurable=false;
    if (page==Cases) {
        const auto cases=document.value("gui")["cases"].toArray();
        for (const auto& index : selection) {
            const int i=proxy->mapToSource(index).row()-offset();
            configurable=selection.size()==1 && i>=0 && i<cases.size();
        }
    }
    if (deleteSelection && deleteShortcut) {
        const QString text=QString("删除所选 (%1)").arg(selection.size());
        deleteSelection->setText(text);
        const bool pendingStimulus=page==Stimulus && stimulusPanel && stimulusPanel->editing();
        deleteSelection->setToolTip(!block.isEmpty()?block:pendingStimulus?
            QString("有未应用激励；先选择应用、放弃或留在当前项，再删除。"):
            QString("仅从草稿删除，可撤销；此操作不会直接删文件。"));
        deleteSelection->setEnabled(deletable);
        deleteShortcut->setVisible(editableTable(page));
        deleteShortcut->setEnabled(deletable);
        deleteShortcut->setText(text);
        deleteShortcut->setToolTip(deleteSelection->toolTip());
    }
    edit->setEnabled(configurable);
    updateCaseControls();
    remove->setEnabled(deletable);
    findChild<QPushButton*>("simulate")->setEnabled(active);
    copyConfigAction->setEnabled(active && !busy);
    copyViewAction->setEnabled(active && table->currentIndex().isValid());
    if (page==Ports) {
        const auto selected=table->selectionModel()->selectedRows();
        const auto& eligible=rows->eligiblePorts;
        const bool allowed=active && !busy && !selected.isEmpty() &&
            std::all_of(selected.begin(),selected.end(),[&](const auto& row){return eligible.contains(row.data().toString());});
        for (const char* id:{"portSample","portStimulus"}) {
            auto button=findChild<QPushButton*>(id);
            button->setEnabled(allowed);
            button->setToolTip(allowed?"使用当前选择":"请选择输入信号（不含时钟、复位）");
        }
    }
    updateOverview();
}

void Window::updateValidation() {
    const auto message=validate(document.value("gui").toObject(),storedInputNames(document["dut"].toObject()));
    validation->setText(message);
    validation->setVisible(currentPage()!=Review && !message.isEmpty());
    preview->setEnabled(!root.isEmpty());
}

void Window::change(int page,const QString& key,const QJsonValue& next,int changedRow,const QString& restoredCase) {
    // A stimulus cell edit stores just the affected row in the undo stack.
    // Whole-page operations still own their complete before/after arrays.
    const bool single=page==Stimulus && changedRow>=0;
    const auto before=single?document.value("gui")[key].toArray().at(changedRow):document.value("gui")[key];
    if (before==next) return;
    const auto removal=caseRemovals.value(restoredCase);
    const bool diskAbsent=absentDiskCasesAtLoad.contains(restoredCase);
    history->push(new Change([this,page,key,before,next,changedRow,single,restoredCase,removal,diskAbsent](bool forward){
        if (!restoredCase.isEmpty()) {
            if (forward) {caseRemovals.remove(restoredCase);absentDiskCasesAtLoad.remove(restoredCase);}
            else {
                if (!removal.project.isEmpty()) caseRemovals.insert(restoredCase,removal);
                if (diskAbsent) absentDiskCasesAtLoad.insert(restoredCase);
            }
        }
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
            if (currentPage()==Instructions) syncConditionPanel();
            else if (conditionPanel) conditionPanel->sync(root,document,{});
            if (currentPage()==Overview) {showPage(Overview);return;}
        } else if (currentPage()!=page) selectPage(page);
        else if (changedRow>=0) {
            const auto item=page==Regression || single?value.toObject():value.toArray().at(changedRow).toObject();
            QStringList cells;
            for (const auto& k : fields(page)) cells<<item[k].toString();
            // Appended visual columns are not persisted fields. Recreate
            // them on in-place row updates as well as whole-page loads.
            if (page==Instructions) cells<<QString{};
            else if (page==Stimulus) {
                const int bits=signalWidth(document["dut"].toObject(),item["sig"].toString());
                cells<<(bits?QString::number(bits):QString("—"));
            }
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
    if (page==Stimulus) {focusStimulusEditor();return;}
    const auto old=document.value("gui")[key];
    if (page==Regression) {
        auto data=old.toObject();
        data[field]=text;
        change(page,key,data,row);
    } else {
        const int i=row-offset();
        auto data=old.toArray();
        auto item=data.at(i).toObject();
        if (page==Instructions && field=="name" && item["name"].toString()!=text) {
            const auto oldName=item["name"].toString();
            const auto newName=text.trimmed();
            if (newName.isEmpty()) return report("指令名不能为空。");
            for (int n=0;n<data.size();++n) if (n!=i && data.at(n)["name"].toString().compare(newName,Qt::CaseInsensitive)==0)
                return report("指令名已使用。");
            if (pendingCaseInput() || configPanelEditing()) return report("请先应用或取消未完成的编辑。");
            const auto before=document.value("gui").toObject();
            auto after=before;
            auto cases=before.value("cases").toArray();
            for (int n=0;n<cases.size();++n) {
                auto tc=cases.at(n).toObject();
                if (tc["kind"].toString()!=oldName || oldName.isEmpty()) continue;
                if (tc.value("meta")["origin"]=="external" || tc.value("meta")["rm_shared"].toBool())
                    return report("指令仍关联手写或共享 RM 的用例 "+tc["name"].toString()+"；请先安全换绑。");
                tc["kind"]=newName;
                cases[n]=tc;
            }
            item[field]=newName;
            data[i]=item;
            after["instrs"]=data;
            after["cases"]=cases;
            history->push(new Change([this,before,after,i](bool forward){
                document["gui"]=forward?after:before;
                if (currentPage()!=Instructions) selectPage(Instructions);
                else {
                    const auto instrs=document.value("gui")["instrs"].toArray();
                    if (i>=0 && i<instrs.size() && rows->rowCount()==instrs.size()) {
                        const auto updated=instrs.at(i).toObject();
                        QStringList cells;
                        for (const auto& k : fields(Instructions)) cells<<updated[k].toString();
                        cells<<QString{};
                        rows->updateRow(i,Row{cells,{}});
                        delegate->kinds.clear();
                        for (const QJsonValue v : instrs) delegate->kinds<<v["name"].toString();
                        refreshDetails();
                        updateActions();
                        updateVersion();
                        updateValidation();
                    } else {
                        showPage(Instructions);
                    }
                }
                const auto mapped=proxy->mapFromSource(rows->index(i,0));
                if (mapped.isValid()) {
                    const auto* grid=dynamic_cast<Grid*>(table);
                    if (!grid || !grid->editing()) {
                        table->selectRow(mapped.row());
                        table->scrollTo(mapped);
                    }
                } else report("指令被筛选隐藏；清除筛选后查看。");
            }));
            return;
        }
        if (page==Cases && field=="name") {
            const auto normalized=normalizedCaseName(text);
            static const QRegularExpression legal("^[a-z][a-z0-9_]*$");
            if (!legal.match(normalized).hasMatch() || normalized=="sanity" || normalized.startsWith("tc_"))
                return report("用例名无效或保留；请勿重复使用 tc_ 前缀。");
            const auto reg="tc_"+normalized;
            if (reg!=caseRegistration(item)) {
                if (hasScannedRegistration(caseIdentities,reg))
                    return report("此用例名已在工程中注册。");
                for (int n=0;n<data.size();++n)
                    if (n!=i && caseRegistration(data.at(n).toObject()).compare(reg,Qt::CaseInsensitive)==0)
                        return report("此用例名已在工程草稿中使用。");
            }
            item[field]=normalized;
        } else item[field]=text;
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

QString Window::deleteBlocker(const QModelIndexList& selection) const {
    const auto page=currentPage();
    if (root.isEmpty() || !editableTable(page)) return "此页没有可删除的记录。";
    if (busy) return "当前运行或读取尚未结束。";
    if (selection.isEmpty()) return "请先选择要删除的可见行。";
    if (pendingCaseInput() || (conditionPanel && conditionPanel->editing()) ||
        (page!=Stimulus && stimulusPanel && stimulusPanel->editing())) return "请先应用或取消未完成的编辑。";
    const auto data=document.value("gui")[fieldKey(page)].toArray();
    for (const auto& viewIndex:selection) {
        const auto source=proxy->mapToSource(viewIndex);
        const auto i=source.row()-offset();
        if (!source.isValid() || i<0 || i>=data.size()) return "所选包含内置或失效记录。";
        const auto item=data.at(i).toObject();
        if (item["meta"]["origin"]=="external") return "所选包含不可删除的手写记录。";
        if (page==Stimulus && document.value("sync_meta")["stim_external"].toArray().contains(item["sig"]))
            return "所选包含只读手写约束。";
        if (page==Instructions) {
            const auto name=item["name"].toString();
            QStringList references;
            for (const QJsonValue tc:document.value("gui")["cases"].toArray())
                if (tc["kind"].toString()==name && !name.isEmpty()) references<<tc["name"].toString();
            if (!references.isEmpty()) return "指令 "+name+" 仍关联 "+references.join("、")+"；请先在测试用例页换绑。";
        }
    }
    return {};
}

void Window::clearDeletion() {
    confirmDeletion={};
    if (deleteImpact) deleteImpact->hide();
}

void Window::requestDelete() {
    const auto selected=table->selectionModel()->selectedRows();
    const auto blocked=deleteBlocker(selected);
    if (!blocked.isEmpty()) return report(blocked);
    const auto page=currentPage();
    if (page==Stimulus) {
        const auto project=root;
        QSet<QString> keys;
        for (const auto& row:selected) keys.insert(row.data().toString());
        if (resolveStimulusEdit([this,project,keys]{
            if (root!=project || currentPage()!=Stimulus) return;
            QSet<QString> now;
            for (const auto& row:table->selectionModel()->selectedRows()) now.insert(row.data().toString());
            if (now!=keys) {report("所选对象已变化，请重新选择后删除。");return;}
            requestDelete();
        })) return;
    }
    const auto field=fieldKey(page);
    const auto original=document.value("gui")[field].toArray();
    const auto project=root;
    const auto revision=document.value("_revision");
    const auto originalGui=document.value("gui");
    QStringList names;
    QList<int> removeRows;
    QSet<QString> registrations;
    bool needsConfirmation=selected.size()>1 || !originalGui["draft"].toBool();
    for (const auto& index:selected) {
        const auto source=proxy->mapToSource(index).row()-offset();
        removeRows<<source;
        const auto item=original.at(source).toObject();
        const auto text=index.siblingAtColumn(0).data().toString();
        names<<(text.isEmpty()?QString("未命名行 %1").arg(source+1):text);
        if (page==Cases) {
            const auto reg=caseRegistration(item);
            if (!reg.isEmpty()) {
                registrations.insert(caseKey(index));
                needsConfirmation |= hasScannedRegistration(caseIdentities,reg);
            }
        }
    }
    std::sort(removeRows.begin(),removeRows.end(),std::greater<int>());
    auto apply=[this,page,field,project,revision,originalGui,original,removeRows,registrations]{
        const auto selected=table->selectionModel()->selectedRows();
        QList<int> current;
        for (const auto& index:selected) current<<proxy->mapToSource(index).row()-offset();
        std::sort(current.begin(),current.end(),std::greater<int>());
        if (current!=removeRows || !deleteBlocker(selected).isEmpty() || root!=project || currentPage()!=page || document.value("_revision")!=revision ||
            document.value("gui")!=originalGui || busy || stale || pendingCaseInput() || configPanelEditing()) {
            report("工程或草稿已变化，删除未执行；请重新选择。");
            return;
        }
        auto next=original;
        for (int i:removeRows) next.removeAt(i);
        const auto previousChecks=checkedCases;
        auto nextChecks=previousChecks;
        for (const auto& reg:registrations) nextChecks.remove(reg);
        const auto beforeRemovals=caseRemovals;
        auto afterRemovals=beforeRemovals;
        if (page==Cases) for (const int index:removeRows) {
            const auto row=original.at(index).toObject();
            const auto reg=caseRegistration(row);
            const auto id=scannedIdentity(caseIdentities,reg);
            if (id.value("managed_v4").toBool() && id.value("rebuild_safe").toBool())
                afterRemovals.insert(reg,{project,revision,id,row,index});
        }
        history->push(new Change([this,page,field,original,next,removeRows,previousChecks,nextChecks,beforeRemovals,afterRemovals](bool forward){
            if (page==Cases) caseRemovals=forward?afterRemovals:beforeRemovals;
            auto gui=document.value("gui").toObject();
            gui[field]=forward?next:original;
            document["gui"]=gui;
            if (page==Cases) checkedCases=forward?nextChecks:previousChecks;
            if (currentPage()!=page) selectPage(page);
            else showPage(page);
            if (!forward) {
                QItemSelection selection;
                for (int i:removeRows) {
                    const auto first=proxy->mapFromSource(rows->index(i+offset(),0));
                    if (first.isValid()) selection.select(first,first.siblingAtColumn(proxy->columnCount()-1));
                }
                table->selectionModel()->select(selection,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
            }
        }));
        report("已从草稿删除；原文件未修改，可以撤销。");
    };
    if (!needsConfirmation) {apply();return;}
    confirmDeletion=std::move(apply);
    deleteTargets->setText(QString("将从草稿移除 %1 项：%2。确认回写前不会修改源文件。")
                          .arg(removeRows.size()).arg(names.join("、")));
    deleteImpact->show();
}

void Window::alterRows(bool erase,bool fromClipboard) {
    if (erase) {
        if (deleteSelection && deleteSelection->isEnabled()) deleteSelection->trigger();
        else report(deleteBlocker(table->selectionModel()->selectedRows()));
        return;
    }
    const int page=currentPage();
    if (busy || root.isEmpty() || !editableTable(page)) return;
    if (page==Stimulus) {
        if (fromClipboard) report("激励列表只读；请在右侧配置或使用批量设置。");
        else if (stimulusPanel) stimulusPanel->addSignal();
        return;
    }
    const auto key=fieldKey(page);
    const auto keys=fields(page);
    if (page==Cases && !erase) {
        if (!fromClipboard) return beginCaseForm(true);
        const auto mime=QApplication::clipboard()->mimeData();
        if (!mime) return;
        const auto copied=QJsonDocument::fromJson(mime->data("application/x-svut-cases")).array();
        if (copied.size()>1) return report("请逐个粘贴用例，核对每个新用例的指令和信号。");
        QJsonObject safe;
        if (copied.size()==1) {
            const auto source=copied.first().toObject();
            // Do not accept the source identity, model, paths or permissions.
            safe={{"name",source["name"]},{"kind",source["kind"]},{"custom",source["custom"]}};
        } else {
            const auto lines=mime->text().trimmed().split(u'\n',Qt::SkipEmptyParts);
            if (lines.size()!=1) return report("请粘贴一行用例名和关联指令。");
            const auto fields=lines.first().split(u'\t');
            if (fields.size()>2) return report("用例粘贴仅接受名称和关联指令。");
            safe={{"name",fields.value(0).trimmed()},{"kind",fields.value(1).trimmed()}};
        }
        return beginCaseForm(true,safe);
    }
    auto data=document.value("gui")[key].toArray();
    const int target=data.size();
    if (fromClipboard) {
        const auto mime=QApplication::clipboard()->mimeData();
        if (!mime) return;
        for (const auto& line : mime->text().split('\n',Qt::SkipEmptyParts)) {
            if (line.trimmed().isEmpty()) continue;
            const auto parts=line.split('\t');
            if (parts.size()>keys.size()) { report("粘贴失败，请按表格列顺序使用制表符分隔"); return; }
            QJsonObject item;
            for (int i=0;i<keys.size();++i) item[keys[i]]=parts.value(i).trimmed();
            data.append(item);
        }
    } else {
        QJsonObject item;
        for (const auto& k : keys) item[k]="";
        if (page==Instructions) { item["beats"]="1"; item["lat"]="0"; }
        if (page==Stimulus) item["typ"]="rand";
        data.append(item);
    }
    if (target==data.size()) return;
    change(page,key,data);
    const auto index=proxy->mapFromSource(rows->index(target+offset(),0));
    if (!index.isValid()) {
        table->setCurrentIndex({});
        report("新增项被筛选隐藏；清除筛选后再定位编辑。");
        return;
    }
    table->setCurrentIndex(index);
    table->selectRow(index.row());
    table->scrollTo(index);
    if (!fromClipboard && page!=Stimulus) table->edit(index);
}

void Window::caseEditor() { beginCaseForm(false); }

void Window::showShortcutsDialog() {
    QDialog dialog(this);
    dialog.setObjectName("shortcutsDialog");
    dialog.setWindowTitle("快捷键速查");
    dialog.resize(520,380);
    auto layout=new QVBoxLayout(&dialog);
    layout->setContentsMargins(16,14,16,14);
    layout->setSpacing(10);
    auto title=new QLabel("SVUT Studio 常用快捷键");
    title->setObjectName("module");
    layout->addWidget(title);
    auto tree=new QTreeWidget;
    tree->setHeaderLabels({"快捷键","功能说明"});
    tree->setRootIsDecorated(false);
    tree->setAlternatingRowColors(true);
    tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree->header()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
    tree->header()->setStretchLastSection(true);
    const QList<QPair<QString,QString>> rows{
        {"Ctrl+K","打开全局命令面板（跳转页面、端口、指令、用例或直写文件）"},
        {"Ctrl+S","在 rtl.f / Makefile 编辑器中直接保存落盘"},
        {"Ctrl+Enter","前往回写审阅并查看最新差异"},
        {"Ctrl+J","跳转到运行与结果页面"},
        {"Ctrl+Z / Ctrl+Y","在表格中撤销 / 重做修改（或点击顶栏 ↩ / ↪）"},
        {"Ctrl+B","折叠 / 展开左侧导航栏"},
        {"Ctrl+F","筛选当前表格或运行页实时输出"},
        {"Ctrl+Shift+D","切换标准 / 紧凑行高密度"},
        {"Enter","在输入采样条件或首拍条件输入框中直接应用当前修改"},
        {"F5","重新读取磁盘工程状态"},
        {"Esc","关闭当前弹窗或清空筛选"}
    };
    for (const auto& [k,desc]:rows) new QTreeWidgetItem(tree,{k,desc});
    layout->addWidget(tree,1);
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Close);
    if (auto b=buttons->button(QDialogButtonBox::Close)) b->setText("知道了");
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

void Window::openCommandPalette() {
    struct Entry {
        QString label, group, search;
        std::function<void()> run;
    };
    QList<Entry> entries;
    for (const auto [page,heading]:navigationOrder) {
        const auto name=pages.at(page);
        entries.push_back({name,"页面",(name+" "+pageKey(page)).toCaseFolded(),[this,page]{ selectPage(page); }});
    }
    if (!root.isEmpty() && !busy) {
        entries.push_back({"编辑 rtl/rtl.f（直接保存落盘）","直写文件","rtl.f filelist 编辑 直写 落盘",[this]{ editProjectFileDirect("rtl/rtl.f"); }});
        entries.push_back({"编辑 sim/Makefile（直接保存落盘）","直写文件","makefile sim 编辑 直写 落盘",[this]{ editProjectFileDirect("sim/Makefile"); }});
    }
    entries.push_back({"快捷键速查","快捷操作","shortcuts help 快捷键 帮助",[this]{ showShortcutsDialog(); }});
    entries.push_back({"切换主题（浅色 / 深色 / 跟随系统）","快捷操作","theme dark light 主题 深色 浅色 系统",[this]{ themeButton->click(); }});
    if (auto* d=findChild<QPushButton*>("density"))
        entries.push_back({"切换表格行高密度","快捷操作","density compact 紧凑 标准 行高",[d]{ d->click(); }});
    if (preview->isEnabled())
        entries.push_back({"审阅回写差异  (Ctrl+Enter)","快捷操作","preview review diff 审阅 回写 差异",[this]{ preview->click(); }});
    if (!root.isEmpty()) {
        const auto selectByName=[this](int page,const QString& target){
            selectPage(page);
            filter->clear();
            auto* m=table->model();
            for (int r=0;r<m->rowCount();++r) {
                const auto idx=m->index(r,0);
                if (idx.data().toString()==target) {
                    table->selectionModel()->select(idx,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
                    table->selectionModel()->setCurrentIndex(idx,QItemSelectionModel::NoUpdate);
                    table->scrollTo(idx);
                    return;
                }
            }
        };
        const auto gui=document["gui"].toObject();
        for (const auto& v:gui["instrs"].toArray()) {
            const auto name=v.toObject()["name"].toString();
            if (!name.isEmpty())
                entries.push_back({"指令 · "+name,"指令与采样",("instr "+name).toCaseFolded(),
                    [selectByName,name]{ selectByName(Instructions,name); }});
        }
        for (const auto& v:gui["cases"].toArray()) {
            const auto name=v.toObject()["name"].toString();
            if (!name.isEmpty())
                entries.push_back({"用例 · "+name,"测试用例",("case tc "+name).toCaseFolded(),
                    [selectByName,name]{ selectByName(Cases,name); }});
        }
        for (const auto& v:document["dut"].toObject()["ports"].toArray()) {
            const auto name=v.toObject()["name"].toString();
            if (!name.isEmpty())
                entries.push_back({"端口 · "+name,"DUT 端口",("port signal "+name).toCaseFolded(),
                    [selectByName,name]{ selectByName(Ports,name); }});
        }
    }

    QDialog dialog(this);
    dialog.setObjectName("commandPalette");
    dialog.setWindowTitle("命令面板");
    dialog.setWindowFlags(Qt::Dialog|Qt::FramelessWindowHint);
    dialog.resize(540,380);
    const bool dark=property("studioDark").toBool();
    dialog.setStyleSheet(QString(R"css(
        #commandPalette { background:%1; border:1px solid %2; border-radius:12px; }
        #commandPalette QLineEdit { background:%3; color:%4; border:1px solid %2; border-radius:8px; padding:8px 12px; font-size:14px; }
        #commandPalette QLineEdit:focus { border:1.5px solid %5; }
        #commandPalette QListWidget { background:%1; color:%4; border:none; outline:0; }
        #commandPalette QListWidget::item { padding:8px 12px; border-radius:7px; }
        #commandPalette QListWidget::item:selected { background:%6; color:%5; font-weight:600; }
        #commandPalette QLabel { color:%7; font-size:12px; background:transparent; }
    )css").arg(dark?"#121B2B":"#FFFFFF",dark?"#2E4260":"#CBD5E1",dark?"#0C1320":"#F8FAFD",
               dark?"#EEF4FF":"#0F172A",dark?"#60A5FA":"#1D4ED8",dark?"#182B4B":"#EBF2FF",
               dark?"#768CAB":"#64748B"));
    auto* lay=new QVBoxLayout(&dialog);
    lay->setContentsMargins(14,14,14,12);
    lay->setSpacing(10);
    auto* input=new QLineEdit(&dialog);
    input->setObjectName("commandPaletteInput");
    input->setPlaceholderText("输入页面、端口、指令、用例或快捷操作…");
    auto* list=new QListWidget(&dialog);
    list->setObjectName("commandPaletteList");
    auto* hint=new QLabel("↑↓ 选择   ·   Enter 执行   ·   Esc 关闭",&dialog);
    lay->addWidget(input);
    lay->addWidget(list,1);
    lay->addWidget(hint);

    QList<int> shown;
    auto populate=[&](const QString& q){
        list->clear();
        shown.clear();
        const auto needle=q.trimmed().toCaseFolded();
        for (int i=0;i<entries.size();++i) {
            if (!needle.isEmpty() && !entries[i].search.contains(needle) &&
                !entries[i].label.toCaseFolded().contains(needle)) continue;
            shown.push_back(i);
            auto* item=new QListWidgetItem(entries[i].label+"    ["+entries[i].group+"]",list);
            item->setData(Qt::UserRole,i);
        }
        if (list->count()) list->setCurrentRow(0);
    };
    populate({});
    connect(input,&QLineEdit::textChanged,&dialog,populate);
    auto runCurrent=[&]{
        auto* item=list->currentItem();
        if (!item) return;
        const int idx=item->data(Qt::UserRole).toInt();
        dialog.accept();
        if (idx>=0 && idx<entries.size()) entries[idx].run();
    };
    connect(list,&QListWidget::itemActivated,&dialog,[&](QListWidgetItem*){ runCurrent(); });
    connect(input,&QLineEdit::returnPressed,&dialog,runCurrent);
    struct NavFilter final : QObject {
        QListWidget* list;
        bool eventFilter(QObject*,QEvent* e) override {
            if (e->type()==QEvent::KeyPress) {
                const auto key=static_cast<QKeyEvent*>(e)->key();
                if ((key==Qt::Key_Down || key==Qt::Key_Up) && list->count()) {
                    const int next=qBound(0,list->currentRow()+(key==Qt::Key_Down?1:-1),list->count()-1);
                    list->setCurrentRow(next);
                    return true;
                }
            }
            return false;
        }
    };
    auto* navFilter=new NavFilter;
    navFilter->setParent(&dialog);
    navFilter->list=list;
    input->installEventFilter(navFilter);
    const auto center=geometry().center();
    dialog.move(center.x()-dialog.width()/2,geometry().top()+76);
    input->setFocus();
    dialog.exec();
}

#include "gui/window_view.inc"
#include "gui/pages/config_surface.inc"

} // namespace svut::desktop
