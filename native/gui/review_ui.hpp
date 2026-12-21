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
    const QString page=dark?"#131D2C":"#F2F5F9", card=dark?"#192940":"#FFFFFF",
                  ink=dark?"#EBF2FF":"#172B45", subtle=dark?"#B1C2DA":"#526B86",
                  rule=dark?"#364A66":"#D0DDED", table=dark?"#21344E":"#EEF3F9",
                  selected=dark?"#254372":"#E7EEFD", blue=dark?"#9DBDFF":"#244FC2";
    surface->setStyleSheet(QString(R"css(
        QWidget[reviewSurface="true"] { background:%1; color:%3; }
        QFrame#reviewCard { background:%2; border:1px solid %5; border-radius:9px; }
        QWidget[reviewSurface="true"] QLabel, QWidget[reviewSurface="true"] QCheckBox {
            background:transparent; color:%3; border:0;
        }
        QWidget[reviewSurface="true"] QLabel[reviewRole="title"] { font-size:24px; font-weight:700; }
        QWidget[reviewSurface="true"] QLabel[reviewRole="heading"] { font-size:17px; font-weight:700; }
        QWidget[reviewSurface="true"] QLabel[reviewRole="context"] { font-size:13px; color:%4; }
        QWidget[reviewSurface="true"] QLabel[reviewRole="chip"] {
            font-size:13px; padding:3px 8px; color:%9; background:%10; border-radius:5px;
        }
        QWidget[reviewSurface="true"] QLabel[reviewRole="notice"] {
            font-size:14px; padding:12px 16px; color:%9; background:%10; border-radius:7px;
        }
        QWidget[reviewSurface="true"] QLabel[reviewRole="danger"] {
            font-size:14px; padding:12px 16px; color:%11; background:%12; border-radius:7px;
        }
        QWidget[reviewSurface="true"] QLabel[reviewRole="success"] { color:%13; background:%14; padding:4px 7px; border-radius:5px; }
        QWidget[reviewSurface="true"] QTableWidget#reviewTable { background:%2; color:%3; border:0; gridline-color:%5; }
        QWidget[reviewSurface="true"] QTableWidget#reviewTable::item { padding:0 12px; color:%3; border-bottom:1px solid %5; }
        QWidget[reviewSurface="true"] QTableWidget#reviewTable::item:selected { background:%7; color:%3; }
        QWidget[reviewSurface="true"] QHeaderView::section {
            background:%6; color:%4; border:0; border-bottom:1px solid %5; padding:0 12px;
            font-size:13px; font-weight:500;
        }
        QWidget[reviewSurface="true"] QPushButton { background:%2; color:%3; border:1px solid %5; border-radius:6px;
            padding:0 12px; min-height:32px; font-size:14px; }
        QWidget[reviewSurface="true"] QPushButton:hover { color:%8; background:%7; }
        QWidget[reviewSurface="true"] QPushButton#apply:enabled { background:#244FC2; color:white; border-color:#244FC2;
            font-weight:700; }
        QWidget[reviewSurface="true"] QPushButton:disabled { color:%4; background:%1; border-style:dashed; }
        QWidget[reviewSurface="true"] QPlainTextEdit[reviewRole="code"] {
            background:%1; color:%3; border:1px solid %5; border-radius:6px; padding:7px 0;
        }
        QWidget[reviewSurface="true"] QPlainTextEdit[reviewRole="notes"] {
            background:%1; color:%4; border:1px solid %5; border-radius:6px; padding:7px 10px;
        }
        QWidget[reviewSurface="true"] QTabWidget::pane { border:none; }
        QWidget[reviewSurface="true"] QTabBar::tab { background:%6; color:%4; border:1px solid %5;
            padding:6px 14px; margin-right:5px; border-radius:5px; }
        QWidget[reviewSurface="true"] QTabBar::tab:selected { background:%7; color:%8; }
        QWidget[reviewSurface="true"] QTabBar::tab:disabled { color:%4; background:%1; border-style:dashed; }
        QWidget[reviewSurface="true"] QScrollArea { background:transparent; border:0; }
        #reviewStack, #reviewPage { background:transparent; }
        #reviewRule { background:%5; border:0; }
        QWidget[reviewSurface="true"] QCheckBox::indicator:unchecked {
            width:14px; height:14px; border:1px solid %4; background:%2; border-radius:4px;
        }
    )css").arg(page,card,ink,subtle,rule,table,selected,blue)
         .arg(dark?"#ffca74":"#8C4700",dark?"#3B3026":"#FFF1D6",
              dark?"#ffadb7":"#B61835",dark?"#452935":"#FDE8EB",
              dark?"#8CF1CF":"#006D58",dark?"#14433C":"#E1F4EE"));
}

inline QLabel* label(const QString& value,const char* role="",bool wrap=false) {
    auto l=new QLabel(value);
    l->setTextFormat(Qt::PlainText);
    l->setProperty("reviewRole",role);
    l->setWordWrap(wrap);
    return l;
}

inline QVBoxLayout* card(QVBoxLayout* outer,int stretch=0,int padding=18) {
    auto frame=new QFrame;
    frame->setObjectName("reviewCard");
    auto body=new QVBoxLayout(frame);
    body->setContentsMargins(padding,16,padding,12);
    body->setSpacing(12);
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
            const QRect chip(opt.rect.x()+12,opt.rect.center().y()-11,w,23);
            const auto dark=opt.palette.color(QPalette::Base).lightness()<120;
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(dark?"#3B3026":"#FFF1D6"));
            p->drawRoundedRect(chip,5,5);
            p->setPen(QColor(dark?"#FFCA74":"#8C4700"));
            p->setFont(opt.font);
            p->drawText(chip,Qt::AlignCenter,text);
            p->restore();
        } else QStyledItemDelegate::paint(p,opt,item);
        if (item.column()==0 && opt.state.testFlag(QStyle::State_Selected))
            p->fillRect(QRect(opt.rect.topLeft(),QSize(3,opt.rect.height())),QColor("#244FC2"));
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
