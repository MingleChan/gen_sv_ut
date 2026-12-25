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
            R"re(//.*|"(?:\\.|[^"\\])*"|\b(?:module|endmodule|parameter|input|output|inout|virtual|function|void|ref|endfunction|begin|end|if|else|return|int|logic|bit|dut_txn|constraint|inside|dist|rand|always_ff|posedge|negedge|assign)\b|\b\d+(?:'[bdhoBDHO][\w]+)?|\b\w+(?=\s*\()|\.\w+)re");
        auto matches=tokens.globalMatch(line);
        while (matches.hasNext()) {
            const auto m=matches.next();
            const auto ch=m.captured().front();
            QTextCharFormat fmt;
            if (ch=='/') { fmt.setForeground(QColor("#6E84A3")); fmt.setFontItalic(true); }
            else if (ch=='.') fmt.setForeground(QColor("#2DD4BF"));
            else if (ch.isDigit() || ch=='"') fmt.setForeground(QColor("#FBBF24"));
            else if (line.mid(m.capturedEnd(),1)=="(") fmt.setForeground(QColor("#7DD3FC"));
            else { fmt.setForeground(QColor("#60A5FA")); fmt.setFontWeight(QFont::DemiBold); }
            setFormat(m.capturedStart(),m.capturedLength(),fmt);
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
    // SVUT Studio v3 Precision Silicon Instrument Tokens:
    // Porcelain Lab (Light) & Obsidian Oscilloscope (Dark — zero purple).
    const QString fg=dark?"#EEF4FF":"#0F172A",
                  bg=dark?"#121B2B":"#FFFFFF",
                  side=dark?"#0D1420":"#EBEEF3",
                  line=dark?"#1E2C42":"#E2E7F0",
                  muted=dark?"#768CAB":"#64748B",
                  accent=dark?"#3B82F6":"#1D4ED8",
                  selected=dark?"#182B4B":"#EBF2FF",
                  canvas=dark?"#0A0F18":"#F3F5F8",
                  subtle=dark?"#0F1725":"#F7F9FC",
                  hover=dark?"#19253A":"#EEF2F8",
                  codeBg=dark?"#0C1320":"#F8FAFD",
                  borderStrong=dark?"#2E4260":"#CBD5E1";
    w->setProperty("studioDark",dark);
    auto palette=w->palette();
    palette.setColor(QPalette::Window,QColor(bg));
    palette.setColor(QPalette::WindowText,QColor(fg));
    palette.setColor(QPalette::Base,QColor(bg));
    palette.setColor(QPalette::Text,QColor(fg));
    palette.setColor(QPalette::AlternateBase,QColor(hover));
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
        button->setIconSize(QSize(16,16));
    }
    auto css=QString(R"css(
        QWidget { color:%1; background:%2; font-family:"Inter","Noto Sans CJK SC","DejaVu Sans","Microsoft YaHei UI"; font-size:%8px }
        #welcome,#workspacePane,#workspaceTablePane,#workspaceContentSplit,#overviewContent,#overviewPane,#overviewBody,#overviewLower { background:%16 }
        #studioTopBar { background:%2; border-bottom:1px solid %4 }
        #topDivider { background:%4; border:0 }
        #railProjectCard { background:transparent; border:none }
        #railProjectCard QLabel { background:transparent }
        #side #railProject { color:%1; font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas"; font-size:14px; font-weight:700 }
        #railModule { color:%5; font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas"; font-size:%9px }
        #navFold,#theme,#cmdTrigger,#topUndo,#topRedo { background:transparent; border:1px solid transparent; border-radius:7px; padding:0 }
        #navFold,#theme { font-size:16px }
        #navFold:hover,#theme:hover,#topUndo:hover:enabled,#topRedo:hover:enabled { background:%21; border-color:%4 }
        #cmdTrigger { background:%20; border:1px solid %4; color:%5; padding:0 10px; text-align:left; font-size:%9px }
        #cmdTrigger:hover { border-color:%23; color:%1; background:%21 }
        #overviewCrumb,#studioMuted { color:%5; font-size:%9px; background:transparent }
        #studioCard,#overviewBanner,#inspector,#workingTable { background:%2; border:1px solid %4; border-radius:10px }
        #studioCard QLabel,#overviewBanner QLabel,#portDetails QLabel { background:transparent }
        #cardTitle { font-size:15px; font-weight:700; letter-spacing:-0.01em }
        #overviewBanner { border-left:4px solid %6; }
        #overviewBanner[failed="true"] { border-left-color:%12; }
        #overviewBanner #overviewBannerMark { background:%7; border:1px solid %4; border-radius:8px; font-size:18px; font-weight:700; color:%6 }
        #overviewBanner #overviewBannerMark[failed="true"] { background:%17; border-color:%12; color:%12 }
        #overviewTableHeader { background:%20; border-bottom:1px solid %4 }
        #studioPropertyRow { border-bottom:1px solid %4 }
        #overviewMetric { font-family:"Inter","Noto Sans CJK SC","DejaVu Sans"; font-size:26px; font-weight:750 }
        #overviewBadge { border-radius:5px; padding:2px 8px; background:%20; border:1px solid %4; color:%5; font-size:%9px; font-weight:500 }
        #overviewBadge[ready="true"] { background:%18; border-color:%15; color:%15 }
        #overviewFile { background:%20; border:1px solid %4; border-radius:7px; padding:10px 13px;
            color:%5; font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas"; font-size:%9px }
        #portDetailName,#portDeclaration,#portValue { font-family:"JetBrains Mono","DejaVu Sans Mono","Noto Sans CJK SC","Consolas"; }
        #portDetailName { font-size:15px; font-weight:700 }
        #portDeclaration { background:%22; border:1px solid %4; border-radius:7px; padding:9px 11px; min-height:40px }
        #portDetails #portDeclaration[narrowDeclaration="true"] { background:%22; border:1px solid %4; border-radius:7px; min-height:34px; padding:5px 11px }
        #portDeclarationLabel { font-weight:600; color:%5; font-size:%9px }
        #portDetails #portPurposeBadge { color:%6; background:%7; border-radius:5px; padding:2px 8px; font-size:%9px; font-weight:500 }
        #studioLink, QPushButton[studioLink="true"] { color:%6; border:0; background:transparent; padding:3px 6px; font-weight:500 }
        #studioLink:hover, QPushButton[studioLink="true"]:hover { text-decoration:underline; background:transparent }
        #studioSecondary,#preview { color:%6; background:%7; border:1px solid %23; font-weight:600 }
        #preview:hover:enabled { border-color:%6 }
        #portStimulus:enabled { color:white; background:%6; border-color:%6; font-weight:600 }
        #portStimulus:disabled { background:%20 }
        #side, #side QLabel, #side QPushButton, QListWidget, #footer { background:%3; color:%5; border:0 }
        #side { border-right:1px solid %4 }
        #quickFilesDock { background:transparent; border:none }
        #quickFilesTitle { color:%5; font-size:11px; font-weight:600; background:transparent }
        #quickFilesTag { color:%15; font-size:10px; font-weight:600; background:%18; border:1px solid %15; border-radius:4px; padding:0 4px }
        #side #quickEditRtlf, #side #quickEditMakefile {
            background:%2; color:%1; border:1px solid %4; border-radius:7px;
            padding:5px 6px; font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas";
            font-size:11.5px; font-weight:600; min-height:24px
        }
        #side #quickEditRtlf:hover:enabled, #side #quickEditMakefile:hover:enabled {
            border-color:%6; background:%7; color:%6
        }
        #side #quickEditRtlf[saved="true"], #side #quickEditMakefile[saved="true"] {
            border-color:%15
        }
        #shortcutsHelp { background:transparent; border:1px solid transparent; color:%5; font-weight:700; border-radius:6px; padding:0 }
        #shortcutsHelp:hover { background:%21; color:%1; border-color:%4 }
        QPushButton[consoleChip="true"] {
            background:%20; color:%5; border:1px solid %4; border-radius:10px;
            padding:2px 8px; min-height:18px; font-size:11px; font-weight:600
        }
        QPushButton[consoleChip="true"]:checked {
            background:%7; color:%6; border-color:%6
        }
        QPushButton[consoleChip="true"][chipTone="danger"]:checked {
            background:%17; color:%12; border-color:%12
        }
        QPushButton[consoleChip="true"][chipTone="warn"]:checked {
            background:%19; color:%13; border-color:%13
        }
        #footer { background:%2; border-top:1px solid %4 }
        #footer QLabel { color:%5; background:transparent; font-size:12px }
        #footerPath { color:%5; font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas"; font-weight:normal }
        #brand { font-size:15px; font-weight:750; color:%1 }
        #brandVersion { font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas"; font-size:10px; font-weight:600; color:%5; background:%20; border:1px solid %4; border-radius:4px; padding:1px 5px }
        #mark { background:%6; border-radius:7px }
        QMenuBar { background:%2; color:%1; spacing:2px }
        QMenuBar::item { padding:6px 9px; border-radius:6px; font-size:%9px; color:%5 }
        QMenuBar::item:selected { background:%21; color:%1 }
        #overviewPane, #overviewContent { background:%16; border:none }
        #overviewCard { background:%2; border:1px solid %4; border-radius:10px }
        #overviewCard QLabel { background:transparent }
        #overviewLead { font-size:%11px; font-weight:700 }

        #welcomeTitle { color:%1; font-size:24px; font-weight:750 }
        #overviewOpen, #overviewCreate { padding:8px 16px; font-weight:600 }
        #recentProject { text-align:left; font-weight:600 }
        #overviewOpen, #overviewPrimary { background:%6; color:white; border-color:%6; font-weight:600 }
        #overviewOpen:hover, #overviewPrimary:hover { background:#1E40AF; border-color:#1E40AF; color:white }
        #side QPushButton[fileLink="true"] { text-align:left; padding-left:10px; font-size:%9px }
        #side #group { font-size:%9px; padding-left:9px }
        QListWidget::item { padding:7px 8px; margin:1px 0; border-radius:7px }
        #navigation { selection-color:%6; selection-background-color:%7 }
        #navigation::item { padding:5px 7px }
        QListWidget::item:selected, #count { background:%7; color:%6; font-weight:600 }
        QListWidget::item:hover:!selected, #side QPushButton:hover { background:%21; color:%1 }
        #module, #inspectorTitle { font-size:%11px; font-weight:700 }
        #heading { font-size:20px; font-weight:750; background:transparent; letter-spacing:-0.02em }
        #heading[compactHeading="true"] { font-size:18px }
        #summary, #hint, #eyebrow { color:%5; font-size:%9px }
        #count { padding:2px 8px; color:%5; background:%20; border:1px solid %4; border-radius:5px; font-size:%9px; font-weight:500 }
        #validation { color:%12 }
        #version { color:%15; font-size:%9px; font-weight:600; background:%18; border:1px solid %15; border-radius:5px; padding:3px 9px }
        #version[dirty="true"] { background:%19; border-color:%13; color:%13 }
        #version[stale="true"] { background:%17; border-color:%12; color:%12 }
        #version[empty="true"] { background:transparent; border:none; padding:0 }
        #pending { color:%13 }

        #object { background:%7; color:%6; padding:9px 11px; border-radius:7px; font-weight:650 }
        QPushButton, QToolButton, QLineEdit, QComboBox, QSpinBox, QPlainTextEdit, QTableView {
            border:1px solid %4; border-radius:7px; padding:5px 10px;
            selection-background-color:%7; selection-color:%6
        }
        QPushButton, QComboBox, QLineEdit, QSpinBox { min-height:20px }
        QComboBox { padding-right:8px }
        QScrollBar:vertical { width:10px; margin:1px; background:transparent }
        QScrollBar:horizontal { height:10px; margin:1px; background:transparent }
        QScrollBar::handle { min-height:28px; min-width:28px; background:%23; border-radius:4px }
        QScrollBar::handle:hover { background:%5 }
        QScrollBar::add-line, QScrollBar::sub-line { width:0; height:0; border:none }
        QScrollBar::add-page, QScrollBar::sub-page { background:transparent }
        QComboBox:focus, QSpinBox:focus, QPlainTextEdit:focus { border-color:%6 }
        QPushButton:pressed { background:%7; border-color:%6 }
        QMenu::item:disabled { color:%14 }
        #emptyTableHint { color:%5; background:transparent; padding:4px; }
        QComboBox::drop-down { border:0; width:22px }
        QComboBox::down-arrow { image:url(:/studio/chevron.xpm); width:10px; height:6px }
        #filter { min-height:26px; padding-top:4px; padding-bottom:4px }
        #filter:focus { border-color:%6 }
        QMenu { border:1px solid %23; border-radius:9px; padding:5px; background:%2 }
        QMenu::item { padding:6px 18px; border-radius:6px }
        QMenu::separator { height:1px; background:%4; margin:4px 6px }
        QMenu::item:selected, QPushButton:hover:enabled, QToolButton:hover:enabled { background:%21; color:%1; border-color:%23 }
        #runStatus { font-weight:600; color:%6 }
        #runStatus[problem="true"] { color:%12 }
        QCheckBox { spacing:6px }
        QCheckBox::indicator { width:14px; height:14px; border-radius:4px }
        QCheckBox::indicator:unchecked { border:1.5px solid %23; background:%2 }
        QCheckBox::indicator:unchecked:hover { border-color:%6 }
        QCheckBox::indicator:checked { border:1.5px solid %6; background:%6; image:url(:/studio/check.xpm) }
        QCheckBox::indicator:disabled { border:1.5px solid %4; background:%20 }
        #cancel:enabled { color:%12; background:%17; border-color:%12; font-weight:600 }
        #side QScrollBar:vertical, #activity QScrollBar:vertical, #runPage QScrollBar:vertical { background:transparent; width:9px; margin:1px }
        #activity QScrollBar:horizontal, #runPage QScrollBar:horizontal { background:transparent; height:9px; margin:1px }
        #side QScrollBar::handle, #activity QScrollBar::handle, #runPage QScrollBar::handle { background:%23; border-radius:4px; min-width:24px; min-height:24px }
        #side QScrollBar::handle:hover, #activity QScrollBar::handle:hover, #runPage QScrollBar::handle:hover { background:%5 }
        #side QScrollBar::add-line, #side QScrollBar::sub-line, #activity QScrollBar::add-line, #runPage QScrollBar::add-line, #activity QScrollBar::sub-line, #runPage QScrollBar::sub-line { width:0; height:0; border:none }
        #side QScrollBar::add-page, #side QScrollBar::sub-page, #activity QScrollBar::add-page, #runPage QScrollBar::add-page, #activity QScrollBar::sub-page, #runPage QScrollBar::sub-page { background:transparent }
        #activity QComboBox::drop-down, #runPage QComboBox::drop-down { border:none; width:22px }
        #activity QTreeView::item:selected, #runPage QTreeView::item:selected { background:%7; color:%6 }
        #activity QHeaderView::section, #runPage QHeaderView::section { padding:6px 10px }
        #settings { background:%20; border-radius:10px }
        #settings QLabel { background:transparent }
        #settings QCheckBox { background:%20 }
        QScrollArea { border:none }
        QTreeView { border:1px solid %4; border-radius:8px; selection-background-color:%7; selection-color:%6 }
        QTreeView::item { padding:4px 8px }
        QTreeView::item:hover { background:%21 }
        #positive { color:%15; font-weight:700 }
        #open, #preview, #reviewCancel { padding:5px 11px }
        #simulate, #start, #apply { padding:5px 12px }
        #simulate { font-weight:600 }
        #simulate:enabled, #start:enabled, #apply:enabled { background:%6; color:white; border-color:%6; font-weight:600 }
        #simulate:hover:enabled, #start:hover:enabled, #apply:hover:enabled { background:#1E40AF; border-color:#1E40AF; color:white }
        #editorTools { border:none; spacing:3px }
        #editorTools QPushButton, #editorTools QToolButton { padding:4px 8px; border:none; color:%5 }
        #editorTools QPushButton:hover, #editorTools QToolButton:hover { color:%6 }
        QPushButton:disabled, #editorTools QPushButton:disabled, #editorTools QToolButton:disabled { color:%14 }
        QLineEdit:focus, QPushButton:focus, QTableView:focus { border:1px solid %6 }
        QTableView { padding:0; alternate-background-color:%20 }
        QTableView QLineEdit { padding:2px 6px }
        QHeaderView { background:%20; border:0; }
        QHeaderView::section { background:%20; border:0; border-bottom:1px solid %4; padding:7px 10px; color:%5; font-weight:600 }
        QTableView QHeaderView::section { min-height:22px }
        #workspaceContentSplit::handle { background:transparent; border:0 }
        QSplitter::handle:hover { background:transparent }
        QPlainTextEdit { padding:8px }
        #parameterSourceCard, #parameterHeader { background:%2; border:1px solid %4; border-radius:10px }
        #parameterSourceCard QLabel, #parameterHeader QLabel { background:transparent }
        #parameterRtlPath, #parameterRtlCode { background:%22; border:1px solid %4;
            border-radius:7px; color:%1; padding:9px 12px }
        #rowDetails { background:%22; border:0; padding:12px }
        #rmCode, #caseCode, #diff, #console, #evidence, #sourceView { background:%22; color:%1; border:1px solid %4;
            border-radius:7px; selection-background-color:%7; selection-color:%1; padding:10px }
        QToolTip { background:%2; color:%1; border:1px solid %23; padding:4px 8px }
    )css");
    // Replace complete indices high to low; adding or removing one selector
    // must never shift the colors of unrelated widgets.
    const QStringList tokens{fg,bg,side,line,muted,accent,selected,QString::number(size),
        QString::number(size-1),QString::number(size+7),QString::number(size+2),
        dark?"#FB7185":"#BE123C",dark?"#FBBF24":"#B45309",
        dark?"#4C6180":"#94A3B8",dark?"#34D399":"#047857",canvas,
        dark?"#331520":"#FFF1F2",dark?"#0D2C26":"#ECFDF5",dark?"#2E2411":"#FFFBEB",
        subtle,hover,codeBg,borderStrong};
    for (int i=tokens.size();i>0;--i) css.replace("%"+QString::number(i),tokens.at(i-1));
    w->setStyleSheet(css+runSurfaceStyle(dark)+configStyle(dark,size));
}

TimingView::TimingView() {
    setObjectName("timingView");
    setAccessibleName("时序示意，左右键逐拍查看");
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(165);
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
    if (pos.y()<42 && pos.x()>width()-84) select(cursor+(pos.x()>width()-42?1:-1));
    else if (pos.x()>=104 && pos.y()>=42)
        select(first+qMin(columns-1,int((pos.x()-104)*columns/qMax(width()-122,1))));
}
void TimingView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool dark=window() && window()->property("studioDark").isValid()
        ? window()->property("studioDark").toBool()
        : palette().color(QPalette::Window).lightness()<128;
    const QColor cardBg(dark?"#121B2B":"#FFFFFF");
    const QColor border(dark?"#1E2C42":"#E2E7F0");
    const QColor ink(dark?"#EEF4FF":"#0F172A");
    const QColor muted(dark?"#768CAB":"#64748B");
    const QColor accent(dark?"#3B82F6":"#1D4ED8");
    const QColor accentSoft(dark?"#182B4B":"#EBF2FF");
    const QColor ok(dark?"#34D399":"#047857");
    const QColor okSoft(dark?"#0D2C26":"#ECFDF5");
    const QColor warn(dark?"#FBBF24":"#B45309");
    const QColor gridLine(dark?"#1E2C42":"#E2E7F0");

    p.setBrush(cardBg);
    if (hasFocus()) {
        p.setPen(QPen(dark?QColor("#60A5FA"):accent,2));
        p.drawRoundedRect(QRectF(rect()).adjusted(1.0,1.0,-1.0,-1.0),9,9);
    } else {
        p.setPen(QPen(border,1));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5,0.5,-0.5,-0.5),10,10);
    }

    auto drawText=[&](QRect r,const QString& s,const QColor& c,int align=Qt::AlignCenter,bool bold=false) {
        auto f=p.font();
        f.setBold(bold);
        p.setFont(f);
        p.setPen(c);
        p.drawText(r,align|Qt::AlignVCenter,p.fontMetrics().elidedText(s,Qt::ElideRight,r.width()));
    };
    const int w=width(), h=height();
    drawText({16,0,qMax(0,w-240),40},"协议时序图  ·  "+title,ink,Qt::AlignLeft,true);
    drawText({w-224,0,136,40},"协议示意 · 非仿真",muted);
    drawText({w-80,0,36,40},"←",ink);
    drawText({w-42,0,36,40},"→",ink);
    p.setPen(border); p.drawLine(1,40,w-1,40);
    if (!message.isEmpty()) {drawText(rect().adjusted(0,40,0,0),message,muted);return;}

    columns=qBound(4,(w-122)/76,10);
    if (cursor>=first+columns) first=cursor-columns+1;
    const double dx=(w-122.)/columns;
    const int waveTop=64, waveBot=h-32;
    const int pitch=qMax(24,(waveBot-waveTop)/3);

    // Selected cycle column highlight
    p.fillRect(QRectF(104+(cursor-first)*dx,41,dx,waveBot-41),accentSoft);

    auto monoFont=QFontDatabase::systemFont(QFontDatabase::FixedFont);
    monoFont.setPixelSize(11);
    p.setFont(monoFont);

    const QColor rowColors[3]={muted,accent,ok};
    const QStringList labels{"clk","in_beat","out_obs"};
    for (int j=0;j<3;++j) {
        const int y=waveTop+pitch*j+pitch/2, a=qBound(5,pitch/4,11);
        drawText({16,y-12,82,24},labels[j],rowColors[j],Qt::AlignLeft,j>0);
        for (int i=0;i<columns;++i) {
            const int n=first+i;
            const double x=104+i*dx;
            if (!j) {
                p.setPen(QPen(gridLine,1,n==cursor?Qt::SolidLine:Qt::DashLine));
                p.drawLine(QPointF(x,41),QPointF(x,waveBot));
                drawText({int(x),41,int(dx),22},QString("T%1").arg(n),n==cursor?accent:muted,Qt::AlignCenter,n==cursor);
            }
            if (!j) {
                p.setPen(QPen(muted,1.5));
                QPainterPath step;
                step.moveTo(x,y+a); step.lineTo(x,y-a); step.lineTo(x+dx/2,y-a);
                step.lineTo(x+dx/2,y+a); step.lineTo(x+dx,y+a);
                p.drawPath(step);
            } else if (j==1?n<beats:outputs.contains(n)) {
                // Bus hexagon polygon matching our v3 SVG oscilloscope aesthetic
                const qreal m=3, bevel=6;
                QPolygonF hex;
                hex<<QPointF(x+m,y)<<QPointF(x+m+bevel,y-a)<<QPointF(x+dx-m-bevel,y-a)
                   <<QPointF(x+dx-m,y)<<QPointF(x+dx-m-bevel,y+a)<<QPointF(x+m+bevel,y+a);
                p.setPen(QPen(j==1?accent:ok,1.5));
                p.setBrush(j==1?accentSoft:okSoft);
                p.drawPolygon(hex);
                drawText(QRect(int(x+m),y-a,int(dx-2*m),a*2),
                         j==1?QString("B%1").arg(n):QString("R%1").arg(n),
                         j==1?accent:ok,Qt::AlignCenter,true);
            } else {
                p.setPen(QPen(border,1.3));
                p.drawLine(QPointF(x,y),QPointF(x+dx,y));
            }
        }
    }
    const int cx=104+int((cursor-first)*dx);
    p.setPen(QPen(warn,1.5)); p.drawLine(cx,63,cx,waveBot);
    p.setBrush(warn); p.drawPolygon(QPolygon{{cx-4,61},{cx+4,61},{cx,67}});
    p.setPen(border); p.drawLine(1,waveBot,w-1,waveBot);
    drawText({16,waveBot,w-32,32},QString("周期 T%1  ·  %2  ·  %3")
             .arg(cursor).arg(cursor<beats?"首拍 / 输入有效":"输入窗口外",outputs.contains(cursor)?"预期输出比对":"无预期输出"),
             muted,Qt::AlignLeft,false);
}

bool shouldSuppressQtMessage(QtMsgType type, const QString& message) {
    if (type==QtCriticalMsg || type==QtFatalMsg) return false;
    return message.contains(QLatin1String("failed to get the current screen resources"),Qt::CaseInsensitive) ||
           message.contains(QLatin1String("in the posix collation implementation"),Qt::CaseInsensitive);
}

namespace {
QtMessageHandler gPreviousQtMessageHandler=nullptr;
bool gQtMessageFilterInstalled=false;
void studioQtMessageHandler(QtMsgType type,const QMessageLogContext& ctx,const QString& msg) {
    if (shouldSuppressQtMessage(type,msg)) return;
    if (gPreviousQtMessageHandler) {
        gPreviousQtMessageHandler(type,ctx,msg);
    } else {
        const QByteArray formatted=qFormatLogMessage(type,ctx,msg).toLocal8Bit();
        std::fwrite(formatted.constData(),1,size_t(formatted.size()),stderr);
        std::fputc('\n',stderr);
        std::fflush(stderr);
    }
}
} // namespace

void installQtMessageFilter() {
    if (gQtMessageFilterInstalled) return;
    gQtMessageFilterInstalled=true;
    gPreviousQtMessageHandler=qInstallMessageHandler(studioQtMessageHandler);
}
}
