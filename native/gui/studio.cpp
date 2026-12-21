#include "gui/studio.hpp"
#include "gui/editor.hpp"
#include "gui/simulation.hpp"
#include "gui/pages/config_style.hpp"
#include <QtWidgets>

namespace svut::desktop {
namespace {
// Action IDs are separate from the existing non-negative page IDs.
enum ActionGlyph { OpenFolder=-4, SaveDraft, PreviewDiff, SourceFile };
// Draw at the device scale. No QtSvg plugin or icon font on the execution host.
QIcon glyph(int page,QColor color,qreal scale) {
    QPixmap image(qRound(20*scale),qRound(20*scale));
    image.setDevicePixelRatio(scale);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color,1.55,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    switch (page) {
    case -6: p.drawEllipse(QPointF(8,8),5.5,5.5); p.drawLine(12,12,18,18); break;
    case -7: p.drawArc(3,3,14,14,22*16,293*16); p.drawPolyline(QPolygon{{12,4},{17,4},{17,9}}); break;
    case -8: p.drawPolygon(QPolygon{{6,3},{16,10},{6,17}}); break;
    case -9: p.drawLine(4,4,16,16); p.drawLine(4,16,16,4); break;
    case OpenFolder:
        p.drawPolyline(QPolygon{{2,16},{2,4},{8,4},{10,6},{17,6},{17,9}});
        p.drawPolygon(QPolygon{{2,16},{5,9},{19,9},{16,16}});
        break;
    case SaveDraft:
        p.drawPolygon(QPolygon{{3,3},{14,3},{17,6},{17,17},{3,17}});
        p.drawPolyline(QPolygon{{6,3},{6,8},{13,8},{13,3}});
        p.drawPolyline(QPolygon{{6,17},{6,12},{14,12},{14,17}});
        break;
    case PreviewDiff:
    case Review: {
        QPainterPath eye;
        eye.moveTo(1,10);
        eye.cubicTo(5,2,15,2,19,10);
        eye.cubicTo(15,18,5,18,1,10);
        p.drawPath(eye);
        p.drawEllipse(QPointF(10,10),2.5,2.5);
        break;
    }
    case SourceFile:
        p.drawPolygon(QPolygon{{4,2},{12,2},{17,7},{17,18},{4,18}});
        p.drawPolyline(QPolygon{{12,2},{12,7},{17,7}});
        p.drawLine(7,11,14,11);
        p.drawLine(7,14,12,14);
        break;
    case Ports:
        p.drawRect(5,5,10,10); p.drawRect(8,8,4,4);
        for (int i:{7,13}) { p.drawLine(i,2,i,5); p.drawLine(i,15,i,18); p.drawLine(2,i,5,i); p.drawLine(15,i,18,i); }
        break;
    case Instructions: p.drawPolyline(QPolygon{{1,12},{5,12},{5,4},{10,4},{10,16},{15,16},{15,8},{19,8}}); break;
    case Stimulus:
        p.drawPolyline(QPolygon{{2,5},{6,5},{14,15},{18,15},{15,12}});
        p.drawPolyline(QPolygon{{2,15},{6,15},{14,5},{18,5},{15,8}});
        break;
    case Cases:
        p.drawPolyline(QPolygon{{6,4},{3,4},{3,18},{17,18},{17,4},{14,4}});
        p.drawRect(6,2,8,4); p.drawLine(6,10,14,10); p.drawLine(6,14,14,14); break;
    case Regression: p.drawPolygon(QPolygon{{5,2},{17,10},{5,18}}); break;
    case Overview:
        for (int x:{3,11}) for (int y:{3,11}) p.drawRect(x,y,6,6);
        break;
    case History:
        p.drawArc(3,3,14,14,225*16,320*16); p.drawPolyline(QPolygon{{2,6},{2,11},{7,11}});
        p.drawPolyline(QPolygon{{10,6},{10,11},{13,12}}); break;
    default:
        for (int y:{5,10,15}) {
            int x=y==10?13:7;
            p.drawLine(2,y,x-2,y); p.drawEllipse(QPoint(x,y),2,2); p.drawLine(x+2,y,18,y);
        }
    }
    return QIcon(image);
}

class SvColor final : public QSyntaxHighlighter {
    void highlightBlock(const QString& line) override {
        static const QRegularExpression tokens(
            R"re(//.*|"(?:\\.|[^"\\])*"|\b(?:virtual|function|void|ref|endfunction|begin|end|if|else|return|int|logic|bit|dut_txn)\b|\b\d+(?:'[bdhoBDHO][\w]+)?|\b\w+(?=\s*\()|\.\w+)re");
        auto matches=tokens.globalMatch(line);
        while (matches.hasNext()) {
            const auto m=matches.next();
            const auto ch=m.captured().front();
            setFormat(m.capturedStart(),m.capturedLength(),
                QColor(ch=='/'?"#97abc6":ch=='.'?"#62e5cd":ch.isDigit() || ch=='"'?"#ffca75":
                       line.mid(m.capturedEnd(),1)=="("?"#78d3ff":"#c7a9ff"));
        }
    }
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;
};
}

QIcon studioGlyph(int id,QColor color,qreal scale) {return glyph(id,color,scale);}

void highlightSv(QPlainTextEdit* editor) {
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    editor->setTabStopDistance(editor->fontMetrics().horizontalAdvance(' ')*4);
    new SvColor(editor->document());
}

void styleStudio(QWidget* w,QListWidget* nav,bool dark,int size) {
    const QString fg=dark?"#EBF2FF":"#172B45", bg=dark?"#192940":"#FFFFFF",
                  side=dark?"#152338":"#F1F5FA", line=dark?"#364A66":"#D7E0EC",
                  muted=dark?"#B1C2DA":"#536981", accent=dark?"#9DBDFF":"#224FC4",
                  selected=dark?"#254372":"#E9F0FF", canvas=dark?"#101B2B":"#F5F7FB";
    w->setProperty("studioDark",dark);
    auto palette=w->palette();
    palette.setColor(QPalette::Window,QColor(bg));
    palette.setColor(QPalette::WindowText,QColor(fg));
    palette.setColor(QPalette::Base,QColor(bg));
    palette.setColor(QPalette::Text,QColor(fg));
    palette.setColor(QPalette::AlternateBase,QColor(side));
    palette.setColor(QPalette::Highlight,QColor(selected));
    palette.setColor(QPalette::HighlightedText,QColor(accent));
    palette.setColor(QPalette::PlaceholderText,QColor(muted));
    w->setPalette(palette);
    for (int i=0;i<nav->count();++i) {
        const auto id=nav->item(i)->data(Qt::UserRole).toInt();
        if (id<0) continue;
        auto icons=glyph(id,QColor(muted),w->devicePixelRatioF());
        icons.addPixmap(glyph(id,QColor(accent),w->devicePixelRatioF()).pixmap(20,20),QIcon::Selected);
        nav->item(i)->setIcon(icons);
    }
    const auto file=glyph(SourceFile,QColor(muted),w->devicePixelRatioF());
    for (auto button:w->findChildren<QPushButton*>()) {
        const auto id=button->objectName();
        if (button->property("fileLink").toBool()) button->setIcon(file);
        else if (id=="open") button->setIcon(glyph(OpenFolder,QColor(fg),w->devicePixelRatioF()));
        else if (id=="reload") button->setIcon(glyph(-7,QColor(fg),w->devicePixelRatioF()));
        else if (id=="simulate") button->setIcon(glyph(-8,Qt::white,w->devicePixelRatioF()));
        else continue;
        button->setIconSize(QSize(18,18));
    }
    auto css=QString(R"css(
        QWidget { color:%1; background:%2; font-family:"DejaVu Sans","Noto Sans CJK SC","Microsoft YaHei UI"; font-size:%8px }
        #welcome,#workspacePane,#workspaceTablePane,#workspaceContentSplit,#overviewContent,#overviewPane,#overviewBody,#overviewLower { background:%16 }
        #studioTopBar { background:%2; border-bottom:1px solid %4 }
        #topDivider { background:%4; border:0 }
        #railProjectCard { border-bottom:1px solid %4; background:%3 }
        #railProjectCard QLabel { background:%3 }
        #side #railProject { color:%1; font-family:"DejaVu Sans Mono","Consolas"; font-size:16px; font-weight:bold }
        #railModule { color:%5; font-size:%9px }
        #navFold,#theme { background:transparent; border:0; padding:0; font-size:18px }
        #navFold:hover,#theme:hover { background:%7 }
        #overviewCrumb,#studioMuted { color:%5; font-size:%9px; background:transparent }
        #studioCard,#overviewBanner,#inspector,#workingTable { background:%2; border:1px solid %4; border-radius:9px }
        #studioCard QLabel,#overviewBanner QLabel,#portDetails QLabel { background:transparent }
        #cardTitle { font-size:18px; font-weight:bold }
        #overviewBanner { border-left:4px solid %6; }
        #overviewBanner[failed="true"] { border-left-color:%12; }
        #overviewBanner #overviewBannerMark { background:%7; border-radius:5px; font-size:22px; color:%6 }
        #overviewBanner #overviewBannerMark[failed="true"] { background:%17; color:%12 }
        #overviewTableHeader { background:%3; border-bottom:1px solid %4 }
        #studioPropertyRow { border-bottom:1px solid %4 }
        #overviewMetric { font-family:"DejaVu Sans","Noto Sans CJK SC","Microsoft YaHei UI"; font-size:28px; font-weight:bold }
        #overviewBadge { border-radius:5px; padding:3px 8px; background:%3; color:%5; font-size:%9px }
        #overviewBadge[ready="true"] { background:%18; color:%15 }
        #overviewFile { background:%16; border:1px solid %4; border-radius:6px; padding:12px 14px;
            color:%5; font-family:"DejaVu Sans Mono","Consolas"; }
        #portDetailName,#portDeclaration,#portValue { font-family:"DejaVu Sans Mono","Noto Sans CJK SC","Consolas"; }
        #portDeclaration { min-height:40px }
        #portDetails #portDeclaration[narrowDeclaration="true"] { background:%16; border:1px solid %4; border-radius:6px; min-height:34px; padding:4px 12px }
        #portDeclarationLabel { font-weight:bold }
        #portDetails #portPurposeBadge { color:%6; background:%7; border-radius:4px; padding:2px 7px; font-size:%9px }
        #studioLink, QPushButton[studioLink="true"] { color:%6; border:0; background:transparent; padding:3px 0 }
        #studioLink:hover, QPushButton[studioLink="true"]:hover { text-decoration:underline }
        #studioSecondary,#preview { color:%6; background:%7; border:1px solid %7; font-weight:bold }
        #portStimulus:enabled { color:white; background:#2456CB; border-color:#2456CB; font-weight:bold }
        #portStimulus:disabled { background:%16 }
        #side, #side QLabel, #side QPushButton, QListWidget, #footer { background:%3; color:%5; border:0 }
        #side { border-right:1px solid %4 }
        #footer { background:%2; border-top:1px solid %4 }
        #footer QLabel { color:%5; background:transparent; font-size:12px }
        #footerPath { color:%5; font-weight:normal }
        #brand { font-size:17px; font-weight:bold; color:%1 }
        #mark { background:#2456CB; border-radius:6px }
        QMenuBar { background:%2; color:%1; spacing:3px }
        QMenuBar::item { padding:8px 10px; border-radius:5px }
        QMenuBar::item:selected { background:%7; color:%6 }
        #overviewPane, #overviewContent { background:%16; border:none }
        #overviewCard { background:%2; border:1px solid %4; border-radius:8px }
        #overviewCard QLabel { background:transparent }
        #overviewLead { font-size:%11px; font-weight:bold }

        #welcomeTitle { color:%1; font-size:26px; font-weight:bold }
        #overviewOpen, #overviewCreate { padding:9px 18px; font-weight:bold }
        #recentProject { text-align:left; font-weight:bold }
        #overviewOpen, #overviewPrimary { background:#2456CB; color:white; border-color:#2456CB; font-weight:bold }
        #overviewOpen:hover, #overviewPrimary:hover { background:#315BD1; color:white }
        #side QPushButton[fileLink="true"] { text-align:left; padding-left:10px; font-size:%9px }
        #side #group { font-size:%9px; padding-left:9px }
        QListWidget::item { padding:9px 7px; margin:1px 0; border-radius:6px }
        #navigation { selection-color:%6; selection-background-color:%7 }
        #navigation::item { padding:6px 7px }
        QListWidget::item:selected, #count { background:%7; color:%6; font-weight:bold }
        QListWidget::item:hover:!selected, #side QPushButton:hover { background:%7; color:%6 }
        #module, #inspectorTitle { font-size:%11px; font-weight:bold }
        #heading { font-size:24px; font-weight:bold; background:transparent }
        #heading[compactHeading="true"] { font-size:20px }
        #path, #summary, #hint, #eyebrow { color:%5; font-size:%9px }
        #count { padding:0; color:%5; background:transparent; font-size:%9px; font-weight:normal }
        #validation { color:%12 }
        #version { color:%5; font-size:%9px; background:%18; border-radius:4px; padding:3px 9px }
        #version[dirty="true"] { background:%19 }
        #version[stale="true"] { background:%17 }
        #version[empty="true"] { background:transparent; padding:0 }
        #pending { color:%13 }

        #object { background:%7; color:%6; padding:10px; border-radius:7px; font-weight:bold }
        QPushButton, QToolButton, QLineEdit, QComboBox, QSpinBox, QPlainTextEdit, QTableView {
            border:1px solid %4; border-radius:6px; padding:6px 9px;
            selection-background-color:%7; selection-color:%6
        }
        QPushButton, QComboBox, QLineEdit, QSpinBox { min-height:21px }
        QComboBox { padding-right:8px }
        QScrollBar:vertical { width:12px; margin:1px; background:transparent }
        QScrollBar:horizontal { height:12px; margin:1px; background:transparent }
        QScrollBar::handle { min-height:28px; min-width:28px; background:#77788ba9; border-radius:5px }
        QScrollBar::handle:hover { background:%5 }
        QScrollBar::add-line, QScrollBar::sub-line { width:0; height:0; border:none }
        QScrollBar::add-page, QScrollBar::sub-page { background:transparent }
        QComboBox:focus, QSpinBox:focus, QPlainTextEdit:focus { border-color:%6 }
        QPushButton:pressed { background:%7; border-color:%6 }
        QMenu::item:disabled { color:%14 }
        #emptyTableHint { color:%5; background:transparent; padding:4px; }
        QComboBox::drop-down { border:0; width:23px }
        QComboBox::down-arrow { image:url(:/studio/chevron.xpm); width:10px; height:6px }
        #filter { min-height:28px; padding-top:4px; padding-bottom:4px }
        #filter:focus { border-color:#224FC4 }
        QMenu { border:1px solid %4; border-radius:8px; padding:5px; background:%2 }
        QMenu::item { padding:7px 20px; border-radius:5px }
        QMenu::separator { height:1px; background:%4; margin:3px 0 }
        QMenu::item:selected, QPushButton:hover, QToolButton:hover { background:%7; color:%6 }
        #runStatus { font-weight:bold; color:%6 }
        #runStatus[problem="true"] { color:%12 }
        #activity QCheckBox::indicator:unchecked, #runPage QCheckBox::indicator:unchecked {
            width:12px; height:12px; border:1px solid %5; border-radius:3px; background:%2 }
        #activity QCheckBox::indicator:checked, #runPage QCheckBox::indicator:checked { width:14px; height:14px }
        #cancel:enabled { color:%12; border-color:%12 }
        #side QScrollBar:vertical, #activity QScrollBar:vertical, #runPage QScrollBar:vertical { background:transparent; width:11px; margin:1px }
        #activity QScrollBar:horizontal, #runPage QScrollBar:horizontal { background:transparent; height:11px; margin:1px }
        #side QScrollBar::handle, #activity QScrollBar::handle, #runPage QScrollBar::handle { background:#88788ba9; border-radius:4px; min-width:24px; min-height:24px }
        #side QScrollBar::handle:hover, #activity QScrollBar::handle:hover, #runPage QScrollBar::handle:hover { background:#8f97c5 }
        #side QScrollBar::add-line, #side QScrollBar::sub-line, #activity QScrollBar::add-line, #runPage QScrollBar::add-line, #activity QScrollBar::sub-line, #runPage QScrollBar::sub-line { width:0; height:0; border:none }
        #side QScrollBar::add-page, #side QScrollBar::sub-page, #activity QScrollBar::add-page, #runPage QScrollBar::add-page, #activity QScrollBar::sub-page, #runPage QScrollBar::sub-page { background:transparent }
        #activity QComboBox::drop-down, #runPage QComboBox::drop-down { border:none; width:22px }
        #activity QTreeView::item:selected, #runPage QTreeView::item:selected { background:%7; color:%6 }
        #activity QHeaderView::section, #runPage QHeaderView::section { padding:5px 7px }
        #settings { background:%3; border-radius:9px }
        #settings QLabel { background:transparent }
        #settings QCheckBox { background:%3 }
        QScrollArea { border:none }
        QTreeView { border:1px solid %4; border-radius:6px; selection-background-color:%7; selection-color:%6 }
        QTreeView::item { padding:4px 6px }
        QTreeView::item:hover { background:%7 }
        #positive { color:%15; font-weight:bold }
        #open, #draft, #preview, #reviewCancel { padding:6px 12px }
        #simulate, #start, #apply { padding:6px 12px }
        #simulate { font-weight:bold }
        #simulate:enabled, #start:enabled, #apply:enabled { background:#2456CB; color:white; border-color:#2456CB }
        #simulate:hover:enabled, #start:hover:enabled, #apply:hover:enabled { background:#315BD1 }
        #editorTools { border:none; spacing:3px }
        #editorTools QPushButton, #editorTools QToolButton { padding:4px 8px; border:none; color:%5 }
        #editorTools QPushButton:hover, #editorTools QToolButton:hover { color:%6 }
        QPushButton:disabled, #editorTools QPushButton:disabled, #editorTools QToolButton:disabled { color:%14 }
        QLineEdit:focus, QPushButton:focus, QTableView:focus { border:1px solid %6 }
        QTableView { padding:0; alternate-background-color:%3 }
        QTableView QLineEdit { padding:2px 6px }
        QHeaderView { background:%3; border:0; }
        QHeaderView::section { background:%3; border:0; border-bottom:1px solid %4; padding:7px 8px; color:%5 }
        QTableView QHeaderView::section { font-weight:normal; min-height:20px }
        #workspaceContentSplit::handle { background:transparent; border:0 }
        QSplitter::handle:hover { background:%7 }
        QPlainTextEdit { padding:9px }
        #parameterSourceCard, #parameterHeader { background:%2; border:1px solid %4; border-radius:8px }
        #parameterSourceCard QLabel, #parameterHeader QLabel { background:transparent }
        #parameterRtlPath, #parameterRtlCode { background:%3; border:1px solid %4;
            border-radius:6px; color:%1; padding:10px 14px }
        #rowDetails { background:%3; border:0; padding:12px }
        #rmCode, #caseCode, #diff, #console, #evidence, #sourceView { background:#151e2e; color:#e1e9f8; border:none;
            selection-background-color:#423986; selection-color:white; padding:15px }
        QToolTip { background:%3; color:%1; border:1px solid %4 }
    )css");
    // Replace complete indices high to low; adding or removing one selector
    // must never shift the colors of unrelated widgets (QString::arg skips
    // missing indices when used as a chain).
    const QStringList tokens{fg,bg,side,line,muted,accent,selected,QString::number(size),
        QString::number(size-1),QString::number(size+7),QString::number(size+2),
        dark?"#ff999f":"#ac2939",dark?"#ffca74":"#985006",
        dark?"#818da5":"#8290aa",dark?"#68d8b8":"#087459",canvas,
        dark?"#4C2436":"#FCE8EA",dark?"#20463F":"#E1F5EF",dark?"#503A1B":"#FFF3D9"};
    for (int i=tokens.size();i>0;--i) css.replace("%"+QString::number(i),tokens.at(i-1));
    w->setStyleSheet(css+runSurfaceStyle(dark)+configStyle(dark,size));
}

TimingView::TimingView() {
    setObjectName("timingView");
    setAccessibleName("时序示意，左右键逐拍查看");
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(185);
    setCursor(Qt::CrossCursor);
}
void TimingView::configure(QString name,QString count,QString latency) {
    title=name;
    outputs.clear();
    first=cursor=0;
    bool ok=false;
    beats=count.toInt(&ok);
    message.clear();
    if (name.isEmpty()) message="选择一条指令查看时序";
    else if (!ok || beats<0) message="请检查输入拍数";
    else if (!beats) message="输入拍数由参考模型决定";
    else {
        if (latency.isEmpty()) latency="0";
        static const QRegularExpression sep("[ ,]+");
        for (const auto& token:latency.split(sep)) {
            const int n=token.toInt(&ok);
            if (!ok || n<0) { message="请检查输出延迟"; break; }
            outputs.insert(n);
        }
    }
    setAccessibleDescription(name+"   输入拍数 "+count+"   输出延迟 "+latency);
    update();
}
void TimingView::select(int cycle) {
    cursor=qBound(0,cycle,INT_MAX-32);
    first=qBound(qMax(0,cursor-columns+1),first,cursor);
    update();
}
void TimingView::keyPressEvent(QKeyEvent* e) {
    if (e->key()==Qt::Key_Left) select(cursor-1);
    else if (e->key()==Qt::Key_Right) select(cursor+1);
    else if (e->key()==Qt::Key_Home) select(0);
    else QWidget::keyPressEvent(e);
}
void TimingView::mousePressEvent(QMouseEvent* e) {
    auto pos=e->position();
    if (pos.y()<48 && pos.x()>width()-85) select(cursor+(pos.x()>width()-44?1:-1));
    else if (pos.x()>=108 && pos.y()>=48)
        select(first+qMin(columns-1,int((pos.x()-108)*columns/qMax(width()-126,1))));
}
void TimingView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(QColor("#151e2e"));
    // A 1 px antialiased stroke on an integer coordinate splits across two
    // pixels. Inset half the stroke so both straight edges stay opaque.
    const bool dark=palette().color(QPalette::Window).lightness()<128;
    p.setPen(hasFocus()?QPen(QColor(dark?"#9187ff":"#7669df"),2):QPen(Qt::NoPen));
    p.drawRoundedRect(QRectF(rect()).adjusted(1,1,-1,-1),10,10);
    auto text=[&](QRect r,QString s,const char* c,int align=Qt::AlignCenter) {
        p.setPen(QColor(c));
        p.drawText(r,align|Qt::AlignVCenter,p.fontMetrics().elidedText(s,Qt::ElideRight,r.width()));
    };
    const int w=width(), h=height();
    text({18,0,qMax(0,w-255),45},"时序示意    /    "+title,"#f2f5ff",Qt::AlignLeft);
    text({w-232,0,142,45},"协议示意 · 非仿真","#acbdd8");
    text({w-82,0,38,45},"←","#d7e3f6");
    text({w-44,0,38,45},"→","#d7e3f6");
    p.setPen(QColor("#303c51")); p.drawLine(3,45,w-3,45);
    if (!message.isEmpty()) {text(rect(),message,"#acbdd8");return;}
    columns=qBound(3,(w-126)/80,10);
    if (cursor>=first+columns) first=cursor-columns+1;
    const double dx=(w-126.)/columns;
    const int pitch=(h-108)/3;
    const QColor amber("#ffc26b");
    p.fillRect(QRectF(108+(cursor-first)*dx,46,dx,h-81),QColor("#27334c"));
    const char* colors[]={"#a7b9d3","#57e2cb","#8bcfff"};
    QStringList labels{"CLK","输入拍","输出拍"};
    for (int j=0;j<3;++j) {
        const int y=72+pitch*j+pitch/2, a=qBound(5,pitch/6,14);
        text({18,y-13,87,26},labels[j],colors[j],Qt::AlignLeft);
        for (int i=0;i<columns;++i) {
            const int n=first+i;
            const double x=108+i*dx;
            if (!j) {
                p.setPen(QPen(QColor("#344158"),1,Qt::DashLine));
                p.drawLine(QPointF(x,74),QPointF(x,h-35));
                text({int(x),46,int(dx),26},QString("+%1").arg(n),n==cursor?"#ffc26b":"#a6b8d1");
            }
            p.setPen(QPen(QColor(colors[j]),1.5));
            if (!j) {
                QPainterPath step;
                step.moveTo(x,y+a); step.lineTo(x,y-a); step.lineTo(x+dx/2,y-a);
                step.lineTo(x+dx/2,y+a); step.lineTo(x+dx,y+a);
                p.drawPath(step);
            } else if (j==1?n<beats:outputs.contains(n)) {
                const QRectF block(x+2,y-a-4,dx-4,a*2+8);
                p.setBrush(QColor(j==1?"#1c424c":"#203c59"));
                p.drawRoundedRect(block,4,4);
                text(block.toRect(),j==1?QString("IN %1").arg(n):"OUT",colors[j]);
            } else p.drawLine(QPointF(x,y+a),QPointF(x+dx,y+a));
        }
    }
    int cx=108+int((cursor-first)*dx);
    p.setPen(amber); p.drawLine(cx,69,cx,h-35);
    p.setBrush(amber); p.drawPolygon(QPolygon{{cx-4,67},{cx+4,67},{cx,73}});
    text({18,h-36,w-36,34},QString("首拍 +%1      %2     ·     %3")
         .arg(cursor).arg(cursor<beats?"输入有效":"输入窗口外",outputs.contains(cursor)?"预期输出":"无预期输出"),
         "#d3def2",Qt::AlignLeft);
}
}
