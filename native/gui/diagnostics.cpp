#include "gui/workspace_split.hpp"
#include "gui/table_widths.hpp"
#include "gui/diagnostics.hpp"
#include "gui/wave_context.hpp"
#include "gui/run_history.hpp"
#include "sim/audit.hpp"
#include "gui/studio.hpp"
#include <climits>
#include <QPainter>

namespace svut::desktop {
namespace {
constexpr int tailLimit=512*1024, lineLimit=8192, rowLimit=2000;
QPlainTextEdit* terminal(const QString& id) {
    auto text=new QPlainTextEdit;
    text->setObjectName(id);
    text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    text->setReadOnly(true);
    return text;
}
void locate(QPlainTextEdit* text,int line) {
    const auto block=text->document()->findBlockByNumber(line-1);
    if (!block.isValid()) return;
    const bool dark=text->palette().color(QPalette::Base).lightness()<128;
    QTextEdit::ExtraSelection s;
    s.cursor=QTextCursor(block);
    s.format.setProperty(QTextFormat::FullWidthSelection,true);
    s.format.setBackground(QColor(dark?"#473b28":"#FEF3C7"));
    text->setExtraSelections({s});
    text->setTextCursor(s.cursor);
    text->centerCursor();
    text->horizontalScrollBar()->setValue(0);
}
class Verdict final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void initStyleOption(QStyleOptionViewItem* opt,const QModelIndex& idx) const override {
        QStyledItemDelegate::initStyleOption(opt,idx);
        if (opt->text.isEmpty()) return;
        const bool dark=opt->palette.color(QPalette::Base).lightness()<128;
        const bool pass=opt->text=="PASS";
        const bool limited=opt->text=="SMOKE_PASS"||opt->text=="UNCHECKED";
        const QColor ink(pass?(dark?"#34D399":"#047857"):limited?(dark?"#FBBF24":"#B45309"):(dark?"#FB7185":"#BE123C"));
        opt->palette.setColor(QPalette::Text,ink);
        if (idx.column()==2) {
            opt->text.prepend(pass?"✓  ":limited?"·  ":"×  ");
            opt->palette.setColor(QPalette::HighlightedText,ink);
        }
    }
};
class RunResultCell final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter,const QStyleOptionViewItem& options,const QModelIndex& idx) const override {
        auto view=options;
        initStyleOption(&view,idx);
        const auto verdict=idx.siblingAtColumn(2).data().toString();
        const bool limited=verdict=="SMOKE_PASS"||verdict=="UNCHECKED";
        const bool failed=verdict!="PASS"&&!limited, dark=view.palette.color(QPalette::Base).lightness()<128;
        const auto negative=QColor(dark?"#FB7185":"#BE123C");
        const auto positive=QColor(dark?"#34D399":"#047857");
        const auto negFill=QColor(dark?"#331520":"#FFF1F2");
        const auto posFill=QColor(dark?"#0D2C26":"#ECFDF5");
        const auto caution=QColor(dark?"#FBBF24":"#B45309");
        const auto cautionFill=QColor(dark?"#422E13":"#FFFBEB");
        const bool failureSelected=failed && view.state.testFlag(QStyle::State_Selected);
        if (failureSelected) {
            view.state &= ~QStyle::State_Selected;
            painter->fillRect(view.rect,negFill);
            view.backgroundBrush=negFill;
            view.palette.setColor(QPalette::Text,negative);
        }
        const auto* style=view.widget?view.widget->style():QApplication::style();
        if (idx.column()!=2 || verdict.isEmpty()) {
            style->drawControl(QStyle::CE_ItemViewItem,&view,painter,view.widget);
            return;
        }
        view.text.clear();
        style->drawControl(QStyle::CE_ItemViewItem,&view,painter,view.widget);
        const auto text=verdict=="PASS"?QString("✓ 通过"):verdict=="FAIL"?QString("× 失败"):
            verdict=="SMOKE_PASS"?QString("冒烟通过"):verdict=="UNCHECKED"?QString("未检查"):verdict;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        QFont font=view.font;
        font.setBold(true);
        painter->setFont(font);
        const auto width=qMin(view.rect.width()-8,painter->fontMetrics().horizontalAdvance(text)+16);
        if (width>10) {
            const QRect badge(view.rect.x()+6,view.rect.center().y()-10,width,20);
            painter->setPen(Qt::NoPen);
            painter->setBrush(limited?cautionFill:failed?negFill:posFill);
            painter->drawRoundedRect(badge,6,6);
            painter->setPen(limited?caution:failed?negative:positive);
            painter->drawText(badge,Qt::AlignCenter,painter->fontMetrics().elidedText(text,Qt::ElideRight,width-6));
        }
        painter->restore();
    }
};
QTreeWidget* grid(const QString& id,const QStringList& columns,const QList<int>& widths) {
    auto tree=new QTreeWidget;
    tree->setObjectName(id);
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setHeaderLabels(columns);
    tree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    for (int i=0;i<widths.size();++i) tree->setColumnWidth(i,widths[i]);
    tree->setMinimumHeight(76);
    tree->setMaximumHeight(158);
    return tree;
}
}

namespace {
inline bool asciiWord(ushort c) {
    return (c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_';
}
inline ushort asciiLower(ushort c) {
    return (c>='A' && c<='Z') ? ushort(c+32) : c;
}
inline bool matchWordAt(const QChar* data,qsizetype n,qsizetype pos,const char* word,qsizetype len) {
    if (pos+len>n) return false;
    if (pos+len<n && asciiWord(data[pos+len].unicode())) return false;
    for (qsizetype i=0;i<len;++i)
        if (asciiLower(data[pos+i].unicode())!=static_cast<ushort>(word[i])) return false;
    return true;
}
inline bool matchExactAt(const QChar* data,qsizetype n,qsizetype pos,const char* lit,qsizetype len) {
    if (pos<0 || pos+len>n) return false;
    for (qsizetype i=0;i<len;++i)
        if (data[pos+i].unicode()!=static_cast<ushort>(lit[i])) return false;
    return true;
}
inline bool matchCiAt(const QChar* data,qsizetype n,qsizetype pos,const char* lowerLit,qsizetype len) {
    if (pos+len>n) return false;
    for (qsizetype i=0;i<len;++i)
        if (asciiLower(data[pos+i].unicode())!=static_cast<ushort>(lowerLit[i])) return false;
    return true;
}
inline bool asciiAlpha(ushort u) {
    return (u>='a' && u<='z') || (u>='A' && u<='Z');
}
// True when the keyword occurrence at [pos,end) is only a zero-count summary
// such as "0 error(s)", "errors: 0", "Errors=0", "Error count: 0", "err=0x0", "err=1'b0" or "no error".
inline bool zeroCountKeyword(const QChar* d,qsizetype n,qsizetype pos,qsizetype end) {
    auto isDigit=[](ushort u){ return u>='0' && u<='9'; };
    auto isHexDigit=[](ushort u){
        return (u>='0' && u<='9') || (u>='a' && u<='f') || (u>='A' && u<='F');
    };
    while (end<n && asciiWord(d[end].unicode())) ++end;
    if (end+2<n && d[end].unicode()=='(' && asciiLower(d[end+1].unicode())=='s' && d[end+2].unicode()==')') end+=3;
    qsizetype j=end;
    while (j<n && d[j].unicode()==' ') ++j;
    // Optional "count" between keyword and ':' / '=' (e.g. "Error count: 0")
    if (j+5<=n && matchCiAt(d,n,j,"count",5) && (j+5==n || !asciiWord(d[j+5].unicode()))) {
        j+=5;
        while (j<n && d[j].unicode()==' ') ++j;
    }
    // after: [ ]*[:=][ ]*(0+ | 0x0+ | [0-9]*'[bdho]0+ | '0)
    if (j<n && (d[j].unicode()==':' || d[j].unicode()=='=')) {
        ++j;
        while (j<n && d[j].unicode()==' ') ++j;
        // Hex zero: 0x0+
        if (j+2<n && d[j].unicode()=='0' && asciiLower(d[j+1].unicode())=='x') {
            qsizetype k=j+2;
            while (k<n && (d[k].unicode()=='0' || d[k].unicode()=='_')) ++k;
            if (k>j+2 && (k==n || (!isHexDigit(d[k].unicode()) && !asciiWord(d[k].unicode())))) return true;
        }
        // SystemVerilog zero literal: '0, 1'b0, 32'h0, 8'd0
        {
            qsizetype k=j;
            while (k<n && isDigit(d[k].unicode())) ++k;
            if (k<n && d[k].unicode()=='\'') {
                ++k;
                if (k<n && (asciiLower(d[k].unicode())=='s')) ++k;
                if (k<n && (asciiLower(d[k].unicode())=='b' || asciiLower(d[k].unicode())=='d' ||
                            asciiLower(d[k].unicode())=='h' || asciiLower(d[k].unicode())=='o')) ++k;
                qsizetype z=k;
                while (z<n && (d[z].unicode()=='0' || d[z].unicode()=='_')) ++z;
                if (z>k && (z==n || !asciiWord(d[z].unicode()))) return true;
            }
        }
        // Decimal zero: 0+ (not followed by another digit/word/'.')
        qsizetype k=j;
        while (k<n && d[k].unicode()=='0') ++k;
        if (k>j && (k==n || (!asciiWord(d[k].unicode()) && d[k].unicode()!='.'))) return true;
    }
    // before: "0 " / "00 " preceded by a non-word char
    qsizetype i=pos;
    while (i>0 && d[i-1].unicode()==' ') --i;
    if (i<pos && i>0 && d[i-1].unicode()=='0') {
        qsizetype k=i;
        while (k>0 && d[k-1].unicode()=='0') --k;
        if (k==0 || (!asciiWord(d[k-1].unicode()) && d[k-1].unicode()!='.')) return true;
    }
    // "no error(s)" / "without errors"
    if (i<pos && i>=2 && asciiLower(d[i-1].unicode())=='o' && asciiLower(d[i-2].unicode())=='n' &&
        (i==2 || !asciiWord(d[i-3].unicode()))) return true;
    if (i<pos && i>=7 && matchCiAt(d,n,i-7,"without",7) && (i==7 || !asciiWord(d[i-8].unicode()))) return true;
    return false;
}
// Exact single-pass equivalent of \b(error|fatal|warning|timeout|fail|unchecked)\b (case-insensitive)
// combined with exact detection of all rare markers in one pass (ignoring zero-count summaries).
struct LineScan {
    bool hasTasksEq=false;
    bool hasSeedEq=false;
    bool hasScbMismatch=false;
    bool hasDiff=false;
    bool hasTriggerSnapshot=false;
    bool hasDiagWord=false;
    bool hasFail=false;
    bool hasTimeout=false;
    bool hasUnchecked=false;
};
inline LineScan scanLineFast(QStringView line) {
    LineScan s;
    const QChar* d=line.data();
    const qsizetype n=line.size();
    bool prevWord=false;
    for (qsizetype i=0;i<n;++i) {
        const ushort u=d[i].unicode();
        if (u=='[') {
            qsizetype k=i+1;
            while (k<n && d[k].unicode()==' ') ++k;
            if (k+4<=n && matchCiAt(d,n,k,"diff",4)) {
                qsizetype end=k+4;
                while (end<n && d[end].unicode()==' ') ++end;
                if (end<n && d[end].unicode()==']') s.hasDiff=true;
            } else if (k+12<=n && matchCiAt(d,n,k,"scb mismatch",12)) {
                qsizetype end=k+12;
                while (end<n && d[end].unicode()==' ') ++end;
                if (end<n && d[end].unicode()==']') s.hasScbMismatch=true;
            }
            prevWord=false;
            continue;
        }
        if (u=='=') {
            if (i>=4 && d[i-1].unicode()=='D' && matchExactAt(d,n,i-4,"SEED",4)) s.hasSeedEq=true;
            else if (i>=5 && d[i-1].unicode()=='S' && matchExactAt(d,n,i-5,"TASKS",5)) s.hasTasksEq=true;
            prevWord=false;
            continue;
        }
        const bool isWord=asciiWord(u);
        if (isWord && !prevWord) {
            if (u=='T' && i+22<=n && d[i+1].unicode()=='r' && matchExactAt(d,n,i,"Trigger Input Snapshot",22))
                s.hasTriggerSnapshot=true;
            const ushort lo=asciiLower(u);
            if (lo=='e' && matchWordAt(d,n,i,"error",5) && !zeroCountKeyword(d,n,i,i+5)) s.hasDiagWord=true;
            else if (lo=='f') {
                if (matchWordAt(d,n,i,"fail",4) && !zeroCountKeyword(d,n,i,i+4)) { s.hasDiagWord=true; s.hasFail=true; }
                else if (matchWordAt(d,n,i,"fatal",5) && !zeroCountKeyword(d,n,i,i+5)) s.hasDiagWord=true;
            } else if (lo=='w' && matchWordAt(d,n,i,"warning",7) && !zeroCountKeyword(d,n,i,i+7)) s.hasDiagWord=true;
            else if (lo=='t' && matchWordAt(d,n,i,"timeout",7)) { s.hasDiagWord=true; s.hasTimeout=true; }
            else if (lo=='u' && matchWordAt(d,n,i,"unchecked",9)) { s.hasDiagWord=true; s.hasUnchecked=true; }
        }
        prevWord=isWord;
    }
    return s;
}
struct ConsoleLevel {
    bool isError=false;
    bool isWarning=false;
};
inline ConsoleLevel classifyConsoleLine(QStringView line) {
    if (line.startsWith(u"[SVUT_ISSUE_V1] ")) return {true,false};
    const QChar* d=line.data();
    const qsizetype n=line.size();
    qsizetype firstNonSpace=0;
    while (firstNonSpace<n && (d[firstNonSpace].unicode()==' ' || d[firstNonSpace].unicode()=='\t'))
        ++firstNonSpace;
    if (firstNonSpace>=n) return {};
    // Command echo lines (e.g. "$ make ...", compile/sim recipe invocations) are never errors.
    if (d[firstNonSpace].unicode()=='$' &&
        (firstNonSpace+1==n || d[firstNonSpace+1].unicode()==' '))
        return {};
    const QStringView trimmed=line.mid(firstNonSpace).trimmed();
    if (trimmed.contains(u" uvs compile ") ||
        (trimmed.startsWith(u"./uvsim ") && (trimmed.contains(u"-logfile ") || trimmed.contains(u"+TC="))))
        return {};
    // Regression PASS lines (even if a testcase name contains "error" or "fail") are never errors.
    if (trimmed.contains(u"SEED=") && trimmed.endsWith(u": PASS"))
        return {};
    enum class Lead { None, Error, Warn, Info };
    Lead lead=Lead::None;
    auto recordLead=[&](Lead kind) {
        if (lead==Lead::None) lead=kind;
    };
    bool hasExplicitErr=false, hasExplicitWarn=false, hasExplicitInfo=false;
    bool hasHardErrTag=false;
    bool hasErrWord=false, hasWarnWord=false;
    auto isTagTail=[&](qsizetype end) {
        if (end>=n) return false;
        const ushort u=d[end].unicode();
        if (u==':' || u==']') return true;
        if (u=='-' && end+1<n && d[end+1].unicode()=='[') return true;
        if (u==' ' && end+1<n && (d[end+1].unicode()==':' || d[end+1].unicode()=='-')) return true;
        return false;
    };
    auto matchTok=[&](qsizetype pos,const char* lit,qsizetype len) {
        return matchCiAt(d,n,pos,lit,len) && (pos+len==n || !asciiWord(d[pos+len].unicode()));
    };
    auto isPathSegment=[&](qsizetype pos,qsizetype end) {
        if (pos>0 && (d[pos-1].unicode()=='/' || d[pos-1].unicode()=='\\')) return true;
        if (end<n && (d[end].unicode()=='/' || d[end].unicode()=='\\')) return true;
        if (end+1<n && d[end].unicode()=='.' && asciiAlpha(d[end+1].unicode())) return true;
        return false;
    };
    auto onlyPrefixBefore=[&](qsizetype pos) {
        for (qsizetype k=0;k<pos;++k) if (asciiAlpha(d[k].unicode())) return false;
        return true;
    };
    for (qsizetype i=firstNonSpace;i<n;++i) {
        const ushort u=d[i].unicode();
        const ushort lo=asciiLower(u);
        if (u=='[') {
            auto matchBracket=[&](const char* lit,qsizetype len) {
                if (!matchCiAt(d,n,i+1,lit,len)) return false;
                qsizetype k=i+1+len;
                while (k<n && d[k].unicode()==' ') ++k;
                return k<n && d[k].unicode()==']';
            };
            if (matchBracket("diff",4) || matchBracket("scb mismatch",12) ||
                matchBracket("error",5) || matchBracket("err",3) ||
                matchBracket("fail",4) || matchBracket("fatal",5) ||
                matchBracket("timeout",7)) {
                hasExplicitErr=true;
                hasHardErrTag=true;
                hasErrWord=true;
                recordLead(Lead::Error);
            } else if (matchBracket("warn",4) || matchBracket("warning",7)) {
                hasExplicitWarn=true;
                hasWarnWord=true;
                recordLead(Lead::Warn);
            } else if (matchBracket("info",4) || matchBracket("debug",5) || matchBracket("note",4)) {
                hasExplicitInfo=true;
                recordLead(Lead::Info);
            }
            continue;
        }
        if (u=='*' && i+2<n && d[i+2].unicode()==',' && (i==0 || !asciiWord(d[i-1].unicode()))) {
            const ushort code=asciiLower(d[i+1].unicode());
            if (code=='e' || code=='f') { hasExplicitErr=true; hasHardErrTag=true; hasErrWord=true; recordLead(Lead::Error); }
            else if (code=='w') { hasExplicitWarn=true; hasWarnWord=true; recordLead(Lead::Warn); }
            else if (code=='n') { hasExplicitInfo=true; recordLead(Lead::Info); }
            continue;
        }
        if (!asciiAlpha(u) || (i>0 && asciiWord(d[i-1].unicode()))) continue;
        // UVM_* and TEST_FAIL compound tags
        if (lo=='u' && matchCiAt(d,n,i,"uvm_",4)) {
            if (matchTok(i+4,"error",5) && !zeroCountKeyword(d,n,i,i+9)) {
                hasExplicitErr=true; hasHardErrTag=true; hasErrWord=true; recordLead(Lead::Error); i+=8; continue;
            }
            if (matchTok(i+4,"fatal",5) && !zeroCountKeyword(d,n,i,i+9)) {
                hasExplicitErr=true; hasHardErrTag=true; hasErrWord=true; recordLead(Lead::Error); i+=8; continue;
            }
            if (matchTok(i+4,"warning",7) && !zeroCountKeyword(d,n,i,i+11)) {
                hasExplicitWarn=true; hasWarnWord=true; recordLead(Lead::Warn); i+=10; continue;
            }
            if (matchTok(i+4,"info",4)) {
                hasExplicitInfo=true; recordLead(Lead::Info); i+=7; continue;
            }
        }
        if (lo=='t' && matchTok(i,"test_fail",9)) {
            hasExplicitErr=true; hasHardErrTag=true; hasErrWord=true; recordLead(Lead::Error); i+=8; continue;
        }
        // Leading Info / Note / Debug tags (e.g. "INFO: ...", "Note: ...", "DEBUG: ...")
        if ((lo=='i' && matchTok(i,"info",4)) ||
            (lo=='n' && matchTok(i,"note",4)) ||
            (lo=='d' && matchTok(i,"debug",5))) {
            const qsizetype len=(lo=='d')?5:4;
            if (isTagTail(i+len) && onlyPrefixBefore(i)) {
                hasExplicitInfo=true;
                recordLead(Lead::Info);
                i+=len-1;
                continue;
            }
        }
        // Warning keywords
        if (lo=='w') {
            qsizetype len=0;
            if (matchTok(i,"warnings",8)) len=8;
            else if (matchTok(i,"warning",7)) len=7;
            else if (matchTok(i,"warn",4)) len=4;
            if (len && !isPathSegment(i,i+len) && !zeroCountKeyword(d,n,i,i+len)) {
                hasWarnWord=true;
                const bool starPref=(i>=3 && matchExactAt(d,n,i-3,"** ",3));
                if (isTagTail(i+len) || starPref || onlyPrefixBefore(i)) {
                    hasExplicitWarn=true;
                    recordLead(Lead::Warn);
                }
                i+=len-1;
                continue;
            }
        }
        if (lo=='s' && matchTok(i,"sigint",6) && !isPathSegment(i,i+6)) {
            hasWarnWord=true;
            i+=5;
            continue;
        }
        // Error keywords
        if (lo=='e') {
            qsizetype len=0;
            bool strictErr=false;
            if (matchTok(i,"errors",6)) len=6;
            else if (matchTok(i,"error",5)) len=5;
            else if (matchTok(i,"err",3)) { len=3; strictErr=true; }
            if (len && !isPathSegment(i,i+len) && !zeroCountKeyword(d,n,i,i+len)) {
                hasErrWord=true;
                const bool starPref=(i>=3 && matchExactAt(d,n,i-3,"** ",3));
                if (isTagTail(i+len) || starPref || (!strictErr && onlyPrefixBefore(i))) {
                    hasExplicitErr=true;
                    if (starPref || (!strictErr && onlyPrefixBefore(i))) hasHardErrTag=true;
                    recordLead(Lead::Error);
                }
                i+=len-1;
                continue;
            }
        }
        if (lo=='f') {
            qsizetype len=0;
            bool isFatal=false;
            if (matchTok(i,"fatal",5)) { len=5; isFatal=true; }
            else if (matchTok(i,"failures",8)) len=8;
            else if (matchTok(i,"failure",7)) len=7;
            else if (matchTok(i,"failed",6)) len=6;
            else if (matchTok(i,"fail",4)) len=4;
            if (len && !isPathSegment(i,i+len) && !zeroCountKeyword(d,n,i,i+len)) {
                hasErrWord=true;
                const bool tagPref=(i>=11 && matchCiAt(d,n,i-11,"simulation ",11)) ||
                                   (i>=3 && matchExactAt(d,n,i-3,"** ",3));
                if (isFatal || tagPref || (len==4 && (isTagTail(i+len) || onlyPrefixBefore(i)))) {
                    hasExplicitErr=true;
                    if (isFatal || tagPref) hasHardErrTag=true;
                    recordLead(Lead::Error);
                }
                i+=len-1;
                continue;
            }
        }
        if (lo=='m') {
            qsizetype len=0;
            if (matchTok(i,"mismatches",10)) len=10;
            else if (matchTok(i,"mismatch",8)) len=8;
            if (len && !isPathSegment(i,i+len) && !zeroCountKeyword(d,n,i,i+len)) {
                hasErrWord=true;
                i+=len-1;
                continue;
            }
        }
        if (lo=='t' && matchTok(i,"timeout",7) && !isPathSegment(i,i+7) && !zeroCountKeyword(d,n,i,i+7)) {
            const bool explicitTimeout=(i>=9 && matchCiAt(d,n,i-9,"watchdog ",9)) ||
                                       (i>=6 && matchCiAt(d,n,i-6,"drain ",6)) ||
                                       (i>=2 && d[i-2].unicode()==':' && d[i-1].unicode()==' ');
            if (explicitTimeout) {
                hasExplicitErr=true;
                hasHardErrTag=true;
                hasErrWord=true;
                recordLead(Lead::Error);
            }
            i+=6;
            continue;
        }
    }
    if (lead==Lead::Warn && !hasHardErrTag) return {false,true};
    if (lead==Lead::Info && !hasHardErrTag && !hasExplicitWarn) return {false,false};
    if (hasExplicitWarn && !hasExplicitErr) return {false,true};
    if (hasExplicitErr && !hasExplicitWarn) return {true,false};
    if (hasExplicitInfo && !hasHardErrTag) return {false,false};
    return {hasErrWord,hasWarnWord};
}
inline bool consoleLineMatches(QStringView line,int mode,QStringView needle) {
    if (mode==1 || mode==2) {
        const auto level=classifyConsoleLine(line);
        if (mode==1 && !level.isError) return false;
        if (mode==2 && !level.isWarning) return false;
    }
    return needle.isEmpty() || line.contains(needle,Qt::CaseInsensitive);
}
inline QRegularExpressionMatch reMatchView(const QRegularExpression& re,QStringView view) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return re.matchView(view);
#else
    return re.match(view);
#endif
}
} // namespace

namespace {
QString stripAnsi(QStringView line) {
    QString out;
    out.reserve(line.size());
    for (qsizetype i=0;i<line.size();++i) {
        if (line[i].unicode()==0x1b && i+1<line.size() && line[i+1]==u'[') {
            i+=2;
            while (i<line.size()) {
                const ushort u=line[i].unicode();
                if (u>=0x40 && u<=0x7e) break;
                ++i;
            }
            continue;
        }
        out+=line[i];
    }
    return out;
}
QString issueType(const std::string& kind) {
    if (kind=="SKIP") return "漏检";
    if (kind=="UNKNOWN") return "未知值";
    if (kind=="DIFF") return "数值不匹配";
    if (kind=="EXTRA") return "多余输出";
    if (kind=="MISSING") return "缺少输出";
    if (kind=="VALID_X") return "有效信号未知";
    return "未知错误类型";
}

const Issue* preferredIssue(const RunRecord& run) {
    for (const auto& issue:run.issues) if (!issue.kind.isEmpty()) return &issue;
    for (const auto& issue:run.issues) if (issue.mismatch) return &issue;
    return nullptr;
}
} // namespace

void RunRecord::invalidIssueLine() {
    channel.clear();
    inputs.clear();
    issueProblem="首错事件格式无效，无法提取字段";
}

void RunRecord::addMismatch(Issue issue) {
    if (issues.size()>=rowLimit) {
        limited=true;
        if (mismatchCount>=rowLimit && (eventCount || issue.kind.isEmpty())) return;
        auto it=std::find_if(issues.begin(),issues.end(),[](const Issue& item){return !item.mismatch;});
        if (it==issues.end()) {
            if (issue.kind.isEmpty() || eventCount) return;
            // Keep the first authoritative event even under a legacy mismatch flood.
            it=issues.end()-1;
            --mismatchCount;
        }
        issues.erase(it);
        issuesCompacted=true;
    }
    if (!issue.kind.isEmpty()) ++eventCount;
    issues.append(std::move(issue));
    ++mismatchCount;
}

void RunRecord::parse(QStringView rawLine,int number) {
    static const QRegularExpression tasks(R"(\bTASKS=(\d+))"),
        event(R"(^\[SVUT_RUN_V1\] ([0-9a-f-]{36}) (START|END) ([A-Za-z_][A-Za-z0-9_]*) ([0-9]+)(?: (PASS|FAIL|ERROR|TIMEOUT|UNCHECKED|SMOKE_PASS))?$)"),
        result(R"(^\s*([A-Za-z_][A-Za-z0-9_]*)\s+SEED=(\d+)\s*:\s*(PASS|FAIL|ERROR|TIMEOUT|UNCHECKED|SMOKE_PASS)\s*$)"),
        header(R"(\[\s*SCB MISMATCH\s*\]\[ch=([^\]]*)\]\s*RM txn_id=(\d+))",QRegularExpression::CaseInsensitiveOption),
        diff(R"(\[\s*DIFF\s*\]\s+([^|]+)\|\s*EXP\s*[:=]\s*([^|]*)\|\s*ACT\s*[:=]\s*(.*))",QRegularExpression::CaseInsensitiveOption),
        location(R"rx(([^\s"(),]+?\.(?:svh?|vh?))\s*["]?\s*[:(,]\s*(\d+))rx",QRegularExpression::CaseInsensitiveOption);
    QString strippedBuf;
    QStringView line=rawLine;
    if (rawLine.contains(QChar(0x1b))) {
        strippedBuf=stripAnsi(rawLine);
        line=strippedBuf;
    }
    while (!line.isEmpty() && line.back()==u'\r') line.chop(1);
    if (line.isEmpty()) {
        if(ledger.active()) ledger.observeLine(line,rawLine);
        return;
    }
    if(line.startsWith(u"[SVUT_CACHE_V1] ")) {
        const auto raw=line.mid(16).toString().toUtf8();
        const auto marker=QJsonDocument::fromJson(raw).object();
        const auto id=marker.value("decision_id").toString();
        static const QRegularExpression hexId("^[0-9a-f]{64}$");
        if(marker.value("schema").toString()=="svut.cache.marker.v1"&&hexId.match(id).hasMatch()) {
            if(!cacheDecisionId.isEmpty()&&cacheDecisionId!=id)cacheMarkerAmbiguous=true;
            cacheDecisionId=id;
        } else cacheMarkerAmbiguous=true;
        return; // cache metadata is not an E01 simulator event
    }
    auto& reg=regression;
    const bool frozen=ledger.active();
    const bool startsProtocol=line.size()>=13 && line[0]==u'[' && line.startsWith(u"[SVUT_RUN_V1]");
    if (frozen) {
        ledger.observeLine(line,rawLine);
        syncSummary();
        if (startsProtocol) return;
    }
    if (!frozen && !reg.runId.isEmpty() && replayDir.isEmpty() && startsProtocol) {
        auto m=reMatchView(event,line);
        if (m.hasMatch() && m.capturedView(1)==reg.runId) {
            const RunPair pair{m.captured(3),m.captured(4)};
            if (reg.taskStates.contains(pair)) {
                reg.eventStream=true;
                if (!reg.completedPairs.contains(pair)) {
                    if (m.capturedView(2)==u"START") reg.taskStates[pair]="运行中";
                    else if (m.capturedView(2)==u"END" && !m.capturedView(5).isEmpty()) reg.taskStates[pair]=m.captured(5);
                }
            }
        }
        return;
    }
    if (startsProtocol && line.startsWith(u"[SVUT_RUN_V1] ")) return;
    // A V1 record is self-contained. Never borrow a legacy header or snapshot.
    if (line.contains(u"[SVUT_ISSUE")) {
        channel.clear();
        inputs.clear();
        const auto bytes=line.toUtf8();
        const auto event=svut::audit::parse_issue({bytes.constData(),size_t(bytes.size())});
        if (!event || line.endsWith(u' ')) {
            invalidIssueLine();
            return;
        }
        const auto& e=*event;
        const auto q=[](const std::string& val){return QString::fromStdString(val);};
        const QString source=q(e.channel)+(e.txn=="-" ? QStringLiteral("  事务缺失") : "  #"+q(e.txn));
        const auto kind=issueType(e.kind);
        const auto message=kind+" ("+q(e.kind)+")  ·  周期 "+(e.cycle=="-" ? QStringLiteral("未采集") : q(e.cycle));
        addMismatch({{source,q(e.field),q(e.expected),q(e.actual),message},line.toString(),number,true,kind});
        failed=true;
        return;
    }
    if (line.startsWith(u"[SVUT_FIELD")) {
        channel.clear();
        inputs.clear();
        return;
    }
    const auto scan=scanLineFast(line);
    if (scan.hasTasksEq && !frozen && reg.requestedPairs.empty() && replayDir.isEmpty() &&
        line.contains(u"回归开始"))
        reg.total=reMatchView(tasks,line).capturedView(1).toInt();
    if (scan.hasSeedEq) {
        auto m=reMatchView(result,line);
        if (m.hasMatch()) {
            if (frozen) return; // Already reconciled by the frozen ledger.
            const auto verdict=m.captured(3);
            const bool pass=verdict=="PASS";
            const bool accepted=reg.accepted(verdict);
            const RunPair pair{m.captured(1),m.captured(2)};
            if (!replayDir.isEmpty()) {
                if (!accepted) failed=true;
                return;
            }
            if (!reg.requestedPairs.empty()) {
                if (!reg.taskStates.contains(pair) || reg.completedPairs.contains(pair)) return;
                reg.completedPairs.insert(pair);
                reg.taskStates[pair]=m.captured(3);
            }
            if (!accepted) failed=true;
            ++reg.completed;
            if (pass) ++reg.passed;
            else if(verdict=="SMOKE_PASS")++reg.smokePassed;
            else if(verdict=="FAIL")++reg.failed;
            else if(verdict=="ERROR")++reg.errored;
            else if(verdict=="TIMEOUT")++reg.timedOut;
            else if(verdict=="UNCHECKED")++reg.unchecked;
            if (!accepted && reg.requested) {
                if (!reg.seen.contains(pair)) {
                    reg.seen.insert(pair);
                    reg.retries.append(pair);
                }
            }
            if (reg.outcomes.size()<rowLimit) reg.outcomes.append({m.captured(1),m.captured(2),m.captured(3)});
            else {
                limited=true;
                if (!accepted && reg.unpassed()<=rowLimit)
                    reg.laterFailures.append({m.captured(1),m.captured(2),m.captured(3)});
            }
            channel.clear();
            inputs.clear();
            return;
        }
    }
    if ((scan.hasFail && line.contains(u"SIMULATION FAIL")) ||
        (scan.hasUnchecked && line.contains(u"BYPASS_SCB UNCHECKED")) ||
        (scan.hasTimeout && (line.contains(u"WATCHDOG TIMEOUT") || line.contains(u"DRAIN TIMEOUT"))))
        failed=true;
    if (scan.hasScbMismatch) {
        auto m=reMatchView(header,line);
        channel=m.hasMatch()?m.captured(1)+"  #"+m.captured(2):QString();
        inputs.clear();
        failed=true;
        return;
    }
    if (scan.hasTriggerSnapshot) {
        const auto snapshot=line.indexOf(u"Trigger Input Snapshot");
        const auto rest=line.mid(snapshot);
        const auto colon=rest.indexOf(u':');
        inputs=colon>=0?rest.mid(colon+1).trimmed().toString():QString();
        return;
    }
    const auto mismatch=scan.hasDiff?reMatchView(diff,line):QRegularExpressionMatch();
    if (mismatch.hasMatch()) failed=true;
    if (!mismatch.hasMatch() && !scan.hasDiagWord) return;
    if (mismatch.hasMatch()) {
        addMismatch({{channel,mismatch.captured(1).trimmed(),mismatch.captured(2).trimmed(),
                      mismatch.captured(3).trimmed(),inputs},line.toString(),number,true});
    } else if (!line.contains(u"回归汇总")) {
        if (issues.size()>=rowLimit) { limited=true; return; }
        auto m=reMatchView(location,line);
        issues.append({{"诊断",m.captured(1),m.captured(2),{},line.trimmed().toString()},line.toString(),number});
    }
}

void RunRecord::syncSummary() {
    if (!ledger.active()) return;
    const auto& summary=ledger.summary();
    auto changed=ledger.takeChangedTasks();
    if (summary.request.kind!=RunKind::Regression && summary.request.kind!=RunKind::Single)
        return; // A replay or tool may show its parent's evidence; never mutate it.
    auto& reg=regression;
    const bool isRegression=summary.request.kind==RunKind::Regression;
    if (isRegression) {
        reg.total=summary.counts.tasks;
        reg.completed=summary.counts.completed;
        reg.passed=summary.counts.passed;
        reg.smokePassed=summary.counts.smokePassed;
        reg.failed=summary.counts.failed;
        reg.errored=summary.counts.errored;
        reg.timedOut=summary.counts.timedOut;
        reg.unchecked=summary.counts.unchecked;
        reg.policy=summary.request.regressionPolicy;
    }
    for (const int i:changed) {
        const auto& result=summary.tasks.at(i);
        const auto& pair=result.pair;
        const auto text=taskStateLabel(result.state);
        if (isRegression) {
            reg.taskStates.insert(pair,text);
            if (isCountedVerdict(result.state)) reg.completedPairs.insert(pair);
            else reg.completedPairs.remove(pair);
            // PASS/SMOKE transport is provisional UNCHECKED while the
            // independent raw audit is pending. Do not crowd actual weak/
            // failing tasks out of the retry list or capped failure rows.
            const bool provisionalPositive=summary.request.requireAudit&&
                result.state==TaskState::Unchecked&&!result.judgment;
            const bool requiredRetry=isRetryableVerdict(result.state)&&!provisionalPositive&&
                !(result.state==TaskState::SmokePassed&&result.judgment&&result.judgment->smoke_pass()&&
                  reg.policy==sim::RegressionPolicy::AllowSmoke);
            if (requiredRetry) {
                if (!reg.seen.contains(pair)) {
                    reg.seen.insert(pair);
                    reg.retries.append(pair);
                }
            } else if (reg.seen.remove(pair)) reg.retries.removeAll(pair);
        }
        if (result.state==TaskState::Queued || result.state==TaskState::Started ||
            (isRegression && (result.state==TaskState::Stopped || result.state==TaskState::Cancelled ||
                              result.state==TaskState::Unknown))) continue;
        const QStringList cells{pair.first,pair.second,text};
        if (const auto row=reg.primaryResultRows.constFind(pair);row!=reg.primaryResultRows.cend())
            reg.outcomes[*row]=cells;
        else if (const auto row=reg.extraResultRows.constFind(pair);row!=reg.extraResultRows.cend())
            reg.laterFailures[*row]=cells;
        else if (reg.outcomes.size()<rowLimit) {
            reg.primaryResultRows.insert(pair,int(reg.outcomes.size()));
            reg.outcomes.append(cells);
        } else {
            limited=true;
            if (!reg.accepted(text) &&
                !(summary.request.requireAudit&&result.state==TaskState::Unchecked&&!result.judgment) &&
                reg.laterFailures.size()<rowLimit) {
                reg.extraResultRows.insert(pair,int(reg.laterFailures.size()));
                reg.laterFailures.append(cells);
            }
        }
        ++reg.outputVersion;
    }
}

void RunRecord::finishSummary(ProcessDisposition disposition, QString reason, qint64 elapsedMs) {
    ledger.finish(disposition,std::move(reason),elapsedMs);
    syncSummary();
}

Diagnostics::Diagnostics(const QString& dir,RunRecord& last,bool styled):root(dir),record(last),styledRun(styled) {
    auto layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(8);
    auto bar=new QHBoxLayout;
    summary=new QLabel;
    summary->setObjectName("module");
    summary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bar->addWidget(summary,1);
    failures=new QCheckBox("仅未通过");
    failures->setObjectName("failures");
    bar->addWidget(failures);
    if (!styledRun) {
        auto history=new QPushButton("运行记录");
        history->setObjectName("runHistory");
        bar->addWidget(history);
        connect(history,&QPushButton::clicked,this,[this]{
            QDialog dialog(this);
            dialog.setWindowTitle("本工程运行记录");
            sizeForScreen(dialog,860,530);
            auto layout=new QVBoxLayout(&dialog);
            layout->addWidget(new QLabel("当前窗口最近 8 次执行的命令及终端摘录。完整仿真日志可在日志目录中查看。"));
            auto records=new QComboBox;
            auto text=terminal("evidence");
            const auto entries=record.history;
            for (const auto& entry:entries) records->addItem(entry.section('\n',0,0));
            records->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            layout->addWidget(records);
            layout->addWidget(text);
            text->setPlaceholderText("还没有结束的运行任务");
            if (!entries.empty()) text->setPlainText(entries.first());
            connect(records,&QComboBox::currentIndexChanged,&dialog,[&](int i){
                text->setPlainText(entries.value(i));
            });
            dialog.exec();
        });
    }
    auto copy=new QPushButton("复制命令");
    copy->setObjectName("copyCommand");
    bar->addWidget(copy);
    layout->addLayout(bar);
    bucketSummary=new QLabel;
    bucketSummary->setObjectName("regressionBuckets");
    bucketSummary->setWordWrap(true);
    bucketSummary->setTextFormat(Qt::PlainText);
    bucketSummary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
    bucketSummary->setAccessibleName("回归判定策略与独立结果分桶");
    bucketSummary->hide();
    if(!styledRun)layout->addWidget(bucketSummary);
    results=grid("results",{"用例","种子","结果","磁盘日志"},{160,90,100});
    results->setMinimumHeight(90);
    results->setItemDelegateForColumn(2,new Verdict(results));
    results->setAccessibleName("本次回归结果，选择任务查看磁盘日志");
    layout->addWidget(results,3);
    auto actions=new QHBoxLayout;
    replayNote=new QLabel("调试日志与波形单独保存");
    replayNote->setObjectName("summary");
    replayNote->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    replayLog=new QPushButton("查看调试日志");
    replayLog->setObjectName("replayLog");
    replayLog->setAutoDefault(false);
    replayLog->setCheckable(true);
    actions->addWidget(replayLog);
    actions->addWidget(replayNote,1);
    connect(replayLog,&QPushButton::clicked,this,&Diagnostics::selectLog);
    debugSelected=new QPushButton("调试选中项");
    debugSelected->setObjectName("debugSelected");
    debugSelected->setToolTip("按原种子和事务数运行选中项 · make all MODE=debug");
    retryFailed=new QPushButton("重跑未通过项");
    retryFailed->setObjectName("retryFailed");
    retryFailed->setToolTip("依次调试非 PASS 的用例与种子组合，自动去重并跳过失效用例");
    for (auto button:{debugSelected,retryFailed}) {
        button->setAutoDefault(false);
        actions->addWidget(button);
    }
    layout->addLayout(actions);
    auto tools=new QHBoxLayout;
    file=new QLabel("运行输出");
    file->setObjectName("summary");
    file->setTextFormat(Qt::PlainText);
    file->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    tools->addWidget(file,1);
    live=new QPushButton("返回终端");
    live->setObjectName("live");
    tools->addWidget(live);
    onlyDiff=new QCheckBox("只看差异");
    onlyDiff->setObjectName("onlyDiff");
    onlyDiff->setToolTip("勾选后仅展示信号比对差异项，隐藏编译警告与其他诊断");
    tools->addWidget(onlyDiff);
    auto extract=new QPushButton("复制诊断");
    tools->addWidget(extract);
    layout->addLayout(tools);
    eventEvidence=new EventEvidencePanel(this);
    eventEvidence->setStateHandler([this]{updatePresentation();});
    layout->addWidget(eventEvidence);
    issues=grid("diagnostics",{"通道 / 事务","字段 / 文件","期望 / 行","实际","输入 / 消息"},{128,132,96,76});
    issues->setItemDelegateForColumn(3,new Verdict(issues));
    issues->setAccessibleName("诊断和比对差异");
    layout->addWidget(issues,2);
    stack=new QStackedWidget;
    console=terminal("console");
    console->setMaximumBlockCount(5000);
    console->setPlaceholderText("执行后在此查看 make 输出");
    evidence=terminal("evidence");
    liveOutput=new QWidget;
    liveOutput->setObjectName("runLiveOutput");
    auto liveLayout=new QVBoxLayout(liveOutput);
    liveLayout->setContentsMargins(0,0,0,0);
    liveLayout->setSpacing(8);
    auto consoleTools=new QHBoxLayout;
    consoleTools->setContentsMargins(0,0,0,0);
    consoleTools->setSpacing(6);
    consoleTools->addStretch();
    followOutput=new QCheckBox("自动滚动");
    followOutput->setObjectName("runAutoScroll");
    followOutput->setChecked(true);
    auto bottom=new QPushButton("到底部");
    bottom->setObjectName("runScrollBottom");
    bottom->setAutoDefault(false);
    auto clear=new QPushButton("清空显示");
    clear->setObjectName("runClearDisplay");
    clear->setAutoDefault(false);
    clear->setToolTip("仅清空实时显示；不删除原始日志或运行记录，也不中断接收");
    consoleTools->addWidget(followOutput);
    consoleTools->addWidget(bottom);
    consoleTools->addWidget(clear);
    liveLayout->addLayout(consoleTools);
    auto* cacheRow=new QWidget(liveOutput);
    cacheRow->setObjectName("cacheReceiptRow");
    auto* cacheLayout=new QHBoxLayout(cacheRow);cacheLayout->setContentsMargins(0,0,0,0);
    cacheReceiptLabel=new QLabel(cacheRow);
    cacheReceiptLabel->setObjectName("cacheReceiptSummary");
    cacheReceiptLabel->setWordWrap(true);cacheReceiptLabel->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
    cacheLayout->addWidget(cacheReceiptLabel,1);
    cacheReceiptCopy=new QPushButton("复制完整缓存差异 JSON",cacheRow);
    cacheReceiptCopy->setObjectName("cacheReceiptCopy");cacheReceiptCopy->setAutoDefault(false);
    cacheLayout->addWidget(cacheReceiptCopy);
    connect(cacheReceiptCopy,&QPushButton::clicked,this,[this]{
        if(!record.cacheReceiptJson.isEmpty())QApplication::clipboard()->setText(record.cacheReceiptJson);
    });
    liveLayout->addWidget(cacheRow);cacheRow->hide();
    liveLayout->addWidget(console,1);
    connect(followOutput,&QCheckBox::toggled,this,[this](bool follow){if (follow) scrollToBottom();});
    connect(bottom,&QPushButton::clicked,this,&Diagnostics::scrollToBottom);
    connect(clear,&QPushButton::clicked,this,&Diagnostics::clearDisplay);
    auto scroll=console->verticalScrollBar();
    connect(scroll,&QScrollBar::actionTriggered,this,[this,scroll]{
        if (scroll->sliderPosition()<scroll->maximum()) followOutput->setChecked(false);
    });
    connect(scroll,&QScrollBar::sliderMoved,this,[this,scroll](int position){
        if (position<scroll->maximum()) followOutput->setChecked(false);
    });
    console->installEventFilter(this);
    console->viewport()->installEventFilter(this);
    stack->addWidget(liveOutput);
    stack->addWidget(evidence);
    layout->addWidget(stack,4);
    if (styledRun) {
        // Move the *same* live widgets into the mock-shaped composition.
        // Existing evidence parsing, selection, and limits remain authoritative.
        for (auto item:{static_cast<QLayout*>(bar),static_cast<QLayout*>(actions),static_cast<QLayout*>(tools)})
            layout->removeItem(item);
        for (auto widget:{static_cast<QWidget*>(results),static_cast<QWidget*>(issues),static_cast<QWidget*>(stack)})
            layout->removeWidget(widget);
        layout->removeWidget(eventEvidence);
        stack->removeWidget(liveOutput);
        stack->removeWidget(evidence);
        liveOutput->setParent(this);
        evidence->setParent(this);
        evidence->hide();
        delete stack;
        stack=nullptr;
        auto makeCard=[](QVBoxLayout*& box){
            auto frame=new QFrame;
            frame->setObjectName("runCard");
            box=new QVBoxLayout(frame);
            box->setContentsMargins(14,14,14,14);
            box->setSpacing(10);
            return frame;
        };
        auto heading=[](QString text){
            auto title=new QLabel(std::move(text));
            title->setObjectName("module");
            return title;
        };
        auto pair=new WorkspaceSplit("runPresentationCanvas");
        pair->setHandleWidth(14);
        regularRun=pair;
        resultsCard=new QWidget;
        resultsCard->setObjectName("runResultsCanvas");
        auto left=new QVBoxLayout(resultsCard);
        left->setContentsMargins(0,0,0,0);
        left->setSpacing(14);
        QVBoxLayout *resultBox=nullptr,*issueBox=nullptr,*liveBox=nullptr;
        auto mainResults=makeCard(resultBox);
        issueCard=makeCard(issueBox);
        terminalCard=makeCard(liveBox);
        liveTerminal=liveBox;
        pair->addWidget(resultsCard);
        pair->addWidget(issueCard);
        pair->addWidget(terminalCard);
        left->addWidget(mainResults,3);
        actions->removeWidget(retryFailed);
        bar->addWidget(retryFailed);
        bar->removeWidget(copy);
        resultBox->addLayout(bar);
        resultBox->addWidget(bucketSummary);
        results->setHeaderLabels({"用例","seed","状态","文件","日志"});
        results->setItemDelegateForColumn(2,nullptr);
        results->setItemDelegate(new RunResultCell(results));
        results->setColumnHidden(3,true); // identity is still the validated log filename
        results->setMinimumHeight(78);
        results->setMaximumHeight(QWIDGETSIZE_MAX);
        results->header()->setStretchLastSection(false);
        TableWidths::attach(results,results->header())->configure("results",{"name","seed","status","path","evidence"},false);
        resultBox->addWidget(results,1);
        issueBox->setContentsMargins(12,10,12,10);
        issueBox->setSpacing(6);
        resultBox->setContentsMargins(12,10,12,10);
        resultBox->setSpacing(6);
        selectionTitle=heading("编译与失败诊断");
        selectionTitle->setAccessibleName("诊断标题");
        selectionTitle->setTextFormat(Qt::PlainText);
        selectionMeta=new QLabel;
        selectionMeta->setObjectName("summary");
        selectionMeta->setAccessibleName("当前诊断的用例和种子");
        selectionMeta->setTextFormat(Qt::PlainText);
        selectionMeta->setWordWrap(false);
        selectionMeta->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        tools->removeWidget(onlyDiff);
        auto issueHead=new QHBoxLayout;
        issueHead->setSpacing(8);
        issueHead->addWidget(selectionTitle);
        issueHead->addWidget(selectionMeta,1);
        issueHead->addWidget(onlyDiff);
        issueBox->addLayout(issueHead);
        issues->setHeaderLabels({"通道 / 事务","信号","期望","实际","输入 / 消息"});
        issues->setMinimumHeight(68);
        issues->setMaximumHeight(QWIDGETSIZE_MAX);
        issues->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        TableWidths::attach(issues,issues->header(),false,true)->configure("diagnostics",{"source","name","expected","actual","message"},false);
        replayNote->setObjectName("runWarning");
        replayNote->setWordWrap(true);
        actions->removeWidget(replayNote);
        connect(results,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem* item,int col){
            if (item && col==4) openSelectedLogFile();
        });
        auto issueScroll=new QScrollArea;
        issueScroll->setObjectName("runIssueScroll");
        issueScroll->setFrameShape(QFrame::NoFrame);
        issueScroll->setWidgetResizable(true);
        issueScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto issueContent=new QWidget;
        auto issueContentLayout=new QVBoxLayout(issueContent);
        issueContentLayout->setContentsMargins(0,0,0,0);
        issueContentLayout->setSpacing(6);
        issueContentLayout->addWidget(eventEvidence);
        issueContentLayout->addWidget(issues,1);
        issueContentLayout->addWidget(replayNote);
        issueContentLayout->addLayout(tools);
        issueScroll->setWidget(issueContent);
        issueBox->addWidget(issueScroll,1);
        issueBox->addLayout(actions);
        resultLinks=new QHBoxLayout;
        issueBox->addLayout(resultLinks);
        // Merge Live Output controls + v4 level filter chips into a single crisp header row
        consoleTools->removeWidget(followOutput);
        consoleTools->removeWidget(bottom);
        consoleTools->removeWidget(clear);
        auto liveHead=new QHBoxLayout;
        liveHead->setSpacing(6);
        liveHead->addWidget(heading("实时输出"));
        auto makeChip=[&](QString label,QString id,int mode,const char* tone){
            auto b=new QPushButton(std::move(label));
            b->setObjectName(std::move(id));
            b->setCheckable(true);
            b->setAutoDefault(false);
            b->setProperty("consoleChip",true);
            if (tone && *tone) b->setProperty("chipTone",QString::fromLatin1(tone));
            connect(b,&QPushButton::clicked,this,[this,mode]{
                consoleFilterMode=mode;
                if (consoleFilterAll) consoleFilterAll->setChecked(mode==0);
                if (consoleFilterErr) consoleFilterErr->setChecked(mode==1);
                if (consoleFilterWarn) consoleFilterWarn->setChecked(mode==2);
                applyConsoleFilter();
            });
            return b;
        };
        consoleFilterAll=makeChip("全部","consoleFilterAll",0,"");
        consoleFilterAll->setChecked(true);
        consoleFilterErr=makeChip("错误","consoleFilterErr",1,"danger");
        consoleFilterWarn=makeChip("警告","consoleFilterWarn",2,"warn");
        consoleSearch=new QLineEdit;
        consoleSearch->setObjectName("consoleSearch");
        consoleSearch->setPlaceholderText("筛选实时输出…");
        consoleSearch->setClearButtonEnabled(true);
        consoleSearch->setMaximumWidth(180);
        auto* searchDebounce=new QTimer(this);
        searchDebounce->setSingleShot(true);
        searchDebounce->setInterval(90);
        connect(searchDebounce,&QTimer::timeout,this,&Diagnostics::applyConsoleFilter);
        connect(consoleSearch,&QLineEdit::textChanged,searchDebounce,[searchDebounce]{ searchDebounce->start(); });
        jumpFirstErr=new QPushButton("定位首错");
        jumpFirstErr->setObjectName("jumpFirstConsoleErr");
        jumpFirstErr->setAutoDefault(false);
        jumpFirstErr->setToolTip("跳转到实时输出中的第一条错误记录");
        connect(jumpFirstErr,&QPushButton::clicked,this,&Diagnostics::jumpToFirstConsoleError);
        liveHead->addWidget(consoleFilterAll);
        liveHead->addWidget(consoleFilterErr);
        liveHead->addWidget(consoleFilterWarn);
        liveHead->addWidget(consoleSearch);
        liveHead->addStretch(1);
        liveHead->addWidget(jumpFirstErr);
        liveHead->addWidget(followOutput);
        liveHead->addWidget(bottom);
        liveHead->addWidget(clear);
        liveHead->addWidget(copy);
        liveTerminal->addLayout(liveHead);
        liveTerminal->addWidget(liveOutput,1);
        liveLayout->setSpacing(0);
        liveOutput->show();
        liveTerminal->setContentsMargins(12,8,12,8);
        liveTerminal->setSpacing(6);
        terminalCard->setProperty("runProcessBox",true);

        processLinks=new QHBoxLayout;
        processLinks->setAlignment(Qt::AlignRight);
        liveTerminal->addLayout(processLinks);
        layout->addWidget(regularRun,1);
        updatePresentation();
    }
    live->hide();
    connect(copy,&QPushButton::clicked,this,[this]{
        if (!record.command.isEmpty()) QApplication::clipboard()->setText(record.command);
    });
    connect(extract,&QPushButton::clicked,this,[this]{
        if (auto item=selected()) QApplication::clipboard()->setText(item->cells.join("\t")+"\n"+item->raw);
    });
    connect(results,&QTreeWidget::currentItemChanged,this,[this]{selectLog();});
    connect(results,&QTreeWidget::itemSelectionChanged,this,&Diagnostics::updateReplay);
    connect(failures,&QCheckBox::toggled,this,[this](bool checked){
        if (auto row=results->currentItem();checked && row && record.regression.accepted(row->text(2))) live->click();
        const auto limit=record.regression.outcomes.size();
        if (!checked && results->indexOfTopLevelItem(results->currentItem())>=limit) live->click();
        for (int i=0;i<results->topLevelItemCount();++i) {
            auto row=results->topLevelItem(i);
            row->setHidden(checked ? record.regression.accepted(row->text(2)) : i>=limit);
        }
    });
    connect(live,&QPushButton::clicked,this,[this]{
        results->setCurrentItem(nullptr);
        selectOutput(true);
        file->setText("运行输出");
        file->setToolTip({});
        live->hide();
        issues->clear();
        displayIssues();
        updatePresentation();
    });
    connect(issues,&QTreeWidget::currentItemChanged,this,[this]{
        const auto item=selected();
        if (!item) return;
        if (!showingLive()) {
            updateReplay();
            evidence->setExtraSelections({});
            if (item->line) locate(evidence,item->line);
            else file->setToolTip(logSource()+"\n"+item->raw);
        } else {
            const auto found=console->document()->find(item->raw,0,QTextDocument::FindCaseSensitively);
            if (!found.isNull()) {
                followOutput->setChecked(false);
                locate(console,found.blockNumber()+1);
            }
            else { file->setText("终端已滚动，原始摘录见提示"); file->setToolTip(item->raw.toHtmlEscaped()); }
        }
    });
    connect(onlyDiff,&QCheckBox::toggled,this,[this](bool checked){
        if (checked && showingLive() && record.mismatchCount==0 && results->topLevelItemCount()>0) {
            for (int i=0;i<results->topLevelItemCount();++i) {
                auto* row=results->topLevelItem(i);
                if (row && !row->isHidden() && !record.regression.accepted(row->text(2))) {
                    results->setCurrentItem(row);
                    return;
                }
            }
        }
        issues->clear();
        displayIssues();
    });
    timer.setSingleShot(true);
    connect(&timer,&QTimer::timeout,this,&Diagnostics::flush);
    if (!record.tail.isEmpty()) {
        const QStringView tailView(record.tail);
        qsizetype pos=0, totalChars=0;
        while (pos<tailView.size()) {
            const auto nl=tailView.indexOf(u'\n',pos);
            const auto ln=nl<0?tailView.mid(pos):tailView.mid(pos,nl-pos);
            if (!ln.startsWith(u"[SVUT_RUN_V1] ")) {
                consoleHistoryLines.emplace_back(ln.toString());
                totalChars+=ln.size()+1;
                if (consoleHistoryLines.size()>5000) {
                    totalChars-=consoleHistoryLines.front().size()+1;
                    consoleHistoryLines.pop_front();
                }
            }
            if (nl<0) break;
            pos=nl+1;
        }
        consoleHistoryEndsWithNewline=record.tail.endsWith(u'\n');
        QString joined;
        joined.reserve(qMax<qsizetype>(0,totalChars));
        for (size_t i=0;i<consoleHistoryLines.size();++i) {
            if (i>0) joined+=u'\n';
            joined+=consoleHistoryLines[i];
        }
        if (consoleHistoryEndsWithNewline && !consoleHistoryLines.empty()) joined+=u'\n';
        console->setPlainText(joined);
    }
    console->moveCursor(QTextCursor::End);
    flush();
}

const Issue* Diagnostics::selected() const {
    auto item=issues->currentItem();
    if (!item) return nullptr;
    const auto& list=showingLive()?record.issues:disk.issues;
    const auto index=issues->indexOfTopLevelItem(item);
    return index>=0 && index<list.size()?&list.at(index):nullptr;
}

void Diagnostics::displayIssues() {
    auto& active=showingLive()?record:disk;
    if (active.issuesCompacted) {
        issues->clear();
        active.issuesCompacted=false;
    }
    const auto& list=active.issues;
    const int existing=issues->topLevelItemCount();
    const bool needHeaderSync=styledRun && (existing!=list.size() || list.empty());
    if (needHeaderSync) {
        const int diffCount=int(std::count_if(list.begin(),list.end(),[](const Issue& item){return item.mismatch;}));
        const bool haveDiff=diffCount>0;
        if (issues->isColumnHidden(1)!=!haveDiff ||
            issues->isColumnHidden(2)!=!haveDiff ||
            issues->isColumnHidden(3)!=!haveDiff) {
            for (int col:{1,2,3}) issues->setColumnHidden(col,!haveDiff);
            issues->header()->setStretchLastSection(true);
            issues->headerItem()->setText(4,haveDiff?"输入 / 消息":"消息");
            if (auto* policy=TableWidths::lookup(issues)) policy->refresh();
        }
        const auto label=list.empty()?QStringLiteral("只看差异"):QString("只看差异 (%1/%2)").arg(diffCount).arg(list.size());
        if (onlyDiff->text()!=label) onlyDiff->setText(label);
        if (!onlyDiff->isVisible()) onlyDiff->setVisible(true);
    }
    if (existing<list.size()) {
        const bool hideNonDiff=onlyDiff->isChecked();
        QList<QTreeWidgetItem*> batch;
        batch.reserve(list.size()-existing);
        for (int i=existing;i<list.size();++i) {
            const auto& issue=list[i];
            auto row=new QTreeWidgetItem(issue.cells);
            row->setData(0,Qt::UserRole,issue.raw);
            for (int col=0;col<issue.cells.size();++col) {
                const auto tip=issue.kind.isEmpty()?issue.cells[col]:issue.cells.join("  ·  ")+"\n"+issue.raw;
                row->setToolTip(col,tip.toHtmlEscaped());
            }
            batch.append(row);
        }
        issues->setUpdatesEnabled(false);
        issues->addTopLevelItems(batch);
        if (hideNonDiff) {
            for (int i=existing;i<list.size();++i)
                if (!list[i].mismatch) batch[i-existing]->setHidden(true);
        }
        issues->setUpdatesEnabled(true);
    }
    if (active.eventCount && !issues->currentItem()) {
        const auto* first=preferredIssue(active);
        if (first) issues->setCurrentItem(issues->topLevelItem(int(first-list.constData())));
    }
    const bool showList=!list.empty();
    if (issues->isVisible()!=showList) issues->setVisible(showList);
}

bool Diagnostics::showingLive() const {
    return liveSelected;
}

void Diagnostics::selectOutput(bool liveMode) {
    liveSelected=liveMode;
    if (stack) stack->setCurrentWidget(liveMode?liveOutput:evidence);
}

void Diagnostics::scrollToBottom() {
    auto scroll=console->verticalScrollBar();
    scroll->setValue(scroll->maximum());
}

void Diagnostics::clearDisplay() {
    // Deliberately leave the decoder (owned by the process), partial parser
    // line, raw tail, ledger, and scheduled presentation updates untouched.
    pending.clear();
    consoleHistoryLines.clear();
    consoleHistoryEndsWithNewline=true;
    clipped=displayLimited=false;
    console->setExtraSelections({});
    console->clear();
}

bool Diagnostics::eventFilter(QObject* target,QEvent* event) {
    if (target==console || (console && target==console->viewport())) {
        if (event->type()==QEvent::Wheel) {
            const auto wheel=static_cast<QWheelEvent*>(event);
            if (wheel->angleDelta().y()>0 || wheel->pixelDelta().y()>0) followOutput->setChecked(false);
        } else if (event->type()==QEvent::KeyPress) {
            const auto key=static_cast<QKeyEvent*>(event);
            if (key->key()==Qt::Key_Up || key->key()==Qt::Key_PageUp ||
                (key->key()==Qt::Key_Home && key->modifiers().testFlag(Qt::ControlModifier)))
                followOutput->setChecked(false);
        }
    }
    return QWidget::eventFilter(target,event);
}

void Diagnostics::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    updatePresentation();
}

bool Diagnostics::hasSelection() const {
    auto row=results->currentItem();
    return row && !row->isHidden() && row->isSelected();
}

void Diagnostics::allowReplay(bool enabled) {
    idle=enabled;
    updateReplay();
}

void Diagnostics::setRunPresentation(bool queue) {
    if (!styledRun) return;
    queueView=queue;
    updatePresentation();
}

void Diagnostics::mountRunLinks(QBoxLayout* links) {
    if (!styledRun) return;
    runLinks=new QWidget(this);
    runLinks->setObjectName("runLinks");
    runLinks->setLayout(links);
    updatePresentation();
}

QWidget* Diagnostics::takeTerminalCard() {
    if (!styledRun || !terminalCard) return nullptr;
    externalTerminal=true;
    terminalCard->setObjectName("runConsoleCard");
    updatePresentation();
    return terminalCard;
}

void Diagnostics::updatePresentation() {
    if (!styledRun || !regularRun) return;
    const bool liveView=showingLive();
    evidence->setVisible(false);
    if (runLinks) {
        const auto linkArea=liveView?processLinks:resultLinks;
        if (linkArea->indexOf(runLinks)<0) {
            for (auto row:{processLinks,resultLinks}) row->removeWidget(runLinks);
            linkArea->addWidget(runLinks,linkArea==processLinks?0:1);
        }
        for (auto b:runLinks->findChildren<QPushButton*>()) {
            const auto id=b->objectName();
            b->setVisible(liveView?(!queueView || id=="folder"):true);
        }
    }
    setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
    const bool haveResults=results->topLevelItemCount()>0 && (!queueView || hasSelection());
    const auto eventState=eventEvidence?eventEvidence->property("eventState").toString():QString();
    // A successfully completed single simulation may contain V2 ACCEPT /
    // COMPLETE evidence with zero diagnostic issues. Do not hide that
    // timeline just because the older issue card has no failures.
    const bool timelineEvidence=eventState=="ready"||eventState=="incomplete"||eventState=="loading";
    const bool diagnosticIssues=!record.issues.empty()||!record.issueProblem.isEmpty();
    regularRun->setVisible(true);
    if (externalTerminal) {
        terminalCard->setVisible(true);
        resultsCard->setVisible(true);
        const bool liveIssues=liveView && (diagnosticIssues||timelineEvidence) && !queueView;
        issueCard->setVisible(!queueView || !liveView || liveIssues);
        issues->setMaximumHeight(QWIDGETSIZE_MAX);
        file->setVisible(!liveView && !file->text().isEmpty());
        if (liveIssues) {
            selectionTitle->setText(!diagnosticIssues&&timelineEvidence?"事务事件证据":"编译与失败诊断");
            selectionMeta->setText(record.testcase.isEmpty()?QString():record.testcase+"    /    seed "+record.seed);
            selectionMeta->setVisible(!record.testcase.isEmpty());
        } else if (liveView) {
            selectionTitle->setText("编译与失败诊断");
            selectionMeta->setText(results->topLevelItemCount()>0?"点击左侧结果查看诊断":"运行后在此查看诊断");
            selectionMeta->setVisible(true);
        }
    } else {
        terminalCard->setVisible(liveView);
        resultsCard->setVisible(haveResults);
        // A real live diagnostic remains available; avoid empty cards for tools,
        // before the first result, and while reading the original evidence.
        const bool liveIssues=liveView && (diagnosticIssues||timelineEvidence) && !queueView && !haveResults;
        issueCard->setVisible(!liveView || liveIssues);
        issues->setMaximumHeight(QWIDGETSIZE_MAX);
        file->setVisible(!liveView && !file->text().isEmpty());
        if (liveIssues) {
            selectionTitle->setText(!diagnosticIssues&&timelineEvidence?"事务事件证据":"编译与失败诊断");
            selectionMeta->setText(record.testcase.isEmpty()?QString():record.testcase+"    /    seed "+record.seed);
            selectionMeta->setVisible(!record.testcase.isEmpty());
        }
    }
    if (auto* split=dynamic_cast<WorkspaceSplit*>(regularRun)) {
        const bool narrow=width()<640;
        split->configure("run/results-diagnostics",narrow?Qt::Vertical:Qt::Horizontal,narrow,4600);
    }
}

void Diagnostics::updateReplay() {
    const auto& reg=record.regression;
    const bool visible=reg.requested && !reg.outcomes.isEmpty();
    const bool canCompare=visible && hasSelection() && reg.debugDirs.contains({testcase(),seed()});
    replayLog->setVisible(canCompare);
    replayLog->setEnabled(idle);
    auto row=results->currentItem();
    const bool failedRow=hasSelection() && !reg.accepted(row->text(2));
    const auto note=evidenceNote();
    if (failedRow || showingLive()) replayNote->setText(note);
    else replayNote->setText(canCompare ? QString() : QString("调试日志与波形单独保存"));
    replayNote->setVisible((visible || failedRow || showingLive()) && !replayNote->text().isEmpty());
    if (styledRun) {
        const bool rowSelected=hasSelection();
        const bool failed=rowSelected&&!reg.accepted(row->text(2))&&row->text(2)!="SMOKE_PASS"&&row->text(2)!="UNCHECKED";
        auto headline=QString("选择回归结果");
        if (rowSelected) {
            if(row->text(2)=="SMOKE_PASS")headline=reg.accepted(row->text(2))?
                "冒烟通过 · 本次允许，非正式":"冒烟通过 · 严格策略未放行";
            else if(row->text(2)=="UNCHECKED")headline="未检查 · 不作为通过";
            else if(failed)headline="失败 · 用例诊断";
            else {
                // A console PASS can arrive before the per-task audit.
                // Only the judgment for this exact run and pair can confirm it.
                const auto& summary=record.ledger.summary();
                const RunPair pair{testcase(),seed()};
                bool verified=false;
                if(record.ledger.active()&&summary.request.runId==reg.runId)
                    for(const auto& task:summary.tasks)if(task.pair==pair){
                        verified=task.state==TaskState::Passed&&task.judgment&&task.judgment->formal_pass();
                        break;
                    }
                headline=verified?"正式通过":"日志标记 PASS · 待核验";
            }
        }
        if (failed) {
            const auto* issue=this->selected();
            if (!issue) issue=preferredIssue(disk);
            if (issue && issue->mismatch) {
                const auto type=issue->kind.isEmpty()?QStringLiteral("不匹配"):issue->kind;
                headline="× 失败 · "+issue->cells[1]+" "+type;
            }
        }
        selectionTitle->setText(headline);
        selectionMeta->setText(rowSelected?testcase()+"    /    seed "+seed():QString());
        selectionMeta->setVisible(rowSelected);
        replayNote->setVisible((failed || showingLive()) && !replayNote->text().isEmpty());
        updatePresentation();
    }
    debugSelected->setVisible(visible);
    retryFailed->setVisible(visible);
    debugSelected->setEnabled(visible && idle && hasSelection());
    retryFailed->setEnabled(visible && idle && !reg.retries.empty());
}

QString Diagnostics::testcase() const {
    return results->currentItem()?results->currentItem()->text(0):record.testcase;
}
QString Diagnostics::seed() const {
    return results->currentItem()?results->currentItem()->text(1):record.seed;
}

void Diagnostics::rememberSelection() {
    auto& reg=record.regression;
    reg.selectedRow=hasSelection()?results->indexOfTopLevelItem(results->currentItem()):-1;
    reg.selectedIssue=selected()?selected()->raw:QString();
    reg.debugLog=replayLog->isChecked();
    reg.selectedSource=logSource();
    reg.selectedIndex=issues->indexOfTopLevelItem(issues->currentItem());
}

void Diagnostics::restoreSelection(bool failuresOnly) {
    const auto& reg=record.regression;
    failures->setChecked(failuresOnly || reg.selectedRow>=reg.outcomes.size());
    auto row=results->topLevelItem(reg.selectedRow);
    const bool restore=row && !row->isHidden();
    if (!restore && !failuresOnly) return;
    if (!restore) {
        for (int i=0;i<results->topLevelItemCount();++i) {
            row=results->topLevelItem(i);
            if (!row->isHidden()) break;
        }
    }
    if (!row || row->isHidden()) return;
    results->setCurrentItem(row);
    results->scrollToItem(row);
    if (!restore) return;
    if (reg.debugLog && reg.debugDirs.contains({testcase(),seed()})) selectLog(true);
    const int i=reg.selectedIndex;
    if (reg.selectedSource==logSource() && i>=0 && i<disk.issues.size() &&
        disk.issues[i].raw==reg.selectedIssue)
        issues->setCurrentItem(issues->topLevelItem(i));
}

QString Diagnostics::evidenceNote() const {
    const auto& active=showingLive()?record:disk;
    QStringList notes;
    if (!active.issueProblem.isEmpty()) notes<<active.issueProblem;
    if (active.eventCount>1) notes<<"多条首错记录可能冲突，按行独立显示";
    if (active.limited && !showingLive()) notes<<"诊断超限，部分内容未解析";
    if (!showingLive() && active.issues.empty() && notes.isEmpty()) notes<<"未提取到结构化诊断";
    return notes.join("  ·  ");
}

QString Diagnostics::failureContext() const {
    const auto row=results->currentItem();
    const bool liveView=showingLive();
    if (!liveView && (!hasSelection() || row->text(2)=="PASS"||row->text(2)=="SMOKE_PASS")) return {};
    const auto& active=liveView?record:disk;
    const auto* item=selected();
    if (liveView && (!item || item->kind.isEmpty())) return {};
    QStringList parts;
    if (!liveView) parts<<row->text(2);
    // Parallel terminal output has no trustworthy per-event seed.
    if (!liveView || !record.regression.requested || !record.replayDir.isEmpty()) {
        if (!testcase().isEmpty()) parts<<testcase();
        if (!seed().isEmpty()) parts<<"SEED="+seed();
    }
    if (!liveView) {
        parts<<(replayLog->isChecked()?"调试日志 ":"原始日志 ")+logSource();
        if (row->text(2)=="证据冲突" && !record.ledger.summary().reason.isEmpty())
            parts<<record.ledger.summary().reason;
    }
    const Issue* diff=item && item->mismatch?item:nullptr;
    // Retain the legacy single-diff context for old source diagnostics only.
    if (!diff && active.mismatchCount==1 && !active.eventCount && active.issueProblem.isEmpty())
        diff=preferredIssue(active);
    if (diff) {
        const auto& c=diff->cells;
        if (!c[0].isEmpty()) parts<<"通道 / 事务 "+c[0];
        parts<<c[1]+"  期望 "+c[2]+"  实际 "+c[3];
        if (!c[4].isEmpty()) parts<<c[4];
        if (!diff->kind.isEmpty()) parts<<diff->raw;
    }
    if (item && !item->mismatch) parts<<item->raw.trimmed();
    if (!item && active.mismatchCount>1) parts<<"请选择对应的诊断行";
    if (active.issues.empty()) parts<<"诊断未采集";
    if (const auto note=evidenceNote(); !note.isEmpty()) parts<<note;
    if (!liveView && diff && !diff->kind.isEmpty()) {
        const auto source=logSource();
        const auto prefix=source.left(source.lastIndexOf('/')+1);
        const auto rel="wave/"+prefix+"wave_"+testcase()+"_"+seed()+".usdb";
        const QFileInfo wave(root+"/sim/"+rel);
        if (wave.isSymLink() || !(wave.isDir() || (wave.isFile() && wave.size()>0)))
            parts<<"同次运行波形未找到";
        else parts<<"波形路径（未核验） "+rel;
    }
    return parts.join("   ·   ");
}

QString Diagnostics::logSource() const {
    const auto row=results->currentItem();
    if (!row && (record.testcase.isEmpty() || record.seed.isEmpty())) return {};
    QString dir=record.evidenceDir;
    if (row && replayLog->isChecked()) {
        dir=record.regression.debugDirs.value({testcase(),seed()});
        if (dir.isEmpty()) return {};
    } else if (!row && !record.replayDir.isEmpty()) dir=record.replayDir;
    const auto name=row?row->text(3):"sim_"+record.testcase+"_"+record.seed+".log";
    return dir.isEmpty()?name:dir+"/"+name;
}

QString Diagnostics::selectedLogPath() const {
    const auto rel=logSource();
    if (rel.isEmpty()) return {};
    const auto base=QFileInfo(root).canonicalFilePath();
    if (base.isEmpty()) return {};
    const auto path=base+"/sim/log/"+rel;
    const QFileInfo info(path);
    if (!info.isFile() || info.canonicalFilePath()!=path) return {};
    return path;
}

void Diagnostics::openSelectedLogFile() {
    const auto path=selectedLogPath();
    if (path.isEmpty()) {
        const auto logDir=root+"/sim/log";
        if (QFileInfo(logDir).isDir()) QDesktopServices::openUrl(QUrl::fromLocalFile(logDir));
        else QMessageBox::information(this,"暂无日志文件","当前没有可打开的仿真日志文件，请先运行仿真。");
        return;
    }
    QFile fileObj(path);
    if (!fileObj.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this,"无法打开日志文件",path);
        return;
    }
    const qint64 sz=fileObj.size();
    const bool clippedLog=sz>tailLimit;
    if (clippedLog) fileObj.seek(sz-tailLimit);
    QByteArray raw=fileObj.read(tailLimit);
    if (clippedLog) raw.remove(0,raw.indexOf('\n')+1);
    const QString fullText=QString::fromUtf8(raw).replace("\r\n","\n").replace('\r','\n');
    const QStringList allLines=fullText.split('\n');

    QDialog dialog(this);
    dialog.setObjectName("logFileDialog");
    dialog.setWindowTitle(QDir::toNativeSeparators(path));
    sizeForScreen(dialog,920,640);
    auto layout=new QVBoxLayout(&dialog);
    layout->setSpacing(8);
    auto head=new QHBoxLayout;
    head->setSpacing(6);
    auto title=new QLabel(QDir(root).relativeFilePath(path));
    title->setObjectName("module");
    title->setTextFormat(Qt::PlainText);
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    head->addWidget(title,1);
    auto filterAll=new QPushButton(QString("全部 (%1)").arg(allLines.size()));
    filterAll->setObjectName("logFilterAll");
    auto filterErr=new QPushButton("错误");
    filterErr->setObjectName("logFilterErr");
    auto filterWarn=new QPushButton("警告");
    filterWarn->setObjectName("logFilterWarn");
    for (auto b:{filterAll,filterErr,filterWarn}) {
        b->setCheckable(true);
        b->setAutoDefault(false);
        b->setProperty("consoleChip",true);
    }
    filterAll->setChecked(true);
    filterErr->setProperty("chipTone","danger");
    filterWarn->setProperty("chipTone","warn");
    auto search=new QLineEdit;
    search->setObjectName("logSearch");
    search->setPlaceholderText("在日志中搜索关键词…");
    search->setClearButtonEnabled(true);
    search->setMaximumWidth(220);
    auto matchCount=new QLabel;
    matchCount->setObjectName("logSearchCount");
    matchCount->setTextFormat(Qt::PlainText);
    matchCount->hide();
    auto prevBtn=new QPushButton("上一个");
    prevBtn->setObjectName("logSearchPrev");
    prevBtn->setAutoDefault(false);
    prevBtn->setToolTip("上一个匹配项 (Shift+Enter)");
    prevBtn->setEnabled(false);
    auto nextBtn=new QPushButton("下一个");
    nextBtn->setObjectName("logSearchNext");
    nextBtn->setAutoDefault(false);
    nextBtn->setToolTip("下一个匹配项 (Enter)");
    nextBtn->setEnabled(false);
    head->addWidget(filterAll);
    head->addWidget(filterErr);
    head->addWidget(filterWarn);
    head->addWidget(search);
    head->addWidget(matchCount);
    head->addWidget(prevBtn);
    head->addWidget(nextBtn);
    layout->addLayout(head);

    auto view=terminal("logFileView");
    view->setPlainText(fullText);
    layout->addWidget(view,1);

    // Auto-locate first failure/error line on open
    const auto* current=selected();
    int firstErrLine=current && !showingLive() && current->line>0 &&
        allLines.value(current->line-1)==current->raw ? current->line : 0;
    for (int i=0;!firstErrLine && i<allLines.size();++i) {
        if (consoleLineMatches(allLines[i],1,QStringView())) { firstErrLine=i+1; break; }
    }

    int mode=0;
    bool hasLinePrefix=false;
    QList<QPair<int,int>> matches;
    int currentMatch=-1;

    auto renderMatches=[&](bool jumpToCurrent){
        if (matches.isEmpty() || currentMatch<0 || currentMatch>=matches.size()) {
            view->setExtraSelections({});
            prevBtn->setEnabled(false);
            nextBtn->setEnabled(false);
            return;
        }
        matchCount->setText(QString("%1 / %2").arg(currentMatch+1).arg(matches.size()));
        matchCount->show();
        prevBtn->setEnabled(true);
        nextBtn->setEnabled(true);
        const bool dark=view->palette().color(QPalette::Base).lightness()<128;
        QTextCharFormat normalFmt;
        normalFmt.setBackground(QColor(dark?"#5A4A1F":"#FEF08A"));
        normalFmt.setForeground(QColor(dark?"#FEF3C7":"#1E293B"));
        QTextCharFormat activeFmt;
        activeFmt.setBackground(QColor(dark?"#D97706":"#F59E0B"));
        activeFmt.setForeground(QColor(dark?"#FFFFFF":"#0F172A"));
        auto* doc=view->document();
        constexpr int maxPainted=1000;
        int startIdx=0, endIdx=int(matches.size());
        if (endIdx>maxPainted) {
            startIdx=qMax(0,currentMatch-maxPainted/2);
            endIdx=qMin(int(matches.size()),startIdx+maxPainted);
            startIdx=qMax(0,endIdx-maxPainted);
        }
        QList<QTextEdit::ExtraSelection> sels;
        sels.reserve(endIdx-startIdx);
        for (int i=startIdx;i<endIdx;++i) {
            const auto& m=matches[i];
            QTextEdit::ExtraSelection s;
            QTextCursor c(doc);
            c.setPosition(m.first);
            c.setPosition(m.first+m.second,QTextCursor::KeepAnchor);
            s.cursor=c;
            s.format=(i==currentMatch)?activeFmt:normalFmt;
            sels.append(s);
        }
        view->setExtraSelections(sels);
        if (jumpToCurrent) {
            const auto& active=matches[currentMatch];
            QTextCursor cursor(doc);
            cursor.setPosition(active.first+active.second);
            view->setTextCursor(cursor);
            view->ensureCursorVisible();
            cursor.setPosition(active.first);
            view->setTextCursor(cursor);
            view->centerCursor();
            view->ensureCursorVisible();
        }
    };

    auto updateSearch=[&](bool jumpToFirst){
        matches.clear();
        currentMatch=-1;
        const QString needle=search->text().trimmed();
        if (needle.isEmpty()) {
            view->setExtraSelections({});
            matchCount->clear();
            matchCount->hide();
            prevBtn->setEnabled(false);
            nextBtn->setEnabled(false);
            return;
        }
        auto* doc=view->document();
        for (auto block=doc->begin();block.isValid();block=block.next()) {
            const QString text=block.text();
            int from=0;
            if (hasLinePrefix) {
                const int colon=text.indexOf(QLatin1String(": "));
                if (colon>=0) from=colon+2;
            }
            while (true) {
                const int hit=text.indexOf(needle,from,Qt::CaseInsensitive);
                if (hit<0) break;
                matches.append({block.position()+hit,int(needle.size())});
                from=hit+int(needle.size());
            }
        }
        if (matches.isEmpty()) {
            view->setExtraSelections({});
            matchCount->setText("0 / 0");
            matchCount->show();
            prevBtn->setEnabled(false);
            nextBtn->setEnabled(false);
            return;
        }
        currentMatch=0;
        renderMatches(jumpToFirst);
    };

    auto stepMatch=[&](int delta){
        if (matches.isEmpty()) return;
        currentMatch=(currentMatch+delta+int(matches.size()))%int(matches.size());
        renderMatches(true);
    };

    auto applyMode=[&]{
        view->setExtraSelections({});
        if (mode==0) {
            hasLinePrefix=false;
            view->setPlainText(fullText);
        } else {
            QStringList matched;
            for (int i=0;i<allLines.size();++i) {
                const auto& ln=allLines[i];
                if (!consoleLineMatches(ln,mode,QStringView())) continue;
                matched.append(QString("%1: %2").arg(i+1,4).arg(ln));
            }
            hasLinePrefix=!matched.isEmpty();
            view->setPlainText(matched.isEmpty()?QString("（日志中无匹配内容）"):matched.join('\n'));
        }
        updateSearch(true);
    };
    auto setMode=[&](int m){
        mode=m;
        filterAll->setChecked(m==0);
        filterErr->setChecked(m==1);
        filterWarn->setChecked(m==2);
        applyMode();
    };
    connect(filterAll,&QPushButton::clicked,&dialog,[&]{ setMode(0); });
    connect(filterErr,&QPushButton::clicked,&dialog,[&]{ setMode(1); });
    connect(filterWarn,&QPushButton::clicked,&dialog,[&]{ setMode(2); });
    connect(search,&QLineEdit::textChanged,&dialog,[&]{ updateSearch(true); });
    connect(search,&QLineEdit::returnPressed,&dialog,[&]{
        stepMatch(QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)?-1:1);
    });
    connect(prevBtn,&QPushButton::clicked,&dialog,[&]{ stepMatch(-1); });
    connect(nextBtn,&QPushButton::clicked,&dialog,[&]{ stepMatch(1); });

    if (firstErrLine>0) QTimer::singleShot(0,&dialog,[&]{
        if (mode==0 && search->text().trimmed().isEmpty()) locate(view,firstErrLine);
    });

    auto foot=new QHBoxLayout;
    auto copyPath=new QPushButton("复制路径");
    auto openDir=new QPushButton("打开所在目录");
    auto openExt=new QPushButton("外部程序打开");
    auto closeBtn=new QPushButton("关闭");
    for (auto b:{copyPath,openDir,openExt,closeBtn}) b->setAutoDefault(false);
    connect(copyPath,&QPushButton::clicked,&dialog,[path]{ QApplication::clipboard()->setText(QDir::toNativeSeparators(path)); });
    connect(openDir,&QPushButton::clicked,&dialog,[path]{ QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath())); });
    connect(openExt,&QPushButton::clicked,&dialog,[path]{ QDesktopServices::openUrl(QUrl::fromLocalFile(path)); });
    connect(closeBtn,&QPushButton::clicked,&dialog,&QDialog::accept);
    foot->addWidget(copyPath);
    foot->addWidget(openDir);
    foot->addWidget(openExt);
    foot->addStretch(1);
    foot->addWidget(closeBtn);
    layout->addLayout(foot);
    dialog.exec();
}

void Diagnostics::applyConsoleFilter() {
    if (!console) return;
    const QString needle=consoleSearch?consoleSearch->text().trimmed():QString{};
    QString out;
    out.reserve(qMin<qsizetype>(tailLimit,qsizetype(consoleHistoryLines.size())*48));
    bool first=true;
    for (const auto& ln:consoleHistoryLines) {
        if ((consoleFilterMode!=0 || !needle.isEmpty()) &&
            !consoleLineMatches(ln,consoleFilterMode,needle)) continue;
        if (!first) out+=u'\n';
        first=false;
        out+=ln;
    }
    console->setExtraSelections({});
    console->setPlainText(out);
    if (followOutput && followOutput->isChecked()) scrollToBottom();
}

void Diagnostics::jumpToFirstConsoleError() {
    if (!console) return;
    if (consoleFilterMode!=0 || (consoleSearch && !consoleSearch->text().isEmpty())) {
        if (followOutput) followOutput->setChecked(false);
        consoleFilterMode=0;
        if (consoleFilterAll) consoleFilterAll->setChecked(true);
        if (consoleFilterErr) consoleFilterErr->setChecked(false);
        if (consoleFilterWarn) consoleFilterWarn->setChecked(false);
        if (consoleSearch) {
            const QSignalBlocker block(consoleSearch);
            consoleSearch->clear();
        }
        applyConsoleFilter();
    }
    const auto doc=console->document();
    for (int i=0;i<doc->blockCount();++i) {
        const QString text=doc->findBlockByNumber(i).text();
        if (consoleLineMatches(text,1,QStringView())) {
            if (followOutput) followOutput->setChecked(false);
            locate(console,i+1);
            return;
        }
    }
    console->setExtraSelections({});
}

void Diagnostics::loadSelectedEventEvidence() {
    if (!eventEvidence) return;
    auto row=results->currentItem();
    if (!row && record.regression.requested && record.replayDir.isEmpty()) {
        eventEvidence->reset();
        return;
    }
    const RunPair pair=row?RunPair{testcase(),seed()}:RunPair{record.testcase,record.seed};
    const auto run=row?(replayLog->isChecked()?record.regression.debugRunIds.value(pair):record.regression.runId):record.runId;
    if (pair.first.isEmpty() || pair.second.isEmpty() || run.isEmpty()) {
        eventEvidence->reset();
        return;
    }
    const auto rel=logSource(),task=pair.first+"_"+pair.second;
    const auto log=selectedLogPath();
    const auto digest=record.logDigests.value(rel);
    const auto provenance=trust::valid_run(record.trustIdentity,run.toStdString())?
        record.trustIdentity:record.trustByRun.value(run);
    eventEvidence->load(log,run,task,digest);
    eventEvidence->setDecodeContext(root,provenance,run);
    const auto directory=rel.section('/',0,0);
    // Accept only exact same isolated log filename/seed and original digest.
    const bool scoped=!log.isEmpty()&&rel==directory+"/sim_"+pair.first+"_"+pair.second+".log";
    const auto vcdKey=scoped?scopedVcdRelative(directory,pair):QString{};
    eventEvidence->setWaveSource(waveContext(root,provenance,run,task,
        vcdKey.isEmpty()?QString{}:scopedVcdPath(root,directory,pair),record.fullVcdDigests.value(vcdKey),digest));
    eventEvidence->setWaveJumpSource(waveJumpContext(root,provenance,run,task,scoped?directory:QString{},
        vcdKey.isEmpty()?QString{}:scopedVcdPath(root,directory,pair),record.fullVcdDigests.value(vcdKey),
        digest,scoped?record.waveJumpSources.value(rel):nlohmann::json{}));
}
void Diagnostics::indexCompletedRun() { loadSelectedEventEvidence(); }

void Diagnostics::selectLog(bool debug) {
    if (eventEvidence) eventEvidence->reset();
    replayLog->setChecked(debug);
    replayLog->setText(debug ? "查看原始日志" : "查看调试日志");
    auto row=results->currentItem();
    issues->clear();
    disk={};
    evidence->setExtraSelections({});
    evidence->clear();
    if (!row) {
        file->clear();
        file->setToolTip({});
        selectOutput(true);
        updateReplay();
        return;
    }
    live->show();
    selectOutput(false);
    const auto path=logSource();
    loadSelectedEventEvidence();
    file->setText(debug ? ("调试  /  "+row->text(3)) : QString());
    file->setToolTip(path);
    // A PASS selection cannot inherit another result's evidence. Its raw log
    // remains accessible via the explicit log viewer.
    if (row->text(2)=="PASS" && !debug) {
        displayIssues();
        updateReplay();
        return;
    }
    auto unavailable=[&](const QString& reason) {
        disk.issueProblem=reason;
        evidence->setPlainText(reason);
        displayIssues();
        updateReplay();
    };
    QFile log(selectedLogPath());
    if (log.fileName().isEmpty() || !log.open(QIODevice::ReadOnly))
        return unavailable("未找到可读取的工程日志。对应日志缺失、路径越界或不可读。");
    const auto size=log.size();
    if (record.logDigests.contains(path)) {
        if (size>8*1024*1024) {
            // The synchronous legacy view must not allocate/hash a large file.
            // The shared V2 worker checks the full hash and retains first error.
            disk.issueProblem="日志较大，原始指纹由后台事件索引核验；末尾文本仅供查看";
            if (log.seek(qMax<qint64>(0,size-tailLimit))) {
                auto bytes=log.read(tailLimit);
                if (size>tailLimit) {
                    auto newline=bytes.indexOf('\n');
                    bytes.remove(0,newline<0?bytes.size():newline+1);
                }
                evidence->setPlainText(disk.issueProblem+"\n"+QString::fromUtf8(bytes));
            }
            displayIssues();
            updateReplay();
            return;
        }
        QCryptographicHash digest(QCryptographicHash::Sha256);
        if (!digest.addData(&log) || !log.seek(0))
            return unavailable("日志指纹冲突，内容已变化或无法核验");
        if (digest.result()!=record.logDigests.value(path)) {
            // Keep the current disk text readable without attributing it to this run.
            unavailable("日志指纹冲突，当前磁盘内容仅供查看，不作原始证据");
            if (size<=tailLimit || log.seek(size-tailLimit))
                evidence->setPlainText(disk.issueProblem+"\n"+QString::fromUtf8(log.read(tailLimit)));
            return;
        }
    }
    const bool tail=size>tailLimit;
    const qint64 tailStart=tail?size-tailLimit:0;
    bool skipFragment=false;
    if (tail) {
        file->setText(debug ? ("调试  /  末尾 512 KiB  /  "+row->text(3)) : QString("末尾 512 KiB"));
        // Consume complete prefix lines. A chunk of an overlong line must
        // never become a stand-alone event, including across the tail cut.
        if (tailStart<=64*1024*1024) {
            bool continuation=false;
            while (log.pos()<tailStart && !log.atEnd()) {
                const auto bytes=log.readLine(lineLimit+2);
                if (bytes.isEmpty()) break;
                const bool more=!bytes.endsWith('\n') && !log.atEnd();
                if (continuation || more) {
                    disk.limited=true;
                    disk.channel.clear();
                    disk.inputs.clear();
                } else {
                    auto text=QString::fromUtf8(bytes);
                    if (text.endsWith('\n')) text.chop(1);
                    if (text.size()<=lineLimit) disk.parse(text);
                    else disk.limited=true;
                }
                continuation=more;
            }
            skipFragment=log.pos()!=tailStart || continuation;
        } else {
            disk.limited=true;
            skipFragment=true;
        }
        if (!log.seek(tailStart)) return unavailable("无法定位日志末尾");
    }
    QByteArray bytes=log.read(tailLimit);
    if (log.error()!=QFileDevice::NoError) return unavailable("日志读取失败");
    if (skipFragment) {
        const qsizetype nl=bytes.indexOf('\n');
        bytes.remove(0,nl<0?bytes.size():nl+1);
    }
    const auto text=QString::fromUtf8(bytes).replace("\r\n","\n").replace('\r','\n');
    evidence->setPlainText(text);
    int n=0;
    for (const auto& line:QStringTokenizer{text,u'\n'}) {
        ++n;
        if (line.size()<=lineLimit) disk.parse(line,n);
        else {
            disk.limited=true;
            disk.channel.clear();
            disk.inputs.clear();
        }
    }
    displayIssues();
    if (!issues->currentItem()) {
        if (const auto* first=preferredIssue(disk))
            issues->setCurrentItem(issues->topLevelItem(int(first-disk.issues.constData())));
    }
    updateReplay();
}

void Diagnostics::showCacheReceipt() {
    if(!cacheReceiptLabel||!cacheReceiptCopy)return;
    cacheReceiptLabel->setText(record.cacheReceiptSummary);
    cacheReceiptLabel->setTextFormat(Qt::PlainText);
    cacheReceiptCopy->setEnabled(!record.cacheReceiptJson.isEmpty());
    cacheReceiptLabel->parentWidget()->setVisible(!record.cacheReceiptSummary.isEmpty());
}
void Diagnostics::begin() {
    showCacheReceipt();
    if (eventEvidence) eventEvidence->reset();
    timer.stop();
    pending.clear();
    partial.clear();
    consoleHistoryLines.clear();
    consoleHistoryEndsWithNewline=true;
    consoleFilterMode=0;
    if (consoleFilterAll) consoleFilterAll->setChecked(true);
    if (consoleFilterErr) consoleFilterErr->setChecked(false);
    if (consoleFilterWarn) consoleFilterWarn->setChecked(false);
    if (consoleSearch) {
        const QSignalBlocker block(consoleSearch);
        consoleSearch->clear();
    }
    clipped=displayLimited=droppedLine=false;
    renderedResultsVersion=0;
    rawTail="$ "+record.command+"\n";
    if (record.replayDir.isEmpty()) results->clear();
    issues->clear();
    onlyDiff->setChecked(false);
    if (record.replayDir.isEmpty()) failures->setChecked(false);
    console->setExtraSelections({});
    console->clear();
    live->click();
    pending=rawTail;
    flush();
    displayIssues();
    updateReplay();
}

void Diagnostics::feed(QString text) {
    if (text.isEmpty()) return;
    // Keep a bounded original tail independent of what Qt has drawn.
    // Let it grow in chunks to avoid moving a 512 KiB prefix on every read.
    if (text.size()>=tailLimit) rawTail=text.right(tailLimit);
    else {
        rawTail+=text;
        if (rawTail.size()>2*tailLimit) rawTail=rawTail.right(tailLimit);
    }
    if (text.size()>=tailLimit) {
        pending=text.right(tailLimit);
        clipped=displayLimited=true;
    } else {
        pending+=text;
        if (pending.size()>tailLimit) {
            pending=pending.right(tailLimit);
            clipped=displayLimited=true;
        }
    }
    // Parse before truncating the display, including records split between reads.
    const QStringView view(text);
    qsizetype pos=0;
    while (pos<view.size()) {
        const auto end=view.indexOf(u'\n',pos);
        const auto part=end<0?view.mid(pos):view.mid(pos,end-pos);
        // The live audit can accept a 65536-byte protocol line (plus CR).
        // Keep the display/legacy transport cap separate. Reader still checks
        // the exact UTF-8 byte length and rejects an overlong line.
        const auto& request=record.ledger.summary().request;
        const auto protocolLimit=record.ledger.active() && request.requireAudit &&
            (request.kind==RunKind::Single || request.kind==RunKind::Replay)?65537:lineLimit;
        if (!droppedLine && part.size()+partial.size()>protocolLimit) {
            record.limited=droppedLine=true;
            record.channel.clear();
            record.inputs.clear();
            record.ledger.incompleteLine();
            partial.clear(); // Never accept a truncated prefix as terminal evidence.
        }
        if (end<0) {
            if (!droppedLine) partial+=part;
            break;
        }
        if (!droppedLine) {
            if (partial.isEmpty()) record.parse(part);
            else {
                partial+=part;
                record.parse(partial);
                partial.clear();
            }
        }
        droppedLine=false;
        pos=end+1;
    }
    if (!timer.isActive()) timer.start(48);
}

void Diagnostics::flush() {
    if (!pending.isEmpty()) {
        const auto scroll=console->verticalScrollBar();
        const bool follow=followOutput->isChecked();
        int former=scroll->value();
        // Record bounded history lines for live filtering without gluing complete lines
        // and strip internal machine-protocol [SVUT_RUN_V1] lines from visible output.
        QStringView pendingView(pending);
        const bool hadTrailingNl=pendingView.endsWith(u'\n');
        const QString needle=consoleSearch?consoleSearch->text().trimmed():QString{};
        const bool filteringActive=consoleFilterMode!=0 || !needle.isEmpty();
        // Fast-skip prefix lines when a single burst already exceeds the 5000-line history cap
        // (and no filter is active that needs older lines in the current chunk).
        if (!filteringActive && pendingView.size()>64*1024) {
            qsizetype scan=pendingView.size();
            if (hadTrailingNl && scan>0) --scan;
            int foundNl=0;
            while (scan>0 && foundNl<5000) {
                const auto prev=pendingView.lastIndexOf(u'\n',scan-1);
                if (prev<0) { scan=0; break; }
                scan=prev;
                ++foundNl;
            }
            if (foundNl>=5000 && scan>0) {
                pendingView=pendingView.mid(scan+1);
                consoleHistoryLines.clear();
                consoleHistoryEndsWithNewline=true;
                clipped=displayLimited=true;
            }
        }
        QString visibleChunk;
        visibleChunk.reserve(filteringActive?qMin<qsizetype>(pendingView.size(),4096):pendingView.size());
        bool gluedFirst=false;
        qsizetype pos=0;
        int idx=0;
        int visibleNewlines=0;
        while (pos<pendingView.size()) {
            const auto nl=pendingView.indexOf(u'\n',pos);
            const bool isLast=nl<0 || nl==pendingView.size()-1;
            const auto line=nl<0?pendingView.mid(pos):pendingView.mid(pos,nl-pos);
            const bool isProtocol=line.size()>=14 && line[0]==u'[' && line.startsWith(u"[SVUT_RUN_V1] ");
            if (idx==0 && !consoleHistoryEndsWithNewline && !consoleHistoryLines.empty()) {
                gluedFirst=true;
                consoleHistoryLines.back()+=line;
                if (consoleHistoryLines.back().startsWith(u"[SVUT_RUN_V1] "))
                    consoleHistoryLines.pop_back();
            } else if (!isProtocol) {
                consoleHistoryLines.emplace_back(line.toString());
                if (consoleHistoryLines.size()>5000) consoleHistoryLines.pop_front();
            }
            if (!isProtocol) {
                if (filteringActive) {
                    if (consoleLineMatches(line,consoleFilterMode,needle)) {
                        if (!visibleChunk.isEmpty()) visibleChunk+=u'\n';
                        visibleChunk+=line;
                    }
                } else {
                    visibleChunk+=line;
                    if (!isLast || hadTrailingNl) { visibleChunk+=u'\n'; ++visibleNewlines; }
                }
            }
            if (nl<0) break;
            pos=nl+1;
            ++idx;
        }
        consoleHistoryEndsWithNewline=hadTrailingNl;
        if (filteringActive) {
            pending.clear();
            clipped=false;
            if (gluedFirst) {
                applyConsoleFilter();
            } else if (!visibleChunk.isEmpty()) {
                QTextCursor cursor(console->document());
                cursor.movePosition(QTextCursor::End);
                if (console->document()->characterCount()>1) cursor.insertText(QStringLiteral("\n"));
                cursor.insertText(visibleChunk);
                if (follow) scrollToBottom();
                else scroll->setValue(former);
            }
        } else {
            pending=std::move(visibleChunk);
            if (!pending.isEmpty() || clipped) {
                // Discard blocks which Qt would immediately evict before laying them
                // out. The parser has already seen the entire stream.
                const int maxBlocks=console->maximumBlockCount();
                if (maxBlocks>0 && visibleNewlines>=maxBlocks) {
                    qsizetype at=pending.size();
                    for (int i=0;i<maxBlocks;++i)
                        at=pending.lastIndexOf(u'\n',at-1);
                    if (at>=0) pending.remove(0,at+1);
                    visibleNewlines=maxBlocks;
                    console->clear();
                    clipped=displayLimited=true;
                    former=0;
                }
                const int oldBlocks=console->blockCount();
                const auto lines=qsizetype(visibleNewlines)+(clipped?2:0);
                console->setUpdatesEnabled(false);
                QTextCursor cursor(console->document());
                cursor.movePosition(QTextCursor::End);
                if (clipped) {
                    cursor.insertText(QStringLiteral("\n… 输出过快，仅显示末尾 …\n"));
                    clipped=false;
                }
                cursor.insertText(pending);
                pending.clear();
                if (console->document()->characterCount()>2*tailLimit) {
                    console->setPlainText(console->toPlainText().right(tailLimit));
                    displayLimited=true;
                }
                const auto evicted=qMax<qsizetype>(0,oldBlocks+lines-console->blockCount());
                if (evicted) displayLimited=true;
                if (follow) scrollToBottom();
                else scroll->setValue(int(qMax<qsizetype>(0,former-evicted)));
                console->setUpdatesEnabled(true);
            }
        }
    }
    const auto& reg=record.regression;
    const bool regression=reg.completed || reg.total;
    QString bins=QString("正式通过 %1 · 冒烟通过 %2 · 未检查 %3 · 失败 %4 · 错误 %5 · 超时 %6")
        .arg(reg.passed).arg(reg.smokePassed).arg(reg.unchecked).arg(reg.failed).arg(reg.errored).arg(reg.timedOut);
    const auto policy=reg.policy==sim::RegressionPolicy::AllowSmoke?
        QString("本次允许冒烟（不授予正式通过）"):reg.policy==sim::RegressionPolicy::Strict?
        QString("严格判定（冒烟不计成功）"):QString("旧记录 · 判定策略未登记");
    QString text=regression?QString("回归    %1 / %2    %3")
        .arg(reg.completed).arg(reg.total?QString::number(reg.total):"—").arg(bins):QStringLiteral("运行日志");
    const auto detailed=policy+"  ·  "+bins;
    if(bucketSummary->text()!=detailed){
        bucketSummary->setText(detailed);bucketSummary->setToolTip(detailed);
        bucketSummary->setAccessibleDescription(detailed);
    }
    if(bucketSummary->isVisible()!=regression)bucketSummary->setVisible(regression);
    if (!record.replayDir.isEmpty()) text.prepend(QStringLiteral("原"));
    if (displayLimited || record.limited || reg.completed>rowLimit) text+=QStringLiteral("    ·    部分显示");
    const QString summaryLabel=styledRun?(regression?QStringLiteral("回归结果"):QStringLiteral("运行记录")):text;
    if (summary->text()!=summaryLabel) summary->setText(summaryLabel);
    if (summary->toolTip()!=text) summary->setToolTip(text);
    if (failures->isVisible()!=regression) failures->setVisible(regression);
    const auto limit=reg.outcomes.size();
    const bool refreshExisting=renderedResultsVersion!=reg.outputVersion;
    renderedResultsVersion=reg.outputVersion;
    bool resultsChanged=refreshExisting;
    const int prevResults=results->topLevelItemCount();
    const int totalRows=int(limit+reg.laterFailures.size());
    for (int i=refreshExisting?0:prevResults;i<totalRows;++i) {
        const auto& cells=i<limit?reg.outcomes.at(i):reg.laterFailures.at(i-limit);
        const auto existing=results->topLevelItem(i);
        auto row=existing?existing:new QTreeWidgetItem(results,cells);
        if (existing && row->text(0)==cells[0] && row->text(1)==cells[1] && row->text(2)==cells[2])
            continue;
        resultsChanged=true;
        if (existing) for (int c=0;c<3;++c) row->setText(c,cells[c]);
        row->setText(3,"sim_"+cells[0]+"_"+cells[1]+".log");
        if (styledRun) row->setText(4,"日志");
        if(cells[2]=="SMOKE_PASS")row->setToolTip(2,"SMOKE_PASS：真实冒烟检查通过，非正式签核");
        else if(cells[2]=="UNCHECKED")row->setToolTip(2,"UNCHECKED：未满足检查或资格条件，不作为通过");
        else row->setToolTip(2,cells[2]);
        row->setHidden(failures->isChecked() ? reg.accepted(cells[2]) : i>=limit);
        if (existing && row==results->currentItem()) selectLog();
    }
    const bool showResults=!reg.outcomes.empty();
    if (results->isVisible()!=showResults) {
        results->setVisible(showResults);
        resultsChanged=true;
    }
    const bool liveIssuesChanged=showingLive() &&
        (record.issuesCompacted || issues->topLevelItemCount()!=record.issues.size());
    if (liveIssuesChanged) displayIssues();
    if (resultsChanged || liveIssuesChanged || !record.issueProblem.isEmpty() ||
        (reg.requested && !reg.outcomes.isEmpty())) updateReplay();
}

void Diagnostics::finish() {
    timer.stop();
    if (!partial.isEmpty()) {
        record.parse(partial);
        partial.clear();
    }
    flush();
    record.tail=rawTail.right(tailLimit);
    if (!record.tail.isEmpty() && record.tail.front().isLowSurrogate()) record.tail.remove(0,1);
}
} // namespace svut::desktop
