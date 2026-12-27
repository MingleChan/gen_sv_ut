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
    setAccessibleName("时序预览，左右键逐拍查看，Home 回首拍，End 到最后事件");
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(165);
    setCursor(Qt::CrossCursor);
    configure({},{},{});
}

void TimingView::configure(QString name,QString count,QString latency,QString headCondition) {
    title=name.trimmed();
    customHead=!headCondition.trimmed().isEmpty();
    beats=first=last=0;
    outputs.clear();
    message.clear();
    summary.clear();

    // Match workbench/protocol.cpp defaults and decimal int range.
    auto number=[](const QString& token) {
        static const QRegularExpression decimal("^[0-9]+$");
        bool ok=false;
        const int n=token.toInt(&ok);
        return ok && decimal.match(token).hasMatch()?n:-1;
    };
    count=count.trimmed();
    if (count.isEmpty()) count="1";
    beats=number(count);
    if (title.isEmpty()) message="选择一条指令查看时序";
    else if (beats<0) message="请检查输入拍数，需为非负整数";
    else {
        static const QRegularExpression sep("[,\\s]+");
        auto tokens=latency.split(sep,Qt::SkipEmptyParts);
        if (tokens.isEmpty()) tokens.append("0");
        latency=tokens.join(" ");
        for (int index=0;index<tokens.size();++index) {
            const int delay=number(tokens[index]);
            if (delay<0) {
                outputs.clear();
                message="请检查输出延迟，需为非负整数";
                break;
            }
            outputs[delay].append(index);
        }
        if (message.isEmpty()) {
            last=qMax(beats-1,outputs.lastKey());
            if (!beats) summary="尾拍由 RM 决定";
            else if (outputs.firstKey()<beats-1) summary="输出早于尾拍";
            else if (tokens.size()>1) summary="多输出 "+tokens.join(" / ");
            else if (last==0) summary="组合 0";
            else summary=QString("延迟 %1").arg(last);
        }
    }
    description=title+"  输入拍数 "+count+"  输出延迟 "+latency+"  "+summary;
    if (message.isEmpty()) {
        description+=customHead?"  自定义首拍，输入接受另判":"  默认首拍按输入接受示意";
        description+="。默认 mon_cb 在上升沿前 #1step 采样，沿后 NBA 更新的寄存输出下一拍可见。"
                     "输出按配置从 #0 编号，计划采样仍受输出门控。";
    }
    select(0);
}

TimingView::Sample TimingView::sampleAt(int cycle) const {
    Sample point;
    if (cycle<0 || !message.isEmpty()) return point;
    if (!cycle) {
        point.acceptance=customHead?"另判":"默认接受";
        point.input=beats==1?"首尾拍":"首拍";
    } else if (cycle<beats) {
        point.input=cycle==beats-1?"尾拍":"中间拍";
    }
    // The monitor enqueues before checking due[tick], even for latency zero.
    point.outputs=outputs.value(cycle);
    point.early=!point.outputs.isEmpty() && cycle<beats-1;
    // Only an illustration for registered outputs. No preceding NBA for +0.
    if (cycle<INT_MAX) point.nbaExample=outputs.value(cycle+1);
    return point;
}

TimingView::Grid TimingView::grid() const {
    const int bar=qBound(21,height()/6,36);
    auto f=font();
    f.setPixelSize(qBound(11,qMin((height()-2*bar)/5-6,QFontInfo(f).pixelSize()),16));
    f.setBold(true);
    const QFontMetrics fm(f);
    const int left=qMax(fm.horizontalAdvance("输入接受"),fm.horizontalAdvance("NBA 示例"))+16;
    const int cell=qMax(fm.horizontalAdvance("首尾拍")+12,
                        fm.horizontalAdvance(QString("T%1").arg(qint64(qMax(cursor,last))+10))+12);
    const int columns=qBound(1,(width()-left-8)/cell,last<6?6:10);
    const int start=qBound(qMax(0,cursor-columns+1),first,qMin(cursor,INT_MAX-columns+1));
    f.setBold(false);
    return {f,bar,height()-bar,left,columns,start};
}

void TimingView::select(qint64 cycle) {
    cursor=message.isEmpty()?int(qBound(0LL,cycle,qint64(INT_MAX))):0;
    first=grid().first;
    QString detail=message;
    if (detail.isEmpty()) {
        const auto point=sampleAt(cursor);
        detail=QString("T%1  ").arg(cursor)+point.acceptance+" "+point.input;
        for (int id:point.outputs) detail+=QString("  计划输出 #%1").arg(id);
        if (point.early) detail+="  早于输入收齐";
        for (int id:point.nbaExample) detail+=QString("  NBA 示例更新 #%1").arg(id);
    }
    setAccessibleDescription(description+"  "+detail);
    setToolTip(Qt::convertFromPlainText(accessibleDescription()));
    update();
}

void TimingView::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
    case Qt::Key_Left: select(cursor-1); break;
    case Qt::Key_Right: select(qint64(cursor)+1); break;
    case Qt::Key_Home: select(0); break;
    case Qt::Key_End: select(last); break;
    case Qt::Key_PageUp: select(cursor-grid().columns); break;
    case Qt::Key_PageDown: select(qint64(cursor)+grid().columns); break;
    default: QWidget::keyPressEvent(e);
    }
}

void TimingView::mousePressEvent(QMouseEvent* e) {
    if (e->button()!=Qt::LeftButton) return QWidget::mousePressEvent(e);
    const auto g=grid();
    const auto pos=e->position();
    if (pos.y()<g.top && pos.x()>=width()-72)
        select(qint64(cursor)+(pos.x()>=width()-36?1:-1));
    else if (pos.y()>=g.top && pos.y()<g.bottom && pos.x()>=g.left && pos.x()<width()-8)
        select(g.first+((int(pos.x())-g.left+1)*g.columns-1)/(width()-8-g.left));
}

void TimingView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool dark=window()->property("studioDark").isValid()
        ? window()->property("studioDark").toBool()
        : palette().color(QPalette::Window).lightness()<128;
    const QColor cardBg(dark?"#121B2B":"#FFFFFF");
    const QColor border(dark?"#293951":"#E2E7F0");
    const QColor ink(dark?"#EEF4FF":"#0F172A");
    const QColor muted(dark?"#A3B6D0":"#52647C");
    const QColor accent(dark?"#78B4FF":"#1D4ED8");
    const QColor accentSoft(dark?"#182F53":"#EBF2FF");
    const QColor ok(dark?"#43DDB0":"#047857");
    const QColor okSoft(dark?"#0D372F":"#E1F8F0");
    const QColor warn(dark?"#FBBF24":"#A34B07");

    p.setBrush(cardBg);
    if (hasFocus()) {
        p.setPen(QPen(dark?QColor("#60A5FA"):accent,2));
        p.drawRoundedRect(QRectF(rect()).adjusted(1.0,1.0,-1.0,-1.0),9,9);
    } else {
        p.setPen(QPen(border,1));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5,0.5,-0.5,-0.5),10,10);
    }

    const auto g=grid();
    const int w=width();
    auto draw=[&](QRect r,const QString& s,QColor color,int align=Qt::AlignCenter,bool bold=false) {
        if (r.isEmpty()) return;
        auto f=g.font;
        f.setBold(bold);
        p.setFont(f);
        p.setPen(color);
        p.drawText(r,align|Qt::AlignVCenter,p.fontMetrics().elidedText(s,Qt::ElideRight,r.width()));
    };
    const QFontMetrics fm(g.font);
    auto strong=g.font;
    strong.setBold(true);
    const QFontMetrics bold(strong);
    const int info=qMin(w/2,fm.horizontalAdvance(summary)+8);
    draw({10,1,w-90-info,g.top-1},"时序示意  ·  "+title,ink,Qt::AlignLeft,true);
    draw({w-76-info,1,info,g.top-1},summary,
         !outputs.isEmpty() && outputs.firstKey()<beats-1?warn:muted,Qt::AlignRight);
    draw({w-72,1,36,g.top-1},"←",ink);
    draw({w-36,1,36,g.top-1},"→",ink);
    p.setPen(border);
    p.drawLine(3,g.top,w-4,g.top);
    if (!message.isEmpty()) {
        draw(rect().adjusted(6,g.top,-6,0),message,muted);
        return;
    }

    const int span=w-8-g.left;
    if (span<=0) return;
    const int pitch=(g.bottom-g.top)/5;
    const QStringList labels{"采样拍","输入接受","输入窗口","计划输出","NBA 示例"};
    const QColor colors[]{muted,accent,accent,ok,warn};
    for (int row=0;row<5;++row)
        draw({10,g.top+row*pitch,g.left-12,pitch},labels[row],colors[row],Qt::AlignLeft);
    for (int i=0;i<g.columns;++i) {
        const int cycle=g.first+i;
        const auto point=sampleAt(cycle);
        const int x=g.left+span*i/g.columns;
        const int dx=g.left+span*(i+1)/g.columns-x;
        if (cycle==cursor) {
            p.fillRect(x,g.top+1,dx,g.bottom-g.top-1,accentSoft);
            p.fillRect(x,g.top,dx,2,accent);
        }
        p.setPen(QPen(border,1,Qt::DashLine));
        p.drawLine(x,g.top+1,x,g.bottom);
        auto cell=[&](int row,const QString& text,QColor color) {
            const QRect r(x+2,g.top+row*pitch,dx-4,pitch);
            if (text.isEmpty()) {
                p.fillRect(r.center().x()-4,r.center().y(),9,1,border);
                return;
            }
            if (row==2 || row==3) {
                p.setBrush(row==2?accentSoft:okSoft);
                p.setPen(color);
                p.drawRoundedRect(r.adjusted(0,1,0,-1),4,4);
            }
            draw(r,text,color,Qt::AlignCenter,row!=0 || cycle==cursor);
        };
        auto ids=[&](const QList<int>& list) {
            QStringList values;
            for (int id:list) values<<QString("#%1").arg(id);
            const auto joined=values.join(" ");
            if (list.size()>1 && bold.horizontalAdvance(joined)>dx-10)
                return QString("×%1").arg(list.size());
            return joined;
        };
        cell(0,QString("T%1").arg(cycle),cycle==cursor?accent:muted);
        cell(1,bold.horizontalAdvance(point.acceptance)>dx-4 && !customHead?"接受":point.acceptance,accent);
        cell(2,point.input,accent);
        cell(3,ids(point.outputs),point.early?warn:ok);
        cell(4,ids(point.nbaExample),warn);
    }
    p.setPen(border);
    p.drawLine(3,g.bottom,w-4,g.bottom);
    QString note="默认上升沿前 #1step 采样  ·  寄存输出在沿后 NBA 更新，下一拍可见  ·  非仿真";
    if (fm.horizontalAdvance(note)>w-16) note="沿前 #1step 采样  ·  沿后 NBA 更新，下一拍可见";
    if (fm.horizontalAdvance(note)>w-16) note="沿前采样 · 沿后 NBA 更新下拍可见";
    draw({8,g.bottom,w-16,g.top-1},note,muted);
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
