#include "gui/editor.hpp"
#include <QCompleter>
#include <QEvent>
#include <QFocusEvent>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QKeyEvent>
#include <QListView>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSet>
#include <QStandardItemModel>
#include <QTimer>

namespace svut::desktop {
namespace {
constexpr int wordRole=Qt::UserRole+1;
bool idPart(QChar c) {
    return (c>=u'a' && c<=u'z') || (c>=u'A' && c<=u'Z') ||
           (c>=u'0' && c<=u'9') || c==u'_' || c==u'$';
}
bool identifier(const QString& s) {
    return !s.isEmpty() && idPart(s.front()) && !s.front().isDigit();
}
// Keep offsets in QTextCursor's UTF-16 coordinates. Hide text which cannot
// declare an SV identifier, including escaped identifier spellings we do not parse.
QString masked(QString source,int caret,bool& opaque) {
    opaque=false;
    for (qsizetype i=0;i<source.size();) {
        const auto c=source[i];
        const auto n=i+1<source.size()?source[i+1]:QChar{};
        if (c!=u'"' && c!=u'\\' && !(c==u'/' && (n==u'/' || n==u'*'))) {++i;continue;}
        const auto start=i;
        bool closed=false;
        if (c==u'/' && n==u'*') {
            i+=2;
            while (i+1<source.size() && !(source[i]==u'*' && source[i+1]==u'/')) ++i;
            if (i+1<source.size()) {i+=2;closed=true;} else i=source.size();
        } else if (c==u'"') {
            ++i;
            while (i<source.size()) {
                if (source[i]==u'\\') {i=qMin(i+2,source.size());continue;}
                if (source[i++]==u'"') {closed=true;break;}
            }
        } else {
            i+=(c==u'/'?2:1);
            while (i<source.size() && (c==u'/'?source[i]!=u'\n':!source[i].isSpace())) ++i;
        }
        if (caret>start && (caret<i || (caret==i && !closed))) opaque=true;
        for (auto j=start;j<i;++j) if (source[j]!=u'\n') source[j]=u' ';
    }
    return source;
}
struct Symbol {QString name,kind;bool txn=false;};
struct Scope {QString close;QList<Symbol> names;};
struct Local {QList<Symbol> names;bool inMethod=false;};
const QSet<QString> qualifiers={"input","output","inout","ref","const","var","static","automatic","signed","unsigned","rand","randc","localparam","parameter"};
const QSet<QString> types={"bit","logic","reg","byte","shortint","int","integer","longint","time","real","realtime","shortreal","string","event","chandle","dut_txn"};
int skipGroup(const QStringList& t,int i,int limit) {
    const auto open=t[i];
    const auto close=open=="("?")":open=="["?"]":"}";
    int depth=1;
    for (++i;i<limit;++i) {
        if(t[i]==open) ++depth;
        if(t[i]==close && --depth==0) return i;
    }
    return limit;
}
// Conservative declarations for scalar/packed built-in and dut_txn types.
// Do not turn arbitrary identifiers, calls or user-defined types into variables.
void namesIn(const QStringList& tokens,int begin,int end,bool args,QList<Symbol>& out) {
    bool known=false,txn=false;
    while (begin<end) {
        int i=begin;
        while(i<end && qualifiers.contains(tokens[i])) ++i;
        if(i<end && types.contains(tokens[i])) {known=true;txn=tokens[i++]=="dut_txn";}
        else if (i!=begin) {known=args;txn=false;}
        while(i<end && qualifiers.contains(tokens[i])) ++i;
        while(i<end && tokens[i]=="[") i=skipGroup(tokens,i,end)+1;
        if(!known || i>=end || !identifier(tokens[i]) || types.contains(tokens[i]) || qualifiers.contains(tokens[i])) return;
        const auto name=tokens[i++];
        while(i<end && tokens[i]=="[") i=skipGroup(tokens,i,end)+1;
        if(i>end || (i<end && tokens[i]!="," && tokens[i]!="=")) return;
        out.append({name,args?QStringLiteral("函数参数"):QStringLiteral("局部变量"),txn});
        for(;i<end && tokens[i]!=",";++i)
            if(tokens[i]=="(" || tokens[i]=="[" || tokens[i]=="{") i=skipGroup(tokens,i,end);
        begin=i+1;
    }
}
Local localNames(QStringView source) {
    static const QRegularExpression lexer(R"([A-Za-z_$][A-Za-z_0-9$]*|[^\s])");
    QStringList t;
    auto matches=lexer.globalMatch(source.toString());
    while(matches.hasNext()) t.append(matches.next().captured());
    QList<Scope> scopes{{{}, {}}};
    for(int i=0;i<t.size();++i) {
        const auto tok=t[i];
        if(tok=="function" || tok=="task") {
            scopes.append({tok=="function"?QStringLiteral("endfunction"):QStringLiteral("endtask"),{}});
            for(int j=i+1;j<t.size() && t[j]!=";";++j) {
                if(t[j]=="[") {j=skipGroup(t,j,t.size());continue;}
                if(t[j]=="(") {
                    int end=skipGroup(t,j,t.size());
                    if(end<t.size()) {namesIn(t,j+1,end,true,scopes.last().names);i=end;}
                    break;
                }
            }
        } else if(tok=="begin" || tok=="fork") {
            scopes.append({tok=="begin"?QStringLiteral("end"):QStringLiteral("join"),{}});
            if(i+2<t.size() && t[i+1]==":" && identifier(t[i+2])) i+=2;
        } else if(tok=="end" || tok=="endfunction" || tok=="endtask" || tok=="join" || tok=="join_any" || tok=="join_none") {
            const auto close=tok.startsWith("join")?QStringLiteral("join"):tok;
            for(int j=scopes.size()-1;j>0;--j) if(scopes[j].close==close) {
                while(scopes.size()>j) scopes.removeLast();
                break;
            }
        } else if((types.contains(tok) || qualifiers.contains(tok)) &&
                  (i==0 || t[i-1]==";" || t[i-1]=="begin" || t[i-1]=="fork" ||
                   (i>=3 && t[i-2]==":" && (t[i-3]=="begin" || t[i-3]=="fork")))) {
            int end=i;
            for(;end<t.size() && t[end]!=";";++end)
                if(t[end]=="(" || t[end]=="[" || t[end]=="{") end=skipGroup(t,end,t.size());
            if(end<t.size()) {namesIn(t,i,end,false,scopes.last().names);i=end;}
        }
    }
    Local result;
    for(auto i=scopes.crbegin();i!=scopes.crend();++i){
        result.inMethod|=i->close=="endfunction" || i->close=="endtask";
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
    QPlainTextEdit* const editor;
    QStandardItemModel model;
    QCompleter words;
    QTimer timer;
    QJsonObject dut;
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
        const auto doc=editor->toPlainText();
        if(doc.size()>262144) return; // Bound work for unusually large external snippets.
        const int pos=editor->textCursor().position();
        bool opaque=false;
        const auto visible=masked(doc,pos,opaque);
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
        const auto ports=dut["ports"].toArray();
        if(ctx.dotted) {
            bool txn=!local.inMethod && (ctx.member=="in_txn" || ctx.member=="exp_txn");
            for(const auto& sym:local.names) if(sym.name==ctx.member) {txn=sym.txn;break;}
            if(!txn) return;
            const bool onlyInput=ctx.member=="in_txn";
            const bool onlyOutput=ctx.member=="exp_txn";
            for(const auto p:ports) {
                const auto name=p.toObject().value("name").toString();
                if((dut["has_clk_port"].toBool() && name==dut["clk_name"].toString()) ||
                   (dut["has_rst_port"].toBool() && name==dut["rst_name"].toString())) continue;
                const auto direction=p.toObject().value("direction").toString();
                if(onlyInput) {
                    if(direction=="input" || direction=="inout") add(name,"输入信号");
                } else if(onlyOutput) {
                    if(direction=="output" || direction=="inout") {
                        add(name,"输出信号");
                        add("check_"+name,"比对标志");
                    }
                } else {
                    add(name,"事务字段");
                    if(direction=="output" || direction=="inout") add("check_"+name,"比对标志");
                }
            }
            if(!onlyInput && !onlyOutput)
                for(const auto name:{"txn_id","timestamp","channel","idle_cycles","beat_valid"}) add(name,"事务字段");
        } else {
            for(const auto& sym:local.names) add(sym.name,sym.kind);
            if(!local.inMethod) {
                add("in_txn","事务对象");add("exp_txn","事务对象");add("out_beat_idx","RM 参数");
            }
            for(const auto p:ports) add(p.toObject().value("name").toString(),"工程信号");
            for(const auto p:dut["params"].toArray()) add(p.toObject().value("name").toString(),"DUT 参数");
            add("init_exp_from_in","RM 方法");
            static const QStringList keywords=QStringLiteral("always always_comb always_ff and assert assign automatic begin bit break byte case casex casez class const continue default do else end endcase endclass endfunction endtask enum for foreach forever fork function generate if import inout input inside int integer interface join localparam logic longint module not or output package parameter rand real ref reg repeat return shortint signed static string struct super task this time typedef union unique unsigned var virtual void wait while with").split(u' ');
            for(const auto& word:keywords) add(word,"SV 关键字");
        }
        if(!model.rowCount()) return;
        begin=ctx.start;end=ctx.end;caret=pos;revision=editor->document()->revision();
        auto rect=editor->cursorRect();rect.setWidth(320);
        words.complete(rect);
        words.popup()->setCurrentIndex(words.completionModel()->index(0,0));
    }
public:
    RmCompletion(QPlainTextEdit* e,const QJsonObject& data):QObject(e),editor(e),words(&model),dut(data),cursorRevision(e->document()->revision()) {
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
