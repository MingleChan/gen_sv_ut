#include "gui/pages/stimulus.hpp"
#include "gui/stimulus_values.hpp"
#include "gui/editor.hpp"
#include "core/workbench.hpp"
#include <QtWidgets>

namespace svut::desktop {
namespace {
QPushButton* button(const QString& text,const char* id) {
    auto b=new QPushButton(text);
    b->setObjectName(id);
    b->setAutoDefault(false);
    return b;
}
QLabel* heading(const QString& text) {
    auto label=new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    return label;
}
// Use the actual combo view for all entry points. A second completer popup
// races the native list, steals Escape, and often replaces partially typed
// input. Filtering the single model preserves both the text and cursor.
class SignalPicker final : public QComboBox {
public:
    SignalPicker() {
        setEditable(true);
        catalog=new QStringListModel(this);
        filter=new QSortFilterProxyModel(this);
        filter->setSourceModel(catalog);
        filter->setFilterCaseSensitivity(Qt::CaseInsensitive);
        setModel(filter);
        setCompleter(nullptr);
        lineEdit()->installEventFilter(this);
        view()->installEventFilter(this);
        view()->viewport()->installEventFilter(this);
        connect(lineEdit(),&QLineEdit::textEdited,this,[this](const QString& query){
            setFilter(query);
        });
        connect(this,QOverload<int>::of(&QComboBox::activated),this,[this](int){
            setFilter({});
        });
    }
    void setChoices(const QStringList& names,const QString& shown,bool resetQuery) {
        const int cursor=lineEdit()->cursorPosition();
        const QSignalBlocker combo(this), input(lineEdit());
        catalog->setStringList(names);
        if (resetQuery) filter->setFilterFixedString({});
        setCurrentIndex(findText(shown,Qt::MatchExactly | Qt::MatchCaseSensitive));
        setEditText(shown);
        lineEdit()->setCursorPosition(qMin(cursor,int(shown.size())));
    }
    int available() const {return catalog->rowCount();}
    void showPopup() override {
        if (view()->isVisible() || filter->rowCount()==0) return;
        QComboBox::showPopup();
    }
protected:
    bool eventFilter(QObject* watched,QEvent* event) override {
        if (watched==lineEdit() && event->type()==QEvent::MouseButtonRelease) {
            const auto* mouse=static_cast<QMouseEvent*>(event);
            if (mouse->button()==Qt::LeftButton) {
                // Defer until the opening click is fully released.
                QTimer::singleShot(0,this,[this]{if (isVisible() && isEnabled()) showPopup();});
            }
        }
        if (event->type()==QEvent::KeyPress) {
            const auto* key=static_cast<QKeyEvent*>(event);
            if (key->key()==Qt::Key_Down && key->modifiers().testFlag(Qt::AltModifier)) {
                if (isEnabled()) showPopup();
                return true;
            }
            if (watched!=lineEdit() && view()->isVisible() &&
                (key->key()==Qt::Key_Backspace || key->key()==Qt::Key_Delete ||
                 (!key->text().isEmpty() && key->text().at(0).isPrint() &&
                  !(key->modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier))))) {
                QKeyEvent typed(QEvent::KeyPress,key->key(),key->modifiers(),key->text(),key->isAutoRepeat());
                QCoreApplication::sendEvent(lineEdit(),&typed);
                return true;
            }
        }
        return QComboBox::eventFilter(watched,event);
    }
private:
    void setFilter(const QString& query) {
        const auto text=lineEdit()->text();
        const auto cursor=lineEdit()->cursorPosition();
        const QSignalBlocker combo(this), input(lineEdit());
        filter->setFilterFixedString(query.trimmed());
        setCurrentIndex(findText(text,Qt::MatchExactly | Qt::MatchCaseSensitive));
        setEditText(text);
        lineEdit()->setCursorPosition(qMin(cursor,int(text.size())));
    }
    QStringListModel* catalog=nullptr;
    QSortFilterProxyModel* filter=nullptr;
};
}
StimulusPage::StimulusPage(QWidget* parent):QWidget(parent) {
    setObjectName("stimQuick");
    setAttribute(Qt::WA_StyledBackground);
    setProperty("configCard",true);
    auto outer=new QVBoxLayout(this);
    outer->setContentsMargins(18,18,18,18);
    outer->setSpacing(12);
    auto titleRow=new QHBoxLayout;
    editorTitle=heading("修改配置");
    editorTitle->setProperty("configTitle",true);
    titleRow->addWidget(editorTitle,1);
    pending=heading("待应用");
    pending->setProperty("configBadge","amber");
    titleRow->addWidget(pending);
    outer->addLayout(titleRow);

    auto identity=new QHBoxLayout;
    auto pinLabel=heading("信号");
    pinLabel->setProperty("configStrong",true);
    identity->addWidget(pinLabel);
    auto identityFrame=new QFrame;
    identityFrame->setProperty("configComboFrame",true);
    auto identityContent=new QHBoxLayout(identityFrame);
    identityContent->setContentsMargins(5,0,5,0);
    identityContent->setSpacing(6);
    pin=new SignalPicker;
    pin->setObjectName("stimSignal");
    pin->setProperty("configCode",true);
    pin->setEditable(true);
    pin->setInsertPolicy(QComboBox::NoInsert);
    pin->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    pin->setMinimumContentsLength(10);
    pin->setFixedHeight(36);
    pinLabel->setBuddy(pin);
    identityContent->addWidget(pin,1);
    pinDetails=heading({});
    pinDetails->setProperty("configCode",true);
    identityContent->addWidget(pinDetails);
    identity->addWidget(identityFrame,1);
    pinBadge=heading("✓ 合法输入");
    pinBadge->setProperty("configBadge","green");
    identity->addWidget(pinBadge);
    outer->addLayout(identity);
    auto quick=new QHBoxLayout;
    quick->setSpacing(8);
    const auto zero=button("0","stimZero"), one=button("1","stimOne"), random=button("随机","stimRandom");
    boundary=button("边界","stimBoundary");
    pattern=button("位模式","stimPattern");
    rangeButton=button("常见范围","stimRange");
    probButton=button("常见概率","stimProbability");
    for(auto b:{zero,one,random,boundary,pattern,rangeButton,probButton}) b->setFixedHeight(35);
    for (auto b:{zero,one,random,boundary,pattern}) quick->addWidget(b);
    for (auto b:{rangeButton,probButton}) {
        b->setProperty("configAction","choice");
        b->setCheckable(true);
    }
    quick->addStretch(1);
    quick->addWidget(rangeButton);
    quick->addWidget(probButton);
    outer->addLayout(quick);
    connect(zero,&QPushButton::clicked,this,[this]{setPattern("fixed","0");});
    connect(one,&QPushButton::clicked,this,[this]{setPattern("fixed","1");});
    connect(random,&QPushButton::clicked,this,[this]{setPattern("rand",{});});
    connect(boundary,&QPushButton::clicked,this,[this]{
        const auto presets=stimulusPresets(width());
        if (width()==1) setPattern("inside","0, 1");
        else if (!presets.isEmpty()) setPattern(presets.last().type,presets.last().value);
    });
    auto patterns=new QMenu(pattern);
    pattern->setMenu(patterns);
    connect(patterns,&QMenu::aboutToShow,this,[this,patterns]{
        patterns->clear();
        if (width()) {
            patterns->addAction("全 0",[this]{setPattern("fixed","'0");});
            for (const auto& p:binaryPatterns(width()))
                patterns->addAction(p.title,[this,p]{setPattern(p.type,p.value);});
            patterns->addSeparator();
        }
        patterns->addAction("编辑高级原文",[this]{mode=Manual;update();value->setFocus();});
    });
    const auto divider=[]{
        auto rule=new QFrame;
        rule->setProperty("configRule",true);
        rule->setFixedHeight(1);
        return rule;
    };
    outer->addSpacing(4);
    outer->addWidget(divider());
    outer->addSpacing(4);

    rangeBox=new QWidget;
    auto range=new QVBoxLayout(rangeBox);
    range->setContentsMargins(0,0,0,0);
    range->setSpacing(12);
    ranges=new QHBoxLayout;
    ranges->setSpacing(10);
    range->addLayout(ranges);
    auto bounds=new QHBoxLayout;
    auto lo=heading("下限");
    lo->setProperty("configStrong",true);
    bounds->addWidget(lo);
    lower=new QLineEdit;
    lower->setObjectName("stimRangeLower");
    lower->setProperty("configCode",true);
    lower->setFixedHeight(38);
    bounds->addWidget(lower,1);
    auto hi=heading("上限");
    hi->setProperty("configStrong",true);
    bounds->addWidget(hi);
    upper=new QLineEdit;
    upper->setObjectName("stimRangeUpper");
    upper->setProperty("configCode",true);
    upper->setFixedHeight(38);
    bounds->addWidget(upper,1);
    auto inclusive=heading("含两端");
    inclusive->setProperty("configMuted",true);
    bounds->addWidget(inclusive);
    range->addLayout(bounds);
    outer->addWidget(rangeBox);
    rangeBox->hide();
    connect(rangeButton,&QPushButton::clicked,this,[this]{showRange();});

    probBox=new QWidget;
    auto probability=new QVBoxLayout(probBox);
    probability->setSpacing(12);
    probability->setContentsMargins(0,0,0,0);
    auto percentButtons=new QHBoxLayout;
    percentButtons->setSpacing(10);
    for (int n:{10,50,90}) {
        auto b=button(QString("%1%").arg(n),"stimProbabilityPreset");
        b->setProperty("percentage",n);
        b->setProperty("configAction","choice");
        b->setCheckable(true);
        b->setFixedHeight(35);
        percentButtons->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,n]{percentage->setText(QString::number(n));update();});
    }
    auto customProb=button("自定义","stimCustomProbability");
    customProb->setFixedHeight(35);
    percentButtons->addWidget(customProb);
    percentButtons->addStretch(1);
    probability->addLayout(percentButtons);
    auto weightRow=new QHBoxLayout;
    auto weightTitle=heading("取 1 的概率");
    weightTitle->setProperty("configStrong",true);
    weightRow->addWidget(weightTitle);
    percentage=new QLineEdit;
    percentage->setObjectName("stimPercentage");
    percentage->setProperty("configCode",true);
    percentage->setFixedHeight(38);
    weightRow->addWidget(percentage,1);
    auto pct=heading("%");
    pct->setProperty("configMuted",true);
    weightRow->addWidget(pct);
    weightText=heading({});
    weightText->setProperty("configMuted",true);
    weightRow->addWidget(weightText);
    probability->addLayout(weightRow);
    connect(customProb,&QPushButton::clicked,percentage,[this]{percentage->setFocus();percentage->selectAll();});
    outer->addWidget(probBox);
    probBox->hide();
    connect(probButton,&QPushButton::clicked,this,&StimulusPage::showProbability);

    manualBox=new QWidget;
    auto manual=new QHBoxLayout(manualBox);
    manual->setContentsMargins(0,0,0,0);
    type=new QComboBox;
    type->setObjectName("constraintKind");
    type->addItems({"rand","fixed","inside","dist"});
    manual->addWidget(type);
    value=new QLineEdit;
    value->setObjectName("constraintValue");
    value->setPlaceholderText("高级原文（未验证的表达式需在真实工具复核）");
    manual->addWidget(value,1);
    outer->addWidget(manualBox);

    problem=heading({});
    problem->setObjectName("constraintError");
    problem->setProperty("configNotice","info");
    problem->setWordWrap(true);
    outer->addWidget(problem);
    auto constraint=new QHBoxLayout;
    auto writing=heading("写入方式");
    writing->setProperty("configStrong",true);
    constraint->addWidget(writing);
    writeMode=new QComboBox(this);
    writeMode->setObjectName("stimWriteMode");
    writeMode->addItems({"替换现有","追加到现有"});
    writeMode->hide();
    appendButton=button("追加到集合","stimAppend");
    replaceButton=button("替换现有","stimReplace");
    for (auto selector:{appendButton,replaceButton}) {
        selector->setFixedHeight(35);
        selector->setProperty("configAction","choice");
        selector->setCheckable(true);
        constraint->addWidget(selector);
    }
    connect(appendButton,&QPushButton::clicked,this,[this]{writeMode->setCurrentIndex(1);update();});
    connect(replaceButton,&QPushButton::clicked,this,[this]{writeMode->setCurrentIndex(0);update();});
    writeInfo=heading({});
    writeInfo->setProperty("configMuted",true);
    writeInfo->setWordWrap(true);
    constraint->addWidget(writeInfo,1);
    outer->addLayout(constraint);
    outer->addSpacing(4);
    outer->addWidget(divider());
    outer->addSpacing(4);
    auto previewTitle=heading("回写 SV 预览");
    previewTitle->setProperty("configStrong",true);
    outer->addWidget(previewTitle);
    preview=new QPlainTextEdit;
    preview->setObjectName("constraintPreview");
    preview->setProperty("configInset",true);
    preview->setProperty("configCode",true);
    preview->setAccessibleName("写回 SV 预览");
    preview->setReadOnly(true);
    preview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    preview->setFixedHeight(45);
    outer->addWidget(preview);
    outer->addStretch(1);
    auto footer=new QHBoxLayout;
    auto workspace=heading("先应用到工作区");
    workspace->setProperty("configMuted",true);
    footer->addWidget(workspace,1);
    cancel=button("取消","stimCancel");
    applyButton=button("应用","stimApply");
    applyButton->setProperty("configAction","primary");
    footer->addWidget(cancel);
    footer->addWidget(applyButton);
    outer->addLayout(footer);
    decision=new QWidget;
    decision->setObjectName("stimTransition");
    auto transitionBox=new QVBoxLayout(decision);
    transitionBox->setContentsMargins(0,4,0,0);
    auto decisionHint=heading("当前激励有未应用的输入。先选择如何处理，再继续刚才的操作。");
    decisionHint->setWordWrap(true);
    transitionBox->addWidget(decisionHint);
    auto choices=new QHBoxLayout;
    applyTransition=button("应用后切换","stimTransitionApply");
    auto discard=button("放弃后切换","stimTransitionDiscard");
    auto stay=button("留在当前项","stimTransitionStay");
    for (auto* b:{applyTransition,discard,stay}) choices->addWidget(b);
    choices->addStretch(1);
    transitionBox->addLayout(choices);
    outer->insertWidget(outer->count()-1,decision);
    decision->hide();
    connect(stay,&QPushButton::clicked,this,[this]{
        auto cancelled=std::move(transitionStay);
        clearTransition();
        if(cancelled)cancelled();
    });
    connect(discard,&QPushButton::clicked,this,[this]{
        auto action=std::move(transition);
        clearTransition();
        discardCurrent();
        if (action) action();
    });
    connect(applyTransition,&QPushButton::clicked,this,[this]{
        if (!commitCurrent()) return;
        auto action=std::move(transition);
        clearTransition();
        if (action) action();
    });
    connect(cancel,&QPushButton::clicked,this,[this]{clearTransition();discardCurrent();});
    connect(applyButton,&QPushButton::clicked,this,[this]{
        if (commitCurrent()) clearTransition();
    });
    connect(pin,&QComboBox::currentTextChanged,this,[this]{
        if (syncing) return;
        if (mode==Range && width()>0 && width()!=presetWidth) {showRange(false);return;}
        update();
    });
    connect(pin,&QComboBox::activated,this,[this]{touched=true;update();});
    connect(pin->lineEdit(),&QLineEdit::textEdited,this,[this]{touched=true;update();});
    connect(type,&QComboBox::activated,this,[this]{mode=Manual;touched=true;update();});
    connect(value,&QLineEdit::textEdited,this,[this]{mode=Manual;touched=true;update();});
    for (auto field:{lower,upper,percentage}) connect(field,&QLineEdit::textChanged,this,[this]{update();});
    connect(writeMode,&QComboBox::currentIndexChanged,this,[this]{update();});
    update();
}
QString StimulusPage::signal() const {return pin->currentText().trimmed();}
int StimulusPage::width() const {return stimulus::presetWidth(dut,signal());}
int StimulusPage::sourcePosition(const QJsonArray& candidates) const {
    const auto key=sourceSignal();
    if (key.isEmpty()) return -1;
    int result=-1;
    for (int i=0;i<candidates.size();++i) if (candidates.at(i)["sig"]==key) {
        if (result>=0) return -1;
        result=i;
    }
    return result;
}
bool StimulusPage::sync(const QString& project,const QJsonObject& doc,int row) {
    if (submitting) {
        deferredSync=Refresh{project,doc,row};
        return true;
    }
    const auto newRows=doc["gui"]["stim"].toArray();
    const auto newDut=doc["dut"].toObject();
    const auto newRevision=doc["_revision"];
    QStringList protect;
    for (const QJsonValue item:doc["sync_meta"]["stim_external"].toArray()) protect<<item.toString();
    const bool dataChanged=project!=root || newRevision!=revision || newDut!=dut || newRows!=rows || protect!=protectedNames;
    const bool selectionChanged=row!=selected;
    if (dirty) {
        if (project!=root) return false;
        const auto source=sourcePosition(newRows);
        const auto valid=original.isEmpty() || (source>=0 && newRows.at(source).toObject()==original);
        if (!valid || originalRevision!=newRevision || newDut!=dut ||
            protect.contains(sourceSignal()) || protect.contains(signal())) {
            ownerChanged=true;
            latestConflict=Refresh{project,doc,row};
            update();
            return false;
        }
        const auto previousSelection=selected>=0 && selected<rows.size()?rows.at(selected)["sig"].toString():QString{};
        const auto nextSelection=row>=0 && row<newRows.size()?newRows.at(row)["sig"].toString():QString{};
        if (nextSelection!=previousSelection) return false;
        if (newRows!=rows || protect!=protectedNames) {
            rows=newRows;protectedNames=protect;
            current=source;
            refreshChoices();
            update();
        }
        selected=row;
        return true;
    }
    if (newDut!=dut) {
        inputOrder=portNames(newDut,true);
        inputNames=QSet<QString>(inputOrder.cbegin(),inputOrder.cend());
    }
    root=project; rows=newRows; dut=newDut; protectedNames=protect;revision=newRevision;
    selected=row;
    if (dataChanged || selectionChanged || ownerChanged) load(row);
    return true;
}
void StimulusPage::clearTransition() {
    transition={};transitionStay={};
    decision->hide();
}
void StimulusPage::updateDecision() {
    if (!transition) return;
    applyTransition->setEnabled(applyButton->isEnabled());
}
void StimulusPage::requestTransition(std::function<void()> action,std::function<void()> onStay) {
    clearTransition();
    if (!dirty) {if (action) action();return;}
    transition=std::move(action);
    transitionStay=std::move(onStay);
    if (!transition) return;
    updateDecision();
    decision->show();
    QTimer::singleShot(0,this,[this]{
        if (decision->isHidden()) return;
        for (auto* parent=parentWidget();parent;parent=parent->parentWidget())
            if (auto* scroll=qobject_cast<QScrollArea*>(parent)) {
                scroll->ensureWidgetVisible(decision,4,8);
                break;
            }
    });
}
bool StimulusPage::commitCurrent() {
    if (!applyButton->isEnabled() || !apply || submitting) return false;
    const auto proposed=staged;
    // A Window refresh is synchronous on undo-stack changes. Adopt it only
    // after the host confirms the exact staged document was accepted.
    submitting=true;
    deferredSync.reset();
    const bool accepted=apply(current,original,proposed);
    submitting=false;
    if (!accepted) {
        deferredSync.reset();
        ownerChanged=true;
        update();
        return false;
    }
    auto refresh=std::move(deferredSync);
    deferredSync.reset();
    touched=dirty=false;
    ownerChanged=false;
    latestConflict.reset();
    if (refresh) {
        sync(refresh->project,refresh->document,refresh->row);
        // In a same-row refresh a host may redraw before moving its proxy
        // selection after a rename. Prefer the newly bound identity.
        for (int i=0;i<rows.size();++i) if (rows.at(i)["sig"]==proposed.value("sig")) {
            selected=i;
            load(i);
            return true;
        }
        // A refresh without the committed identity must not invent a row.
        return true;
    }
    const int output=current>=0?current:int(rows.size());
    if (current>=0 && current<rows.size()) rows[current]=proposed;
    else rows.append(proposed);
    load(output);
    return true;
}
void StimulusPage::discardCurrent() {
    touched=dirty=false;
    const auto refresh=std::move(latestConflict);
    latestConflict.reset();
    if (refresh) {
        ownerChanged=true;
        // Keep the former owner's row when still present, rather than the
        // row previously attempted before the inline choice.
        const auto source=sourcePosition(refresh->document["gui"]["stim"].toArray());
        sync(refresh->project,refresh->document,source>=0?source:refresh->row);
    } else load(selected);
}
void StimulusPage::focusEditor() {
    if (pin->isEnabled()) pin->setFocus(Qt::OtherFocusReason);
}
void StimulusPage::addSignal() {
    requestTransition([this]{
        selected=-1;
        load(-1);
        if (enteredNew) enteredNew();
        focusEditor();
        pin->showPopup();
    });
}
bool StimulusPage::configureSignal(const QString& name) {
    if (!inputNames.contains(name) || protectedNames.contains(name)) return false;
    requestTransition([this,name]{
        for (int i=0;i<rows.size();++i) if (rows.at(i)["sig"]==name) {
            load(i);
            focusEditor();
            return;
        }
        if (!inputNames.contains(name) || protectedNames.contains(name)) return;
        selected=-1;
        load(-1);
        if (enteredNew) enteredNew();
        pin->setCurrentText(name);
        touched=true;
        update();
        focusEditor();
    });
    return true;
}
void StimulusPage::refreshChoices(bool resetQuery) {
    configuredElsewhere.clear();
    configuredElsewhere.reserve(rows.size());
    for (int i=0;i<rows.size();++i)
        if (i!=current) configuredElsewhere.insert(rows.at(i)["sig"].toString());
    const QSet<QString> locked(protectedNames.cbegin(),protectedNames.cend());
    QStringList available;
    for (const auto& input:std::as_const(inputOrder))
        if (!configuredElsewhere.contains(input) && !locked.contains(input)) available.append(input);
    static_cast<SignalPicker*>(pin)->setChoices(available,resetQuery?sourceSignal():pin->currentText(),resetQuery);
    pin->lineEdit()->setPlaceholderText(available.isEmpty()?"没有可配置的输入信号":"从下拉列表选择未配置的输入");
    pin->setToolTip(available.isEmpty()?"没有未配置、可编辑的输入信号":QString{});
}
void StimulusPage::load(int row) {
    syncing=true;
    current=row>=0 && row<rows.size()?row:-1;
    // The new-row sentinel must stay empty. A non-const QJsonObject
    // operator[] on its missing fields inserts null members, turning a
    // valid unsaved new configuration into a fictitious existing owner.
    original=current>=0?rows.at(current).toObject():QJsonObject{};
    originalRevision=revision;
    ownerChanged=false;
    latestConflict.reset();
    presetWidth=0;
    refreshChoices(true);
    mode=Manual;
    type->setCurrentText(original.value("typ").toString().isEmpty()?"rand":original.value("typ").toString());
    value->setText(original.value("val").toString()); writeMode->setCurrentIndex(0);
    syncing=false;
    touched=false;
    update();
}
void StimulusPage::setPattern(const QString& kind,const QString& text) {
    if (kind!="rand" && width()<1) {
        problem->setText("当前位宽或符号不明确，不能自动设置取值；可填写高级原文并在真实工具中复核");
        return;
    }
    syncing=true;
    mode=Pattern; touched=true;
    type->setCurrentText(kind);value->setText(text);
    writeMode->setCurrentIndex(0);
    syncing=false;
    update();
}
void StimulusPage::showRange(bool reset) {
    if (width()<1) {update();return;}
    mode=Range;
    if (reset) touched=true;
    presetWidth=width();
    syncing=true;
    const auto max=unsignedDecimalLimit(width());
    const QString mid=width()==1?"1":stimulus::greaterByOne(unsignedDecimalLimit(width()-1));
    QList<QPair<QString,QString>> presets;
    const auto add=[&](const QString& l,const QString& h){
        const QPair<QString,QString> p{l,h};
        if (stimulus::cmp(h,max)<=0 && !presets.contains(p)) presets<<p;
    };
    add("0","15");add("0","255");
    add(mid,max);
    if(presets.isEmpty()) add("0",max);
    while (auto item=ranges->takeAt(0)) {
        if (auto* old=item->widget()) {old->hide();old->deleteLater();}
        delete item;
    }
    for (const auto& [a,b]:presets) {
        auto choice=button(a+"–"+b,"stimRangePreset");
        choice->setProperty("rangeLow",a);
        choice->setProperty("rangeHigh",b);
        choice->setProperty("configAction","choice");
        choice->setCheckable(true);
        choice->setFixedHeight(35);
        const bool wide=a.size()+b.size()>14;
        if (wide) {choice->setToolTip(a+"–"+b);choice->setText(a=="0"?(b==max?"全域":"下半域"):"上半域");}
        ranges->addWidget(choice);
        connect(choice,&QPushButton::clicked,this,[this,a,b]{lower->setText(a);upper->setText(b);update();});
    }
    auto customRange=button("自定义","stimCustomRange");
    customRange->setFixedHeight(35);
    connect(customRange,&QPushButton::clicked,lower,[this]{lower->setFocus();lower->selectAll();});
    ranges->addWidget(customRange);
    ranges->addStretch(1);
    if (reset) {
        lower->setText("0");
        upper->setText(presets.front().second);
        writeMode->setCurrentIndex(0);
    }
    syncing=false;
    update();
}
void StimulusPage::showProbability() {
    if (width()!=1) {update();return;}
    mode=Probability; touched=true;
    syncing=true;
    percentage->setText("50");
    writeMode->setCurrentIndex(0);
    syncing=false;
    update();
}
void StimulusPage::update() {
    if (syncing) return;
    const auto name=signal();
    const bool allowed=inputNames.contains(name);
    const bool protectedPin=protectedNames.contains(name)||protectedNames.contains(original.value("sig").toString());
    const int bits=width();
    rangeBox->setVisible(mode==Range);
    rangeButton->setChecked(mode==Range);
    probButton->setChecked(mode==Probability);
    editorTitle->setText(current>=0?"修改配置":"新增信号配置");
    pinDetails->setText(allowed?QString("/  %1 bit  输入").arg(bits?QString::number(bits):"未知"):"");
    pinBadge->setVisible(allowed && !protectedPin);
    applyButton->setText(name.isEmpty()?QString("应用"):name.size()<=18?"应用到 "+name:"应用到此信号");
    for (auto* item:rangeBox->findChildren<QPushButton*>("stimRangePreset"))
        item->setChecked(item->property("rangeLow")==lower->text() && item->property("rangeHigh")==upper->text());
    for (auto* item:probBox->findChildren<QPushButton*>("stimProbabilityPreset"))
        item->setChecked(item->property("percentage").toString()==percentage->text().trimmed());
    bool isWeight=false;
    const int rawWeight=percentage->text().trimmed().toInt(&isWeight);
    weightText->setText(isWeight && rawWeight>=0 && rawWeight<=100?
                        QString("0 的权重 %1   /   1 的权重 %2").arg(100-rawWeight).arg(rawWeight):QString{});
    probBox->setVisible(mode==Probability);
    manualBox->setVisible(mode==Manual || mode==Pattern);
    value->setEnabled(type->currentText()!="rand");
    const bool appendable=mode==Range
        ? original.value("typ")=="inside"
        : mode==Manual && (type->currentText()=="inside" || type->currentText()=="dist") && original.value("typ")==type->currentText();
    const bool samePin=name==original.value("sig").toString();
    const bool canAppend=appendable && samePin && bits && !protectedPin;
    auto appendItem=qobject_cast<QStandardItemModel*>(writeMode->model());
    if (appendItem) appendItem->item(1)->setEnabled(canAppend);
    if (!canAppend && writeMode->currentIndex()==1) {
        const QSignalBlocker block(writeMode);writeMode->setCurrentIndex(0);
    }
    appendButton->setVisible(mode!=Probability);
    appendButton->setEnabled(canAppend);
    appendButton->setChecked(writeMode->currentIndex()==1);
    replaceButton->setChecked(writeMode->currentIndex()==0);
    replaceButton->setText(mode==Probability?"替换权重对":"替换现有");
    writeInfo->setText(mode==Probability?"同一个值不会重复追加":"追加时合并重叠区间");
    rangeButton->setEnabled(allowed && bits>0 && !protectedPin);
    rangeButton->setToolTip(bits?QString("已知 %1 位，快捷设置闭区间").arg(bits):"仅适用于已知无符号位宽");
    probButton->setEnabled(allowed && bits==1 && !protectedPin);
    probButton->setToolTip(bits==1?"改变随机化的相对权重；其他约束与用例可能改变实测分布":
                         "仅适用于 1 位输入；多位值使用高级 dist 权重");
    boundary->setEnabled(rangeButton->isEnabled());
    pattern->setEnabled(allowed && !protectedPin);
    // Invalid input is still user input. Do not treat failed validation as
    // permission to reset or transition the editor.
    dirty=touched;
    pending->setVisible(dirty);
    staged={};
    problem->setVisible(!root.isEmpty());
    applyButton->setEnabled(false);
    preview->clear();
    if (root.isEmpty()) {problem->clear();updateDecision();return;}
    try {
        if (ownerChanged) throw std::runtime_error("工程版本或原始信号配置已经变化；输入保留，请核对后放弃或另行复制。");
        if (protectedPin) throw std::runtime_error("手写约束，只读；请在原始 SV 中修改");
        if (name.isEmpty()) throw std::runtime_error(static_cast<SignalPicker*>(pin)->available()?
            "请选择输入信号":"没有未配置、可编辑的输入信号");
        if (!allowed) throw std::runtime_error("只能配置非时钟、非复位的输入");
        if (configuredElsewhere.contains(name)) throw std::runtime_error("这个信号已有配置，请选择该行");
        const auto append=canAppend && writeMode->currentIndex()==1?original.value("val").toString():QString{};
        auto kind=type->currentText(), text=value->text().trimmed();
        QString note;
        switch (mode) {
        case Range:
            kind="inside";text=stimulus::range(bits,lower->text(),upper->text(),append);
            note=QString("ⓘ   %1 位无符号，允许 0 至 %2。").arg(bits).arg(unsignedDecimalLimit(bits));
            break;
        case Probability: {
            bool ok=false;
            const auto raw=stimulus::canonical(percentage->text());
            const int n=raw.toInt(&ok);
            if (!ok || bits!=1) throw std::runtime_error("概率仅用于 1 位输入，范围 0–100");
            const auto value=stimulus::probability(n);
            kind=value.type;text=value.value;
            note=kind=="fixed"?"ⓘ   端点转为固定值。":"ⓘ   概率表示随机化时的相对权重。其他约束和用例赋值会改变最终分布。";
            break;
        }
        case Manual:
            if (kind=="inside" && bits) {
                if (!append.isEmpty()) {
                    QList<stimulus::Range> intervals;
                    const auto max=unsignedDecimalLimit(bits);
                    for (const auto& src:{append,text})
                        for (const auto& v:stimulus::unwrap(src).split(',')) intervals<<stimulus::parseRange(v,max);
                    text=stimulus::joinRanges(intervals);
                } else text=stimulus::validateInside(bits,text);
            } else if (kind=="dist" && bits) text=stimulus::weights(bits,text,append);
            else if (!bits && kind!="rand") note="位宽或符号未确认：高级文本需用真实工具验证";
            [[fallthrough]];
        case Pattern:
            if (kind=="fixed") {
                if (text.startsWith("0x",Qt::CaseInsensitive)) {
                    static const QRegularExpression hex("^0[xX][0-9a-fA-F]+$");
                    if (!hex.match(text).hasMatch()) throw std::runtime_error("无效十六进制取值");
                    text="'h"+text.mid(2);
                }
                static const QRegularExpression literalRe("^(?:[0-9]+|(?:[0-9]+)?'[hHbBoOdD][0-9a-fA-F]+)$");
                if (bits && literalRe.match(text).hasMatch())
                    stimulus::checked(text,text,unsignedDecimalLimit(bits));
                const auto literal=portValue(text,bits);
                if (!literal || (bits && text.startsWith('-')))
                    throw std::runtime_error("无符号取值无效或超出信号位宽");
                text=*literal;
            } else if (kind=="rand") text.clear();
            break;
        }
        const auto sv=QString::fromStdString(preview_stimulus(name.toStdString(),kind.toStdString(),text.toStdString()));
        preview->setPlainText(sv);
        if (name.size()>25) pin->setToolTip(name);
        else pin->setToolTip({});
        if (mode!=Probability && samePin && original.value("typ")==kind && original.value("val")!=text && original.value("typ")!="rand") {
            if (!note.isEmpty()) note+=" · ";
            note+=(append.isEmpty()?"替换原值：":"追加到：")+original.value("val").toString();
        }
        problem->setText(note);
        problem->setVisible(!note.isEmpty());
        staged=original;
        staged["sig"]=name;staged["typ"]=kind;staged["val"]=text;
        const bool unchangedRaw=mode==Manual && writeMode->currentIndex()==0 && samePin &&
            original.value("typ")==type->currentText() && original.value("val").toString()==value->text();
        dirty=touched && !unchangedRaw && staged!=original;
        applyButton->setEnabled(dirty);
        pending->setVisible(dirty);
    } catch (const std::exception& e) {problem->show();problem->setText(QString::fromUtf8(e.what()));}
    updateDecision();
}
}
