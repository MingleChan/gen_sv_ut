#include "gui/pages/conditions.hpp"
#include <QScopedValueRollback>
#include <QJsonArray>
#include <optional>
#include "core/condition_config.hpp"
#include "gui/editor.hpp"
#include "gui/quick_values.hpp"
#include <QtWidgets>
#include <set>

namespace svut::desktop {
namespace {
class Candidates final : public QAbstractTableModel {
    QStringList names;
    SignalWidths widths;
public:
    using QAbstractTableModel::QAbstractTableModel;
    void replace(const QStringList& entries,const QJsonObject& dto) {
        beginResetModel();
        names=entries; widths.reset(dto);
        endResetModel();
    }
    int rowCount(const QModelIndex& parent={}) const override {return parent.isValid()?0:names.size();}
    int columnCount(const QModelIndex& parent={}) const override {return parent.isValid()?0:2;}
    Qt::ItemFlags flags(const QModelIndex& i) const override {
        return i.isValid()?Qt::ItemIsSelectable|Qt::ItemIsEnabled:Qt::NoItemFlags;
    }
    QVariant headerData(int i,Qt::Orientation axis,int role) const override {
        return axis==Qt::Horizontal && role==Qt::DisplayRole?
            QVariant(i==0?"信号名":"位宽"):QVariant{};
    }
    QVariant data(const QModelIndex& i,int role) const override {
        if (!i.isValid() || i.row()>=names.size() || (role!=Qt::DisplayRole && role!=Qt::ToolTipRole)) return {};
        const auto& name=names.at(i.row());
        if (!i.column()) return name;
        const int bits=widths.width(name);
        return bits?QVariant(bits):QVariant("未知");
    }
};
class CandidatePaint final:public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter,const QStyleOptionViewItem& opt,const QModelIndex& item) const override {
        const bool active=opt.state.testFlag(QStyle::State_Selected);
        const bool dark=opt.palette.text().color().lightness()>128;
        painter->save();
        if(active) painter->fillRect(opt.rect,QColor(dark?"#182B4B":"#EBF2FF"));
        if(active && !item.column()) painter->fillRect(opt.rect.left(),opt.rect.top(),3,opt.rect.height(),QColor(dark?"#3B82F6":"#1D4ED8"));
        const auto color=QColor(dark?"#1E2C42":"#E2E7F0");
        painter->setPen(color);
        if(item.row()!=item.model()->rowCount()-1)
            painter->drawLine(opt.rect.bottomLeft(),opt.rect.bottomRight());
        auto font=QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font.setPixelSize(opt.font.pixelSize()>0?opt.font.pixelSize()-1:13);
        painter->setFont(font);
        painter->setPen(active?QColor(dark?"#60A5FA":"#1D4ED8"):opt.palette.text().color());
        const auto rect=opt.rect.adjusted(12,0,-5,0);
        painter->drawText(rect,Qt::AlignVCenter|Qt::AlignLeft,
            QFontMetrics(font).elidedText(item.data().toString(),Qt::ElideRight,rect.width()));
        painter->restore();
    }
};
QPushButton* push(const QString& text,const char* name) {
    auto b=new QPushButton(text);
    b->setObjectName(name);
    b->setAutoDefault(false);
    return b;
}
QLabel* title(const QString& text) {
    auto l=new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    return l;
}
}

ConditionsPage::ConditionsPage(QWidget* parent):QWidget(parent) {
    setObjectName("conditionEditorPanel");
    auto layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(10);

    // Zone 1: Independent Project-Global Input Sampling Section
    // Mounted at top of Instructions page by Window (above Instruction List),
    // and stays inline here when ConditionsPage is used standalone in unit tests.
    samplingSection=new QWidget;
    samplingSection->setObjectName("globalSamplingSection");
    auto samplingRoot=new QVBoxLayout(samplingSection);
    samplingRoot->setContentsMargins(0,0,0,0);
    samplingRoot->setSpacing(10);

    auto globalCard=new QFrame;
    globalCard->setObjectName("globalSamplingCard");
    globalCard->setProperty("configCard",true);
    auto globalLayout=new QVBoxLayout(globalCard);
    globalLayout->setContentsMargins(14,8,14,8);
    globalLayout->setSpacing(6);

    auto samplingHeader=new QHBoxLayout;
    samplingHeader->setSpacing(8);
    auto samplingTitle=title("输入采样条件");
    samplingTitle->setProperty("configTitle",true);
    samplingHeader->addWidget(samplingTitle);
    auto globalBadge=title("工程全局 · 独立于指令");
    globalBadge->setToolTip("所有指令共用同一个输入采样条件（is_in_handshake），不随所选指令变化");
    globalBadge->setProperty("configBadge","emerald");
    samplingHeader->addWidget(globalBadge);
    samplingHeader->addStretch(1);
    sampleInsertBtn=push("+ 插入输入信号 ▾","samplingInsertPin");
    sampleInsertBtn->setProperty("configAction","secondary");
    sampleInsertBtn->setFixedHeight(28);
    sampleInsertBtn->setMenu(new QMenu(sampleInsertBtn));
    samplingHeader->addWidget(sampleInsertBtn);
    generate=push("从已选指令生成…","merge");
    generate->setProperty("configAction","secondary");
    generate->setFixedHeight(28);
    samplingHeader->addWidget(generate);
    globalLayout->addLayout(samplingHeader);

    auto sampleInputRow=new QHBoxLayout;
    sampleInputRow->setSpacing(6);
    sample=new QLineEdit;
    sample->setObjectName("sampling");
    sample->setAccessibleName("输入采样条件");
    sample->setPlaceholderText("留空使用默认采样条件（用于 is_in_handshake）");
    sample->setProperty("configCode",true);
    sample->setFixedHeight(32);
    sampleInputRow->addWidget(sample,1);
    for (QString symbol:{"&&","||","!","(",")"}) {
        auto b=push(QString(symbol).replace("&","&&"),"samplingOperator");
        b->setProperty("operator",symbol);
        b->setProperty("configAction","operator");
        b->setFixedHeight(30);
        b->setFocusPolicy(Qt::NoFocus);
        sampleInputRow->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,symbol]{
            insertInto(sample,symbol=="!" || symbol=="(" || symbol==")"?symbol:" "+symbol+" ");
        });
    }
    globalLayout->addLayout(sampleInputRow);

    batchBox=new QWidget;
    auto batch=new QHBoxLayout(batchBox);
    batch->setContentsMargins(0,0,0,0);
    batch->addWidget(title("已选 DUT 输入"));
    for (int n:{0,1}) {
        auto b=push(QString("全部置 %1").arg(n),n?"samplingGroupOne":"samplingGroupZero");
        batch->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,n]{previewBatch(n);});
    }
    auto all=push("全部候选","conditionAllInputs");
    batch->addWidget(all);
    batch->addStretch(1);
    globalLayout->addWidget(batchBox);
    batchBox->hide();
    connect(all,&QPushButton::clicked,this,[this]{subset.clear();batchBox->hide();rebuildCandidates();});

    auto actionLine=new QHBoxLayout;
    actionLine->setSpacing(8);
    auto clock=title("采样时序   mon_cb · 请在接口源文件核对   ·   用于 is_in_handshake");
    clock->setProperty("configMuted",true);
    clock->setWordWrap(true);
    sampleClock=clock;
    sampleCancel=push("取消采样","conditionCancelSampling");
    sampleCancel->setFixedHeight(30);
    sampleApply=push("应用采样","conditionApplySampling");
    sampleApply->setProperty("configAction","primary");
    sampleApply->setFixedHeight(30);
    actionLine->addWidget(clock,1);
    actionLine->addWidget(sampleCancel);
    actionLine->addWidget(sampleApply);
    globalLayout->addLayout(actionLine);
    samplingRoot->addWidget(globalCard);

    auto genCard=new QFrame;
    genCard->setObjectName("conditionGeneratePanel");
    genCard->setProperty("configCard",true);
    generateBox=genCard;
    auto gen=new QVBoxLayout(generateBox);
    gen->setContentsMargins(16,14,16,14);
    gen->setSpacing(10);
    auto genHeader=new QHBoxLayout;
    auto genTitle=title("从已选指令首拍生成全局采样条件");
    genTitle->setProperty("configTitle",true);
    genHeader->addWidget(genTitle);
    auto pending=title("预览 · 未应用");
    pending->setProperty("configBadge","amber");
    genHeader->addWidget(pending);
    genHeader->addStretch(1);
    generationDetails=title({});
    generationDetails->setProperty("configMuted",true);
    genHeader->addWidget(generationDetails);
    gen->addLayout(genHeader);
    group=new QComboBox(generateBox);
    group->setObjectName("conditionGroup");
    group->addItems({"||","&&"});
    group->hide();
    method=new QComboBox(generateBox);
    method->setObjectName("conditionMergeMode");
    method->addItems({"保留原值","替换","与原值 ||","与原值 &&"});
    method->hide();
    auto makeChips=[&](QHBoxLayout* row,QComboBox* combo,const char* id) {
        for(int i=0;i<combo->count();++i){
            auto b=push(QString(combo->itemText(i)).replace("&","&&"),id);
            b->setProperty("configAction","choice");
            b->setCheckable(true);
            b->setChecked(i==combo->currentIndex());
            b->setFixedHeight(32);
            row->addWidget(b);
            connect(b,&QPushButton::clicked,this,[this,combo,i]{combo->setCurrentIndex(i);syncGenerationButtons();});
        }
    };
    auto options=new QHBoxLayout;
    options->addWidget(title("组内连接"));
    makeChips(options,group,"conditionGroupChoice");
    sourceOrder=title({});
    sourceOrder->setProperty("configMuted",true);
    sourceOrder->setWordWrap(true);
    options->addWidget(sourceOrder,1);
    gen->addLayout(options);
    auto oldRow=new QHBoxLayout;
    oldRow->addWidget(title("原采样值"));
    oldText=title({});
    oldText->setProperty("configCode",true);
    oldText->setWordWrap(true);
    oldText->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    oldRow->addWidget(oldText,1);
    makeChips(oldRow,method,"conditionMergeChoice");
    gen->addLayout(oldRow);
    auto resultFrame=new QFrame;
    resultFrame->setProperty("configInset",true);
    auto resultLayout=new QVBoxLayout(resultFrame);
    resultLayout->setContentsMargins(14,10,14,8);
    resultLayout->setSpacing(4);
    auto resultTitle=title("生成结果");
    resultTitle->setProperty("configTitle",true);
    resultLayout->addWidget(resultTitle);
    generated=new QPlainTextEdit;
    generated->setReadOnly(true);
    generated->setObjectName("conditionGenerated");
    generated->setProperty("configCode",true);
    generated->setFixedHeight(32);
    generated->setFrameShape(QFrame::NoFrame);
    resultLayout->addWidget(generated);
    gen->addWidget(resultFrame);
    generationNotice=title({});
    generationNotice->setProperty("configNotice","info");
    generationNotice->setWordWrap(true);
    gen->addWidget(generationNotice);
    auto generateActions=new QHBoxLayout;
    auto noteGen=title("不会修改所选指令的首拍条件。");
    noteGen->setProperty("configMuted",true);
    generateActions->addWidget(noteGen,1);
    auto rejectGeneration=push("取消","conditionCancelGeneration");
    acceptGeneration=push("应用到采样条件","conditionApplyGeneration");
    acceptGeneration->setProperty("configAction","primary");
    generateActions->addWidget(rejectGeneration);
    generateActions->addWidget(acceptGeneration);
    gen->addLayout(generateActions);
    samplingRoot->addWidget(generateBox);
    generateBox->hide();

    layout->addWidget(samplingSection);

    // Zone 3: Current Instruction First-Beat Condition + Read-Only Input Candidates
    editorBox=new QWidget;
    auto main=new QBoxLayout(QBoxLayout::LeftToRight,editorBox);
    main->setContentsMargins(0,0,0,0);
    main->setSpacing(12);
    layout->addWidget(editorBox,1);
    const auto card=[&](int stretch) {
        auto frame=new QFrame;
        frame->setProperty("configCard",true);
        auto content=new QVBoxLayout(frame);
        content->setContentsMargins(14,10,14,10);
        content->setSpacing(7);
        main->addWidget(frame,stretch);
        return content;
    };
    auto fields=card(600), pins=card(400);
    auto firstHeading=new QHBoxLayout;
    headLabel=title("首拍条件");
    headLabel->setProperty("configTitle",true);
    firstHeading->addWidget(headLabel);
    auto scope=title("仅当前指令");
    scope->setProperty("configBadge","blue");
    firstHeading->addWidget(scope);
    firstHeading->addStretch(1);
    fields->addLayout(firstHeading);

    head=new QLineEdit;
    head->setObjectName("expression");
    head->setAccessibleName("首拍条件");
    head->setPlaceholderText("空值沿用当前指令的默认首拍");
    head->setProperty("configCode",true);
    head->setFixedHeight(34);
    fields->addWidget(head);
    auto signs=new QHBoxLayout;
    signs->setSpacing(4);
    fields->addLayout(signs);
    for (QString symbol:{"&&","||","!","(",")","==","===","!=","!=="}) {
        auto b=push(QString(symbol).replace("&","&&"),"conditionOperator");
        b->setProperty("operator",symbol);
        b->setProperty("configAction","operator");
        b->setFixedHeight(28);
        b->setFocusPolicy(Qt::NoFocus);
        signs->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,symbol]{
            insert(symbol=="!" || symbol=="(" || symbol==")"?symbol:" "+symbol+" ");
        });
    }
    signs->addStretch(1);
    auto headHint=title("用于判断该指令首拍触发条件，与上方全局输入采样条件相互独立。");
    headHint->setProperty("configMuted",true);
    headHint->setWordWrap(true);
    fields->addWidget(headHint);

    auto note=new QFrame;
    note->setObjectName("conditionNotice");
    note->setProperty("configNotice","success");
    notice=note;
    auto noteLayout=new QHBoxLayout(note);
    noteLayout->setContentsMargins(12,6,12,6);
    message=title({});
    message->setObjectName("conditionError");
    message->setWordWrap(true);
    noteLayout->addWidget(message,1);
    undoSampling=push("撤销","conditionUndo");
    undoSampling->setProperty("configAction","link");
    noteLayout->addWidget(undoSampling);
    connect(undoSampling,&QPushButton::clicked,this,[this]{
        if (undoEdit) undoEdit();
        showMessage({});
    });
    note->hide();
    fields->addWidget(note);

    orphanDrafts=new QWidget;
    orphanDrafts->setObjectName("conditionOrphans");
    auto orphanLayout=new QVBoxLayout(orphanDrafts);
    orphanLayout->setContentsMargins(0,0,0,0);
    auto orphanHint=title("有首拍草稿失去所属指令，不能直接应用。");
    orphanHint->setWordWrap(true);
    orphanLayout->addWidget(orphanHint);
    orphanChoice=new QComboBox;
    orphanChoice->setAccessibleName("失去所属指令的首拍草稿");
    orphanLayout->addWidget(orphanChoice);
    auto actions=new QHBoxLayout;
    auto copyOrphan=push("复制草稿","conditionCopyOrphan");
    auto discardOrphan=push("仅丢弃此草稿","conditionDiscardOrphan");
    actions->addWidget(copyOrphan);
    actions->addWidget(discardOrphan);
    actions->addStretch(1);
    orphanLayout->addLayout(actions);
    orphanDrafts->hide();
    fields->addWidget(orphanDrafts);
    connect(copyOrphan,&QPushButton::clicked,this,[this]{resolveOrphan(false);});
    connect(discardOrphan,&QPushButton::clicked,this,[this]{resolveOrphan(true);});

    fields->addStretch(1);
    auto headActions=new QHBoxLayout;
    headActions->addStretch(1);
    cancel=push("取消首拍","conditionCancel");
    cancel->setFixedHeight(30);
    apply=push("应用首拍","conditionApply");
    apply->setProperty("configAction","primary");
    apply->setFixedHeight(30);
    headActions->addWidget(cancel);
    headActions->addWidget(apply);
    fields->addLayout(headActions);

    auto pinTitle=new QHBoxLayout;
    auto candidateTitle=title("输入候选");
    candidateTitle->setProperty("configTitle",true);
    pinTitle->addWidget(candidateTitle);
    auto lock=title("只读");
    lock->setProperty("configBadge","neutral");
    pinTitle->addWidget(lock);
    pinTitle->addStretch(1);
    auto pinInsert=push("插入","conditionInsert");
    pinInsert->setProperty("configAction","secondary");
    pinInsert->setFixedHeight(28);
    pinActions<<pinInsert;
    pinTitle->addWidget(pinInsert);
    pins->addLayout(pinTitle);
    search=new QLineEdit;
    search->setObjectName("conditionSearch");
    search->setPlaceholderText("筛选输入信号");
    search->setClearButtonEnabled(true);
    search->setAccessibleName("筛选输入候选");
    search->setFixedHeight(30);
    pins->addWidget(search);
    candidates=new QTableView;
    candidates->setObjectName("conditionPins");
    candidates->setProperty("configCompactTable",true);
    candidates->setSelectionBehavior(QAbstractItemView::SelectRows);
    candidates->setSelectionMode(QAbstractItemView::SingleSelection);
    candidates->setEditTriggers(QAbstractItemView::NoEditTriggers);
    candidates->setDragDropMode(QAbstractItemView::NoDragDrop);
    candidates->setAcceptDrops(false);
    candidates->setShowGrid(false);
    candidates->setItemDelegate(new CandidatePaint(candidates));
    candidates->verticalHeader()->hide();
    candidates->verticalHeader()->setDefaultSectionSize(28);
    candidates->setModel(new Candidates(candidates));
    candidates->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft|Qt::AlignVCenter);
    candidates->horizontalHeader()->setFixedHeight(28);
    candidates->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
    candidates->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Fixed);
    candidates->horizontalHeader()->resizeSection(1,52);
    candidates->setMinimumHeight(96);
    candidates->setMaximumHeight(240);
    candidates->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
    candidates->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    pins->addWidget(candidates,1);
    auto comparisons=new QHBoxLayout;
    comparisons->setSpacing(6);
    pins->addLayout(comparisons);
    const auto addValue=[&](const char* label,const char* id,const QString& val) {
        auto b=push(label,id);
        b->setFixedHeight(28);
        pinActions<<b;
        comparisons->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,val]{
            const auto name=chosen();
            const int w=signalWidth(dut,name);
            if (const auto v=portValue(val,w)) insert(comparePort(name,w,*v));
        });
    };
    addValue("= 1","conditionOne","1");
    addValue("= 0","conditionZero","0");
    addValue("全 1","conditionAllOnes","'1");
    custom=push("指定值","conditionCustom");
    custom->setFixedHeight(28);
    custom->setCheckable(true);
    pinActions<<custom;
    comparisons->addWidget(custom);
    comparisons->addStretch(1);
    customValue=new QLineEdit;
    customValue->setObjectName("conditionCustomValue");
    customValue->setPlaceholderText("实际比较值，回车插入");
    customValue->hide();
    pins->addWidget(customValue);
    auto candidateHint=title("双击名称插入到上次编辑的光标位置（首拍条件或全局采样条件）。");
    candidateHint->setProperty("configMuted",true);
    candidateHint->setWordWrap(true);
    pins->addWidget(candidateHint);
    pins->addStretch(0);
    connect(custom,&QPushButton::toggled,customValue,&QLineEdit::setVisible);
    connect(customValue,&QLineEdit::returnPressed,this,[this]{
        const auto name=chosen();
        if (name.isEmpty()) return;
        const auto w=signalWidth(dut,name);
        if (const auto val=portValue(customValue->text(),w)) insert(comparePort(name,w,*val));
        else showMessage("指定值为空或超出位宽");
    });

    connect(search,&QLineEdit::textChanged,this,[this]{rebuildCandidates();});
    connect(candidates,&QTableView::doubleClicked,this,[this](const QModelIndex& i){
        if (i.isValid() && i.column()==0) insert(i.data().toString());
    });
    connect(pinInsert,&QPushButton::clicked,this,[this]{insert(chosen());});

    candidates->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(candidates,&QTableView::customContextMenuRequested,this,[this](const QPoint& point){
        const auto index=candidates->indexAt(point).siblingAtColumn(0);
        QMenu menu(candidates);
        menu.addAction("筛选候选信号",[this]{search->show();search->setFocus();});
        if (!index.isValid()) {menu.exec(candidates->viewport()->mapToGlobal(point));return;}
        const auto pin=index.data().toString();
        auto place=menu.addAction("插入信号",[this,pin]{insert(pin);});
        place->setEnabled(target && target->isEnabled());
        menu.addAction("复制信号名",[pin]{QApplication::clipboard()->setText(pin);});
        menu.exec(candidates->viewport()->mapToGlobal(point));
    });
    connect(candidates->selectionModel(),&QItemSelectionModel::currentChanged,this,[this]{updateButtons();});
    for (auto line:{head,sample}) {
        const auto rememberPosition=[this,line]{
            if (!synchronizing && line->hasFocus()) {
                focusChanged(line);
                storeDraft(line,false);
            }
        };
        connect(line,&QLineEdit::cursorPositionChanged,this,rememberPosition);
        connect(line,&QLineEdit::selectionChanged,this,rememberPosition);
        connect(line,&QLineEdit::textEdited,this,[this,line]{
            focusChanged(line);
            storeDraft(line,true);
            if (generateBox->isVisible()) {closeGeneration();showMessage("条件有修改，请重新生成预览");}
            updateButtons();
        });
    }
    connect(qApp,&QApplication::focusChanged,this,[this](QWidget*,QWidget* now){
        if (now==head || now==sample) focusChanged(static_cast<QLineEdit*>(now));
    });
    connect(generate,&QPushButton::clicked,this,[this]{batchValue=-1;previewGeneration(true);});
    connect(group,&QComboBox::currentIndexChanged,this,[this]{if(!generateBox->isHidden()) previewGeneration(false);});
    connect(method,&QComboBox::currentIndexChanged,this,[this]{if(!generateBox->isHidden()) previewGeneration(false);});
    connect(rejectGeneration,&QPushButton::clicked,this,&ConditionsPage::closeGeneration);
    connect(acceptGeneration,&QPushButton::clicked,this,[this]{
        const auto before=previewSources;
        const auto old=previewOld,value=previewValue;
        const auto initialProject=previewProject;
        const auto initialRevision=previewRevision;
        previewGeneration(false);
        if (!acceptGeneration->isEnabled() || before!=previewSources || old!=previewOld || value!=previewValue ||
            initialProject!=root || initialRevision!=revision) {
            closeGeneration();
            showMessage("预览来源有变化，请重新生成");
            return;
        }
        closeGeneration();
        applyField(sample,value);
    });
    connect(apply,&QPushButton::clicked,this,[this]{applyField(head,head->text());});
    connect(sampleApply,&QPushButton::clicked,this,[this]{applyField(sample,sample->text());});
    connect(cancel,&QPushButton::clicked,this,[this]{cancelField(head);});
    connect(sampleCancel,&QPushButton::clicked,this,[this]{cancelField(sample);});
    connect(head,&QLineEdit::returnPressed,apply,&QPushButton::click);
    connect(sample,&QLineEdit::returnPressed,sampleApply,&QPushButton::click);
}
void ConditionsPage::syncGenerationButtons() {
    for (const auto& [id,combo]:QList<QPair<QString,QComboBox*>>{{"conditionGroupChoice",group},{"conditionMergeChoice",method}}) {
        const auto buttons=generateBox->findChildren<QPushButton*>(id);
        for(qsizetype i=0;i<buttons.size();++i) buttons.at(i)->setChecked(i==combo->currentIndex());
    }
}
void ConditionsPage::showMessage(const QString& text,bool success,bool withUndo) {
    message->setText(text);
    notice->setProperty("configNotice",success?"success":"info");
    notice->style()->unpolish(notice);
    notice->style()->polish(notice);
    undoSampling->setVisible(withUndo);
    notice->setVisible(!text.isEmpty());
}
void ConditionsPage::closeGeneration() {
    generateBox->hide();
    editorBox->show();
    updateButtons();
}
void ConditionsPage::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    auto* cards=static_cast<QBoxLayout*>(editorBox->layout());
    const int needed=cards->itemAt(0)->minimumSize().width()+cards->itemAt(1)->minimumSize().width()+cards->spacing();
    cards->setDirection(e->size().width()>=qMax(600,needed+4)?
                        QBoxLayout::LeftToRight:QBoxLayout::TopToBottom);
}
QString ConditionsPage::chosen() const {
    return candidates->currentIndex().siblingAtColumn(0).data().toString();
}
void ConditionsPage::focusChanged(QLineEdit* line) {
    target=line;
    cursorAt=line->cursorPosition();
    selectionAt=line->selectionStart();
    selectionLength=line->selectedText().size();
}
void ConditionsPage::insertInto(QLineEdit* editor,const QString& value) {
    if (!editor || !editor->isEnabled() || value.isEmpty()) return;
    if (target!=editor) focusChanged(editor);
    if (selectionAt>=0 && selectionAt+selectionLength<=editor->text().size())
        editor->setSelection(selectionAt,selectionLength);
    else editor->setCursorPosition(qMin(cursorAt,int(editor->text().size())));
    editor->insert(value);
    storeDraft(editor,true);
    editor->setFocus();
    focusChanged(editor);
    updateButtons();
}
void ConditionsPage::insert(const QString& value) {
    insertInto(target,value);
}
void ConditionsPage::rebuildSamplingPinMenu() {
    if (!sampleInsertBtn || !sampleInsertBtn->menu()) return;
    auto* menu=sampleInsertBtn->menu();
    menu->clear();
    SignalWidths widths;
    widths.reset(dut);
    for (const auto& pin:std::as_const(inputOrder)) {
        const int w=widths.width(pin);
        const QString text=w>0?QString("%1   (%2 bit)").arg(pin).arg(w):pin;
        menu->addAction(text,this,[this,pin]{ insertInto(sample,pin); });
    }
    sampleInsertBtn->setEnabled(!root.isEmpty() && !inputOrder.isEmpty());
}
void ConditionsPage::rebuildCandidates() {
    const auto previous=chosen();
    QStringList names;
    const QSet<QString> selected(subset.cbegin(),subset.cend());
    const auto query=search->text().trimmed();
    for (const auto& pin:std::as_const(inputOrder))
        if ((selected.isEmpty()||selected.contains(pin)) && pin.contains(query,Qt::CaseInsensitive))
            names<<pin;
    auto model=static_cast<Candidates*>(candidates->model());
    model->replace(names,dut);
    if (!names.isEmpty()) candidates->setCurrentIndex(model->index(qMax(0,int(names.indexOf(previous))),0));
    updateButtons();
}
const ConditionsPage::Draft* ConditionsPage::draft(const QString& name) const {
    const auto project=drafts.constFind(root);
    if (project==drafts.cend()) return nullptr;
    const auto item=project.value().constFind(name);
    return item==project.value().cend()?nullptr:&item.value();
}
ConditionsPage::EditBase ConditionsPage::base(const QString& name) const {
    return {root,name,name.isEmpty()?loadedSample:loadedHead,revision};
}
bool ConditionsPage::matches(const EditBase& basis,const QString& original) const {
    return basis.project==root && basis.revision==revision && basis.original==original;
}
bool ConditionsPage::hasSamplingDraft() const {return draft({})!=nullptr;}
QString ConditionsPage::firstPendingInstruction() const {
    QStringList pending;
    const auto items=drafts.value(root);
    for (auto it=items.cbegin();it!=items.cend();++it)
        if (!it.key().isEmpty() && !it->orphaned) pending<<it.key();
    pending.sort();
    return pending.value(0);
}
QStringList ConditionsPage::pendingEntries() const {
    auto names=drafts.value(root).keys();
    names.sort();
    for (auto& name:names) {
        const auto* pending=draft(name);
        name=name.isEmpty()?QString("工程输入采样"):name+" 首拍"+
            (pending && pending->orphaned?"（没有可靠所属指令）":"");
    }
    return names;
}
bool ConditionsPage::validHeadOwner() const {
    const auto* entry=draft(loadedName);
    return targetRow.isValid() && !loadedName.isEmpty() && owners.value(loadedName)==1 &&
           !(entry && entry->orphaned);
}
void ConditionsPage::resolveOrphan(bool discard) {
    const auto name=orphanChoice->currentText();
    const auto* entry=draft(name);
    if (!entry || name.isEmpty() || !entry->orphaned) return;
    if (!discard) {
        QApplication::clipboard()->setText(entry->value);
        return;
    }
    drafts[root].remove(name);
    head->setEnabled(validHeadOwner());
    if (loadedName==name) {
        const QScopedValueRollback guard(synchronizing,true);
        head->setText(validHeadOwner()?loadedHead:QString{});
    }
    updateButtons();
}
void ConditionsPage::storeDraft(QLineEdit* editor,bool changed) {
    if (synchronizing || root.isEmpty() || (editor==head && !validHeadOwner())) return;
    const auto name=editor==head?loadedName:QString{};
    if (editor==head && name.isEmpty()) return;
    const auto* existing=draft(name);
    if (!changed && !existing) return;
    const auto original=existing?existing->base:base(name);
    const bool edited=editor->text()!=original.original;
    if (changed && !edited && matches(original,base(name).original)) {
        drafts[root].remove(name);
    } else {
        drafts[root].insert(name,{original,editor->text(),editor->cursorPosition(),editor->selectionStart(),
                                  int(editor->selectedText().size())});
    }
}
void ConditionsPage::displayDraft(QLineEdit* editor,const QString& name,const QString& original) {
    auto* entry=editor==head && name.isEmpty()?nullptr:draft(name);
    if (entry && entry->orphaned) entry=nullptr;
    const auto text=entry?entry->value:original;
    if (editor->text()!=text) editor->setText(text);
    if (entry) {
        if (entry->selection>=0 && entry->selection+entry->length<=text.size())
            editor->setSelection(entry->selection,entry->length);
        else editor->setCursorPosition(qBound(0,entry->cursor,int(text.size())));
    }
}
void ConditionsPage::applyField(QLineEdit* editor,const QString& value) {
    const auto name=editor==head?loadedName:QString{};
    if (root.isEmpty() || (editor==head && !validHeadOwner())) return;
    const auto current=base(name);
    const auto* entry=draft(name);
    const auto prior=entry?std::optional<Draft>(*entry):std::nullopt;
    const auto basis=prior?prior->base:current;
    if (!matches(basis,current.original)) {
        showMessage("此项基线已变化。编辑保留，请复制内容后取消此项，再按新值修改。");
        return;
    }
    if (prior) drafts[root].remove(name);
    const auto next=value.trimmed();
    if (next!=current.original &&
        (!applyCondition || !applyCondition(basis,next))) {
        if (prior) drafts[basis.project].insert(name,*prior);
        showMessage("工程、版本或原值已变化；本次未应用。");
        return;
    }
    if (next==current.original) {
        const QScopedValueRollback guard(synchronizing,true);
        editor->setText(current.original);
        showMessage(name.isEmpty()?"采样条件未变化。":"首拍条件未变化。");
        updateButtons();
        return;
    }
    undoSampling->setText(name.isEmpty()?"撤销采样":"撤销首拍");
    showMessage(name.isEmpty()?"✓   仅更新工程输入采样，尚未回写 SV。":
                                "✓   仅更新 "+name+" 的首拍，尚未回写 SV。",true,true);
    updateButtons();
}
void ConditionsPage::cancelField(QLineEdit* editor) {
    if (editor==head && !validHeadOwner()) return;
    const auto name=editor==head?loadedName:QString{};
    if (!draft(name)) return;
    drafts[root].remove(name);
    const QScopedValueRollback guard(synchronizing,true);
    editor->setText(base(name).original);
    closeGeneration();
    showMessage({});
    updateButtons();
}
bool ConditionsPage::editing() const {return !drafts.value(root).isEmpty();}
void ConditionsPage::updateButtons() {
    for (auto b:pinActions) b->setEnabled(target && target->isEnabled() && !chosen().isEmpty());
    const auto selected=selectedConditions?selectedConditions():QList<QPair<QString,QString>>{};
    bool hasSource=false;
    for (const auto& source:selected) {
        const auto* pending=draft(source.first);
        hasSource|=!(pending?pending->value:source.second).trimmed().isEmpty();
    }
    generate->setEnabled(!root.isEmpty() && hasSource);
    auto adjust=[this](QPushButton* accept,QPushButton* reject,const QString& name,bool enabled){
        const auto* entry=enabled?draft(name):nullptr;
        const bool conflict=entry && !matches(entry->base,base(name).original);
        accept->setEnabled(entry && !conflict);
        accept->setToolTip(conflict?"基线已变化；草稿保留，请复制内容后取消此项。":QString{});
        reject->setEnabled(entry);
    };
    adjust(apply,cancel,loadedName,validHeadOwner());
    adjust(sampleApply,sampleCancel,{},!root.isEmpty());
    const auto items=drafts.value(root);
    QStringList orphanNames;
    for (auto it=items.cbegin();it!=items.cend();++it) if (it->orphaned) orphanNames<<it.key();
    orphanNames.sort();
    const auto selectedName=orphanChoice->currentText();
    QStringList prior;
    for (int i=0;i<orphanChoice->count();++i) prior<<orphanChoice->itemText(i);
    if (prior!=orphanNames) {
        const QSignalBlocker guard(orphanChoice);
        orphanChoice->clear();
        orphanChoice->addItems(orphanNames);
        orphanChoice->setCurrentIndex(qMax(0,int(orphanNames.indexOf(selectedName))));
    }
    orphanDrafts->setVisible(!orphanNames.isEmpty());
}
void ConditionsPage::focusEditor(bool firstBeat,const QStringList& selectedPins) {
    subset=selectedPins;
    batchBox->setVisible(!subset.isEmpty());
    search->clear();
    rebuildCandidates();
    auto line=firstBeat&&head->isEnabled()?head:sample;
    line->setFocus(); line->selectAll();
    focusChanged(line);
    updateButtons();
}
void ConditionsPage::sync(const QString& project,const QJsonObject& doc,const QModelIndex& row) {
    const QScopedValueRollback guard(synchronizing,true);
    const auto nextRevision=doc["_revision"];
    const bool fresh=root!=project || nextRevision!=revision;
    const auto nextDut=doc["dut"].toObject();
    const bool catalog=dut!=nextDut;
    const auto baseline=doc["gui"]["in_cond"].toString();
    const auto headValue=row.data().toString();
    const auto name=row.siblingAtColumn(0).data().toString();
    const bool scopeChanged=name!=loadedName || root!=project;
    const bool rowChanged=row!=targetRow;
    const auto previousSample=loadedSample,previousHead=loadedHead;
    if (root!=project) {
        const QSignalBlocker guard(search);
        search->clear();
    }
    root=project; revision=nextRevision; dut=nextDut; targetRow=row;
    loadedHead=headValue; loadedName=name; loadedSample=baseline;
    owners.clear();
    for (const QJsonValue item:doc["gui"]["instrs"].toArray()) {
        const auto owner=item["name"].toString();
        if (!owner.isEmpty()) ++owners[owner];
    }
    if (auto projectDrafts=drafts.find(root);projectDrafts!=drafts.end())
        for (auto it=projectDrafts.value().begin();it!=projectDrafts.value().end();++it)
            if (!it.key().isEmpty() && owners.value(it.key())!=1) it->orphaned=true;
    if (fresh || baseline!=previousSample) displayDraft(sample,{},baseline);
    if (fresh || scopeChanged || headValue!=previousHead || !validHeadOwner())
        displayDraft(head,validHeadOwner()?name:QString{},validHeadOwner()?headValue:QString{});
    if (fresh) {
        auto edge=QString("请在接口源文件核对");
        if(!project.isEmpty()) {
            QFile source(QDir(project).filePath("tb/env/dut_if.sv"));
            if (source.open(QIODevice::ReadOnly) && source.size()<=256*1024) {
                const auto contents=QString::fromUtf8(source.readAll());
                static const QRegularExpression declaration(
                    R"sv(^[ \t]*clocking[ \t]+mon_cb[ \t]*@[ \t]*\([ \t]*(posedge|negedge)[ \t]+[A-Za-z_]\w*[ \t]*\)[ \t]*;)sv",
                    QRegularExpression::MultilineOption);
                auto matches=declaration.globalMatch(contents);
                if(matches.hasNext()) {
                    const auto found=matches.next().captured(1);
                    if(!matches.hasNext()) edge=found=="posedge"?"上升沿":"下降沿";
                }
            }
        }
        sampleClock->setText("采样时序   mon_cb · "+edge+"   ·   用于 is_in_handshake");
        showMessage({});subset.clear();batchBox->hide();closeGeneration();
        if (editing()) showMessage("工程版本已变化。未应用编辑保留；过期的内容不会写入。");
    } else if ((scopeChanged || rowChanged) && batchValue<0 && !generateBox->isHidden()) {
        closeGeneration();showMessage("选择已变化，请重新生成预览");
    } else if (scopeChanged) {
        showMessage({});
    }
    headLabel->setText(name.isEmpty()?"首拍条件":name+" · 首拍条件");
    head->setEnabled(validHeadOwner()&&!root.isEmpty());
    head->setToolTip(row.isValid()&&!validHeadOwner()?
        "先给这一行设置唯一的指令名；如果有失去归属的草稿，请先选择复制或丢弃。":QString{});
    sample->setEnabled(!root.isEmpty());
    if (!target || (target==head && !validHeadOwner())) focusChanged(validHeadOwner()?head:sample);
    else if ((target==head && (scopeChanged || headValue!=previousHead)) ||
             (target==sample && baseline!=previousSample)) focusChanged(target);
    if (fresh || catalog) {
        inputOrder=portNames(dut,true);
        completeExpression(head,inputOrder);completeExpression(sample,inputOrder);
        rebuildCandidates();
        rebuildSamplingPinMenu();
    }
    updateButtons();
}
void ConditionsPage::previewBatch(int value) {
    batchValue=value;
    previewGeneration(true);
}
void ConditionsPage::previewGeneration(bool reset) {
    QList<QPair<QString,QString>> sources;
    if (batchValue>=0) {
        SignalWidths widths;
        widths.reset(dut);
        const QSet<QString> selected(subset.cbegin(),subset.cend());
        for (const auto& pin:portNames(dut,true))
            if (selected.contains(pin)) {
                const auto width=widths.width(pin);
                if (const auto val=portValue(QString::number(batchValue),width))
                    sources.push_back({pin,comparePort(pin,width,*val)});
            }
    } else if (selectedConditions) sources=selectedConditions();
    QStringList draftNames,emptyNames,conflicted;
    if (batchValue<0) for (auto& source:sources) {
        if (const auto* pending=draft(source.first)) {
            if (pending->orphaned || !matches(pending->base,source.second)) conflicted<<source.first;
            source.second=pending->value;
            draftNames<<source.first;
        }
        if (source.second.trimmed().isEmpty()) emptyNames<<source.first;
    }
    const auto* pendingSample=draft({});
    if (pendingSample && !matches(pendingSample->base,loadedSample)) conflicted<<"工程输入采样";
    if (reset) {
        const QSignalBlocker a(group),b(method);
        group->setCurrentIndex(0);method->setCurrentIndex(0);
        generateBox->show();
        if (samplingSection->parentWidget()==this) editorBox->hide();
    }
    std::set<std::string> names;
    for (const auto& pin:portNames(dut,true)) names.insert(pin.toStdString());
    std::vector<conditions::Source> input;
    for (const auto& [name,value]:sources) input.push_back({name.toStdString(),value.toStdString()});
    const auto original=sample->text();
    const auto result=conditions::preview(input,names,original.toStdString(),group->currentIndex()==1,
        static_cast<conditions::Merge>(method->currentIndex()));
    previewSources=sources; previewOld=original; previewValue=QString::fromStdString(result.value);
    previewProject=root;previewRevision=revision;
    generated->setPlainText(previewValue);
    acceptGeneration->setEnabled(result.ready && result.invalid.empty() && conflicted.isEmpty());
    oldText->setText(original.trimmed().isEmpty()?QString("—"):original.trimmed());
    oldText->setToolTip(original);
    QStringList sourceNames;
    for (const auto& source:sources) sourceNames<<source.first;
    sourceOrder->setText("整个工程 · 按原始顺序连接 "+sourceNames.join("、"));
    if (!draftNames.isEmpty()) sourceOrder->setText(sourceOrder->text()+" · 未应用草稿："+draftNames.join("、"));
    generationDetails->setText(QString("所选 %1 条   跳过空值 %2   去重 %3")
                                .arg(sources.size()).arg(result.empty).arg(result.duplicates));
    QString hint;
    if (!result.invalid.empty()) hint="不能自动转换："+QString::fromStdString(result.invalid);
    else if (result.group.empty()) hint="没有可合并的非空首拍条件。";
    else if (!result.ready && !original.trimmed().isEmpty() && method->currentIndex()==0)
        hint="ⓘ   当前保留原值。选择写入方式后，才可将预览应用到采样条件。";
    else hint="ⓘ   预览还没有应用，磁盘上的 SV 也没有变化。";
    if (!emptyNames.isEmpty()) hint+="  已跳过空值："+emptyNames.join("、")+"。";
    if (!conflicted.isEmpty()) hint="基线已变化，禁止应用。请处理："+conflicted.join("、")+"。";
    if (group->currentIndex()==1 && sources.size()>1)
        hint+="  如果各指令互斥，全部成立可能导致没有采样。";
    generationNotice->setText(hint);
    syncGenerationButtons();
    updateButtons();
    if (reset) {
        for (auto* widget=samplingSection->parentWidget();widget;widget=widget->parentWidget())
            if (auto* area=qobject_cast<QScrollArea*>(widget)) {
                area->ensureWidgetVisible(generationDetails,4,4);break;
            }
    }
}
}
