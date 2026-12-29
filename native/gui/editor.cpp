#include "gui/studio.hpp"
#include "gui/editor.hpp"
#include "core/rm_template.hpp"
#include "core/port_catalog.hpp"
#include <algorithm>
#include "gui/quick_values.hpp"
#include <QtWidgets>

namespace svut::desktop {
QString fieldKey(int page) {
    switch (page) {
    case Instructions: return "instrs";
    case Stimulus: return "stim";
    case Cases: return "cases";
    case Regression: return "run";
    default: return {};
    }
}
QStringList fields(int page) {
    switch (page) {
    case Instructions: return {"name","beats","lat","cond"};
    case Stimulus: return {"sig","typ","val"};
    case Cases: return {"name","kind"};
    case Regression: return {"case","seed","txn_num"};
    default: return {};
    }
}

namespace {
ports::Entry portEntry(const QJsonObject& dut,const QJsonObject& port) {
    const auto name=port["name"].toString();
    return ports::classify({name.toStdString(),port["direction"].toString().toStdString(),
        ports::Role::other,false,
        dut["has_clk_port"].toBool() && name==dut["clk_name"].toString(),
        dut["has_rst_port"].toBool() && name==dut["rst_name"].toString()});
}
}
QString portRole(const QJsonObject& dut,const QJsonObject& port) {
    static const QStringList labels{"时钟","复位","握手 · 有效","握手 · 就绪","请求","应答",
        "操作码","使能","地址","数据","掩码","状态","其他"};
    const auto entry=portEntry(dut,port);
    return labels.at(static_cast<int>(entry.role))+
        (entry.basis==ports::Basis::suggested?"（推断）":"");
}
QStringList portNames(const QJsonObject& dut,bool inputsOnly) {
    QStringList preferred, names;
    for (QJsonValue value:dut["ports"].toArray()) {
        const auto p=value.toObject();
        const auto name=p["name"].toString();
        if (name.isEmpty()) continue;
        if (!inputsOnly) {names << name; continue;}
        const auto entry=portEntry(dut,p);
        if (!entry.eligible) continue;
        (entry.preferred?preferred:names)<<name;
    }
    return preferred+names;
}
QStringList storedInputNames(const QJsonObject& dut) {
    // Do not invalidate saved drafts merely due to an inferred timing name.
    QStringList names;
    for (QJsonValue p:dut["ports"].toArray()) {
        const auto name=p["name"].toString();
        if (p["direction"]=="input" && !name.isEmpty() &&
            !(dut["has_clk_port"].toBool() && name==dut["clk_name"].toString()) &&
            !(dut["has_rst_port"].toBool() && name==dut["rst_name"].toString()))
            names<<name;
    }
    return names;
}
bool eligibleInput(const QJsonObject& dut,const QString& name) {
    return portNames(dut,true).contains(name);
}

bool validConstraint(const QJsonObject& item) {
    const auto type=item["typ"].toString(), value=item["val"].toString();
    return type=="rand" || ((type=="fixed" || type=="inside" || type=="dist") &&
        !value.trimmed().isEmpty() && !value.contains(';'));
}

void Delegate::paint(QPainter* painter,const QStyleOptionViewItem& opt,const QModelIndex& idx) const {
    if (page==Instructions || page==Stimulus) {
        const bool selected=opt.state.testFlag(QStyle::State_Selected);
        const auto& palette=opt.palette;
        const bool dark=palette.base().color().lightness()<128;
        const QColor accent=dark?"#60A5FA":"#1D4ED8";
        const QColor accentSolid=dark?"#3B82F6":"#1D4ED8";
        const QColor primary=dark?"#182B4B":"#EBF2FF";
        const QColor line=dark?"#1E2C42":"#E2E7F0";
        painter->save();
        if(selected) painter->fillRect(opt.rect,primary);
        if(selected && idx.column()==(page==Instructions?4:0))
            painter->fillRect(opt.rect.left(),opt.rect.top(),3,opt.rect.height(),accentSolid);
        painter->setPen(line);
        painter->drawLine(opt.rect.bottomLeft(),opt.rect.bottomRight());
        if (page==Instructions && idx.column()==4) {
            painter->setRenderHint(QPainter::Antialiasing);
            const auto check=QRectF(opt.rect.left()+13,opt.rect.center().y()-7,15,15);
            painter->setBrush(selected?accentSolid:palette.base().color());
            painter->setPen(selected?accentSolid:(dark?QColor("#2E4260"):QColor("#CBD5E1")));
            painter->drawRoundedRect(check,4,4);
            if(selected) {
                painter->setPen(QPen(Qt::white,1.5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
                painter->drawPolyline(QPolygonF{check.topLeft()+QPointF(3.5,7.8),check.topLeft()+QPointF(6.5,10.8),check.topLeft()+QPointF(11.8,4.3)});
            }
        } else {
            auto font=opt.font;
            if ((page==Instructions && (idx.column()==0 || idx.column()==3)) ||
                (page==Stimulus && idx.column()==0)) {
                font=QFontDatabase::systemFont(QFontDatabase::FixedFont);
                font.setPixelSize(opt.font.pixelSize()>0?opt.font.pixelSize()-1:13);
            }
            font.setBold(page==Instructions && idx.column()==0);
            const auto rect=opt.rect.adjusted(12,0,-6,0);
            const auto value=idx.data().toString();
            painter->setFont(font);
            painter->setPen(page==Instructions && idx.column()==5?accent:
                (selected && idx.column()==0?accent:palette.text().color()));
            auto text=value;
            if(page==Instructions && idx.column()==2 && !text.isEmpty())
                for (auto loc=text.size();loc-->0;) if(text.at(loc).isDigit() &&
                    (loc==0 || text.at(loc-1).isSpace() || text.at(loc-1)==u',')) text.insert(loc,u'+');
            painter->drawText(rect,Qt::AlignLeft|Qt::AlignVCenter|Qt::TextSingleLine,
                              QFontMetrics(font).elidedText(text,Qt::ElideRight,rect.width()));
        }
        painter->restore();
        return;
    }
    const bool selected=opt.state.testFlag(QStyle::State_Selected);
    const auto& palette=opt.palette;
    const bool dark=palette.base().color().lightness()<128;
    const bool isVisualLeft=(page==Cases?idx.column()==4:idx.column()==0);
    if (selected) {
        painter->fillRect(opt.rect,palette.highlight());
        if (isVisualLeft) painter->fillRect(opt.rect.left(),opt.rect.top(),3,opt.rect.height(),palette.highlightedText());
    } else if (opt.features.testFlag(QStyleOptionViewItem::Alternate))
        painter->fillRect(opt.rect,palette.alternateBase());
    if (idx.data(Qt::CheckStateRole).isValid()) {
        const bool checked=idx.data(Qt::CheckStateRole).toInt()==Qt::Checked;
        const QColor accentSolid=dark?"#3B82F6":"#1D4ED8";
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const auto check=QRectF(opt.rect.center().x()-7.5,opt.rect.center().y()-7.5,15,15);
        painter->setBrush(checked?accentSolid:palette.base().color());
        painter->setPen(QPen(checked?accentSolid:(dark?QColor("#2E4260"):QColor("#CBD5E1")),1.5));
        painter->drawRoundedRect(check,4,4);
        if (checked) {
            painter->setPen(QPen(Qt::white,1.6,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            painter->drawPolyline(QPolygonF{check.topLeft()+QPointF(3.5,7.8),check.topLeft()+QPointF(6.5,10.8),check.topLeft()+QPointF(11.8,4.3)});
        }
        painter->restore();
        return;
    }
    auto rect=opt.rect.adjusted(10,0,-7,0);
    const auto text=idx.data().toString();
    painter->setPen(selected?palette.highlightedText().color():palette.text().color());
    if (page==Ports && text.size()<=128 && !text.contains('\n') && !text.contains('\r')) {
        // Reuse shaped labels across viewport paints. Keep the cache bounded
        // even when scrolling through a design with thousands of ports.
        if (labelFont!=painter->font()) {
            labels.clear();
            labelFont=painter->font();
        }
        const auto key=qMakePair(text,rect.width());
        auto label=labels.object(key);
        if (!label) {
            label=new QStaticText(opt.fontMetrics.elidedText(text,Qt::ElideRight,rect.width()));
            label->setTextFormat(Qt::PlainText);
            label->prepare(painter->worldTransform(),labelFont);
            labels.insert(key,label);
        }
        painter->drawStaticText(rect.left(),rect.top()+qRound((rect.height()-label->size().height())/2),*label);
    } else {
        painter->drawText(rect,Qt::AlignLeft|Qt::AlignVCenter|Qt::TextSingleLine,
                          opt.fontMetrics.elidedText(text,Qt::ElideRight,rect.width()));
    }
    if (opt.state.testFlag(QStyle::State_HasFocus)) {
        painter->setPen(palette.highlightedText().color());
        painter->drawRect(opt.rect.adjusted(0,0,-1,-1));
    }
}

QString validate(const QJsonObject& gui,const QStringList& inputs) {
    static const QRegularExpression id("^[a-zA-Z_][a-zA-Z0-9_]*$");
    static const QRegularExpression tc("^[a-z][a-z0-9_]*$");
    static const QRegularExpression number("^[0-9]+$");
    static const QRegularExpression latency("^[0-9]+([ ,]+[0-9]+)*$");
    QSet<QString> kinds, used, cases{"sanity"};
    int i=0;
    for (QJsonValue item : gui["instrs"].toArray()) {
        ++i;
        const auto name=item["name"].toString(), beats=item["beats"].toString(), lat=item["lat"].toString();
        if (!id.match(name).hasMatch() || kinds.contains(name))
            return QString("指令第 %1 行名称无效或重复").arg(i);
        kinds.insert(name);
        if ((!beats.isEmpty() && !number.match(beats).hasMatch()) ||
            (!lat.isEmpty() && !latency.match(lat).hasMatch()))
            return QString("指令第 %1 行拍数或延迟应为非负整数").arg(i);
    }
    const QSet<QString> allowed(inputs.begin(),inputs.end());
    i=0;
    for (QJsonValue item : gui["stim"].toArray()) {
        ++i;
        const auto name=item["sig"].toString();
        if (!allowed.contains(name) || used.contains(name))
            return QString("激励第 %1 行需要未重复的输入信号").arg(i);
        used.insert(name);
        if (!validConstraint(item.toObject()))
            return QString("激励第 %1 行类型或取值无效").arg(i);
    }
    i=0;
    for (QJsonValue item : gui["cases"].toArray()) {
        ++i;
        auto name=item["name"].toString().toLower();
        const auto kind=item["kind"].toString();
        if (name.startsWith("tc_")) name.remove(0,3);
        if (item["meta"]["origin"]!="external" &&
            (!tc.match(name).hasMatch() || cases.contains(name) || (!kind.isEmpty() && !kinds.contains(kind))))
            return QString("用例第 %1 行名称无效、重复或引用未知指令").arg(i);
        cases.insert(name);
    }
    for (auto key : {"seed","txn_num"}) {
        const auto value=gui["run"].toObject().value(key).toString();
        if (!value.isEmpty() && !number.match(value).hasMatch()) return "种子和事务数应为非负整数";
    }
    return {};
}

// Complete just the identifier at the caret, keeping the rest of an SV
// expression (including a member access prefix) intact.
namespace {
class Completion final : public QObject {
    QCompleter* words;
    QLineEdit* line;
    QPlainTextEdit* code;
    QString prefix() const {
        QString text=line?line->text().left(line->cursorPosition()):
            code->textCursor().block().text().left(code->textCursor().positionInBlock());
        int i=text.size();
        while (i && (text[i-1].isLetterOrNumber() || text[i-1]=='_')) --i;
        return text.mid(i);
    }
public:
    Completion(QWidget* editor,const QStringList& names): QObject(editor),
        words(new QCompleter(names,this)),line(qobject_cast<QLineEdit*>(editor)),
        code(qobject_cast<QPlainTextEdit*>(editor)) {
        words->setCaseSensitivity(Qt::CaseInsensitive);
        words->setWidget(editor);
        connect(words,qOverload<const QString&>(&QCompleter::activated),this,[this](const QString& word){
            const int length=prefix().size();
            if (line) {
                line->setSelection(line->cursorPosition()-length,length);
                line->insert(word);
            } else {
                auto cursor=code->textCursor();
                if (length) cursor.movePosition(QTextCursor::Left,QTextCursor::KeepAnchor,length);
                cursor.insertText(word);
            }
        });
        editor->installEventFilter(this);
    }
    bool eventFilter(QObject*,QEvent* event) override {
        if (event->type()!=QEvent::KeyPress) return false;
        const auto key=static_cast<QKeyEvent*>(event);
        const bool force=key->key()==Qt::Key_Space && key->modifiers().testFlag(Qt::ControlModifier);
        if (force || (!key->text().isEmpty() && key->text().front().isPrint())) {
            QTimer::singleShot(0,this,[this,force]{
                if (!words->widget()->hasFocus()) return;
                const auto part=prefix();
                if (!force && part.isEmpty()) { words->popup()->hide(); return; }
                words->setCompletionPrefix(part);
                words->popup()->setCurrentIndex(words->completionModel()->index(0,0));
                if (line) words->complete();
                else {
                    auto rect=code->cursorRect();
                    rect.setWidth(260);
                    words->complete(rect);
                }
            });
        }
        return force;
    }
};
}

void completeExpression(QLineEdit* editor,const QStringList& names) {
    delete editor->findChild<QObject*>("completion");
    (new Completion(editor,names))->setObjectName("completion");
}
QWidget* Delegate::createEditor(QWidget* parent,const QStyleOptionViewItem&,const QModelIndex& index) const {
    const auto key=fields(page).value(index.column());
    if (page==Stimulus && key=="sig") {
        auto combo=new QComboBox(parent);
        combo->setObjectName("stimSignalCell");
        combo->setEditable(true);
        combo->setInsertPolicy(QComboBox::NoInsert);
        const auto current=index.data().toString();
        auto choices=inputs;
        for (int i=0;i<index.model()->rowCount();++i)
            if (i!=index.row()) choices.removeAll(index.model()->index(i,0).data().toString());
        if (!current.isEmpty() && !choices.contains(current)) choices.prepend(current);
        combo->addItems(choices);
        combo->setCurrentText(current);
        auto popup=new QCompleter(combo->model(),combo);
        popup->setFilterMode(Qt::MatchContains);
        popup->setCaseSensitivity(Qt::CaseInsensitive);
        combo->setCompleter(popup);
        return combo;
    }
    auto line=new QLineEdit(parent);
    line->setProperty("svutLiveIndex",QVariant::fromValue(QPersistentModelIndex(index)));
    line->setProperty("svutLivePage",page);
    line->setFrame(false);
    if (key=="cond") completeExpression(line,inputs);
    else {
        QStringList choices;
        if (key=="kind") choices=kinds;
        if (key=="typ") choices={"fixed","rand","inside","dist"};
        if (!choices.empty()) {
            auto popup=new QCompleter(choices,line);
            popup->setCaseSensitivity(Qt::CaseInsensitive);
            line->setCompleter(popup);
        }
    }
    return line;
}

bool Delegate::commitLiveEditor(QLineEdit* line) {
    if(!line||committingLiveEditor)return false;
    QScopedValueRollback<bool> guard(committingLiveEditor,true);
    const auto index=line->property("svutLiveIndex").value<QPersistentModelIndex>();
    const auto fail=[&](const QString& reason){
        line->setToolTip(reason+"；修正后继续，或按 Esc 取消。");
        if(editProblem)editProblem(line->toolTip());
        return false;
    };
    if(!index.isValid()||line->property("svutLivePage").toInt()!=page||
       !index.flags().testFlag(Qt::ItemIsEditable))
        return fail("原单元格或工程已变化，未提交此输入");
    const auto text=line->text().trimmed(),key=fields(page).value(index.column());
    // Adding a row opens an empty placeholder automatically. A user who
    // has not entered or changed anything may leave that placeholder (and
    // its existing document validation) without an artificial commit.
    // Once edited, even returning to the same invalid value is not valid.
    if(!line->isModified()&&text==index.data(Qt::EditRole).toString().trimmed())return true;
    static const QRegularExpression name("^[a-zA-Z_][a-zA-Z0-9_]*$");
    static const QRegularExpression number("^[0-9]+$");
    static const QRegularExpression latency("^[0-9]+([ ,]+[0-9]+)*$");
    if(page==Instructions){
        const auto prefix=QString("指令第 %1 行：").arg(index.row()+1);
        if(key=="name"&&!name.match(text).hasMatch())
            return fail(prefix+"名称需要以字母或下划线开头的标识符");
        if(key=="beats"&&!text.isEmpty()&&!number.match(text).hasMatch())
            return fail(prefix+"拍数应为非负整数");
        if(key=="lat"&&!text.isEmpty()&&!latency.match(text).hasMatch())
            return fail(prefix+"延迟应为用空格或逗号分隔的非负整数");
    }
    if(page==Regression&&(key=="seed"||key=="txn_num")&&!text.isEmpty()&&!number.match(text).hasMatch())
        return fail("种子、事务数应为非负整数");
    // The model still owns protected names, duplicates, shared RM and the
    // single undo entry. Do not bypass its existing business constraints.
    auto* model=const_cast<QAbstractItemModel*>(index.model());
    const QPointer<QLineEdit> alive(line);
    if(!model->setData(index,text,Qt::EditRole)){
        if(alive)alive->setToolTip("未提交到原单元格；请核对下方原因、修正或按 Esc 取消。");
        return false;
    }
    if(alive)alive->setToolTip({});
    return true;
}

bool Delegate::eventFilter(QObject* watched,QEvent* event) {
    auto* line=qobject_cast<QLineEdit*>(watched);
    if(!line||!line->property("svutLiveIndex").isValid())
        return QStyledItemDelegate::eventFilter(watched,event);
    if(line->property("svutLiveClosing").toBool()||committingLiveEditor)
        return false;
    auto suggestions=line->findChildren<QCompleter*>();
    if(line->completer()&&!suggestions.contains(line->completer()))suggestions.append(line->completer());
    const bool completionOpen=std::any_of(suggestions.cbegin(),suggestions.cend(),[](auto* completer){
        return completer&&completer->popup()&&completer->popup()->isVisible();
    });
    const QPointer<QLineEdit> alive(line);
    if(event->type()==QEvent::FocusOut){
        const auto* focus=static_cast<QFocusEvent*>(event);
        // A suggestion popup or other application's window activation is
        // not an attempt to commit a cell. Keep the real editor in place;
        // navigation will independently submit its original index.
        if(completionOpen||focus->reason()==Qt::ActiveWindowFocusReason)return false;
        if(commitLiveEditor(line)&&alive){
            alive->setProperty("svutLiveClosing",true);
            emit closeEditor(alive,QAbstractItemDelegate::NoHint);
        }
        // Qt's default FocusOut would unconditionally close the editor
        // even when setData failed. Suppress that path on rejection.
        return true;
    }
    if(event->type()==QEvent::KeyPress&&!completionOpen){
        const auto* key=static_cast<QKeyEvent*>(event);
        const bool plain=!(key->modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier));
        if(!plain)return false; // leave Ctrl+stage/Ctrl+Enter and other application shortcuts alone
        if(key->key()==Qt::Key_Escape){
            line->setProperty("svutLiveClosing",true);
            return QStyledItemDelegate::eventFilter(watched,event);
        }
        if(plain&&(key->key()==Qt::Key_Return||key->key()==Qt::Key_Enter||
                   key->key()==Qt::Key_Tab||key->key()==Qt::Key_Backtab)){
            const auto hint=key->key()==Qt::Key_Backtab||
                    (key->key()==Qt::Key_Tab&&key->modifiers().testFlag(Qt::ShiftModifier))
                ?QAbstractItemDelegate::EditPreviousItem:key->key()==Qt::Key_Tab
                ?QAbstractItemDelegate::EditNextItem:QAbstractItemDelegate::SubmitModelCache;
            if(commitLiveEditor(line)&&alive){
                alive->setProperty("svutLiveClosing",true);
                emit closeEditor(alive,hint);
            }
            return true;
        }
    }
    if(completionOpen&&event->type()==QEvent::KeyPress)return false;
    return QStyledItemDelegate::eventFilter(watched,event);
}

QString caseSummary(const QJsonObject& item) {
    QStringList custom;
    for (QJsonValue a : item["custom"].toArray())
        custom << a["sig"].toString()+" = "+a["val"].toString();
    return custom.join("\n");
}

bool editCase(QWidget* owner,QJsonObject& item,const QJsonObject& document) {
    QDialog dialog(owner);
    dialog.setWindowTitle("用例设置  ·  "+item["name"].toString());
    sizeForScreen(dialog,840,630);
    auto layout=new QVBoxLayout(&dialog);
    auto custom=new QPlainTextEdit;
    custom->setObjectName("custom");
    custom->setPlainText(caseSummary(item));
    custom->setMaximumHeight(112);
    const auto meta=item.value("meta").toObject();
    custom->setReadOnly(meta["complex_custom"].toBool());
    layout->addWidget(new QLabel(custom->isReadOnly()?"复杂赋值请在 SV 中修改":"信号覆盖    每行填写 信号 = 表达式"));
    layout->addWidget(custom);
    const auto inputs=portNames(document["dut"].toObject(),true);
    new Completion(custom,inputs);
    const auto inherited=meta["inherited_values"].toObject();
    auto customError=new QLabel;
    customError->setObjectName("overrideError");
    customError->setTextFormat(Qt::PlainText);
    customError->setWordWrap(true);
    customError->hide();
    if (!custom->isReadOnly() && !inputs.empty()) {
        auto assign=new QHBoxLayout;
        auto signal=new QComboBox;
        signal->setObjectName("overrideSignal");
        signal->setAccessibleName("要覆盖的输入信号");
        signal->setEditable(true);
        auto choices=new QStringListModel(inputs,signal);
        signal->setModel(choices);
        signal->lineEdit()->setPlaceholderText("选择或输入信号名");
        signal->setInsertPolicy(QComboBox::NoInsert);
        signal->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        signal->setMinimumContentsLength(8);
        signal->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        auto value=new QLineEdit;
        value->setObjectName("overrideValue");
        value->setPlaceholderText("十进制数或 SV 表达式");
        auto insert=new QPushButton("设置");
        insert->setObjectName("overrideSet");
        auto zero=new QPushButton("置 0");
        zero->setObjectName("overrideZero");
        auto one=new QPushButton("置 1");
        one->setObjectName("overrideOne");
        auto clear=new QPushButton("清除");
        clear->setObjectName("overrideClear");
        clear->setToolTip("清除本用例的设置；存在父类值时恢复父类值");
        auto more=new QPushButton("更多…");
        more->setObjectName("overrideMore");
        assign->addWidget(signal,2);
        assign->addWidget(value,2);
        for (auto b:{insert,zero,one,clear,more}) {
            b->setAutoDefault(false);
            assign->addWidget(b);
        }
        layout->addLayout(assign);
        auto source=new QLabel;
        source->setObjectName("overrideSource");
        source->setTextFormat(Qt::PlainText);
        source->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        auto sourceBar=new QHBoxLayout;
        sourceBar->addWidget(source,1);
        auto only=new QCheckBox("仅已配置");
        only->setObjectName("overrideConfiguredOnly");
        only->setToolTip("只筛选信号下拉列表，保留所有当前修改和从父类继承的值");
        sourceBar->addWidget(only);
        layout->addLayout(sourceBar);
        layout->addWidget(customError);
        auto allowed=[=](const QString& name){
            return signal->findText(name,Qt::MatchExactly|Qt::MatchCaseSensitive)>=0;
        };

        auto apply=[=](const QString& text,bool restoring){
            const auto name=signal->currentText().trimmed();
            if (!allowed(name)) {
                customError->setText("请选择有效的输入信号");
                customError->show();
                signal->setFocus();
                return;
            }
            const auto width=signalWidth(document["dut"].toObject(),name);
            const auto next=restoring?std::optional<QString>(inherited[name].toString()):portValue(text,width);
            if (!next) {
                customError->setText("请输入有效的单行表达式；十进制值必须在信号位宽内");
                customError->show();
                value->setFocus();
                return;
            }
            QRegularExpression assignment(QString(R"(^\s*%1\s*=)").arg(QRegularExpression::escape(name)));
            QStringList lines;
            bool found=false;
            for (const auto& line:custom->toPlainText().split(u'\n')) {
                if (!assignment.match(line).hasMatch()) {
                    lines<<line;
                } else if (!found) {
                    found=true;
                    if (!next->isEmpty()) lines<<name+" = "+*next;
                }
            }
            if (!found && !next->isEmpty()) {
                if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
                lines<<name+" = "+*next;
            }
            const auto result=lines.join(u'\n');
            if (result!=custom->toPlainText()) {
                auto cursor=custom->textCursor();
                cursor.beginEditBlock();
                cursor.select(QTextCursor::Document);
                cursor.insertText(result);
                cursor.endEditBlock();
            }
            value->clear();
            customError->hide();
        };
        auto updateSource=[=]{
            const auto name=signal->currentText().trimmed();
            const int width=signalWidth(document["dut"].toObject(),name);
            const auto parent=inherited.value(name).toString();
            const auto owner=meta["parent_sources"].toObject().value(name).toObject()["class"].toString();
            const auto type=width?QString("%1 bit").arg(width):QString("位宽未知");
            const auto who=owner.isEmpty()?QString("父类"):owner;
            const auto text=name.isEmpty()?QString("请选择信号"):parent.isEmpty()?type:
                type+"   ·   清除后恢复 "+who+" 的值："+parent;
            source->setText(source->fontMetrics().elidedText(text,Qt::ElideRight,420));
            source->setToolTip(text);
            for (auto b:{insert,zero,one,clear,more}) b->setEnabled(allowed(name));
        };
        auto refreshChoices=[=]{
            auto names=inputs;
            if (only->isChecked()) {
                QSet<QString> configured;
                for (auto it=inherited.constBegin();it!=inherited.constEnd();++it)
                    configured.insert(it.key());
                for (const auto& line:custom->toPlainText().split(u'\n')) {
                    const auto equals=line.indexOf(u'=');
                    if (equals>0 && !line.mid(equals+1).trimmed().isEmpty())
                        configured.insert(line.left(equals).trimmed());
                }
                names.removeIf([&](const QString& name){return !configured.contains(name);});
            }
            if (names!=choices->stringList()) {
                const auto before=signal->currentText();
                const QSignalBlocker blocker(signal);
                choices->setStringList(names);
                const auto index=names.indexOf(before);
                signal->setCurrentIndex(int(index));
                if (index<0) signal->clearEditText();
            }
            updateSource();
        };
        QObject::connect(only,&QCheckBox::toggled,&dialog,refreshChoices);
        auto filterTimer=new QTimer(&dialog);
        filterTimer->setSingleShot(true);
        filterTimer->setInterval(80);
        QObject::connect(filterTimer,&QTimer::timeout,&dialog,refreshChoices);
        QObject::connect(custom,&QPlainTextEdit::textChanged,&dialog,[=]{
            if (only->isChecked()) filterTimer->start();
        });
        updateSource();
        QObject::connect(signal,&QComboBox::currentTextChanged,&dialog,updateSource);
        QObject::connect(value,&QLineEdit::returnPressed,&dialog,[=]{apply(value->text(),false);});
        QObject::connect(insert,&QPushButton::clicked,&dialog,[=]{apply(value->text(),false);});
        QObject::connect(zero,&QPushButton::clicked,&dialog,[=]{apply("0",false);});
        QObject::connect(one,&QPushButton::clicked,&dialog,[=]{apply("1",false);});
        QObject::connect(clear,&QPushButton::clicked,&dialog,[=]{apply({},true);});
        auto menu=new QMenu(more);
        more->setMenu(menu);
        QObject::connect(menu,&QMenu::aboutToShow,&dialog,[=]{
            menu->clear();
            const auto name=signal->currentText().trimmed();
            if (!allowed(name)) return;
            for (const auto& preset:casePresets(signalWidth(document["dut"].toObject(),name))) {
                auto a=menu->addAction(preset.title,[apply,preset]{apply(preset.value,false);});
                a->setData(preset.value);
                a->setToolTip(preset.value);
            }
            menu->addSeparator();
            menu->addAction("指定值…",[value]{value->setFocus();value->selectAll();});
        });
        if (const auto data=item["custom"].toArray();!data.isEmpty()) {
            const auto name=data.first().toObject()["sig"].toString();
            if (inputs.contains(name)) signal->setCurrentText(name);
        }
    } else customError->setParent(&dialog);
    auto bar=new QHBoxLayout;
    bar->addWidget(new QLabel(meta["rm_shared"].toBool()?"共享 RM    回写时需确认":"RM 判定代码    Tab / Enter 接受候选"));
    bar->addStretch();
    auto load=new QPushButton("填入模板");
    bar->addWidget(load);
    layout->addLayout(bar);
    auto code=new QPlainTextEdit;
    code->setObjectName("rmCode");
    highlightSv(code);
    code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    code->setPlainText(item.value("rm_code").toString());
    code->setPlaceholderText("留空使用默认实现");
    code->setReadOnly(meta["origin"]=="external" && (meta["multi_rm"].toBool() || meta["rm_def_class"].toString().isEmpty()));
    load->setEnabled(!code->isReadOnly());
    layout->addWidget(code);
    completeRm(code,document["dut"].toObject());
    auto error=new QLabel;
    error->setTextFormat(Qt::PlainText);
    error->setStyleSheet("color:#a12c1a");
    layout->addWidget(error);
    QObject::connect(load,&QPushButton::clicked,&dialog,[&]{
        try {
            const auto value=rm_template(QJsonDocument(document["gui"]["instrs"].toArray()).toJson().toStdString(),
                                         QJsonDocument(item).toJson().toStdString());
            code->selectAll();
            code->insertPlainText(QString::fromStdString(value));
        } catch (const std::exception& e) { error->setText(QString::fromUtf8(e.what())); }
    });
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        QJsonArray values;
        QSet<QString> seen;
        if (!custom->isReadOnly()) for (auto text : custom->toPlainText().split('\n',Qt::SkipEmptyParts)) {
            if (text.trimmed().isEmpty()) continue;
            const int eq=text.indexOf('=');
            const auto name=text.left(eq).trimmed(), value=text.mid(eq+1).trimmed();
            if (eq<1 || !inputs.contains(name) || seen.contains(name) || value.isEmpty() || value.contains(';')) {
                error->setText("请检查信号名、重复赋值和表达式    "+text);
                return;
            }
            seen.insert(name);
            values.append(QJsonObject{{"sig",name},{"val",value}});
        }
        if (!custom->isReadOnly()) {
            // Removing the local row cannot delete an inherited SV assignment.
            // Restore the parent value just as the clear preset does.
            for (auto i=inherited.constBegin();i!=inherited.constEnd();++i)
                if (!seen.contains(i.key())) values.append(QJsonObject{{"sig",i.key()},{"val",i.value()}});
            item["custom"]=values;
        }
        if (!code->isReadOnly()) item["rm_code"]=code->toPlainText();
        dialog.accept();
    });
    return dialog.exec()==QDialog::Accepted;
}
} // namespace svut::desktop
