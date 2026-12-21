#include "gui/case_form.hpp"
#include "gui/editor.hpp"
#include "gui/quick_values.hpp"
#include "gui/studio.hpp"
#include "gui/view_state.hpp"
#include "gui/window.hpp"
#include "core/rm_template.hpp"
#include <QtWidgets>
#include <algorithm>

namespace svut::desktop {
namespace {
QLabel* plain(const QString& text={}) {
    auto label=new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}
void tabState(QPushButton* tab,bool active) {
    if(tab->property("activeTab").toBool()==active) return;
    tab->setProperty("activeTab",active);
    tab->style()->unpolish(tab);
    tab->style()->polish(tab);
}
void statusTone(QLabel* status,const char* tone) {
    if(status->property("tone").toString()==QLatin1String(tone)) return;
    status->setProperty("tone",QLatin1String(tone));
    status->style()->unpolish(status);
    status->style()->polish(status);
}
QString caseStyle(bool dark) {
    const QString bg=dark?"#182237":"#ffffff";
    const QString border=dark?"#364762":"#D7E0EC";
    const QString fg=dark?"#E5ECF9":"#172B45";
    const QString muted=dark?"#A5B7CF":"#536981";
    const QString pale=dark?"#202E45":"#F1F5FA";
    const QString code=dark?"#151E2E":"#F6F9FD";
    const QString accent=dark?"#ADC4FF":"#244FC2";
    const QString active=dark?"#293F69":"#E9F0FF";
    return QString(R"css(
        #caseListFrame, #caseRightCard {
            background:%1; border:1px solid %2; border-radius:9px;
        }
        #caseListFrame QWidget, #caseRightCard QWidget { background:%1; color:%3; }
        #caseListFrame QLabel, #caseRightCard QLabel { background:transparent; }
        #caseListFrame QTableView, #caseListFrame QTableView:focus {
            border:0; padding:0; border-radius:0; gridline-color:%2; selection-color:%7;
            selection-background-color:%8; alternate-background-color:%1;
        }
        #caseListFrame QHeaderView::section, #caseLocalOverrides QHeaderView::section {
            background:%5; border:0; border-bottom:1px solid %2; color:%4;
            padding:9px 12px; font-size:13px; font-weight:normal;
        }
        #caseListFrame QTableView::item, #caseLocalOverrides::item { padding:0 10px; }
        #caseListTitle, #caseSectionTitle, #caseFormTitle, #caseModelTitle, #caseReferenceTitle {
            font-weight:700; font-size:16px; color:%3;
        }
        #caseListCount, #caseFormExplain, #caseCodeMeta, #caseOrigin { color:%4; font-size:12px; }
        #caseModeBadge { color:%7; background:%8; padding:4px 8px; border-radius:4px; font-size:12px; }
        #caseFileStrip, #caseRmSource { color:%4; background:%6; border:1px solid %2; border-radius:5px;
            padding:6px 10px; font-size:13px;
        }
        #caseRightCard #caseCode {
            background:%6; color:%3; border:1px solid %2; border-radius:6px; padding:4px 8px;
            selection-color:%3; selection-background-color:%8; font-size:13px;
        }
        #caseRightCard #caseCode QScrollBar, #caseRightCard QScrollArea { border:0; }
        #caseRightCard #caseTabBar { border:0; border-bottom:1px solid %2; border-radius:0; }
        #caseRightCard QPushButton[caseTab="true"] {
            padding:0 8px; color:%4; border:0; border-radius:0; background:transparent;
            border-bottom:2px solid transparent; min-height:35px;
        }
        #caseRightCard QPushButton[caseTab="true"][activeTab="true"] {
            color:%7; border-bottom:2px solid %7; font-weight:650;
        }
        #caseRightCard QPushButton[caseTab="true"]:hover, #caseListFrame QPushButton:hover,
        #caseRightCard QPushButton[caseLink="true"]:hover { color:%7; background:%8; }
        #caseRightCard QPushButton:disabled { color:%4; }
        #caseRightCard QPushButton[caseLink="true"], #caseListFrame QPushButton[caseLink="true"] {
            padding:4px 6px; border:0; color:%7; text-align:left; background:transparent;
        }
        #caseRightCard QPushButton[caseLink="true"]:focus, #caseListFrame QPushButton[caseLink="true"]:focus {
            border:1px solid %7;
        }
        #caseRightCard QPushButton[caseMain="true"]:enabled, #caseHeadingTools QPushButton[caseMain="true"]:enabled {
            color:white; background:#244FC2; border-color:#244FC2; font-weight:600;
        }
        #caseRightCard QPushButton[caseMain="true"]:hover:enabled, #caseHeadingTools QPushButton[caseMain="true"]:hover:enabled {
            background:#315BD1; color:white;
        }
        #caseLocalOverrides { border:0; border-radius:0; padding:0; gridline-color:%2;
            alternate-background-color:%1; selection-background-color:%8; selection-color:%7; }
        #caseRmHint, #caseFormError { font-size:12px; color:%4; }
        #caseRmHint[tone="warn"], #caseFormError[tone="warn"] {
            color:%9; background:%10; padding:8px 10px; border-radius:5px;
        }
        #caseFormError[tone="ok"] { color:%11; background:%12; padding:8px 10px; border-radius:5px; }
        #caseReferenceList { border-top:1px solid %2; }
    )css").arg(bg,border,fg,muted,pale,code,accent,active).arg(dark?"#F3D698":"#735110",dark?"#423825":"#FFF1D3",
        dark?"#AFE7D3":"#19604F",dark?"#244139":"#E1F4EF");
}
QPushButton* visualButton(const char* name,const QString& label,const char* property=nullptr) {
    auto widget=new QPushButton(label);
    widget->setObjectName(name);
    if(property) widget->setProperty(property,true);
    widget->setAutoDefault(false);
    return widget;
}
class Numbers final : public QWidget {
public:
    explicit Numbers(RmCodeView* view):QWidget(view),editor(view) {setAttribute(Qt::WA_OpaquePaintEvent);}
    QSize sizeHint() const override { return {editor->numberWidth(),0}; }
private:
    void paintEvent(QPaintEvent* event) override {editor->paintNumbers(event);}
    RmCodeView* editor;
};
class CaseSvColor final : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;
    bool dark=false;
private:
    void highlightBlock(const QString& line) override {
        static const QRegularExpression tokens(
            R"re(//.*|"(?:\\.|[^"\\])*"|\b(?:virtual|function|void|ref|endfunction|begin|end|if|else|return|int|logic|bit)\b|\b\d+(?:'[bdhoBDHO][\w]+)?|\b\w+(?=\s*\()|\.\w+)re");
        auto matches=tokens.globalMatch(line);
        while(matches.hasNext()) {
            const auto token=matches.next();
            const auto first=token.captured().front();
            QTextCharFormat style;
            if(first==u'/') style.setForeground(QColor(dark?"#A6B5CB":"#526882"));
            else if(first==u'.') style.setForeground(QColor(dark?"#82C9B9":"#2D536C"));
            else if(first.isDigit()||first==u'"') style.setForeground(QColor(dark?"#FFCF85":"#975826"));
            else if(line.mid(token.capturedEnd(),1)=="(") style.setForeground(QColor(dark?"#9DCEFF":"#264E86"));
            else {
                style.setForeground(QColor(dark?"#C1BAFF":"#244FC2"));
                style.setFontWeight(QFont::DemiBold);
            }
            setFormat(token.capturedStart(),token.capturedLength(),style);
        }
    }
};
QString ownerKey(const QJsonObject& item,const QJsonObject& identities) {
    const auto meta=item["meta"].toObject();
    const auto id=identities[caseRegistration(item)].toObject();
    if (meta["origin"]!="external") {
        // Native v4 generates a distinct definition per managed TC. Even
        // identical algorithm text must not silently turn this into a shared RM.
        return QString("managed:")+caseRegistration(item);
    }
    if (meta["multi_rm"].toBool() || meta["multi_kind"].toBool()) return {};
    const auto file=meta["rm_file"].toString();
    const auto owner=meta["rm_def_class"].toString();
    const auto method=meta["rm_fn"].toString();
    if (file.isEmpty() || owner.isEmpty() || method.isEmpty() || id["name"].toString().isEmpty()) return {};
    return QStringList{file,owner,method}.join(QChar(0x1f));
}
QString sourceText(const QJsonObject& item,const QJsonObject& identities) {
    const auto meta=item["meta"].toObject();
    const auto id=identities[caseRegistration(item)].toObject();
    const auto file=meta["rm_file"].toString(id["method_file"].toString(id["rm_file"].toString()));
    const auto implementation=meta["rm_def_class"].toString(id["inherited_from"].toString(id["implementation"].toString()));
    QStringList pieces;
    if (meta["origin"]=="external") pieces<<"手写定义";
    else pieces<<(id.isEmpty()?"未回写的 v4 用例":"本工程生成的 v4 用例");
    if (!file.isEmpty()) pieces<<file;
    if (!implementation.isEmpty()) pieces<<implementation;
    return pieces.join("  ·  ");
}
}

RmCodeView::RmCodeView(QWidget* parent):QPlainTextEdit(parent),numberArea(new Numbers(this)) {
    setObjectName("caseCode");
    setAccessibleName("参考模型预览");
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    document()->setDocumentMargin(8);
    setTabChangesFocus(false);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabStopDistance(fontMetrics().horizontalAdvance(' ')*4);
    syntax=new CaseSvColor(document());
    setReadOnly(true);
    setAcceptDrops(false);
    setAttribute(Qt::WA_InputMethodEnabled,false);
    setUndoRedoEnabled(false);
    connect(this,&QPlainTextEdit::blockCountChanged,this,[this]{updateNumberArea();});
    connect(this,&QPlainTextEdit::updateRequest,this,[this](const QRect& area,int dy){
        if(dy) numberArea->scroll(0,dy);
        else numberArea->update(0,area.y(),numberArea->width(),area.height());
        if(area.contains(viewport()->rect())) updateNumberArea();
    });
    updateNumberArea();
}

void RmCodeView::setCodeTheme(bool dark) {
    if(codeDark==dark) return;
    codeDark=dark;
    static_cast<CaseSvColor*>(syntax)->dark=dark;
    syntax->rehighlight();
    numberArea->update();
}

int RmCodeView::numberWidth() const {
    return 14+fontMetrics().horizontalAdvance(u'9')*std::max<qsizetype>(2,QString::number(blockCount()).size());
}

void RmCodeView::updateNumberArea() {
    const auto width=numberWidth();
    if (viewportMargins().left()!=width) setViewportMargins(width,0,0,0);
    const auto rect=contentsRect();
    numberArea->setGeometry(rect.left(),rect.top(),width,rect.height());
    numberArea->update();
}

void RmCodeView::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    updateNumberArea();
}

void RmCodeView::changeEvent(QEvent* event) {
    QPlainTextEdit::changeEvent(event);
    if (event->type()==QEvent::FontChange) {
        setTabStopDistance(fontMetrics().horizontalAdvance(u' ')*4);
        updateNumberArea();
    }
}

void RmCodeView::paintNumbers(QPaintEvent* event) {
    QPainter p(numberArea);
    p.fillRect(event->rect(),QColor(codeDark?"#1B2940":"#EFF4FA"));
    p.setPen(QColor(codeDark?"#ABBDD6":"#536981"));
    auto block=firstVisibleBlock();
    int top=qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    while (block.isValid() && top<=event->rect().bottom()) {
        const auto h=qRound(blockBoundingRect(block).height());
        if (block.isVisible() && top+h>=event->rect().top())
            p.drawText(0,top,numberArea->width()-6,h,Qt::AlignRight|Qt::AlignVCenter,
                       QString::number(block.blockNumber()+1));
        top+=h;
        block=block.next();
    }
}

void RmCodeView::loadText(const QString& value) {
    if (toPlainText()==value) return;
    QSignalBlocker blocker(this);
    setPlainText(value);
    updateNumberArea();
}

void RmCodeView::useEditor(bool allowEditing,const QJsonObject& dut) {
    if (allowEditing && (isReadOnly() || completionDut!=dut)) {
        if(auto filter=findChild<QObject*>("rmCompletionController",Qt::FindDirectChildrenOnly)) delete filter;
        completionDut=dut;
        completeRm(this,dut);
    } else if (!allowEditing && !isReadOnly()) {
        // Preview has no completion event filter and cannot change the document.
        if(auto filter=findChild<QObject*>("rmCompletionController",Qt::FindDirectChildrenOnly)) delete filter;
    }
    if(isReadOnly()==allowEditing) setReadOnly(!allowEditing);
    setAcceptDrops(false);
    setAttribute(Qt::WA_InputMethodEnabled,allowEditing);
    // Don't clear the undo chain just for a mode change. Read-only blocks the
    // inherited action handlers; the top-level save copies only editable text.
    if(allowEditing && !isUndoRedoEnabled()) setUndoRedoEnabled(true);
    setAccessibleName(allowEditing?"编辑指令参考模型":"参考模型只读预览");
}

QString normalizedCaseName(const QString& text) {
    auto name=text.trimmed().toLower();
    if(name.startsWith("tc_")) name.remove(0,3);
    return name;
}
QString caseRegistration(const QJsonObject& item) {
    const auto meta=item["meta"].toObject();
    if(meta["origin"]=="external")
        return meta["reg_name"].toString(item["name"].toString());
    const auto name=normalizedCaseName(item["name"].toString());
    return name.isEmpty()?QString{}:"tc_"+name;
}

CaseModelView instructionModel(const QJsonArray& cases,const QJsonObject& identities,const QString& kind) {
    CaseModelView view;
    if(kind.isEmpty()) {view.reason="请选择指令。";return view;}
    QString key;
    for(int i=0;i<cases.size();++i) {
        const auto row=cases[i].toObject();
        if(row["kind"].toString()!=kind) continue;
        const auto next=ownerKey(row,identities);
        const auto text=row["rm_code"].toString();
        if(view.affected.isEmpty()){
            key=next;
            view.text=text;
            view.source=sourceText(row,identities);
        } else if(next!=key || view.text!=text) {
            view.reason="v4 中同名指令存在多个模型定义或草稿分歧；不会自动选取或合并。请先从用例页查看实际来源。";
        }
        view.affected<<i;
    }
    if (view.affected.isEmpty()){view.reason="暂无关联用例，v4 工程没有独立的指令 RM 文件。";return view;}
    if (key.isEmpty() && view.reason.isEmpty()) view.reason="未能确认唯一 RM 定义。请从用例页查看定义。";
    if (!view.reason.isEmpty()) {view.text.clear();return view;}
    // Editing an external definition can affect cases of other instructions.
    // Include every verified referencing row in the draft; old patch logic
    // still requires its own shared-change review before writing disk SV.
    if (!key.startsWith("managed:")) for(int i=0;i<cases.size();++i) {
        if(view.affected.contains(i)) continue;
        const auto row=cases[i].toObject();
        if(ownerKey(row,identities)==key) {
            if (row["rm_code"].toString()!=view.text) {
                view.reason="不同用例对同一来源保留了不一致的草稿；请先核对定义。";
                view.text.clear();
                return view;
            }
            view.affected<<i;
        }
    }
    view.editable=true;
    return view;
}

CaseForm::CaseForm(QWidget* parent):QWidget(parent) {
    setObjectName("caseForm");
    auto layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(13);
    auto titleRow=new QHBoxLayout;
    title=plain();
    title->setObjectName("caseFormTitle");
    formBadge=plain();
    formBadge->setObjectName("caseModeBadge");
    titleRow->addWidget(title,1);
    titleRow->addWidget(formBadge);
    layout->addLayout(titleRow);
    auto labels=new QHBoxLayout;
    labels->setSpacing(10);
    name=new QLineEdit;
    name->setObjectName("caseName");
    name->setPlaceholderText("例如 tc_add_carry");
    name->setAccessibleName("用例名");
    name->setMinimumHeight(36);
    instruction=new QComboBox;
    instruction->setObjectName("caseInstruction");
    instruction->setAccessibleName("关联指令");
    instruction->setMinimumHeight(36);
    instruction->setMinimumContentsLength(8);
    instruction->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    auto nameLabel=plain("用例名");
    nameLabel->setBuddy(name);
    auto instructionLabel=plain("关联指令");
    instructionLabel->setBuddy(instruction);
    labels->addWidget(nameLabel);
    labels->addWidget(name,3);
    labels->addWidget(instructionLabel);
    labels->addWidget(instruction,1);
    layout->addLayout(labels);
    fileStrip=plain();
    fileStrip->setObjectName("caseFileStrip");
    fileStrip->setTextInteractionFlags(Qt::TextSelectableByMouse);
    fileStrip->setMinimumHeight(40);
    layout->addWidget(fileStrip);

    auto section=new QHBoxLayout;
    auto custom=plain("自定义信号");
    custom->setObjectName("caseSectionTitle");
    section->addWidget(custom,1);
    auto addOverride=visualButton("caseAddSignal","＋  添加信号","caseLink");
    section->addWidget(addOverride);
    layout->addLayout(section);
    error=plain();
    error->setObjectName("caseFormError");
    layout->addWidget(error);
    overrides=new QTableWidget(0,4);
    overrides->setObjectName("caseLocalOverrides");
    overrides->setHorizontalHeaderLabels({"信号","继承值或来源","本用例设置","操作"});
    overrides->verticalHeader()->hide();
    overrides->horizontalHeader()->setMinimumHeight(36);
    overrides->verticalHeader()->setDefaultSectionSize(42);
    overrides->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    overrides->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
    overrides->horizontalHeader()->setSectionResizeMode(3,QHeaderView::ResizeToContents);
    overrides->setSelectionBehavior(QAbstractItemView::SelectRows);
    overrides->setEditTriggers(QAbstractItemView::NoEditTriggers);
    overrides->setShowGrid(false);
    overrides->setMinimumHeight(88);
    layout->addWidget(overrides);
    connect(overrides,&QTableWidget::cellClicked,this,[this](int row,int){
        if(auto entry=overrides->item(row,0)) selectSignal(entry->text());
    });
    explain=plain();
    explain->setObjectName("caseFormExplain");
    layout->addWidget(explain);

    overrideControls=new QWidget;
    auto tools=new QGridLayout(overrideControls);
    tools->setContentsMargins(0,0,0,0);
    tools->setSpacing(7);
    connect(addOverride,&QPushButton::clicked,this,[this]{
        if(complex) return;
        overrideControls->show();
        signal->setFocus();
    });
    signal=new QComboBox;
    signal->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    signal->setMinimumContentsLength(9);
    signal->setObjectName("caseOverrideSignal");
    signal->setAccessibleName("自定义输入信号");
    signal->setEditable(true);
    signal->setInsertPolicy(QComboBox::NoInsert);
    signal->lineEdit()->setPlaceholderText("添加或选择信号");
    value=new QLineEdit;
    value->setObjectName("caseOverrideValue");
    value->setPlaceholderText("十进制值或 SV 表达式");
    setValue=new QPushButton("设置值");
    setValue->setObjectName("caseOverrideSet");
    restoreButton=new QPushButton("恢复继承");
    restoreButton->setObjectName("caseOverrideRestore");
    auto zero=new QPushButton("置 0");
    auto one=new QPushButton("置 1");
    auto more=new QPushButton("常用值");
    for (auto button : {setValue,restoreButton,zero,one,more}) button->setAutoDefault(false);
    tools->addWidget(signal,0,0,1,3);
    tools->addWidget(value,0,3,1,3);
    tools->addWidget(setValue,1,0);
    tools->addWidget(zero,1,1);
    tools->addWidget(one,1,2);
    tools->addWidget(more,1,3);
    tools->addWidget(restoreButton,1,4,1,2);
    layout->addWidget(overrideControls);

    layout->addStretch(1);
    auto buttons=new QHBoxLayout;
    buttons->addStretch();
    auto close=new QPushButton("取消");
    close->setObjectName("caseFormCancel");
    confirm=new QPushButton("添加到草稿");
    confirm->setObjectName("caseFormApply");
    confirm->setProperty("caseMain",true);
    buttons->addWidget(close);
    buttons->addWidget(confirm);
    layout->addLayout(buttons);
    connect(close,&QPushButton::clicked,this,[this]{if(cancel) cancel();});
    connect(confirm,&QPushButton::clicked,this,&CaseForm::submit);
    connect(setValue,&QPushButton::clicked,this,[this]{setOverride(value->text());});
    connect(value,&QLineEdit::returnPressed,this,[this]{setOverride(value->text());});
    connect(zero,&QPushButton::clicked,this,[this]{setOverride("0");});
    connect(one,&QPushButton::clicked,this,[this]{setOverride("1");});
    connect(restoreButton,&QPushButton::clicked,this,&CaseForm::restore);
    auto presets=new QMenu(more);
    more->setMenu(presets);
    connect(presets,&QMenu::aboutToShow,this,[this,presets]{
        presets->clear();
        const auto pin=signal->currentText().trimmed();
        for(const auto& option:casePresets(signalWidth(snapshot["dut"].toObject(),pin)))
            presets->addAction(option.title,[this,option]{setOverride(option.value);});
        if(presets->isEmpty()) {auto none=presets->addAction("没有适用的位宽预设");none->setEnabled(false);}
    });
    overrides->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(overrides,&QTableWidget::customContextMenuRequested,this,[this](const QPoint& pos){
        const auto index=overrides->indexAt(pos);
        if(!index.isValid()) return;
        selectSignal(overrides->item(index.row(),0)->text());
        QMenu menu(this);
        auto setting=menu.addAction("设置本用例值",[this]{overrideControls->show();value->setFocus();value->selectAll();});
        auto restoring=menu.addAction("恢复继承",this,&CaseForm::restore);
        setting->setEnabled(!complex && inputs.contains(signal->currentText()));
        restoring->setEnabled(setting->isEnabled());
        menu.exec(overrides->viewport()->mapToGlobal(pos));
    });
}

void CaseForm::begin(const QJsonObject& item,const QJsonObject& document,bool isNew) {
    original=item;
    snapshot=document;
    creating=isNew;
    const auto meta=item["meta"].toObject();
    complex=meta["complex_custom"].toBool();
    external=meta["origin"]=="external";
    values=item["custom"].toArray();
    inherited=meta["inherited_values"].toObject();
    visibleSignals.clear();
    inputs=portNames(document["dut"].toObject(),true);
    name->setText(item["name"].toString());
    name->setReadOnly(external);
    instruction->clear();
    if (!creating && item["kind"].toString().isEmpty()) instruction->addItem("未绑定（旧工程）",QString{});
    for(const QJsonValue value:document.value("gui")["instrs"].toArray()) {
        const auto id=value["name"].toString();
        if(!id.isEmpty() && instruction->findData(id)<0) instruction->addItem(id,id);
    }
    const auto originalKind=item["kind"].toString();
    if(!originalKind.isEmpty() && instruction->findData(originalKind)<0)
        instruction->addItem(originalKind+"（已缺失）",originalKind);
    instruction->setCurrentIndex(instruction->findData(originalKind));
    // A v4 binding change could apply the old RM to a different instruction.
    // Leave it to the grouped, reviewed two-file operation.
    instruction->setEnabled(creating);
    signal->clear();
    signal->addItems(inputs);
    signal->setCurrentIndex(-1);
    value->clear();
    setStatus({});
    overrideControls->hide();
    title->setText(creating?"新增测试用例":caseRegistration(item)+"  ·  自定义信号");
    const auto id=snapshot["_case_identities"][caseRegistration(item)].toObject();
    const auto path=meta["source_file"].toString(id["source_file"].toString());
    fileStrip->setText(path.isEmpty()?"▤   尚未生成 SV 文件":QString("▤   %1").arg(path));
    formBadge->setText(creating?"尚未生成文件":"草稿编辑");
    if (auto addSignal=findChild<QPushButton*>("caseAddSignal")) addSignal->setEnabled(!complex && !inputs.isEmpty());
    explain->setText(complex?"检测到复杂或外部赋值，保留源文件原样。请在 SV 中编辑。":
        creating?"v4 草稿按当前格式保存，暂不生成指令分组文件。自定义信号在随机化之后生效。":
        "恢复继承只移除本用例的设置。换绑只在支持分组审阅的隔离工程中开放。");
    confirm->setText(creating?"添加到草稿":"应用到草稿");
    value->setEnabled(!complex);
    signal->setEnabled(!complex);
    setValue->setEnabled(!complex);
    restoreButton->setEnabled(!complex);
    refresh();
    if(creating) name->setFocus();
}

bool CaseForm::isDirty() const {
    return name->text()!=original["name"].toString() ||
           instruction->currentData().toString()!=original["kind"].toString() ||
           values!=original["custom"].toArray() || !value->text().trimmed().isEmpty();
}

const QStringList CaseForm::existingSignals() const {
    QStringList list=visibleSignals;
    for(const QJsonValue item:values) list<<item["sig"].toString();
    for(auto i=inherited.begin();i!=inherited.end();++i) list<<i.key();
    for(const QJsonValue policy:snapshot.value("gui")["stim"].toArray()) {
        const auto pin=policy["sig"].toString();
        if(inputs.contains(pin)) list<<pin;
    }
    list.removeAll(QString{});
    list.removeDuplicates();
    return list;
}

QString CaseForm::effectiveSource(const QString& pin) const {
    const auto fromParent=inherited.value(pin).toString();
    if (!fromParent.isEmpty()) {
        const auto owner=original.value("meta")["parent_sources"][pin]["class"].toString();
        return QString("父类 %1 · %2").arg(owner,fromParent);
    }
    for (const QJsonValue strategy:snapshot.value("gui")["stim"].toArray()) {
        if (strategy["sig"].toString()!=pin) continue;
        if(strategy["typ"]=="rand") return "项目默认 · 随机";
        return QString("项目默认 · %1 %2").arg(strategy["typ"].toString(),strategy["val"].toString());
    }
    return "未设置固定值 · 由协议/随机激励决定";
}

void CaseForm::refresh() {
    const auto list=existingSignals();
    overrides->setRowCount(list.size());
    overrides->setMaximumHeight(37+qBound(2,int(list.size()),5)*42+3);
    for(int i=0;i<list.size();++i) {
        const auto pin=list[i];
        QString local="继承";
        for (const QJsonValue entry:values) if(entry["sig"].toString()==pin) {
            auto v=entry["val"].toString();
            if(v!=inherited.value(pin).toString()) local=v;
        }
        for (const auto& [col,text]:std::initializer_list<std::pair<int,QString>>{{0,pin},{1,effectiveSource(pin)},{2,local}}) {
            auto item=new QTableWidgetItem(text);
            item->setToolTip(text);
            overrides->setItem(i,col,item);
        }
        const bool hasLocal=local!="继承";
        auto action=visualButton("caseInlineOverride",hasLocal?"恢复继承":"设置值","caseLink");
        action->setEnabled(!complex && inputs.contains(pin));
        action->setAccessibleName(pin+" "+action->text());
        connect(action,&QPushButton::clicked,this,[this,pin,hasLocal]{
            selectSignal(pin);
            if(hasLocal) restore();
            else {
                overrideControls->show();
                value->setFocus();
                value->selectAll();
            }
        });
        overrides->setCellWidget(i,3,action);
    }
}

void CaseForm::selectSignal(const QString& pin) {
    if(auto i=signal->findText(pin,Qt::MatchExactly|Qt::MatchCaseSensitive);i>=0)
        signal->setCurrentIndex(i);
}

void CaseForm::setOverride(const QString& expression) {
    if(complex) return;
    const auto pin=signal->currentText().trimmed();
    if(!inputs.contains(pin)){setStatus("请选择有效的输入信号。");return;}
    const auto clean=portValue(expression,signalWidth(snapshot["dut"].toObject(),pin));
    if(!clean){setStatus("请输入有效的单行表达式，数字不可超出位宽。");return;}
    if(inherited.value(pin).toString()==*clean) {
        setStatus("此值与父类相同。v4 无法区分固定相同值与继承；请使用“恢复继承”。");
        return;
    }
    QJsonObject next{{"sig",pin},{"val",*clean}};
    bool found=false;
    for(int i=0;i<values.size();++i) if(values[i].toObject()["sig"].toString()==pin){
        if(!found){values[i]=next;found=true;}
        else values.removeAt(i--);
    }
    if(!found) values.append(next);
    visibleSignals<<pin;
    value->clear();
    setStatus({});
    refresh();
}

void CaseForm::restore() {
    if(complex) return;
    const auto pin=signal->currentText().trimmed();
    if(!inputs.contains(pin)){setStatus("请选择有效的输入信号。");return;}
    const auto fromParent=inherited.value(pin).toString();
    bool found=false;
    for(int i=0;i<values.size();++i) if(values[i].toObject()["sig"].toString()==pin){
        if(!found && !fromParent.isEmpty()) {values[i]=QJsonObject{{"sig",pin},{"val",fromParent}};found=true;}
        else values.removeAt(i--);
    }
    if(!found && !fromParent.isEmpty()) values.append(QJsonObject{{"sig",pin},{"val",fromParent}});
    visibleSignals<<pin;
    value->clear();
    setStatus(QString("已恢复 %1 的继承值；应用到草稿后生效。").arg(pin),"ok");
    refresh();
}

void CaseForm::setStatus(const QString& message,const char* tone) {
    error->setText(message);
    statusTone(error,tone);
    error->setVisible(!message.isEmpty());
}

void CaseForm::submit() {
    const auto originalName=original["name"].toString();
    const auto requestedName=normalizedCaseName(name->text());
    const bool rename=!creating && !external && name->text()!=originalName;
    const auto nextName=creating || rename?requestedName:originalName;
    const auto nextKind=instruction->currentData().toString();
    static const QRegularExpression legal("^[a-z][a-z0-9_]*$");
    if ((creating || rename) && (!legal.match(nextName).hasMatch() || nextName.startsWith("tc_"))) {
        setStatus("用例名以字母开头，只能包含字母、数字和下划线；不要重复使用 tc_ 前缀。");return;
    }
    if (creating && nextKind.isEmpty()) {setStatus("请先选择关联的指令。");return;}
    if (!value->text().trimmed().isEmpty()) {setStatus("有尚未应用的信号输入。请先点“设置值”，或清空输入。");return;}
    if (creating || rename) {
        const auto reg="tc_"+nextName;
        if (nextName=="sanity") {setStatus("tc_sanity 是保留用例名。");return;}
        const auto indexed=snapshot["_case_identities"].toObject();
        for (auto it=indexed.begin();it!=indexed.end();++it) if (it.key().compare(reg,Qt::CaseInsensitive)==0) {
            setStatus("工程中已存在同名的已注册用例。");return;
        }
        for(const auto& other:snapshot.value("gui")["cases"].toArray()) if(caseRegistration(other.toObject()).compare(reg,Qt::CaseInsensitive)==0){
            setStatus("已存在同名的用例草稿。");return;
        }
    }
    QJsonObject result=original;
    result["name"]=nextName;
    result["kind"]=nextKind;
    if(!complex && (creating || values!=original["custom"].toArray())) result["custom"]=values;
    if (creating) result["rm_code"]="";
    if(apply) apply(result);
}

int Window::caseRowNumber(const QModelIndex& index) const {
    const auto proxy=qobject_cast<QSortFilterProxyModel*>(table->model());
    if(!proxy || !index.isValid() || currentPage()!=Cases) return -1;
    return proxy->mapToSource(index).row()-offset();
}

QString Window::caseKey(const QModelIndex& index) const {
    const auto row=caseRowNumber(index);
    const auto cases=document.value("gui")["cases"].toArray();
    if(row>=0 && row<cases.size()) {
        const auto item=cases[row].toObject();
        const auto id=item["id"].toString();
        if(!id.isEmpty()) return "case-id:"+id;
        return caseRegistration(item);
    }
    return index.isValid()?index.siblingAtColumn(0).data().toString():QString{};
}

bool Window::caseRowRegistered(const QModelIndex& index) const {
    if (!index.isValid() || currentPage()!=Cases) return false;
    const auto row=caseRowNumber(index);
    const auto cases=document.value("gui")["cases"].toArray();
    const auto reg=row>=0 && row<cases.size()?caseRegistration(cases.at(row).toObject()):
        index.siblingAtColumn(0).data().toString();
    return !reg.isEmpty() && caseIdentities.value(reg)["name"].toString()==reg;
}

QModelIndexList Window::visibleCaseChecks() const {
    QModelIndexList selected;
    if (currentPage()!=Cases || checkedCases.isEmpty()) return selected;
    for(int row=0;row<table->model()->rowCount();++row) {
        const auto item=table->model()->index(row,0);
        if(checkedCases.contains(caseKey(item)) && caseRowRegistered(item)) selected<<item;
    }
    return selected;
}

bool Window::pendingCaseInput() const {
    return (caseFormOpen && caseForm && caseForm->isDirty()) || !rmDrafts.isEmpty();
}

void Window::fitCasePane() {
    auto split=findChild<QSplitter*>("studioMainSplit");
    if(!split || !caseListFrame || !caseStack) return;
    const bool cases=currentPage()==Cases && !root.isEmpty();
    const bool instruction=currentPage()==Instructions && rmOpen && !root.isEmpty();
    const bool batch=cases && !caseFormOpen && checkedCases.size()>1;
    const bool local=cases || instruction;
    const int mode=local?(batch?3:instruction?2:1):0;
    const auto orientation=local && !batch && width()>=1050?Qt::Horizontal:Qt::Vertical;
    const bool dark=theme==1 || (theme==2 && qApp->palette().color(QPalette::Window).lightness()<128);
    const bool changed=caseSurface!=mode || split->orientation()!=orientation;
    const int display=local && !batch && orientation==Qt::Horizontal?currentPage():-1;
    if(caseColumnPresentation!=display) {
        const QSignalBlocker header(table->horizontalHeader());
        if(caseColumnPresentation==currentPage()) {
            for(auto column:caseAutoHiddenColumns) table->showColumn(column);
            for(auto it=caseColumnWidths.begin();it!=caseColumnWidths.end();++it) table->setColumnWidth(it.key(),it.value());
        }
        caseAutoHiddenColumns.clear();
        caseColumnWidths.clear();
        caseColumnPresentation=display;
    }
    table->setProperty("caseCompactColumns",display==Cases);
    table->setProperty("instructionRmCompactColumns",display==Instructions);
    if (display>=0 && !restoringView) {
        const QSignalBlocker header(table->horizontalHeader());
        const auto hideColumn=[this](int column) {
            if (column<table->model()->columnCount() && !table->isColumnHidden(column)) {
                caseAutoHiddenColumns.insert(column);
                table->hideColumn(column);
            }
        };
        if(cases) for(int column:{2,3}) hideColumn(column);
        else if (instruction) {
            for(int column=3;column<table->model()->columnCount();++column) hideColumn(column);
            for (int column=0;column<qMin(3,table->model()->columnCount());++column) {
                const auto target=QList<int>{122,67,70}.at(column);
                if(table->columnWidth(column)>target && !caseColumnWidths.contains(column)) {
                    caseColumnWidths[column]=table->columnWidth(column);
                    table->setColumnWidth(column,target);
                }
            }
        }
    }
    if(caseSurface!=mode || caseVisualDark!=dark) {
        const auto css=caseStyle(dark);
        caseVisualDark=dark;
        caseListFrame->setObjectName(local?"caseListFrame":"caseUnwrappedList");
        caseListFrame->setStyleSheet(local?css:QString{});
        codeBox->setStyleSheet(css);
        static_cast<RmCodeView*>(code)->setCodeTheme(dark);
        if(caseHeadingTools) caseHeadingTools->setStyleSheet(css);
        table->setAlternatingRowColors(!local);
        split->setHandleWidth(local?16:9);
        auto tableLayout=caseListFrame->layout();
        tableLayout->setContentsMargins(local?1:0,local?1:0,local?1:0,local?1:0);
        codeBox->layout()->setContentsMargins(18,16,18,16);
    }
    caseSurface=mode;
    caseListHead->setVisible(local);
    caseReferences->setVisible(instruction);
    if(auto pocket=caseListFrame->findChild<QWidget*>("caseTablePocket")) {
        auto list=qobject_cast<QVBoxLayout*>(caseListFrame->layout());
        pocket->setMaximumHeight(instruction?39+qBound(1,table->model()->rowCount(),6)*(compact?32:height()<610?37:45)
                                            :QWIDGETSIZE_MAX);
        list->setStretch(1,instruction?0:1);
        list->setStretch(3,instruction?1:0);
    }
    if(instruction || cases) codeBox->show();
    if(local) {
        if(inspector) inspector->hide();
        if(path) path->hide();
    }
    if (caseHeadingTools) caseHeadingTools->setVisible(local || currentPage()==Instructions);
    if (auto filterRow=findChild<QWidget*>("sharedSearch"))
        if(local) filterRow->setVisible(caseSearchExpanded || !filter->text().isEmpty());
    if (auto propertyTool=findChild<QPushButton*>("toggleInfo"))
        if(local) propertyTool->hide();
    if(auto toolbar=findChild<QToolBar*>("editorTools"))
        if(caseHeadingTools) toolbar->setVisible(!local && currentPage()==Instructions && !configSurface);

    if(instruction) caseListLabel->setText("指令");
    else caseListLabel->setText(batch?"选择回归范围":"用例列表");
    if (local) {
        auto header=table->horizontalHeader();
        auto rowsHeader=table->verticalHeader();
        header->setMinimumHeight(37);
        if(!rowsHeader->property("caseRowHeight").isValid()) rowsHeader->setProperty("caseRowHeight",rowsHeader->defaultSectionSize());
        rowsHeader->setDefaultSectionSize(compact?32:height()<610?37:45);
    } else {
        auto header=table->horizontalHeader();
        auto rowsHeader=table->verticalHeader();
        header->setMinimumHeight(0);
        if(rowsHeader->property("caseRowHeight").isValid()) {
            rowsHeader->setDefaultSectionSize(rowsHeader->property("caseRowHeight").toInt());
            rowsHeader->setProperty("caseRowHeight",QVariant{});
        }
    }
    if(!changed) return;
    if(split->orientation()!=orientation) split->setOrientation(orientation);
    if(orientation==Qt::Horizontal) {
        const auto sizeList=[this,split,mode,instruction]{
            if(mode!=caseSurface || split->orientation()!=Qt::Horizontal) return;
            const auto preferred=viewState?viewState->layout(instruction?u"instructions":u"cases",viewNarrow).sections:QList<int>{};
            const int target=preferred.size()==3 && preferred[0]>0 && preferred[1]==0 && preferred[2]>0?
                qBound(220,preferred[0],qMax(split->width()-300,220)):instruction?264:324;
            const int extent=qMax(split->width(),target+300);
            split->setSizes({target,0,extent-target-16});
        };
        sizeList();
        // A newly hidden shared inspector can widen the canvas after this
        // call. Anchor the reference-size card after that layout completes.
        QTimer::singleShot(0,split,sizeList);
    } else if (batch) split->setSizes({230,0,360});
    else if (local) split->setSizes({195,0,360});
}

void Window::initCaseControls(QToolBar* toolbar) {
    auto headingRow=findChild<QHBoxLayout*>("workspaceHeadingRow");
    if(!headingRow && pageLayout) for(int i=0;i<pageLayout->count();++i)
        if(auto row=qobject_cast<QHBoxLayout*>(pageLayout->itemAt(i)->layout());row&&row->indexOf(heading)>=0) {
            headingRow=row;
            break;
        }
    QHBoxLayout* tools=nullptr;
    if(headingRow) {
        caseHeadingTools=new QWidget;
        caseHeadingTools->setObjectName("caseHeadingTools");
        tools=new QHBoxLayout(caseHeadingTools);
        tools->setContentsMargins(0,0,0,0);
        tools->setSpacing(8);
        headingRow->addWidget(caseHeadingTools);
        caseHeadingTools->hide();
    }
    auto action=[toolbar,tools](const char* name,const QString& text,const char* style=nullptr) {
        auto button=visualButton(name,text,style);
        if (tools) {
            tools->addWidget(button);
            button->hide();
        } else {
            auto item=toolbar->addWidget(button);
            item->setVisible(false);
        }
        return button;
    };
    caseAddShortcut=action("caseAddShortcut","＋  新增用例");
    connect(caseAddShortcut,&QPushButton::clicked,this,[this]{add->click();});
    rmTools=action("instructionRmTools","参考模型");
    caseRun=action("runCurrentCase","▷  运行当前用例");
    caseRegression=action("runSelectedCases","回归所选","caseMain");
    clearHiddenCases=action("clearHiddenCases","清除隐藏选择","caseLink");
    connect(rmTools,&QPushButton::clicked,this,[this]{
        rmOpen=!rmOpen;
        if (!rmOpen) rmEditMode=false;
        refreshCasePane();
        updateLayout();
    });
    connect(caseRun,&QPushButton::clicked,this,[this]{
        const auto indexes=table->selectionModel()->selectedRows();
        if (indexes.size()==1) runCaseRows(indexes,false);
    });
    connect(caseRegression,&QPushButton::clicked,this,[this]{
        const auto selected=visibleCaseChecks();
        if(!checkedCases.isEmpty() && selected.size()!=checkedCases.size())
            return report("部分已勾选用例因筛选或版本变化不可见。请先清除隐藏选择。");
        runCaseRows(checkedCases.isEmpty()?table->selectionModel()->selectedRows():selected,true);
    });
    connect(clearHiddenCases,&QPushButton::clicked,this,[this]{
        QSet<QString> keep;
        for(const auto& index:visibleCaseChecks()) keep.insert(caseKey(index));
        checkedCases=keep;
        updateCaseControls();
        refreshCasePane();
    });
}

void Window::updateCaseControls() {
    if(!caseRun || !rmTools) return;
    const auto toolbar=findChild<QToolBar*>("editorTools");
    if(!toolbar) return;
    const int page=currentPage();
    const bool active=!root.isEmpty() && !busy;
    const auto selected=table->selectionModel()->selectedRows();
    const auto checks=visibleCaseChecks();
    const auto hidden=checkedCases.size()-checks.size();
    if(caseHeadingTools) {
        caseAddShortcut->setVisible(page==Cases);
        rmTools->setVisible(page==Instructions && !rmOpen && !configSurface);
        caseRun->setVisible(page==Cases);
        caseRegression->setVisible(page==Cases);
        clearHiddenCases->setVisible(page==Cases && hidden>0);
    }
    for(const auto item:toolbar->actions()) {
        const auto widget=toolbar->widgetForAction(item);
        if(widget==rmTools) item->setVisible(page==Instructions);
        else if(widget==caseRun || widget==caseRegression || widget==caseAddShortcut) item->setVisible(page==Cases);
        else if(widget==clearHiddenCases) item->setVisible(page==Cases && hidden>0);
    }
    rmTools->setEnabled(active && table->currentIndex().isValid());
    if(page!=Cases) return;
    const auto batch=checkedCases.isEmpty()?selected:checks;
    const auto validBatch=!batch.isEmpty() && std::all_of(batch.begin(),batch.end(),[this](const QModelIndex& index){
        return caseRowRegistered(index);
    });
    const bool enabled=active && !caseFormOpen && bool(caseRunHandler);
    caseAddShortcut->setEnabled(active && !caseFormOpen);
    caseRun->setEnabled(enabled && selected.size()==1 && caseRowRegistered(selected.first()));
    caseRegression->setEnabled(enabled && hidden==0 && validBatch);
    caseRegression->setText(batch.isEmpty()?QString("回归所选"):QString("回归所选 (%1)").arg(batch.size()));
    clearHiddenCases->setText(QString("清除隐藏 (%1)").arg(hidden));
    clearHiddenCases->setToolTip(QString("另有 %1 个已勾选用例因筛选或磁盘版本变化而不可见。").arg(hidden));
    caseRegression->setToolTip(hidden>0?clearHiddenCases->toolTip():
        validBatch?QString{}:QString("请只选择磁盘已注册的用例。"));
    caseRun->setToolTip(caseRun->isEnabled()?QString{}:QString("请单选一个磁盘已注册的用例。"));
    if(caseListCount) caseListCount->setText(checkedCases.size()>1?
        QString("已选 %1 / %2").arg(checks.size()).arg(table->model()->rowCount()):
        QString("已显示 %1 项").arg(table->model()->rowCount()));
    if(caseStack) {
        const bool wasBatch=caseSurface==3;
        fitCasePane();
        if (wasBatch || caseSurface==3) refreshCasePane();
    }
}

void Window::runCaseRows(const QModelIndexList& indexes,bool regression) {
    if(busy || root.isEmpty() || !caseRunHandler || indexes.isEmpty()) return;
    QStringList names;
    const auto cases=document.value("gui")["cases"].toArray();
    for(const auto& index:indexes) {
        if(!index.isValid()) return;
        const auto row=caseRowNumber(index);
        const auto reg=row>=0 && row<cases.size()?caseRegistration(cases[row].toObject()):
            index.siblingAtColumn(0).data().toString();
        if(reg.isEmpty() || caseIdentities.value(reg)["name"].toString()!=reg)
            return report("选择包含未回写或未注册的用例；没有启动。");
        if(!names.contains(reg)) names<<reg;
    }
    if(regression || names.size()==1) caseRunHandler(names,regression);
}

void Window::appendCaseActions(QMenu& menu,const QModelIndex& index) {
    if(currentPage()!=Cases) return;
    if(!index.isValid()) {
        auto newCase=menu.addAction("新增用例",add,&QPushButton::click);
        auto pasteCase=menu.addAction("粘贴并校验用例配置",paste,&QPushButton::click);
        newCase->setEnabled(add->isEnabled()&&!caseFormOpen);
        pasteCase->setEnabled(paste->isEnabled()&&!caseFormOpen);
        return;
    }
    const auto row=index.siblingAtColumn(0);
    auto selection=table->selectionModel()->selectedRows();
    if(!selection.contains(row)) {
        table->setCurrentIndex(row);
        table->selectRow(row.row());
        selection={row};
    } else {
        table->selectionModel()->setCurrentIndex(row,QItemSelectionModel::NoUpdate);
    }
    const QPersistentModelIndex chosen(row);
    const auto explicitlyChecked=visibleCaseChecks();
    const auto hidden=checkedCases.size()-explicitlyChecked.size();
    if(!checkedCases.isEmpty()) selection=explicitlyChecked;
    QList<QPersistentModelIndex> frozen;
    for (const auto& selected:selection) frozen<<QPersistentModelIndex(selected);
    auto single=menu.addAction("仅运行这一用例",[this,chosen]{if(chosen.isValid()) runCaseRows({chosen},false);});
    auto multiple=menu.addAction(QString("回归所选 %1 项").arg(selection.size()),
        [this,frozen]{
            QModelIndexList indices;
            for(const auto& item:frozen) {
                if(!item.isValid()) return report("用例列表已刷新，请重新选择。");
                indices<<QModelIndex(item);
            }
            runCaseRows(indices,true);
        });
    single->setEnabled(!busy && !caseFormOpen && bool(caseRunHandler) && caseRowRegistered(row));
    multiple->setEnabled(!busy && !caseFormOpen && bool(caseRunHandler) && !selection.isEmpty() && hidden==0 &&
                         std::all_of(selection.begin(),selection.end(),[this](const QModelIndex& i){return caseRowRegistered(i);}));
    if(hidden>0) {
        auto clear=menu.addAction(QString("清除 %1 个隐藏选择").arg(hidden),clearHiddenCases,&QPushButton::click);
        clear->setEnabled(!caseFormOpen);
    }
    menu.addSeparator();
    auto config=menu.addAction("配置本用例的自定义信号",[this,chosen]{
        if(chosen.isValid()) {table->selectRow(chosen.row());beginCaseForm(false);}
    });
    config->setEnabled(!busy && !caseFormOpen && caseRowNumber(row)>=0);
    auto source=menu.addAction("查看所属指令和 RM",[this,chosen]{
        if(chosen.isValid()) {
            table->selectionModel()->setCurrentIndex(chosen,QItemSelectionModel::NoUpdate);
            jumpToInstructionRm();
        }
    });
    source->setEnabled(!busy && !caseFormOpen && !row.siblingAtColumn(1).data().toString().isEmpty());
    menu.addAction("查看回归历史",this,[this]{ selectPage(History); });
    menu.addAction("复制注册名",this,[this,chosen]{
        if(!chosen.isValid()) return;
        const auto index=caseRowNumber(chosen);
        const auto cases=document.value("gui")["cases"].toArray();
        const auto name=index>=0 && index<cases.size()?caseRegistration(cases[index].toObject()):chosen.data().toString();
        if(!name.isEmpty()) QApplication::clipboard()->setText(name);
    });
    menu.addSeparator();
    auto pasteCase=menu.addAction("粘贴并校验用例配置",paste,&QPushButton::click);
    pasteCase->setEnabled(paste->isEnabled()&&!caseFormOpen);
    auto removeCase=menu.addAction("从草稿删除",remove,&QPushButton::click);
    removeCase->setEnabled(remove->isEnabled()&&!caseFormOpen);
}

void Window::initCaseModelPane(QVBoxLayout* layout) {
    auto split=findChild<QSplitter*>("studioMainSplit");
    caseListFrame=new QWidget;
    caseListFrame->setAttribute(Qt::WA_StyledBackground,true);
    auto listLayout=new QVBoxLayout(caseListFrame);
    listLayout->setContentsMargins(0,0,0,0);
    listLayout->setSpacing(0);
    caseListHead=new QWidget;
    auto listHead=new QHBoxLayout(caseListHead);
    listHead->setContentsMargins(15,11,12,10);
    listHead->setSpacing(7);
    caseListLabel=plain("用例列表");
    caseListLabel->setObjectName("caseListTitle");
    listHead->addWidget(caseListLabel,1);
    caseListCount=plain();
    caseListCount->setObjectName("caseListCount");
    listHead->addWidget(caseListCount);
    caseSearch=visualButton("caseListSearch","⌕","caseLink");
    caseSearch->setToolTip("筛选当前列表  Ctrl+F");
    caseSearch->setAccessibleName("筛选当前列表");
    listHead->addWidget(caseSearch);
    connect(caseSearch,&QPushButton::clicked,this,[this]{
        caseSearchExpanded=!caseSearchExpanded;
        fitCasePane();
        if(caseSearchExpanded) {filter->setFocus();filter->selectAll();}
    });
    listLayout->addWidget(caseListHead);
    if(split && split->indexOf(table)==0) split->replaceWidget(0,caseListFrame);
    auto pocket=new QWidget;
    pocket->setObjectName("caseTablePocket");
    auto pocketLayout=new QVBoxLayout(pocket);
    pocketLayout->setContentsMargins(0,0,0,0);
    pocketLayout->setSpacing(0);
    pocketLayout->addWidget(table);
    listLayout->addWidget(pocket,1);
    caseReferences=new QFrame(caseListFrame);
    caseReferences->setObjectName("caseReferenceList");
    auto references=new QVBoxLayout(caseReferences);
    references->setContentsMargins(15,12,15,13);
    references->setSpacing(6);
    auto refsTitle=plain("引用此模型的用例");
    refsTitle->setObjectName("caseReferenceTitle");
    references->addWidget(refsTitle);
    auto refs=plain();
    refs->setObjectName("caseReferenceNames");
    refs->setTextInteractionFlags(Qt::TextSelectableByMouse);
    references->addWidget(refs);
    listLayout->addWidget(caseReferences);
    listLayout->addStretch(0);
    caseListHead->hide();
    caseReferences->hide();
    if(auto search=findChild<QWidget*>("sharedSearch")) connect(filter,&QLineEdit::textChanged,search,[this,search](const QString& text){
        if((currentPage()==Cases || (currentPage()==Instructions && rmOpen)) && !text.isEmpty()) search->show();
    });

    codeBox->setObjectName("caseRightCard");
    codeBox->setAttribute(Qt::WA_StyledBackground,true);
    layout->setContentsMargins(18,16,18,16);
    layout->setSpacing(0);
    caption->hide(); // local headings stand inside the card rather than above it
    caseStack=new QStackedWidget;
    caseStack->setMinimumHeight(110);
    caseStack->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Ignored);
    layout->addWidget(caseStack,1);
    auto panel=new QWidget;
    panel->setObjectName("caseModelPanel");
    auto modelLayout=new QVBoxLayout(panel);
    modelLayout->setContentsMargins(0,0,0,0);
    modelLayout->setSpacing(13);

    caseRmTitle=plain();
    caseRmTitle->setObjectName("caseModelTitle");
    modelLayout->addWidget(caseRmTitle);
    auto tabs=new QFrame;
    tabs->setObjectName("caseTabBar");
    auto controls=new QHBoxLayout(tabs);
    controls->setContentsMargins(0,0,0,0);
    controls->setSpacing(13);
    rmEdit=visualButton("instructionRmEdit","编辑 RM","caseTab");
    rmPreview=visualButton("instructionRmPreview","预览 RM","caseTab");
    rmApply=visualButton("instructionRmApply","应用到草稿","caseMain");
    rmDiscard=visualButton("instructionRmDiscard","取消编辑");
    rmTemplate=visualButton("instructionRmTemplate","生成模板");
    rmBack=visualButton("returnToCase","←  返回用例");
    rmJump=visualButton("caseRmJump","前往编辑","caseMain");
    caseTabValues=visualButton("caseTabValues","自定义信号","caseTab");
    caseTabPreview=visualButton("caseTabPreview","参考模型 · 只读","caseTab");
    rmTabTiming=visualButton("instructionTimingTab","条件与时序","caseTab");
    for(auto tab:{caseTabValues,caseTabPreview,rmTabTiming,rmEdit,rmPreview}) controls->addWidget(tab);
    controls->addStretch(1);
    if (caseHeadingTools) {
        auto row=qobject_cast<QHBoxLayout*>(caseHeadingTools->layout());
        row->addWidget(rmBack);
        rmBack->hide();
    } else controls->addWidget(rmBack);
    modelLayout->addWidget(tabs);
    auto sourceRow=new QHBoxLayout;
    sourceRow->setObjectName("caseModelSourceRow");
    caseRmOrigin=plain();
    caseRmOrigin->setObjectName("caseOrigin");
    sourceRow->addWidget(caseRmOrigin,1);
    sourceRow->addWidget(rmJump);
    modelLayout->addLayout(sourceRow);
    caseRmSource=plain();
    // Keep the legacy object identity for testing/source-copy actions.
    caseRmSource->setObjectName("caseRmSource");
    caseRmSource->setProperty("caseFile",true);
    caseRmSource->setTextInteractionFlags(Qt::TextSelectableByMouse);
    caseRmSource->setMinimumHeight(42);
    modelLayout->addWidget(caseRmSource);
    auto identityToggle=visualButton("caseIdentityToggle","ⓘ  来源详情","caseLink");
    identityToggle->setCheckable(true);
    sourceRow->insertWidget(1,identityToggle);
    auto identityDetails=plain();
    identityDetails->setObjectName("caseFileStrip");
    identityDetails->setTextInteractionFlags(Qt::TextSelectableByMouse);
    identityDetails->hide();
    modelLayout->addWidget(identityDetails);
    connect(identityToggle,&QPushButton::toggled,identityDetails,&QWidget::setVisible);
    code=new RmCodeView(panel);
    code->setFixedHeight(236);
    modelLayout->addWidget(code);
    caseRmFormat=plain();
    caseRmFormat->setObjectName("caseCodeMeta");
    modelLayout->addWidget(caseRmFormat);
    caseRmHint=plain();
    caseRmHint->setObjectName("caseRmHint");
    modelLayout->addWidget(caseRmHint);
    auto buttons=new QHBoxLayout;
    buttons->addWidget(rmTemplate);
    buttons->addStretch(1);
    buttons->addWidget(rmDiscard);
    buttons->addWidget(rmApply);
    modelLayout->addLayout(buttons);
    modelLayout->addStretch(1);
    auto modelScroll=new QScrollArea;
    modelScroll->setObjectName("caseModelScroll");
    modelScroll->setWidgetResizable(true);
    modelScroll->setFrameShape(QFrame::NoFrame);
    modelScroll->setWidget(panel);
    caseStack->addWidget(modelScroll);
    auto scroll=new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    caseForm=new CaseForm;
    scroll->setWidget(caseForm);
    caseStack->addWidget(scroll);
    auto batchPanel=new QWidget;
    batchPanel->setObjectName("caseBatchSettings");
    auto batchLayout=new QVBoxLayout(batchPanel);
    batchLayout->setContentsMargins(0,0,0,0);
    batchLayout->setSpacing(12);
    auto batchHeading=new QHBoxLayout;
    auto batchTitle=plain("回归设置");
    batchTitle->setObjectName("caseSectionTitle");
    batchHeading->addWidget(batchTitle,1);
    auto stage=visualButton("caseBatchOptions","设置种子与并行数","caseMain");
    batchHeading->addWidget(stage);
    batchLayout->addLayout(batchHeading);
    auto batchNames=plain();
    batchNames->setObjectName("caseFileStrip");
    batchNames->setMinimumHeight(42);
    batchNames->setTextInteractionFlags(Qt::TextSelectableByMouse);
    batchLayout->addWidget(batchNames);
    auto batchState=plain();
    batchState->setObjectName("caseBatchState");
    batchLayout->addWidget(batchState);
    auto batchHint=plain("继续到运行页后可配置种子、并行数、事务数、波形及覆盖率。这里只固定所选用例，不会启动仿真。");
    batchHint->setObjectName("caseFormExplain");
    batchLayout->addWidget(batchHint);
    batchLayout->addStretch(1);
    caseStack->addWidget(batchPanel);
    connect(stage,&QPushButton::clicked,this,[this]{
        if(busy || caseFormOpen || checkedCases.size()<2) return;
        const auto rows=visibleCaseChecks();
        if(rows.size()!=checkedCases.size()) return report("先清除隐藏或已失效的勾选，才能配置回归。");
        const auto cases=document.value("gui")["cases"].toArray();
        QStringList names;
        for (const auto& row:rows) {
            if(!caseRowRegistered(row)) return report("选择包含未回写或未注册的用例。");
            const auto index=caseRowNumber(row);
            const auto name=index>=0 && index<cases.size()?caseRegistration(cases[index].toObject()):
                row.siblingAtColumn(0).data().toString();
            if(!name.isEmpty() && !names.contains(name)) names<<name;
        }
        if(names.size()!=rows.size()) return report("选中项注册名存在冲突；未打开回归配置。");
        dispatchRun(names,true,false);
    });

    connect(caseTabValues,&QPushButton::clicked,this,[this]{beginCaseForm(false);});
    connect(rmTabTiming,&QPushButton::clicked,rmTools,&QPushButton::click);
    connect(rmJump,&QPushButton::clicked,this,&Window::jumpToInstructionRm);
    connect(rmBack,&QPushButton::clicked,this,&Window::returnToCase);
    connect(rmEdit,&QPushButton::clicked,this,[this]{rmEditMode=true;refreshCasePane();code->setFocus();});
    connect(rmPreview,&QPushButton::clicked,this,[this]{rmEditMode=false;refreshCasePane();});
    connect(rmApply,&QPushButton::clicked,this,&Window::applyInstructionRm);
    connect(rmDiscard,&QPushButton::clicked,this,[this]{
        rmDrafts.remove(activeRmKey);
        rmDraftBases.remove(activeRmKey);
        refreshCasePane();
    });
    connect(code,&QPlainTextEdit::textChanged,this,[this]{
        if(currentPage()!=Instructions || activeRmKey.isEmpty() || code->isReadOnly()) return;
        const auto model=instructionModel(document.value("gui")["cases"].toArray(),caseIdentities,activeRmKey);
        if(!model.editable) return;
        const auto edited=code->toPlainText();
        if(model.text==edited) {
            rmDrafts.remove(activeRmKey);
            rmDraftBases.remove(activeRmKey);
        } else {
            if(!rmDraftBases.contains(activeRmKey)) rmDraftBases[activeRmKey]=model.text;
            rmDrafts[activeRmKey]=edited;
        }
        rmApply->setEnabled(rmDrafts.contains(activeRmKey));
        rmDiscard->setEnabled(rmDrafts.contains(activeRmKey));
    });
    connect(rmTemplate,&QPushButton::clicked,this,[this]{
        const auto cases=document.value("gui")["cases"].toArray();
        const auto model=instructionModel(cases,caseIdentities,activeRmKey);
        if(!model.editable || model.affected.isEmpty() || code->isReadOnly() || !code->toPlainText().isEmpty()) return;
        try {
            const auto data=QJsonDocument(document.value("gui")["instrs"].toArray()).toJson().toStdString();
            const auto item=QJsonDocument(cases[model.affected.first()].toObject()).toJson().toStdString();
            code->insertPlainText(QString::fromStdString(rm_template(data,item)));
        } catch(const std::exception& err) { report(QString::fromUtf8(err.what())); }
    });
    caseForm->cancel=[this]{
        caseFormOpen=false;
        refreshCasePane();
        updateCaseControls();
    };
    caseForm->apply=[this](const QJsonObject& next) {
        if(!caseFormOpen || busy || root!=formRoot || document["_revision"]!=formRevision)
            return report("磁盘版本已变，保留表单供核对；本次没有改动草稿。");
        auto cases=document.value("gui")["cases"].toArray();
        if(!caseFormCreating && (formIndex<0 || formIndex>=cases.size() || cases[formIndex].toObject()!=formBefore))
            return report("该用例在表单打开后已变；未覆盖。请重新打开配置。");
        const auto kind=next["kind"].toString();
        if (caseFormCreating) {
            const auto instrs=document.value("gui")["instrs"].toArray();
            if(!std::any_of(instrs.begin(),instrs.end(),[&](QJsonValue item){return item["name"].toString()==kind;}))
                return report("关联指令已变；未新增用例。");
            const auto reg=caseRegistration(next);
            if (caseIdentities.contains(reg) || std::any_of(cases.begin(),cases.end(),[&](const auto& item){
                return caseRegistration(item.toObject()).compare(reg,Qt::CaseInsensitive)==0;
            })) return report("用例名已存在；未新增用例。");
            cases.append(next);
        } else cases[formIndex]=next;
        caseFormOpen=false;
        change(Cases,"cases",cases);
        const auto name=next["name"].toString();
        for(int row=0;row<table->model()->rowCount();++row) {
            const auto idx=table->model()->index(row,0);
            if(idx.data().toString()==name){
                table->selectionModel()->select(idx,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
                table->selectionModel()->setCurrentIndex(idx,QItemSelectionModel::NoUpdate);
                table->scrollTo(idx);
                break;
            }
        }
        refreshCasePane();
        updateCaseControls();
        report("用例已应用到草稿，未写入 SV。");
    };
}

void Window::beginCaseForm(bool creating,const QJsonObject& copied) {
    if(currentPage()!=Cases || !caseForm || root.isEmpty() || busy) return;
    if(caseFormOpen && caseForm->isDirty()) return report("先应用或取消当前用例表单。");
    const auto rows=table->selectionModel()->selectedRows();
    formIndex=creating?-1:rows.size()==1?caseRowNumber(rows.first()):-1;
    const auto cases=document.value("gui")["cases"].toArray();
    if(!creating && (formIndex<0 || formIndex>=cases.size())) return;
    formBefore=creating?copied:cases[formIndex].toObject();
    const auto dut=document["dut"].toObject();
    if(creating && formBefore.contains("custom")) {
        const auto allowed=portNames(dut,true);
        auto input=formBefore["custom"].toArray();
        QJsonArray cleaned;
        QSet<QString> pins;
        for(const QJsonValue item:input) {
            const auto name=item["sig"].toString();
            const auto expr=item["val"].toString();
            const auto value=allowed.contains(name)?portValue(expr,signalWidth(dut,name)):std::nullopt;
            if(!value || pins.contains(name)) return report("粘贴的自定义信号含无效表达式或重复信号；未导入。");
            pins.insert(name);
            cleaned.append(QJsonObject{{"sig",name},{"val",*value}});
        }
        formBefore["custom"]=cleaned;
    }
    formRoot=root;
    formRevision=document["_revision"];
    caseFormOpen=true;
    caseFormCreating=creating;
    auto snapshot=document;
    snapshot["_case_identities"]=caseIdentities;
    caseForm->begin(formBefore,snapshot,creating);
    refreshCasePane();
    updateCaseControls();
}

void Window::refreshCasePane() {
    if(!caseStack || !code) return;
    if(root!=paneRoot) {
        checkedCases.clear();
        caseReturn={};
        caseFormOpen=false;
        rmOpen=false;
        rmEditMode=false;
        rmDrafts.clear();
        rmDraftBases.clear();
        caseSearchExpanded=false;
        paneRoot=root;
    }
    fitCasePane();
    const int page=currentPage();
    const auto idx=table->currentIndex();
    const bool instruction=page==Instructions;
    const bool cases=page==Cases;
    if (instruction) {
        rmTools->setText(rmOpen?"条件与时序":"参考模型");
        timing->setVisible(!rmOpen && !root.isEmpty() && configTimingOpen);
        sampleBox->setVisible(!rmOpen && !root.isEmpty() && !configTimingOpen);
    }
    const bool batch=cases && !caseFormOpen && checkedCases.size()>1;
    codeBox->setVisible(!root.isEmpty() && (cases || (instruction && rmOpen)));
    if(!(cases || (instruction && rmOpen)) || root.isEmpty()) {
        static_cast<RmCodeView*>(code)->useEditor(false);
        activeRmKey.clear();
        if(rmBack) rmBack->hide();
        return;
    }
    if(caseListCount) {
        if(instruction) caseListCount->setText(QString("共 %1 条").arg(table->model()->rowCount()));
        else if(!batch) caseListCount->setText(QString("已显示 %1 项").arg(table->model()->rowCount()));
    }
    caseStack->setCurrentIndex(batch?2:cases && caseFormOpen?1:0);
    if(cases && caseFormOpen) {
        rmBack->hide();
        return;
    }
    if (batch) {
        static_cast<RmCodeView*>(code)->useEditor(false);
        activeRmKey.clear();
        if(auto panel=caseStack->currentWidget()) {
            const auto selection=visibleCaseChecks();
            const auto cases=document.value("gui")["cases"].toArray();
            QStringList names;
            for(const auto& row:selection) {
                const int index=caseRowNumber(row);
                names<<(index>=0&&index<cases.size()?caseRegistration(cases[index].toObject()):
                    row.siblingAtColumn(0).data().toString());
            }
            panel->findChild<QLabel*>("caseFileStrip")->setText(names.isEmpty()?"未选中可运行的用例":
                QString("▤   %1").arg(names.join("    ·    ")));
            const auto hidden=checkedCases.size()-selection.size();
            panel->findChild<QLabel*>("caseBatchState")->setText(hidden?
                QString("⚠  有 %1 个勾选因筛选或版本变化不可见，请先清除。").arg(hidden):
                QString("✓  已勾选 %1 个注册用例。启动前仍会核对磁盘上的 SV。").arg(selection.size()));
            panel->findChild<QPushButton*>("caseBatchOptions")->setEnabled(!busy && hidden==0 && selection.size()>1);
        }
        return;
    }

    auto view=static_cast<RmCodeView*>(code);
    activeRmKey.clear();
    rmEdit->setVisible(instruction);
    rmPreview->setVisible(instruction);
    rmTabTiming->setVisible(instruction);
    caseTabValues->setVisible(cases);
    caseTabPreview->setVisible(cases);
    rmBack->setVisible(instruction && caseReturn.root==root && !caseReturn.key.isEmpty());
    rmJump->setVisible(cases);
    rmApply->setVisible(instruction);
    rmDiscard->setVisible(instruction);
    rmTemplate->setVisible(instruction);
    const auto available=document.value("gui")["cases"].toArray();
    if(auto modelPanel=caseStack->currentWidget()->findChild<QWidget*>("caseModelPanel");
       modelPanel && modelPanel->layout()) {
        auto panelLayout=qobject_cast<QVBoxLayout*>(modelPanel->layout());
        const int desiredTitle=instruction?1:0;
        if(panelLayout && panelLayout->indexOf(caseRmTitle)!=desiredTitle) {
            panelLayout->removeWidget(caseRmTitle);
            panelLayout->insertWidget(desiredTitle,caseRmTitle);
        }
    }
    if(cases) {
        const int row=caseRowNumber(idx);
        const auto item=row>=0 && row<available.size()?available[row].toObject():QJsonObject{};
        const auto kind=item["kind"].toString();
        const auto name=idx.isValid()?idx.siblingAtColumn(0).data().toString():QString{};
        const auto registration=caseRegistration(item);
        caseRmTitle->setText(name.isEmpty()?"参考模型":(registration.isEmpty()?name:registration)+
            (kind.isEmpty()?QString{}:"   ·   "+kind));
        caseTabValues->setEnabled(!item.isEmpty()&&!busy);
        caseTabPreview->setEnabled(true);
        tabState(caseTabPreview,true);
        code->setFixedHeight(237);
        const auto model=instructionModel(available,caseIdentities,kind);
        const bool linked=model.editable && model.affected.contains(row);
        rmJump->setText(linked?"✎  前往编辑":"查看所属指令");
        rmJump->setEnabled(!kind.isEmpty()&&!busy);
        view->useEditor(false);
        view->loadText(item["rm_code"].toString());
        view->setPlaceholderText(item.isEmpty()?"选择业务用例查看其参考模型。":"没有可预览的函数；请核对磁盘定义和检查位。");
        const bool draft=!history->isClean() || document.value("gui")["draft"].toBool();
        caseRmSource->setText(item.isEmpty()?"▤   模板示例或未选择用例":"▤   "+sourceText(item,caseIdentities)+
            (draft?"  ·  显示工作区草稿":"  ·  显示磁盘版本"));
        caseRmOrigin->setText(linked?QString("由 %1 指令维护，%2 个用例引用此定义").arg(kind).arg(model.affected.size()):
            kind.isEmpty()?"没有可确认的指令定义":QString("关联 %1 指令 · 按本用例真实来源预览").arg(kind));
        caseRmFormat->setText("♧  只读    ·    语法 SV    ·    缩进 4 空格    ·    UTF-8");
        if(auto* button=caseStack->currentWidget()->findChild<QPushButton*>("caseIdentityToggle")) {
            auto card=caseStack->currentWidget();
            const auto id=caseIdentities[registration.isEmpty()?name:registration].toObject();
            const auto definition=[&id](const char* label,const char* name,const char* path) {
                return QString("%1：%2  ·  %3").arg(QString::fromUtf8(label),
                    id[name].toString("未识别"),id[path].toString("文件未识别"));
            };
            auto details=card->findChildren<QLabel*>("caseFileStrip");
            if(!details.isEmpty()) {
                const auto value=definition("用例","name","source_file")+'\n'+
                    definition("RM 基类","base","base_file")+'\n'+
                    definition("RM 实现","implementation","rm_file")+'\n'+
                    definition("计算方法继承自","inherited_from","method_file");
                details.first()->setText(value);
                button->setVisible(!id.isEmpty());
                details.first()->setVisible(!id.isEmpty() && button->isChecked());
            }
        }
        statusTone(caseRmHint,"neutral");
        caseRmHint->setText(linked?QString{}:"不会把其他同指令的定义当成本用例的模型。");
        caseRmHint->setVisible(!caseRmHint->text().isEmpty());
        return;
    }
    activeRmKey=idx.siblingAtColumn(0).data().toString();
    if(auto* button=caseStack->currentWidget()->findChild<QPushButton*>("caseIdentityToggle")){
        button->setChecked(false);
        button->hide();
    }
    const auto model=instructionModel(available,caseIdentities,activeRmKey);
    const auto pending=rmDrafts.contains(activeRmKey);
    const bool conflict=pending && (!model.editable || rmDraftBases[activeRmKey]!=model.text);
    const bool writable=model.editable && !conflict && !busy;
    caseRmTitle->setText(activeRmKey.isEmpty()?"参考模型":activeRmKey+"  ·  参考模型");
    tabState(rmEdit,rmEditMode);
    tabState(rmPreview,!rmEditMode);
    rmEdit->setEnabled(writable);
    rmPreview->setEnabled(true);
    rmApply->setEnabled(writable && pending && rmEditMode);
    rmDiscard->setEnabled(pending);
    rmTemplate->setEnabled(writable && rmEditMode && !pending && model.text.isEmpty());
    view->loadText(pending?rmDrafts[activeRmKey]:model.text);
    view->useEditor(writable && rmEditMode,document["dut"].toObject());
    code->setFixedHeight(236);
    view->setPlaceholderText("没有已确认的算法。可编辑时用“生成模板”开始。");
    caseRmSource->setText(model.source.isEmpty()?"▤   未确认来源":"▤   "+model.source+(pending?"  ·  暂存，尚未应用到草稿":""));
    QStringList affected;
    for(int i:model.affected) affected<<caseRegistration(available[i].toObject());
    if(auto refs=caseReferences->findChild<QLabel*>("caseReferenceNames")) {
        refs->setText(affected.isEmpty()?"没有已确认的引用":affected.join(u'\n'));
        refs->setToolTip(affected.join(u'\n'));
    }
    if(auto title=caseReferences->findChild<QLabel*>("caseReferenceTitle"))
        title->setText(model.editable?"引用此模型的用例":"关联指令的用例 · 未合并定义");
    caseRmOrigin->setText(writable?(rmEditMode?"可编辑 · 更改先应用为草稿":"只读预览 · 仅检查本次编辑"):
                                  "只读 · 当前指令没有可确认的单一模型定义");
    caseRmFormat->setText(rmEditMode?"Tab / Enter 接受候选    ·    输入停顿 150 ms 后提示    ·    UTF-8":
        "来自当前工作区    ·    未写入磁盘    ·    4 空格    ·    UTF-8");
    statusTone(caseRmHint,"warn");
    caseRmHint->setText(conflict?"⚠  基线已变，保留输入但不能覆盖。请复制后取消这份编辑。":
        model.reason.isEmpty()?QString("⚠  回写将影响 %1，提交前请审阅。").arg(affected.join("、")):model.reason);
    caseRmHint->setVisible(!caseRmHint->text().isEmpty());
}

void Window::applyInstructionRm() {
    if(currentPage()!=Instructions || activeRmKey.isEmpty() || !rmDrafts.contains(activeRmKey) || busy) return;
    auto cases=document.value("gui")["cases"].toArray();
    const auto model=instructionModel(cases,caseIdentities,activeRmKey);
    if(!model.editable || model.text!=rmDraftBases[activeRmKey])
        return report("参考模型来源或内容已变；未覆盖草稿。");
    const auto anchor=activeRmKey;
    const auto next=rmDrafts.take(anchor);
    rmDraftBases.remove(anchor);
    for(int row:model.affected) {
        auto item=cases[row].toObject();
        item["rm_code"]=next;
        cases[row]=item;
    }
    // The existing core preview is responsible for validating SV signatures and
    // confirming shared definitions. This operation only updates working state.
    change(Instructions,"cases",cases);
    for(int r=0;r<table->model()->rowCount();++r) {
        const auto row=table->model()->index(r,0);
        if(row.data().toString()==anchor){table->setCurrentIndex(row);table->selectRow(r);break;}
    }
    refreshCasePane();
    report("参考模型已应用到草稿；没有写入磁盘 SV。");
}

void Window::jumpToInstructionRm() {
    const auto current=table->currentIndex();
    const auto index=caseRowNumber(current);
    const auto cases=document.value("gui")["cases"].toArray();
    if(index<0 || index>=cases.size() || busy || caseFormOpen) return;
    const auto kind=cases.at(index)["kind"].toString();
    if(kind.isEmpty()) return;
    caseReturn={root,caseKey(current),filter->text(),{},table->verticalScrollBar()->value(),current.row()};
    for(const auto& selected:table->selectionModel()->selectedRows()) caseReturn.selection<<caseKey(selected);
    rmOpen=true;
    rmEditMode=instructionModel(cases,caseIdentities,kind).editable;
    selectPage(Instructions);
    auto locate=[this,&kind]() {
        for(int row=0;row<table->model()->rowCount();++row) {
            const auto next=table->model()->index(row,0);
            if(next.data().toString()==kind){table->setCurrentIndex(next);table->selectRow(row);table->scrollTo(next);return true;}
        }
        return false;
    };
    if(!locate()) {filter->clear();if(!locate()) report("未找到该用例的所属指令。");}
    refreshCasePane();
}

void Window::returnToCase() {
    if(caseReturn.root!=root || busy || caseReturn.key.isEmpty()) return;
    const auto saved=caseReturn;
    caseReturn={};
    selectPage(Cases);
    filter->setText(saved.filter);
    table->selectionModel()->clearSelection();
    QModelIndex target;
    for(int row=0;row<table->model()->rowCount();++row) {
        const auto index=table->model()->index(row,0);
        const auto key=caseKey(index);
        if(saved.selection.contains(key)) table->selectionModel()->select(index,QItemSelectionModel::Select|QItemSelectionModel::Rows);
        if(key==saved.key) target=index;
    }
    if(target.isValid()) {
        table->selectionModel()->setCurrentIndex(target,QItemSelectionModel::NoUpdate);
        if(!table->selectionModel()->isRowSelected(target.row(),{}))
            table->selectionModel()->select(target,QItemSelectionModel::Select|QItemSelectionModel::Rows);
    } else {
        const auto fallback=std::clamp(saved.row,0,std::max(0,table->model()->rowCount()-1));
        table->selectRow(fallback);
        report("原用例已不可见；定位到当前筛选结果中最近的一项。");
    }
    table->verticalScrollBar()->setValue(saved.scroll);
    refreshCasePane();
}

}
