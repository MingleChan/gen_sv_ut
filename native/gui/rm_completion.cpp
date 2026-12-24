#include "gui/editor.hpp"
#include <QCompleter>
#include <QEvent>
#include <QFocusEvent>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QKeyEvent>
#include <QListView>
#include <QPlainTextEdit>
#include <QSet>
#include <QStandardItemModel>
#include <QTimer>

namespace svut::desktop {
namespace {
constexpr int wordRole=Qt::UserRole+1;
inline bool idPart(QChar c) {
    const auto u=c.unicode();
    return (u>=u'a' && u<=u'z') || (u>=u'A' && u<=u'Z') ||
           (u>=u'0' && u<=u'9') || u==u'_' || u==u'$';
}
inline bool idStart(QChar c) {
    const auto u=c.unicode();
    return (u>=u'a' && u<=u'z') || (u>=u'A' && u<=u'Z') || u==u'_' || u==u'$';
}
inline bool identifier(QStringView s) {
    return !s.isEmpty() && idStart(s.front());
}
// Keep offsets in QTextCursor's UTF-16 coordinates. Hide text which cannot
// declare an SV identifier, including escaped identifier spellings we do not parse.
void maskInPlace(QString& source,int caret,bool& opaque) {
    opaque=false;
    qsizetype limit=qMin<qsizetype>(caret,source.size());
    while (limit<source.size() && idPart(source[limit])) ++limit;
    QChar* data=source.data();
    const qsizetype n=source.size();
    for (qsizetype i=0;i<limit;) {
        const auto c=data[i];
        const auto next=i+1<n?data[i+1]:QChar{};
        if (c!=u'"' && c!=u'\\' && !(c==u'/' && (next==u'/' || next==u'*'))) {++i;continue;}
        const auto start=i;
        bool closed=false;
        if (c==u'/' && next==u'*') {
            i+=2;
            while (i+1<n && !(data[i]==u'*' && data[i+1]==u'/')) ++i;
            if (i+1<n) {i+=2;closed=true;} else i=n;
        } else if (c==u'"') {
            ++i;
            while (i<n) {
                if (data[i]==u'\\') {i=qMin(i+2,n);continue;}
                if (data[i++]==u'"') {closed=true;break;}
            }
        } else {
            i+=(c==u'/'?2:1);
            while (i<n && (c==u'/'?data[i]!=u'\n':!data[i].isSpace())) ++i;
        }
        if (caret>start && (caret<i || (caret==i && !closed))) {opaque=true;return;}
        const auto maskEnd=qMin(i,limit);
        for (auto j=start;j<maskEnd;++j) if (data[j]!=u'\n') data[j]=u' ';
    }
}
struct Symbol {QString name,kind;bool txn=false;};
struct Scope {QStringView close;QList<Symbol> names;};
struct Local {QList<Symbol> names;bool inMethod=false;};

inline bool isQualifier(QStringView s) {
    if (s.size()<3 || s.size()>10) return false;
    switch (s.front().unicode()) {
    case u'a': return s==u"automatic";
    case u'c': return s==u"const";
    case u'i': return s==u"input" || s==u"inout";
    case u'l': return s==u"localparam";
    case u'o': return s==u"output";
    case u'p': return s==u"parameter";
    case u'r': return s==u"ref" || s==u"rand" || s==u"randc";
    case u's': return s==u"static" || s==u"signed";
    case u'u': return s==u"unsigned";
    case u'v': return s==u"var";
    default: return false;
    }
}
inline bool isType(QStringView s) {
    if (s.size()<3 || s.size()>9) return false;
    switch (s.front().unicode()) {
    case u'b': return s==u"bit" || s==u"byte";
    case u'c': return s==u"chandle";
    case u'd': return s==u"dut_txn";
    case u'e': return s==u"event";
    case u'i': return s==u"int" || s==u"integer";
    case u'l': return s==u"logic" || s==u"longint";
    case u'r': return s==u"reg" || s==u"real" || s==u"realtime";
    case u's': return s==u"shortint" || s==u"shortreal" || s==u"string";
    case u't': return s==u"time";
    default: return false;
    }
}
int skipGroup(const QList<QStringView>& t,int i,int limit) {
    const auto open=t[i];
    const auto close=open==u"("?u")":open==u"["?u"]":u"}";
    int depth=1;
    for (++i;i<limit;++i) {
        if(t[i]==open) ++depth;
        if(t[i]==close && --depth==0) return i;
    }
    return limit;
}
// Conservative declarations for scalar/packed built-in and dut_txn types.
// Do not turn arbitrary identifiers, calls or user-defined types into variables.
void namesIn(const QList<QStringView>& tokens,int begin,int end,bool args,QList<Symbol>& out) {
    bool known=false,txn=false;
    while (begin<end) {
        int i=begin;
        while(i<end && isQualifier(tokens[i])) ++i;
        if(i<end && isType(tokens[i])) {known=true;txn=tokens[i++]==u"dut_txn";}
        else if (i!=begin) {known=args;txn=false;}
        while(i<end && isQualifier(tokens[i])) ++i;
        while(i<end && tokens[i]==u"[") i=skipGroup(tokens,i,end)+1;
        if(!known || i>=end || !identifier(tokens[i]) || isType(tokens[i]) || isQualifier(tokens[i])) return;
        const auto name=tokens[i++];
        while(i<end && tokens[i]==u"[") i=skipGroup(tokens,i,end)+1;
        if(i>end || (i<end && tokens[i]!=u"," && tokens[i]!=u"=")) return;
        out.append({name.toString(),args?QStringLiteral("函数参数"):QStringLiteral("局部变量"),txn});
        for(;i<end && tokens[i]!=u",";++i)
            if(tokens[i]==u"(" || tokens[i]==u"[" || tokens[i]==u"{") i=skipGroup(tokens,i,end);
        begin=i+1;
    }
}
Local localNames(QStringView source) {
    QList<QStringView> t;
    t.reserve(source.size()/4+8);
    const qsizetype n=source.size();
    for (qsizetype i=0;i<n;) {
        const QChar c=source[i];
        if (c.isSpace()) {++i;continue;}
        if (idStart(c)) {
            const qsizetype s=i++;
            while (i<n && idPart(source[i])) ++i;
            t.append(source.sliced(s,i-s));
        } else {
            t.append(source.sliced(i++,1));
        }
    }
    QList<Scope> scopes{{{}, {}}};
    const int count=int(t.size());
    for(int i=0;i<count;++i) {
        const auto tok=t[i];
        if(tok==u"function" || tok==u"task") {
            scopes.append({tok==u"function"?QStringView(u"endfunction"):QStringView(u"endtask"),{}});
            for(int j=i+1;j<count && t[j]!=u";";++j) {
                if(t[j]==u"[") {j=skipGroup(t,j,count);continue;}
                if(t[j]==u"(") {
                    int end=skipGroup(t,j,count);
                    if(end<count) {namesIn(t,j+1,end,true,scopes.last().names);i=end;}
                    break;
                }
            }
        } else if(tok==u"begin" || tok==u"fork") {
            scopes.append({tok==u"begin"?QStringView(u"end"):QStringView(u"join"),{}});
            if(i+2<count && t[i+1]==u":" && identifier(t[i+2])) i+=2;
        } else if(tok==u"end" || tok==u"endfunction" || tok==u"endtask" || tok==u"join" || tok==u"join_any" || tok==u"join_none") {
            const auto close=tok.startsWith(u"join")?QStringView(u"join"):tok;
            for(int j=int(scopes.size())-1;j>0;--j) if(scopes[j].close==close) {
                while(scopes.size()>j) scopes.removeLast();
                break;
            }
        } else if((isType(tok) || isQualifier(tok)) &&
                  (i==0 || t[i-1]==u";" || t[i-1]==u"begin" || t[i-1]==u"fork" ||
                   (i>=3 && t[i-2]==u":" && (t[i-3]==u"begin" || t[i-3]==u"fork")))) {
            int end=i;
            for(;end<count && t[end]!=u";";++end)
                if(t[end]==u"(" || t[end]==u"[" || t[end]==u"{") end=skipGroup(t,end,count);
            if(end<count) {namesIn(t,i,end,false,scopes.last().names);i=end;}
        }
    }
    Local result;
    for(auto i=scopes.crbegin();i!=scopes.crend();++i){
        result.inMethod|=i->close==u"endfunction" || i->close==u"endtask";
        result.names.append(i->names);
    }
    return result;
}
struct Context {int start,end;QString prefix,member;bool dotted=false;};
Context context(const QString& text,int caret) {
    Context ctx{caret,caret,{},{},false};
    while(ctx.start>0 && idPart(text[ctx.start-1])) --ctx.start;
    while(ctx.end<text.size() && idPart(text[ctx.end])) ++ctx.end;
    ctx.prefix=text.mid(ctx.start,caret-ctx.start);
    int dot=ctx.start;
    while(dot>0 && text[dot-1].isSpace()) --dot;
    if(dot>0 && text[dot-1]==u'.') {
        ctx.dotted=true;
        int end=dot-1;
        while(end>0 && text[end-1].isSpace()) --end;
        // A typed transaction array retains its element type after indexing.
        while(end>0 && text[end-1]==u']') {
            int depth=1;
            --end;
            while(end>0 && depth) {
                const auto c=text[--end];
                if(c==u']') ++depth;
                else if(c==u'[') --depth;
            }
            if(depth) return ctx;
            while(end>0 && text[end-1].isSpace()) --end;
        }
        int start=end;
        while(start>0 && idPart(text[start-1])) --start;
        ctx.member=text.mid(start,end-start);
    }
    return ctx;
}
class RmCompletion final : public QObject {
    struct CachedPort {
        QString name;
        QString checkName;
        bool isInput=false;
        bool isOutput=false;
        bool isClkRst=false;
    };
    QPlainTextEdit* const editor;
    QStandardItemModel model;
    QCompleter words;
    QTimer timer;
    QList<CachedPort> cachedPorts;
    QStringList cachedParams;
    int revision=-1, caret=-1, begin=0, end=0;
    int cursorRevision;
    bool composing=false, inserting=false;
    void clear() {
        timer.stop();
        revision=-1;
        words.popup()->hide();
    }
    bool current() const {
        return !composing && !editor->isReadOnly() && !editor->textCursor().hasSelection() &&
               editor->document()->revision()==revision && editor->textCursor().position()==caret;
    }
    void insert(const QModelIndex& index) {
        if(!current() || !index.isValid()) return;
        const auto name=index.data(wordRole).toString();
        if(name.isEmpty()) return;
        auto cursor=editor->textCursor();
        cursor.setPosition(begin);
        cursor.setPosition(end,QTextCursor::KeepAnchor);
        inserting=true;
        clear();
        cursor.insertText(name);
        editor->setTextCursor(cursor);
        editor->setFocus(Qt::PopupFocusReason);
        inserting=false;
    }
    void show() {
        if(composing || editor->isReadOnly() || !editor->hasFocus() || editor->textCursor().hasSelection()) return;
        auto visible=editor->toPlainText();
        if(visible.size()>262144) return; // Bound work for unusually large external snippets.
        const int pos=editor->textCursor().position();
        bool opaque=false;
        maskInPlace(visible,pos,opaque);
        if(opaque) return;
        const auto ctx=context(visible,pos);
        if((ctx.prefix.isEmpty() && !ctx.dotted) || (!ctx.prefix.isEmpty() && !identifier(ctx.prefix))) return;
        const auto local=localNames(QStringView(visible).left(ctx.start));
        QSet<QString> seen;
        model.clear();
        auto add=[&](const QString& name,const QString& kind){
            if(name.isEmpty() || !name.startsWith(ctx.prefix,Qt::CaseSensitive) || seen.contains(name)) return;
            seen.insert(name);
            auto row=new QStandardItem(name+QStringLiteral("   ·   ")+kind);
            row->setData(name,wordRole);
            model.appendRow(row);
        };
        if(ctx.dotted) {
            bool txn=!local.inMethod && (ctx.member=="in_txn" || ctx.member=="exp_txn");
            for(const auto& sym:local.names) if(sym.name==ctx.member) {txn=sym.txn;break;}
            if(!txn) return;
            const bool onlyInput=ctx.member=="in_txn";
            const bool onlyOutput=ctx.member=="exp_txn";
            static const QString kInput=QStringLiteral("输入信号");
            static const QString kOutput=QStringLiteral("输出信号");
            static const QString kCheck=QStringLiteral("比对标志");
            static const QString kField=QStringLiteral("事务字段");
            for(const auto& p:cachedPorts) {
                if(p.isClkRst) continue;
                if(onlyInput) {
                    if(p.isInput) add(p.name,kInput);
                } else if(onlyOutput) {
                    if(p.isOutput) {
                        add(p.name,kOutput);
                        add(p.checkName,kCheck);
                    }
                } else {
                    add(p.name,kField);
                    if(p.isOutput) add(p.checkName,kCheck);
                }
            }
            if(!onlyInput && !onlyOutput) {
                static const QStringList kMetaFields={
                    QStringLiteral("txn_id"),QStringLiteral("timestamp"),QStringLiteral("channel"),
                    QStringLiteral("idle_cycles"),QStringLiteral("beat_valid")
                };
                for(const auto& name:kMetaFields) add(name,kField);
            }
        } else {
            for(const auto& sym:local.names) add(sym.name,sym.kind);
            if(!local.inMethod) {
                add(QStringLiteral("in_txn"),QStringLiteral("事务对象"));
                add(QStringLiteral("exp_txn"),QStringLiteral("事务对象"));
                add(QStringLiteral("out_beat_idx"),QStringLiteral("RM 参数"));
            }
            static const QString kPort=QStringLiteral("工程信号");
            static const QString kParam=QStringLiteral("DUT 参数");
            static const QString kKeyword=QStringLiteral("SV 关键字");
            for(const auto& p:cachedPorts) add(p.name,kPort);
            for(const auto& p:cachedParams) add(p,kParam);
            add(QStringLiteral("init_exp_from_in"),QStringLiteral("RM 方法"));
            static const QStringList keywords=QStringLiteral("always always_comb always_ff and assert assign automatic begin bit break byte case casex casez class const continue default do else end endcase endclass endfunction endtask enum for foreach forever fork function generate if import inout input inside int integer interface join localparam logic longint module not or output package parameter rand real ref reg repeat return shortint signed static string struct super task this time typedef union unique unsigned var virtual void wait while with").split(u' ');
            for(const auto& word:keywords) add(word,kKeyword);
        }
        if(!model.rowCount()) return;
        begin=ctx.start;end=ctx.end;caret=pos;revision=editor->document()->revision();
        auto rect=editor->cursorRect();rect.setWidth(320);
        words.complete(rect);
        words.popup()->setCurrentIndex(words.completionModel()->index(0,0));
    }
public:
    RmCompletion(QPlainTextEdit* e,const QJsonObject& data):QObject(e),editor(e),words(&model),cursorRevision(e->document()->revision()) {
        const bool hasClk=data["has_clk_port"].toBool();
        const bool hasRst=data["has_rst_port"].toBool();
        const auto clkName=data["clk_name"].toString();
        const auto rstName=data["rst_name"].toString();
        const auto ports=data["ports"].toArray();
        cachedPorts.reserve(ports.size());
        for(const auto& v:ports) {
            const auto obj=v.toObject();
            const auto name=obj.value("name").toString();
            const auto dir=obj.value("direction").toString();
            CachedPort p;
            p.name=name;
            p.checkName=QStringLiteral("check_")+name;
            p.isInput=(dir==QStringLiteral("input") || dir==QStringLiteral("inout"));
            p.isOutput=(dir==QStringLiteral("output") || dir==QStringLiteral("inout"));
            p.isClkRst=(hasClk && name==clkName) || (hasRst && name==rstName);
            cachedPorts.append(std::move(p));
        }
        const auto params=data["params"].toArray();
        cachedParams.reserve(params.size());
        for(const auto& v:params) cachedParams.append(v.toObject().value("name").toString());
        words.setWidget(editor);
        words.setCompletionRole(wordRole);
        words.setCompletionMode(QCompleter::UnfilteredPopupCompletion);
        words.popup()->setObjectName("rmCompletionPopup");
        words.setMaxVisibleItems(8);
        editor->installEventFilter(this);
        editor->viewport()->installEventFilter(this);
        words.popup()->installEventFilter(this);
        timer.setSingleShot(true);
        timer.setInterval(150);
        timer.setTimerType(Qt::PreciseTimer);
        connect(&timer,&QTimer::timeout,this,&RmCompletion::show);
        connect(&words,qOverload<const QModelIndex&>(&QCompleter::activated),this,&RmCompletion::insert);
        connect(editor,&QPlainTextEdit::textChanged,this,[this]{
            clear();
            if(!inserting && !composing && !editor->isReadOnly() && editor->hasFocus()) timer.start();
        });
        connect(editor,&QPlainTextEdit::cursorPositionChanged,this,[this]{
            const auto now=editor->document()->revision();
            if(now==cursorRevision && !inserting) clear();
            cursorRevision=now;
        });
    }
    ~RmCompletion() override { words.popup()->removeEventFilter(this); }
    bool eventFilter(QObject* observed,QEvent* event) override {
        if(event->type()==QEvent::InputMethod) {
            composing=!static_cast<QInputMethodEvent*>(event)->preeditString().isEmpty();
            clear();
        } else if(event->type()==QEvent::FocusOut) {
            if(static_cast<QFocusEvent*>(event)->reason()!=Qt::PopupFocusReason) { composing=false;clear(); }
        } else if(event->type()==QEvent::MouseButtonPress || event->type()==QEvent::Hide) {
            if(observed!=words.popup()) clear();
        } else if(event->type()==QEvent::KeyPress || event->type()==QEvent::ShortcutOverride) {
            auto key=static_cast<QKeyEvent*>(event);
            auto modifiers=key->modifiers();
            modifiers.setFlag(Qt::KeypadModifier,false);
            const bool accept=modifiers==Qt::NoModifier && (key->key()==Qt::Key_Tab || key->key()==Qt::Key_Return || key->key()==Qt::Key_Enter);
            if(accept && words.popup()->isVisible() && current() && words.popup()->currentIndex().isValid()) {
                key->accept();
                if(event->type()==QEvent::KeyPress) insert(words.popup()->currentIndex());
                return true;
            }
            if(event->type()==QEvent::KeyPress && (accept || key->key()==Qt::Key_Escape || key->key()==Qt::Key_Backtab)) clear();
        }
        return false;
    }
};
}

void completeRm(QPlainTextEdit* editor,const QJsonObject& dut) { (new RmCompletion(editor,dut))->setObjectName("rmCompletionController"); }
}
