#include "gui/studio.hpp"
#include "gui/editor.hpp"
#include "core/rm_template.hpp"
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

QStringList portNames(const QJsonObject& dut,bool inputsOnly) {
    QStringList names;
    for (QJsonValue p : dut["ports"].toArray()) {
        const auto name=p["name"].toString();
        if (inputsOnly && (p["direction"]!="input" ||
                (dut["has_clk_port"].toBool() && name==dut["clk_name"].toString()) ||
                (dut["has_rst_port"].toBool() && name==dut["rst_name"].toString()))) continue;
        names << name;
    }
    return names;
}

bool validConstraint(const QJsonObject& item) {
    const auto type=item["typ"].toString(), value=item["val"].toString();
    return type=="rand" || ((type=="fixed" || type=="inside" || type=="dist") &&
        !value.trimmed().isEmpty() && !value.contains(';'));
}

void Delegate::paint(QPainter* painter,const QStyleOptionViewItem& opt,const QModelIndex& idx) const {
    const bool selected=opt.state.testFlag(QStyle::State_Selected);
    const auto& palette=opt.palette;
    if (selected) {
        painter->fillRect(opt.rect,palette.highlight());
        if (!idx.column()) painter->fillRect(opt.rect.left(),opt.rect.top(),3,opt.rect.height(),palette.highlightedText());
    } else if (opt.features.testFlag(QStyleOptionViewItem::Alternate))
        painter->fillRect(opt.rect,palette.alternateBase());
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
    auto line=new QLineEdit(parent);
    line->setFrame(false);
    const auto key=fields(page).value(index.column());
    if (key=="cond") completeExpression(line,inputs);
    else {
        QStringList choices;
        if (key=="sig") choices=inputs;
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
    if (!custom->isReadOnly() && !inputs.empty()) {
        auto assign=new QHBoxLayout;
        auto signal=new QComboBox;
        signal->setEditable(true);
        signal->addItems(inputs);
        signal->setInsertPolicy(QComboBox::NoInsert);
        auto value=new QLineEdit;
        value->setPlaceholderText("数值或 SV 表达式");
        auto insert=new QPushButton("添加覆盖");
        assign->addWidget(signal);
        assign->addWidget(value,1);
        assign->addWidget(insert);
        layout->addLayout(assign);
        QObject::connect(insert,&QPushButton::clicked,&dialog,[=]{
            if (value->text().trimmed().isEmpty()) return value->setFocus();
            custom->appendPlainText(signal->currentText()+" = "+value->text().trimmed());
            value->clear();
        });
    }
    auto bar=new QHBoxLayout;
    bar->addWidget(new QLabel(meta["rm_shared"].toBool()?"共享 RM    回写时需确认":"RM 判定代码    Ctrl+Space 补全"));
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
    auto symbols=portNames(document["dut"].toObject(),false);
    for (QJsonValue p : document["dut"]["ports"].toArray())
        if (p["direction"]=="output") symbols<<"check_"+p["name"].toString();
    symbols<<"in_txn"<<"exp_txn"<<"out_beat_idx"<<"init_exp_from_in";
    new Completion(code,symbols);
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
        for (auto text : custom->toPlainText().split('\n',Qt::SkipEmptyParts)) {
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
        if (!custom->isReadOnly()) item["custom"]=values;
        if (!code->isReadOnly()) item["rm_code"]=code->toPlainText();
        dialog.accept();
    });
    return dialog.exec()==QDialog::Accepted;
}
} // namespace svut::desktop
