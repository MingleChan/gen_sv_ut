#pragma once
#include <QtWidgets>
#include <algorithm>

namespace svut::desktop::reviewui {
// Shared visual grammar for P20/P21/P32. A preview owns only a view, not a writer.
inline bool isDark(const QWidget* owner) {
    if (!owner) return false;
    const auto shell=owner->window();
    const auto mode=shell->property("studioDark");
    return mode.isValid()?mode.toBool():shell->palette().color(QPalette::Window).lightness()<120;
}

inline QFont mono(int px=14) {
    auto font=QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPixelSize(px);
    return font;
}

inline void appearance(QWidget* surface,bool dark) {
    const QString page=dark?"#0A0F18":"#F3F5F8", card=dark?"#121B2B":"#FFFFFF",
                  ink=dark?"#EEF4FF":"#0F172A", subtle=dark?"#768CAB":"#64748B",
                  rule=dark?"#1E2C42":"#E2E7F0", table=dark?"#0F1725":"#F7F9FC",
                  selected=dark?"#182B4B":"#EBF2FF", blue=dark?"#3B82F6":"#1D4ED8";
    surface->setStyleSheet(QString(R"css(
        QWidget[reviewSurface="true"] { background:%1; color:%3; }
        QFrame#reviewCard { background:%2; border:1px solid %5; border-radius:10px; }
        QWidget[reviewSurface="true"] QLabel, QWidget[reviewSurface="true"] QCheckBox {
            background:transparent; color:%3; border:0;
        }
        QWidget[reviewSurface="true"] QLabel[reviewRole="title"] { font-size:20px; font-weight:750; }
        QWidget[reviewSurface="true"] QLabel[reviewRole="heading"] { font-size:15px; font-weight:700; }
        QWidget[reviewSurface="true"] QLabel[reviewRole="context"] { font-size:12.5px; color:%4; }
        QWidget[reviewSurface="true"] QLabel[reviewRole="chip"] {
            font-size:12px; font-weight:600; padding:2px 8px; color:%9; background:%10; border-radius:5px;
        }
        QWidget[reviewSurface="true"] QLabel[reviewRole="notice"] {
            font-size:13px; padding:10px 14px; color:%9; background:%10; border-radius:7px;
        }
        QWidget[reviewSurface="true"] QLabel[reviewRole="danger"] {
            font-size:13px; padding:10px 14px; color:%11; background:%12; border-radius:7px;
        }
        QWidget[reviewSurface="true"] QLabel[reviewRole="success"] { color:%13; background:%14; padding:3px 8px; border-radius:5px; }
        QWidget[reviewSurface="true"] QTableWidget#reviewTable { background:%2; color:%3; border:0; gridline-color:%5; }
        QWidget[reviewSurface="true"] QTableWidget#reviewTable::item { padding:0 12px; color:%3; border-bottom:1px solid %5; }
        QWidget[reviewSurface="true"] QTableWidget#reviewTable::item:selected { background:%7; color:%3; }
        QWidget[reviewSurface="true"] QHeaderView::section {
            background:%6; color:%4; border:0; border-bottom:1px solid %5; padding:0 12px;
            font-size:12px; font-weight:600;
        }
        QWidget[reviewSurface="true"] QPushButton { background:%2; color:%3; border:1px solid %5; border-radius:7px;
            padding:0 12px; min-height:30px; font-size:13px; font-weight:500; }
        QWidget[reviewSurface="true"] QPushButton:hover:enabled { color:%8; background:%7; border-color:%8; }
        QWidget[reviewSurface="true"] QPushButton#apply:enabled { background:%8; color:white; border-color:%8;
            font-weight:650; }
        QWidget[reviewSurface="true"] QPushButton:disabled { color:%4; background:%1; border-style:dashed; }
        QWidget[reviewSurface="true"] QPlainTextEdit[reviewRole="code"] {
            background:%15; color:%3; border:1px solid %5; border-radius:7px; padding:7px 0;
        }
        QWidget[reviewSurface="true"] QPlainTextEdit[reviewRole="notes"] {
            background:%15; color:%4; border:1px solid %5; border-radius:7px; padding:7px 10px;
        }
        QWidget[reviewSurface="true"] QTabWidget::pane { border:none; }
        QWidget[reviewSurface="true"] QTabBar::tab { background:%6; color:%4; border:1px solid %5;
            padding:6px 14px; margin-right:5px; border-radius:6px; }
        QWidget[reviewSurface="true"] QTabBar::tab:selected { background:%7; color:%8; }
        QWidget[reviewSurface="true"] QTabBar::tab:disabled { color:%4; background:%1; border-style:dashed; }
        QWidget[reviewSurface="true"] QScrollArea { background:transparent; border:0; }
        #reviewStack, #reviewPage { background:transparent; }
        #reviewRule { background:%5; border:0; }
        QWidget[reviewSurface="true"] QCheckBox { spacing:6px; }
        QWidget[reviewSurface="true"] QCheckBox::indicator { width:14px; height:14px; border-radius:4px; }
        QWidget[reviewSurface="true"] QCheckBox::indicator:unchecked {
            border:1.5px solid %4; background:%2;
        }
        QWidget[reviewSurface="true"] QCheckBox::indicator:checked {
            border:1.5px solid %8; background:%8; image:url(:/studio/check.xpm);
        }
    )css").arg(page,card,ink,subtle,rule,table,selected,blue)
         .arg(dark?"#FBBF24":"#B45309",dark?"#2E2411":"#FFFBEB",
              dark?"#FB7185":"#BE123C",dark?"#331520":"#FFF1F2",
              dark?"#34D399":"#047857",dark?"#0D2C26":"#ECFDF5",
              dark?"#0C1320":"#F8FAFD"));
}

inline QLabel* label(const QString& value,const char* role="",bool wrap=false) {
    auto l=new QLabel(value);
    l->setTextFormat(Qt::PlainText);
    l->setProperty("reviewRole",role);
    l->setWordWrap(wrap);
    return l;
}

inline QVBoxLayout* card(QVBoxLayout* outer,int stretch=0,int padding=16) {
    auto frame=new QFrame;
    frame->setObjectName("reviewCard");
    auto body=new QVBoxLayout(frame);
    body->setContentsMargins(padding,14,padding,12);
    body->setSpacing(10);
    outer->addWidget(frame,stretch);
    return body;
}

class Rows : public QStyledItemDelegate {
public:
    explicit Rows(QWidget* owner) : QStyledItemDelegate(owner) {}
    void paint(QPainter* p,const QStyleOptionViewItem& opt,const QModelIndex& item) const override {
        const bool badge=item.data(Qt::UserRole+1).toBool();
        if (badge) {
            auto empty=opt;
            initStyleOption(&empty,item);
            const auto text=empty.text;
            empty.text.clear();
            auto style=opt.widget?opt.widget->style():QApplication::style();
            style->drawControl(QStyle::CE_ItemViewItem,&empty,p,opt.widget);
            const auto w=opt.fontMetrics.horizontalAdvance(text)+16;
            const QRect chip(opt.rect.x()+12,opt.rect.center().y()-11,w,22);
            const auto dark=opt.palette.color(QPalette::Base).lightness()<120;
            const bool isAdd=text=="新增", isDel=text=="删除";
            const QColor bg=isAdd?QColor(dark?"#0D2C26":"#ECFDF5"):isDel?QColor(dark?"#331520":"#FFF1F2"):QColor(dark?"#2E2411":"#FFFBEB");
            const QColor fg=isAdd?QColor(dark?"#34D399":"#047857"):isDel?QColor(dark?"#FB7185":"#BE123C"):QColor(dark?"#FBBF24":"#B45309");
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(Qt::NoPen);
            p->setBrush(bg);
            p->drawRoundedRect(chip,5,5);
            p->setPen(fg);
            p->setFont(opt.font);
            p->drawText(chip,Qt::AlignCenter,text);
            p->restore();
        } else QStyledItemDelegate::paint(p,opt,item);
        if (item.column()==0 && opt.state.testFlag(QStyle::State_Selected))
            p->fillRect(QRect(opt.rect.topLeft(),QSize(3,opt.rect.height())),QColor("#1D4ED8"));
    }
};

inline QTableWidget* table(const QStringList& headers) {
    auto result=new QTableWidget(0,headers.size());
    result->setObjectName("reviewTable");
    result->setHorizontalHeaderLabels(headers);
    result->setItemDelegate(new Rows(result));
    result->setShowGrid(false);
    result->verticalHeader()->hide();
    result->verticalHeader()->setDefaultSectionSize(45);
    auto h=result->horizontalHeader();
    h->setMinimumHeight(36);
    h->setDefaultAlignment(Qt::AlignLeft|Qt::AlignVCenter);
    h->setSectionResizeMode(QHeaderView::Stretch);
    h->setSectionsClickable(false);
    result->setSelectionBehavior(QAbstractItemView::SelectRows);
    result->setSelectionMode(QAbstractItemView::SingleSelection);
    result->setEditTriggers(QAbstractItemView::NoEditTriggers);
    result->setDragDropMode(QAbstractItemView::NoDragDrop);
    result->setWordWrap(false);
    result->setTextElideMode(Qt::ElideMiddle);
    result->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    return result;
}

inline void row(QTableWidget* table,const QStringList& cells,std::initializer_list<int> monos={},bool fixedHeight=true) {
    const auto y=table->rowCount();
    table->insertRow(y);
    for (qsizetype x=0;x<cells.size();++x) {
        auto cell=new QTableWidgetItem(cells.at(x));
        cell->setToolTip(cells.at(x).toHtmlEscaped());
        if (std::find(monos.begin(),monos.end(),x)!=monos.end()) cell->setFont(mono());
        if (!x && (cells.at(x)=="新增" || cells.at(x)=="修改" || cells.at(x)=="删除" || cells.at(x).startsWith("拟")))
            cell->setData(Qt::UserRole+1,true);
        table->setItem(y,x,cell);
    }
    // Show three rows without scrolling, like the reference. Longer lists
    // scroll independently; horizontal scrolling/selection remains native.
    if (fixedHeight) table->setFixedHeight(36+qMin(table->rowCount(),3)*45+1);
}

void setDiffDark(QPlainTextEdit* view,bool dark);
QPlainTextEdit* fileDiff(bool dark,const QString& objectName="diff");
void showFileDiff(QPlainTextEdit* view,const QString& text);
}
