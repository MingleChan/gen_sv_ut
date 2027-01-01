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

void refreshStudioGlyphs(QWidget* w,QListWidget* nav,bool dark) {
    const QString fg=dark?"#F1F5F9":"#0F172A",muted=dark?"#94A3B8":"#475569",accent=dark?"#14B8A6":"#0F766E";
    const qreal scale=w->devicePixelRatioF();w->setProperty("studioIconDpr",scale);
    for (int i=0;i<nav->count();++i) {
        const auto id=nav->item(i)->data(Qt::UserRole).toInt();
        if (id<0) continue;
        auto icons=glyph(id,QColor(muted),scale);
        icons.addPixmap(glyph(id,QColor(accent),scale).pixmap(QSize(20,20),scale),QIcon::Selected);
        nav->item(i)->setIcon(icons);
    }
    const auto file=glyph(SourceFile,QColor(muted),scale);
    for (auto button:w->findChildren<QPushButton*>()) {
        const auto id=button->objectName();
        if (button->property("fileLink").toBool()) button->setIcon(file);
        else if (id=="open") button->setIcon(glyph(OpenFolder,QColor(fg),scale));
        else if (id=="reload") button->setIcon(glyph(-7,QColor(fg),scale));
        else if (id=="simulate") button->setIcon(glyph(-8,Qt::white,scale));
        else if(id=="parameterSearch"||id=="showTableFilter")button->setIcon(glyph(-6,QColor(muted),scale));
        else continue;
        button->setIconSize(QSize(16,16));
    }
    for(auto* action:w->findChildren<QAction*>()){
        const auto id=action->objectName();
        if(id=="filterClearIcon")action->setIcon(glyph(-9,QColor(fg),scale));
        else if(id=="filterSearchIcon")action->setIcon(glyph(-6,QColor(muted),scale));
    }
}

void styleStudio(QWidget* w,QListWidget* nav,bool dark,int size) {
    // SVUT Studio v3 Clean Operate Instrument Tokens:
    // Neutral Slate surfaces + Deep Teal single domain accent (zero purple/indigo, zero gradients).
    const QString fg=dark?"#F1F5F9":"#0F172A",
                  bg=dark?"#1E293B":"#FFFFFF",
                  side=dark?"#111827":"#F1F5F9",
                  line=dark?"#334155":"#E2E8F0",
                  muted=dark?"#94A3B8":"#475569",
                  accent=dark?"#14B8A6":"#0F766E",
                  accentHover=dark?"#0D9488":"#115E59",
                  selected=dark?"#134E4A":"#F0FDFA",
                  selectedFg=dark?"#5EEAD4":"#0F766E",
                  canvas=dark?"#0F172A":"#F8FAFC",
                  subtle=dark?"#273549":"#F1F5F9",
                  hover=dark?"#1E293B":"#E2E8F0",
                  codeBg=dark?"#0F172A":"#F8FAFC",
                  borderStrong=dark?"#475569":"#CBD5E1";
    w->setProperty("studioDark",dark);
    auto palette=w->palette();
    palette.setColor(QPalette::Window,QColor(bg));
    palette.setColor(QPalette::WindowText,QColor(fg));
    palette.setColor(QPalette::Base,QColor(bg));
    palette.setColor(QPalette::Text,QColor(fg));
    palette.setColor(QPalette::AlternateBase,QColor(hover));
    palette.setColor(QPalette::Highlight,QColor(selected));
    palette.setColor(QPalette::HighlightedText,QColor(selectedFg));
    palette.setColor(QPalette::PlaceholderText,QColor(muted));
    w->setPalette(palette);
    refreshStudioGlyphs(w,nav,dark);
    // MSVC limits each narrow string literal to 16,380 bytes.
    auto css=QString(R"css(
        QWidget { color:%1; background:%2; font-family:"Inter","Noto Sans CJK SC","DejaVu Sans","Microsoft YaHei UI"; font-size:%8px }
        QDialog, QMessageBox { background:%16; color:%1 }
        QDialog QLabel, QMessageBox QLabel, QGroupBox QLabel { background:transparent }
        #welcome,#workspacePane,#workspaceTablePane,#workspaceContentSplit,#overviewContent,#overviewPane,#overviewBody,#overviewLower { background:%16 }
        #studioTopBar { background:%2; border-bottom:1px solid %4 }
        #trustHud { background:%20; border-bottom:1px solid %4 }
        #trustHud QLabel { background:%20; font-size:12px }
        #trustApplicability[trustCurrent="true"] { color:%1 }
        #trustApplicability[trustCurrent="false"] { color:%13 }
        #taskWorkspace { background:%2; border-bottom:1px solid %4 }
        #taskWorkspace QLabel { background:transparent; color:%5; font-size:12px }
        #zoneTaskActions { background:%7; color:%25; border:1px solid %23; border-radius:6px; padding:3px 10px; font-weight:600; font-size:12.5px }
        #zoneTaskActions:hover:enabled { background:%21; border-color:%6; color:%25 }
        #zoneTaskActions::menu-indicator { image:url(:/studio/chevron.xpm); width:9px; height:5px; subcontrol-position:right center; right:6px }
        #workspaceSelectionDetails { background:%20; color:%5; border:1px solid %4; border-radius:6px; padding:3px 9px; font-size:12px }
        #workspaceSelectionDetails:checked { background:%7; color:%25; border-color:%6 }
        #topDivider { background:%4; border:0 }
        #railProjectCard { background:transparent; border:none }
        #railProjectCard QLabel { background:transparent }
        #side #railProject { color:%1; font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas"; font-size:13px; font-weight:700 }
        #railModule { color:%5; font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas"; font-size:%9px }
        #navFold,#theme,#cmdTrigger,#topUndo,#topRedo { background:transparent; border:1px solid transparent; border-radius:6px; padding:0 }
        #navFold,#theme { font-size:15px }
        #navFold:hover,#theme:hover,#topUndo:hover:enabled,#topRedo:hover:enabled { background:%21; border-color:%4 }
        #cmdTrigger { background:%20; border:1px solid %4; color:%5; padding:0 10px; text-align:left; font-size:%9px }
        #cmdTrigger:hover { border-color:%23; color:%1; background:%21 }
        #overviewCrumb,#studioMuted { color:%5; font-size:%9px; background:transparent }
        #studioCard,#overviewBanner,#inspector,#workingTable,QFrame[svutCard="true"] { background:%2; border:1px solid %4; border-radius:8px }
        #studioCard QLabel,#overviewBanner QLabel,#portDetails QLabel,QFrame[svutCard="true"] QLabel { background:transparent }
        #cardTitle, #overviewState { font-size:15px; font-weight:700; letter-spacing:-0.01em }
        #overviewBanner { border:1px solid %4; }
        #overviewBanner[failed="true"] { border-color:%12; }
        #overviewBanner #overviewBannerMark { background:%7; border:1px solid %4; border-radius:6px; font-size:16px; font-weight:700; color:%25 }
        #overviewBanner #overviewBannerMark[failed="true"] { background:%17; border-color:%12; color:%12 }
        #overviewTableHeader { background:%20; border-bottom:1px solid %4 }
        #studioPropertyRow { border-bottom:1px solid %4 }
        #overviewMetric { font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas"; font-size:24px; font-weight:700 }
        #overviewBadge { border-radius:4px; padding:2px 7px; background:%20; border:1px solid %4; color:%5; font-size:12px; font-weight:500 }
        #overviewBadge[ready="true"] { background:%18; border-color:%15; color:%15 }
        #overviewFile { background:%20; border:1px solid %4; border-radius:6px; padding:9px 12px;
            color:%5; font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas"; font-size:%9px }
        #portDetailName,#portDeclaration,#portValue { font-family:"JetBrains Mono","DejaVu Sans Mono","Noto Sans CJK SC","Consolas"; }
        #portDetailName { font-size:15px; font-weight:700 }
        #portDeclaration { background:%22; border:1px solid %4; border-radius:6px; padding:9px 11px; min-height:40px }
        #portDetails #portDeclaration[narrowDeclaration="true"] { background:%22; border:1px solid %4; border-radius:6px; min-height:34px; padding:5px 11px }
        #portDeclarationLabel { font-weight:600; color:%5; font-size:%9px }
        #portDetails #portPurposeBadge { color:%25; background:%7; border:1px solid %4; border-radius:4px; padding:2px 7px; font-size:12px; font-weight:500 }
        #studioLink, QPushButton[studioLink="true"] { color:%25; border:0; background:transparent; padding:3px 6px; font-weight:500 }
        #studioLink:hover, QPushButton[studioLink="true"]:hover { text-decoration:underline; background:transparent }
        #studioSecondary,#preview,QPushButton[svutRole="secondary"] { color:%25; background:%7; border:1px solid %23; font-weight:600 }
        #preview:hover:enabled,QPushButton[svutRole="secondary"]:hover:enabled { border-color:%6 }
        QPushButton[svutRole="primary"]:enabled, QPushButton[blueprintPrimary="true"]:enabled { background:%6; color:#FFFFFF; border:1px solid %6; font-weight:600 }
        QPushButton[svutRole="primary"]:hover:enabled, QPushButton[blueprintPrimary="true"]:hover:enabled { background:%24; border-color:%24; color:#FFFFFF }
        QPushButton[svutRole="primary"]:disabled { background:%20; color:%14; border:1px solid %4 }
        QPushButton[svutRole="danger"]:enabled { color:%12; background:%17; border:1px solid %12; font-weight:600 }
        QPushButton[svutRole="danger"]:hover:enabled { background:%12; color:#FFFFFF; border-color:%12 }
        QLabel[svutBadge="accent"] { background:%7; color:%25; border:1px solid %6; border-radius:4px; padding:4px 10px; font-weight:600; font-size:12.5px }
        QLabel[svutBadge="ok"] { background:%18; color:%15; border:1px solid %15; border-radius:4px; padding:4px 10px; font-weight:600; font-size:12.5px }
        QLabel[svutBadge="warn"] { background:%19; color:%13; border:1px solid %13; border-radius:4px; padding:4px 10px; font-weight:600; font-size:12.5px }
        QLabel[svutBadge="fail"] { background:%17; color:%12; border:1px solid %12; border-radius:4px; padding:4px 10px; font-weight:600; font-size:12.5px }
        QLabel[svutBadge="muted"] { background:%20; color:%5; border:1px solid %4; border-radius:4px; padding:4px 10px; font-weight:500; font-size:12.5px }
        QLabel[svutTone="ok"] { color:%15; font-weight:600; background:transparent }
        QLabel[svutTone="accent"] { color:%25; font-weight:600; background:transparent }
        QLabel[svutTone="warn"] { color:%13; font-weight:600; background:transparent }
        QLabel[svutTone="fail"] { color:%12; font-weight:600; background:transparent }
        QLabel[svutTone="muted"] { color:%5; background:transparent }
        #portStimulus:enabled { color:white; background:%6; border-color:%6; font-weight:600 }
        #portStimulus:disabled { background:%20 }
        #side, #side QLabel, #side QPushButton, QListWidget, #footer { background:%3; color:%5; border:0 }
        #side { border-right:1px solid %4 }
        #standaloneToolsDock { background:transparent; border-top:1px solid %4; padding-top:4px }
        #standaloneToolsTitle { color:%5; font-size:12px; font-weight:600; padding:0 4px; background:transparent }
        #side #standaloneVerifyBtn, #side #standaloneAuditBtn, #side #standaloneEnvCheckBtn {
            text-align:left; background:transparent; color:%1; border:1px solid transparent;
            border-radius:6px; padding:3px 8px; font-size:12.5px; font-weight:500; min-height:20px
        }
        #side #standaloneVerifyBtn:hover:enabled, #side #standaloneAuditBtn:hover:enabled, #side #standaloneEnvCheckBtn:hover:enabled {
            background:%2; border-color:%23; color:%25
        }
        #quickFilesDock { background:transparent; border:none }
        #quickFilesTitle { color:%5; font-size:12px; font-weight:600; background:transparent }
        #quickFilesTag { color:%15; font-size:12px; font-weight:600; background:%18; border:1px solid %15; border-radius:4px; padding:0 4px }
        #side #quickEditRtlf, #side #quickEditMakefile {
            background:%2; color:%1; border:1px solid %4; border-radius:6px;
            padding:5px 6px; font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas";
            font-size:12px; font-weight:600; min-height:24px
        }
        #side #quickEditRtlf:hover:enabled, #side #quickEditMakefile:hover:enabled {
            border-color:%6; background:%7; color:%25
        }
        #side #quickEditRtlf[saved="true"], #side #quickEditMakefile[saved="true"] {
            border-color:%15
        }
        #shortcutsHelp { background:transparent; border:1px solid transparent; color:%5; font-weight:700; border-radius:6px; padding:0 }
        #shortcutsHelp:hover { background:%21; color:%1; border-color:%4 }
        QPushButton[consoleChip="true"] {
            background:%20; color:%5; border:1px solid %4; border-radius:6px;
            padding:2px 8px; min-height:20px; font-size:12px; font-weight:600
        }
        QPushButton[consoleChip="true"]:checked {
            background:%7; color:%25; border-color:%6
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
        #brand { font-size:14px; font-weight:700; color:%1 }
        #brandVersion { font-family:"JetBrains Mono","DejaVu Sans Mono","Consolas"; font-size:12px; font-weight:600; color:%5; background:%20; border:1px solid %4; border-radius:4px; padding:1px 5px }
        #mark { background:%6; border-radius:6px }
        QMenuBar { background:%2; color:%1; spacing:2px }
        QMenuBar::item { padding:5px 8px; border-radius:6px; font-size:%9px; color:%5 }
        QMenuBar::item:selected { background:%21; color:%1 }
        #overviewPane, #overviewContent { background:%16; border:none }
        #overviewCard { background:%2; border:1px solid %4; border-radius:8px }
        #overviewCard QLabel { background:transparent }
        #overviewLead { font-size:%11px; font-weight:700 }
)css");
    css+=QString(R"css(
        #welcomeTitle { color:%1; font-size:22px; font-weight:700 }
        #overviewOpen, #overviewCreate, #overviewExamples { padding:7px 14px; font-weight:600 }
        #recentProject { text-align:left; font-weight:600 }
        #overviewCreate, #overviewPrimary, #on05HistoryFirst:enabled,
        #tableSaveAndRun:enabled, #blueprintQuickRun:enabled, #gp02Run:enabled {
            background:%6; color:white; border:1px solid %6; font-weight:600
        }
        #overviewCreate:hover, #overviewPrimary:hover, #on05HistoryFirst:enabled:hover,
        #tableSaveAndRun:enabled:hover, #blueprintQuickRun:enabled:hover, #gp02Run:enabled:hover {
            background:%24; border-color:%24; color:white
        }
        #side QPushButton[fileLink="true"] { text-align:left; padding-left:10px; font-size:%9px }
        #side #group { font-size:%9px; padding-left:9px }
        QListWidget::item { padding:5px 8px; margin:1px 0; border-radius:6px }
        #navigation { selection-color:%25; selection-background-color:%7 }
        #navigation::item { padding:4px 7px }
        QListWidget::item:selected, #count { background:%7; color:%25; font-weight:600 }
        QListWidget::item:hover:!selected, #side QPushButton:hover { background:%21; color:%1 }
        #module, #inspectorTitle { font-size:%11px; font-weight:700 }
        #heading { font-size:18px; font-weight:700; background:transparent; letter-spacing:-0.01em }
        #heading[compactHeading="true"] { font-size:16px }
        #summary, #hint, #eyebrow { color:%5; font-size:%9px }
        #count { padding:2px 8px; color:%5; background:%20; border:1px solid %4; border-radius:4px; font-size:12px; font-weight:500 }
        #validation { color:%12 }
        #version { color:%15; font-size:12px; font-weight:600; background:%18; border:1px solid %15; border-radius:4px; padding:2px 8px }
        #version[dirty="true"] { background:%19; border-color:%13; color:%13 }
        #version[stale="true"] { background:%17; border-color:%12; color:%12 }
        #version[empty="true"] { background:transparent; border:none; padding:0 }
        #pending { color:%13 }

        #object { background:%7; color:%25; padding:8px 10px; border-radius:6px; font-weight:600 }
        QPushButton, QToolButton, QLineEdit, QComboBox, QSpinBox, QPlainTextEdit, QTableView, QTableWidget {
            border:1px solid %4; border-radius:6px; padding:5px 10px;
            selection-background-color:%7; selection-color:%25
        }
        QPushButton, QComboBox, QLineEdit, QSpinBox { min-height:20px; background:%2 }
        QComboBox { padding-right:22px }
        QComboBox QAbstractItemView {
            background:%2; color:%1; border:1px solid %23; border-radius:6px; padding:4px; outline:0;
            selection-background-color:%7; selection-color:%25
        }
        QComboBox QAbstractItemView::item { padding:5px 10px; border-radius:4px; min-height:22px }
        QSpinBox::up-button, QSpinBox::down-button { width:18px; border:none; background:transparent }
        QTabWidget::pane { background:%2; border:1px solid %4; border-radius:8px; top:-1px; padding:4px }
        QTabBar::tab {
            background:transparent; color:%5; padding:6px 14px; margin-right:2px;
            border:1px solid transparent; border-bottom:none;
            border-top-left-radius:6px; border-top-right-radius:6px; font-weight:500
        }
        QTabBar::tab:hover:!selected { background:%21; color:%1 }
        QTabBar::tab:selected { background:%2; color:%25; border:1px solid %4; border-bottom:1px solid %2; font-weight:600 }
        QTabBar::tab:disabled { color:%14 }
        QGroupBox { background:%2; border:1px solid %4; border-radius:8px; margin-top:12px; padding:12px 10px 10px 10px; font-weight:600 }
        QGroupBox::title { subcontrol-origin:margin; subcontrol-position:top left; left:10px; padding:0 6px; color:%5; background:%16 }
        QRadioButton { spacing:6px; background:transparent }
        QRadioButton::indicator { width:14px; height:14px; border-radius:7px; border:1.5px solid %23; background:%2 }
        QRadioButton::indicator:checked { border:4px solid %6; background:%2 }
        QProgressBar { border:1px solid %4; border-radius:4px; background:%20; text-align:center; min-height:16px; color:%1; font-size:12px }
        QProgressBar::chunk { background:%6; border-radius:3px }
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
        QMenu { border:1px solid %23; border-radius:8px; padding:4px; background:%2 }
        QMenu::item { padding:6px 16px; border-radius:5px }
        QMenu::separator { height:1px; background:%4; margin:4px 6px }
        QMenu::item:selected, QPushButton:hover:enabled, QToolButton:hover:enabled { background:%21; color:%1; border-color:%23 }
        #runStatus { font-weight:600; color:%25 }
        #runStatus[problem="true"] { color:%12 }
        QCheckBox { spacing:6px; background:transparent }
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
        #activity QTreeView::item:selected, #runPage QTreeView::item:selected { background:%7; color:%25 }
        #activity QHeaderView::section, #runPage QHeaderView::section { padding:6px 10px }
        #settings { background:%20; border-radius:8px }
        #settings QLabel { background:transparent }
        #settings QCheckBox { background:%20 }
        QScrollArea { border:none; background:transparent }
        QTreeView { border:1px solid %4; border-radius:8px; selection-background-color:%7; selection-color:%25; outline:0 }
        QTreeView::item { padding:4px 8px }
        QTreeView::item:hover { background:%21 }
        #positive { color:%15; font-weight:700 }
        #open, #preview, #reviewCancel { padding:5px 11px }
        #simulate, #start, #apply { padding:5px 12px }
        #simulate { font-weight:600 }
        #simulate:enabled, #start:enabled, #apply:enabled { background:%6; color:white; border-color:%6; font-weight:600 }
        #simulate:hover:enabled, #start:hover:enabled, #apply:hover:enabled { background:%24; border-color:%24; color:white }
        #editorTools { border:none; spacing:3px }
        #editorTools QPushButton, #editorTools QToolButton { padding:4px 8px; border:none; color:%5 }
        #editorTools QPushButton:hover, #editorTools QToolButton:hover { color:%25 }
        QPushButton:disabled, #editorTools QPushButton:disabled, #editorTools QToolButton:disabled { color:%14 }
        QLineEdit:focus, QPushButton:focus, QTableView:focus, QTableWidget:focus { border:1px solid %6 }
        QTableView, QTableWidget { padding:0; alternate-background-color:%20; gridline-color:%4; outline:0 }
        QTableView QLineEdit, QTableWidget QLineEdit { padding:2px 6px }
        QHeaderView { background:%20; border:0; }
        QHeaderView::section { background:%20; border:0; border-bottom:1px solid %4; padding:7px 10px; color:%5; font-weight:600 }
        QTableView QHeaderView::section, QTableWidget QHeaderView::section { min-height:22px }
        #workspaceContentSplit::handle { background:transparent; border:0 }
        QSplitter::handle:hover { background:transparent }
        QPlainTextEdit { padding:8px; background:%2 }
        #parameterSourceCard, #parameterHeader { background:%2; border:1px solid %4; border-radius:8px }
        #parameterSourceCard QLabel, #parameterHeader QLabel { background:transparent }
        #parameterRtlPath, #parameterRtlCode { background:%22; border:1px solid %4;
            border-radius:6px; color:%1; padding:9px 12px }
        #rowDetails { background:%22; border:0; padding:12px }
        #rmCode, #caseCode, #diff, #console, #evidence, #sourceView { background:%22; color:%1; border:1px solid %4;
            border-radius:6px; selection-background-color:%7; selection-color:%1; padding:10px }
        #advancedPanelBar { background:%2; border:1px solid %4; border-radius:6px; padding:0 }
        #closeTaskAdvanced { padding:2px 8px; min-height:18px; border:0; background:transparent; color:%25; font-weight:600 }
        #closeTaskAdvanced:hover { background:%7; border-radius:4px }
        #advancedPanelTitle { font-size:13px; font-weight:600; color:%5; background:transparent }
        #commandPalette { background:%2; border:1px solid %23; border-radius:10px }
        #commandPalette QLineEdit { background:%22; color:%1; border:1px solid %23; border-radius:6px; padding:8px 12px; font-size:14px }
        #commandPalette QLineEdit:focus { border:1px solid %6 }
        #commandPalette QListWidget { background:%2; color:%1; border:none; outline:0 }
        #commandPalette QListWidget::item { padding:7px 12px; border-radius:6px }
        #commandPalette QListWidget::item:selected { background:%7; color:%25; font-weight:600 }
        #commandPalette QLabel { color:%5; font-size:12px; background:transparent }
        QToolTip { background:%2; color:%1; border:1px solid %23; padding:4px 8px; border-radius:4px }
    )css");
    // Replace complete indices high to low; adding or removing one selector
    // must never shift the colors of unrelated widgets.
    const QStringList tokens{fg,bg,side,line,muted,accent,selected,QString::number(size),
        QString::number(qMax(12,size-1)),QString::number(size+6),QString::number(size+2),
        dark?"#F87171":"#B91C1C",dark?"#FBBF24":"#B45309",
        dark?"#64748B":"#94A3B8",dark?"#4ADE80":"#15803D",canvas,
        dark?"#450A0A":"#FEE2E2",dark?"#14532D":"#DCFCE7",dark?"#451A03":"#FEF3C7",
        subtle,hover,codeBg,borderStrong,accentHover,selectedFg};
    for (int i=tokens.size();i>0;--i) css.replace("%"+QString::number(i),tokens.at(i-1));
    const QString fullStyle=css+runSurfaceStyle(dark)+configStyle(dark,size);
    if(qApp)qApp->setStyleSheet(fullStyle);
    w->setStyleSheet(fullStyle);
}

QString projectSamplingEdge(const QString& project) {
    if(project.isEmpty())return {};
    QFile source(QDir(project).filePath("tb/env/dut_if.sv"));
    if(!source.open(QIODevice::ReadOnly)||source.size()>256*1024)return {};
    const auto contents=QString::fromUtf8(source.readAll());
    static const QRegularExpression declaration(
        R"sv(^[ \t]*clocking[ \t]+mon_cb[ \t]*@[ \t]*\([ \t]*(posedge|negedge)[ \t]+[A-Za-z_]\w*[ \t]*\)[ \t]*;)sv",
        QRegularExpression::MultilineOption);
    auto matches=declaration.globalMatch(contents);
    if(!matches.hasNext())return {};
    const auto found=matches.next().captured(1);
    return matches.hasNext()?QString{}:found;
}

TimingView::TimingView() {
    setObjectName("timingView");
    setAccessibleName("时序预览，左右键逐拍查看，Home 回首拍，End 到最后事件");
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(165);
    setCursor(Qt::CrossCursor);
    setMouseTracking(true);
    configure({},{},{});
}

void TimingView::configure(QString name,QString count,QString latency,QString headCondition,QString edge) {
    // A refreshed project/row invalidates any press in flight.
    drag.reset();pendingPicker.reset();dragHandler={};dragBegin={};armedOrdinal=-1;dragNote.clear();setCursor(Qt::CrossCursor);
    samplingEdge=edge=="posedge"?"上升沿":edge=="negedge"?"下降沿":QString{};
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
        description+=samplingEdge.isEmpty()?"。mon_cb 采样沿未确认，请核对接口源文件。":
            QString("。mon_cb 在%1前 #1step 采样，沿后 NBA 更新的寄存输出下一拍可见。").arg(samplingEdge);
        description+="输出按配置从 #0 编号，计划采样仍受输出门控。";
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
    if(dragHandler)detail+="。可拖动计划输出标记；仅改变该编号的延迟，松开后可撤销。";
    if(!dragNote.isEmpty())detail+="  "+dragNote;
    setAccessibleDescription(description+"  "+detail);
    setToolTip(Qt::convertFromPlainText(accessibleDescription()));
    update();
}

void TimingView::keyPressEvent(QKeyEvent* e) {
    if(drag||pendingPicker) {
        if(e->key()==Qt::Key_Escape){cancelDrag();e->accept();return;}
        // Other navigation invalidates the hit grid; no coordinate rebinding.
        cancelDrag();
    }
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

void TimingView::setDragHandler(DragHandler handler,std::function<bool()> begin) {
    drag.reset();pendingPicker.reset();armedOrdinal=-1;dragNote.clear();dragHandler=std::move(handler);dragBegin=std::move(begin);
    select(cursor);
}
void TimingView::cancelPreview() {
    drag.reset();pendingPicker.reset();dragNote.clear();setCursor(Qt::CrossCursor);select(cursor);
}
void TimingView::cancelDrag() {
    if(drag||pendingPicker)cancelPreview();
}
QList<TimingView::Marker> TimingView::markers(const Grid& g,int column) const {
    const auto ids=outputs.value(g.first+column);
    if(ids.isEmpty()||!dragHandler)return {};
    const int span=width()-8-g.left,pitch=(g.bottom-g.top)/5;
    const int xl=g.left+span*column/g.columns+2;
    const int xr=g.left+span*(column+1)/g.columns-2;
    const QRect cell(xl,g.top+3*pitch+1,xr-xl,pitch-2);
    int minWidth=0;
    auto bold=g.font;bold.setBold(true);QFontMetrics fm(bold);
    for(int id:ids)minWidth=qMax(minWidth,fm.horizontalAdvance(QString("#%1").arg(id))+8);
    if(ids.size()>1&&qint64(minWidth)*ids.size()>cell.width())return {{cell,ids}};
    QList<Marker> result;
    for(int i=0;i<ids.size();++i){
        const int x=xl+cell.width()*i/ids.size();
        const int r=xl+cell.width()*(i+1)/ids.size();
        result.push_back({QRect(x,cell.top(),r-x,cell.height()).adjusted(1,0,-1,0),{ids[i]}});
    }
    return result;
}
std::optional<int> TimingView::targetAt(const Grid& g,const QPoint& pos) const {
    const int span=width()-8-g.left,pitch=(g.bottom-g.top)/5;
    if(span<=0||pitch<=0||pos.x()<g.left||pos.x()>=width()-8||
       pos.y()<g.top+3*pitch||pos.y()>=g.top+4*pitch)return std::nullopt;
    const auto col=(qint64(pos.x()-g.left+1)*g.columns-1)/span;
    const auto tick=qint64(g.first)+col;
    if(tick<0||tick>INT_MAX)return std::nullopt;
    return int(tick);
}
std::optional<TimingView::Marker> TimingView::markerAt(const Grid& g,const QPoint& pos) const {
    const auto target=targetAt(g,pos);
    if(!target)return std::nullopt;
    for(const auto& m:markers(g,*target-g.first))if(m.rect.contains(pos))return m;
    return std::nullopt;
}
void TimingView::mousePressEvent(QMouseEvent* e) {
    if (e->button()!=Qt::LeftButton) return QWidget::mousePressEvent(e);
    if(drag||pendingPicker)cancelPreview();
    const auto g=grid();
    const auto pos=e->position();
    if(dragHandler)if(const auto marker=markerAt(g,pos.toPoint())){
        int ordinal=marker->ordinals[0];
        if(marker->ordinals.size()>1) {
            // Selecting from a collapsed cell is explicit: never silently use
            // the first ID at a coincident tick. Then drag that chosen marker.
            if(!marker->ordinals.contains(armedOrdinal)){
                // Open on release, not within mousePress: the implicit
                // press grab must finish before a popup can receive input.
                pendingPicker=*marker;
                e->accept();return;
            }
            ordinal=armedOrdinal;
        }
        const auto tick=targetAt(g,pos.toPoint());
        if(tick) {
            if(dragBegin&&!dragBegin()){e->accept();return;}
            select(*tick);
            drag=Drag{ordinal,*tick,pos.toPoint(),*tick,false};
            setCursor(Qt::ClosedHandCursor);
            e->accept();return;
        }
    }
    armedOrdinal=-1;dragNote.clear();
    if (pos.y()<g.top && pos.x()>=width()-72)
        select(qint64(cursor)+(pos.x()>=width()-36?1:-1));
    else if (pos.y()>=g.top && pos.y()<g.bottom && pos.x()>=g.left && pos.x()<width()-8)
        select(qint64(g.first)+((qint64(int(pos.x())-g.left+1)*g.columns-1)/(width()-8-g.left)));
}
void TimingView::mouseMoveEvent(QMouseEvent* e) {
    const auto g=grid();
    if(!drag) {
        setCursor(dragHandler&&markerAt(g,e->position().toPoint())?Qt::OpenHandCursor:Qt::CrossCursor);
        return QWidget::mouseMoveEvent(e);
    }
    drag->moved=drag->moved||(e->position().toPoint()-drag->start).manhattanLength()>=QApplication::startDragDistance();
    drag->target=targetAt(g,e->position().toPoint());
    if(drag->moved){
        dragNote=drag->target?QString("预览：输出 #%1  T%2 → T%3（松开应用）").arg(drag->ordinal).arg(drag->origin).arg(*drag->target):
            QString("输出 #%1：无效落点，松开取消").arg(drag->ordinal);
        select(cursor);
    }
    e->accept();
}
void TimingView::mouseReleaseEvent(QMouseEvent* e) {
    if(e->button()==Qt::LeftButton&&pendingPicker) {
        const auto picker=*pendingPicker;
        pendingPicker.reset();
        if(picker.rect.contains(e->position().toPoint())&&dragHandler){
            // Queue the menu after this release is returned to Qt's dispatcher,
            // so the original button cannot accidentally select a popup item.
            QTimer::singleShot(0,this,[this,picker]{
                if(!isVisible()||!dragHandler)return;
                const auto current=markerAt(grid(),picker.rect.center());
                if(!current||current->ordinals!=picker.ordinals)return;
                QMenu menu(this);
                for(int id:picker.ordinals){
                    auto* action=menu.addAction(QString("选择输出 #%1").arg(id));action->setData(id);
                }
                if(auto* selected=menu.exec(mapToGlobal(picker.rect.bottomLeft()))) {
                    // Selection only arms an ordinal. A second physical press
                    // and release are required to request any declaration edit.
                    armedOrdinal=selected->data().toInt();
                    dragNote=QString("已选择输出 #%1；再次按住此处拖动").arg(armedOrdinal);
                    select(cursor);
                }
            });
        }
        e->accept();return;
    }
    if(e->button()!=Qt::LeftButton||!drag)return QWidget::mouseReleaseEvent(e);
    const auto move=*drag;
    const auto target=targetAt(grid(),e->position().toPoint());
    const auto moved=move.moved||(e->position().toPoint()-move.start).manhattanLength()>=QApplication::startDragDistance();
    const auto commit=dragHandler; // owner callback may synchronously reconfigure this widget
    cancelPreview();armedOrdinal=-1;
    if(moved&&target&&*target!=move.origin&&commit) {
        if(commit(move.ordinal,move.origin,*target))select(*target);
    }
    e->accept();
}
void TimingView::focusOutEvent(QFocusEvent* e){
    cancelDrag();QWidget::focusOutEvent(e);
}
void TimingView::hideEvent(QHideEvent* e){
    cancelDrag();QWidget::hideEvent(e);
}

void TimingView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool dark=window()->property("studioDark").isValid()
        ? window()->property("studioDark").toBool()
        : palette().color(QPalette::Window).lightness()<128;
    const QColor cardBg(dark?"#1E293B":"#FFFFFF");
    const QColor border(dark?"#334155":"#E2E8F0");
    const QColor ink(dark?"#F1F5F9":"#0F172A");
    const QColor muted(dark?"#94A3B8":"#475569");
    const QColor accent(dark?"#14B8A6":"#0F766E");
    const QColor accentSoft(dark?"#134E4A":"#F0FDFA");
    const QColor ok(dark?"#4ADE80":"#15803D");
    const QColor okSoft(dark?"#14532D":"#DCFCE7");
    const QColor warn(dark?"#FBBF24":"#B45309");

    p.setBrush(cardBg);
    if (hasFocus()) {
        p.setPen(QPen(accent,2));
        p.drawRoundedRect(QRectF(rect()).adjusted(1.0,1.0,-1.0,-1.0),8,8);
    } else {
        p.setPen(QPen(border,1));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5,0.5,-0.5,-0.5),8,8);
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
        if(!dragHandler||point.outputs.isEmpty())cell(3,ids(point.outputs),point.early?warn:ok);
        else for(const auto& marker:markers(g,i)){
            const bool active=drag&&marker.ordinals.contains(drag->ordinal);
            p.setBrush(active?accentSoft:okSoft);
            p.setPen(QPen(active?accent:(point.early?warn:ok),active?2:1));
            p.drawRoundedRect(marker.rect,4,4);
            const QString label=marker.ordinals.size()==1?QString("#%1").arg(marker.ordinals[0]):
                marker.ordinals.contains(armedOrdinal)?QString("#%1 ▾").arg(armedOrdinal):
                QString("×%1 ▾").arg(marker.ordinals.size());
            draw(marker.rect.adjusted(2,0,-2,0),label,active?accent:(point.early?warn:ok),Qt::AlignCenter,true);
        }
        cell(4,ids(point.nbaExample),warn);
    }
    if(drag&&drag->moved&&drag->target){
        const auto i=qint64(*drag->target)-g.first;
        if(i>=0&&i<g.columns){
            const int x=g.left+span*int(i)/g.columns;
            const int dx=g.left+span*int(i+1)/g.columns-x;
            const QRect target(x+2,g.top+3*pitch+1,dx-4,pitch-2);
            p.setBrush(accentSoft);p.setPen(QPen(accent,2,Qt::DashLine));
            p.drawRoundedRect(target,5,5);
            draw(target,QString("#%1 → T%2").arg(drag->ordinal).arg(*drag->target),accent,Qt::AlignCenter,true);
        }
    }
    p.setPen(border);
    p.drawLine(3,g.bottom,w-4,g.bottom);
    const auto edge=samplingEdge.isEmpty()?QString("采样沿未确认"):samplingEdge;
    QString note=samplingEdge.isEmpty()?edge+"  ·  请核对接口源文件  ·  非仿真":
        edge+"前 #1step 采样  ·  寄存输出在沿后 NBA 更新，下一拍可见  ·  非仿真";
    if (fm.horizontalAdvance(note)>w-16) note=edge+(samplingEdge.isEmpty()?" · 核对接口":"前 #1step 采样  ·  沿后 NBA 更新，下一拍可见");
    if (fm.horizontalAdvance(note)>w-16) note=edge+(samplingEdge.isEmpty()?"":"前采样 · NBA 更新下拍可见");
    if(!dragNote.isEmpty())draw({8,g.bottom,w-16,g.top-1},dragNote,accent);
    else if(dragHandler)draw({8,g.bottom,w-16,g.top-1},note+" · 拖动输出标记",muted);
    else draw({8,g.bottom,w-16,g.top-1},note,muted);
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
