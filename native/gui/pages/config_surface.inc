// Page-specific layout adapters for the real Conditions and Stimulus models.
// Shared Qt tables are reparented, never cloned or rendered as mock images.
void Window::initConfigSurface(QVBoxLayout* body,QHBoxLayout* headingTools) {
    configContext=label("configContext");
    configContext->setProperty("configMuted",true);
    configContext->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Preferred);
    headingTools->insertWidget(2,configContext);
    configAux=new QPushButton;
    configAux->setObjectName("configAuxAction");
    configAdd=new QPushButton;
    configAdd->setObjectName("configAddAction");
    configAdd->setProperty("configAction","primary");
    headingTools->addWidget(configAux);
    headingTools->addWidget(configAdd);
    connect(configAux,&QPushButton::clicked,this,[this]{
        if (currentPage()==Stimulus) {
            if (auto batch=findChild<QPushButton*>("batch")) batch->click();
        } else if (currentPage()==Instructions) {
            configTimingOpen=rmOpen || !configTimingOpen;
            switchInstructionMode(false);
            if (configTimingOpen) QTimer::singleShot(0,this,[this]{
                if (currentPage()==Instructions && !rmOpen && configTimingOpen)
                    ensureInstructionVisible(timing);
            });
        }
    });
    connect(configAdd,&QPushButton::clicked,add,&QPushButton::click);
    configSurface=new QScrollArea;
    configSurface->setObjectName("configSurface");
    configSurface->setWidgetResizable(true);
    configSurface->setFrameShape(QFrame::NoFrame);
    configSurface->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    configSurface->setMinimumSize(0,0);
    configSurface->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
    configSurface->setFocusPolicy(Qt::NoFocus);
    auto configRoot=new QWidget;
    configRoot->setObjectName("configSurfaceRoot");
    auto configRootLayout=new QVBoxLayout(configRoot);
    configRootLayout->setContentsMargins(0,0,0,0);
    configRootLayout->setSpacing(0);

    // Stimulus page split (preserved intact for Stimulus layout and S5 tests)
    auto stack=new WorkspaceSplit("configSurfaceBody");
    configColumns=stack;
    configColumns->setHandleWidth(16);

    configLeft=new QWidget;
    configLeft->setObjectName("configSurfaceLeft");
    configLeftLayout=new QVBoxLayout(configLeft);
    configLeftLayout->setContentsMargins(0,0,0,0);
    configLeftLayout->setSpacing(14);
    auto configured=new QFrame;
    configured->setObjectName("stimConfiguredList");
    configured->setProperty("configCard",true);
    stimListCard=configured;
    auto configuredLayout=new QVBoxLayout(configured);
    configuredLayout->setContentsMargins(0,0,0,1);
    configuredLayout->setSpacing(0);
    auto configuredTitle=new QWidget;
    configuredTitle->setProperty("configClear",true);
    auto configuredHeader=new QHBoxLayout(configuredTitle);
    configuredHeader->setContentsMargins(16,0,16,0);
    configuredTitle->setFixedHeight(48);
    auto configuredLabel=label("stimConfiguredHeading");
    configuredLabel->setProperty("configTitle",true);
    configuredLabel->setText("已配置信号");
    configuredHeader->addWidget(configuredLabel,1);
    stimCount=label("stimConfiguredCount");
    stimCount->setProperty("configMuted",true);
    configuredHeader->addWidget(stimCount);
    configuredLayout->addWidget(configuredTitle);
    configLeftLayout->addWidget(configured,1);
    configColumns->addWidget(configLeft);
    configColumns->addWidget(stimulusPanel);
    configRootLayout->addWidget(configColumns,1);

    // Instructions & Sampling 3-Zone Vertical Architecture:
    // Zone 1: Independent Project-Global Input Sampling Card (always visible, even in RM mode)
    // Zone 2: Compact Full-Width Instruction List (sized tightly to actual instruction count)
    // Zone 3: Full-Width Current Instruction Workspace (First-Beat & Timing / Direct RM Editor)
    instructionPage=new QWidget;
    instructionPage->setObjectName("instructionPage");
    auto instrRoot=new QVBoxLayout(instructionPage);
    instrRoot->setContentsMargins(0,0,0,0);
    instrRoot->setSpacing(12);
    if (conditionPanel && conditionPanel->globalSamplingSection())
        instrRoot->addWidget(conditionPanel->globalSamplingSection(),0);

    auto instrSplit=new WorkspaceSplit("instructionPageSplit");
    instructionSplit=instrSplit;
    instrSplit->setOrientation(Qt::Vertical);
    instrSplit->setHandleWidth(12);

    auto listCard=new QFrame;
    listCard->setObjectName("instructionListCard");
    listCard->setProperty("configCard",true);
    instructionListCard=listCard;
    auto listLayout=new QVBoxLayout(listCard);
    listLayout->setContentsMargins(0,0,0,1);
    listLayout->setSpacing(0);
    auto listHead=new QWidget;
    listHead->setObjectName("instructionListHeader");
    listHead->setProperty("configClear",true);
    listHead->setFixedHeight(30);
    auto listHeadRow=new QHBoxLayout(listHead);
    listHeadRow->setContentsMargins(14,0,14,0);
    listHeadRow->setSpacing(8);
    auto listTitle=label("instructionListHeading");
    listTitle->setProperty("configTitle",true);
    listTitle->setText("指令列表");
    listHeadRow->addWidget(listTitle);
    instrCount=label("instructionListCount");
    instrCount->setProperty("configMuted",true);
    listHeadRow->addWidget(instrCount,1);
    auto listHint=label("instructionListHint");
    listHint->setProperty("configMuted",true);
    listHint->setText("勾选参与全局采样合并 · 拖动下方分栏调整高度");
    listHeadRow->addWidget(listHint);
    listLayout->addWidget(listHead);
    instrSplit->addWidget(listCard);

    instructionWork=new QWidget;
    instructionWork->setObjectName("instructionWorkspace");
    instructionWork->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    auto work=new QVBoxLayout(instructionWork);
    work->setContentsMargins(0,0,0,0);
    work->setSpacing(8);
    auto modes=new QHBoxLayout;
    modes->setSpacing(8);
    instructionConditionsMode=new QPushButton("首拍条件与时序");
    instructionConditionsMode->setObjectName("instructionConditionsMode");
    instructionRmMode=new QPushButton("编辑 RM");
    instructionRmMode->setObjectName("instructionRmMode");
    auto choices=new QButtonGroup(instructionWork);
    for (auto* button:{instructionConditionsMode,instructionRmMode}) {
        button->setProperty("configAction","choice");
        button->setCheckable(true);
        button->setMinimumHeight(30);
        choices->addButton(button);
        modes->addWidget(button);
    }
    modes->addStretch(1);
    work->addLayout(modes);
    connect(instructionConditionsMode,&QPushButton::clicked,this,[this]{switchInstructionMode(false);});
    connect(instructionRmMode,&QPushButton::clicked,this,[this]{switchInstructionMode(true);});
    instructionModes=new QStackedWidget;
    instructionModes->setObjectName("instructionModes");
    instructionModes->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    instructionConditions=new QWidget;
    auto conditionLayout=new QVBoxLayout(instructionConditions);
    conditionLayout->setContentsMargins(0,0,0,0);
    conditionLayout->setSpacing(10);
    conditionLayout->addWidget(sampleBox,1);
    conditionLayout->addWidget(timing);
    instructionConditionScroll=new QScrollArea;
    instructionConditionScroll->setObjectName("instructionConditionScroll");
    instructionConditionScroll->setFrameShape(QFrame::NoFrame);
    instructionConditionScroll->setWidgetResizable(true);
    instructionConditionScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    instructionConditionScroll->setWidget(instructionConditions);
    instructionModes->addWidget(instructionConditionScroll);
    work->addWidget(instructionModes,1);
    instrSplit->addWidget(instructionWork);
    instrSplit->setStretchFactor(0,0);
    instrSplit->setStretchFactor(1,1);
    instrRoot->addWidget(instrSplit,1);
    configRootLayout->addWidget(instructionPage,1);

    configSurface->setWidget(configRoot);
    body->addWidget(configSurface,1);
    configSurface->hide();
    instructionPage->hide();
    configContext->hide();configAdd->hide();configAux->hide();
}
void Window::swapConfigSurface(int page) {
    const bool active=page==Instructions || page==Stimulus;
    const bool stim=page==Stimulus;
    const bool instruction=page==Instructions;
    if (instruction && instructionModes->indexOf(codeBox)<0) instructionModes->addWidget(codeBox);
    if (!instruction && instructionModes->indexOf(codeBox)>=0) {
        instructionModes->removeWidget(codeBox);
        tableSplit->addWidget(codeBox);
    }
    instructionPage->setVisible(instruction);
    configColumns->setVisible(stim);
    instructionWork->setVisible(instruction);
    if (!instruction) configSurface->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    if (active) {
        if (stim) {
            if (tableSplit->parentWidget()!=stimListCard)
                static_cast<QVBoxLayout*>(stimListCard->layout())->addWidget(tableSplit,1);
        } else if (tableSplit->parentWidget()!=instructionListCard) {
            static_cast<QVBoxLayout*>(instructionListCard->layout())->addWidget(tableSplit,1);
        }
        tableSplit->show();
    } else if (auto host=findChild<QWidget*>("workspaceTablePane");
               host && tableSplit->parentWidget()!=host) {
        auto layout=static_cast<QVBoxLayout*>(host->layout());
        const int header=layout->indexOf(host->findChild<QWidget*>("parameterHeader"));
        layout->insertWidget(header<0?0:header+1,tableSplit,1);
        tableSplit->setVisible(page!=Overview);
    }
    configSurface->setVisible(active);
    configContext->setVisible(active);
    configAdd->setVisible(active);
    configAux->setVisible(active);
    stimListCard->setVisible(stim);
    stimulusPanel->setVisible(stim);
    table->setProperty("configTable",active?(stim?"stimulus":"instruction"):"");
    table->style()->unpolish(table);table->style()->polish(table);
    if(active) table->horizontalHeader()->setFixedHeight(32);
    else {
        table->horizontalHeader()->setMinimumHeight(0);
        table->horizontalHeader()->setMaximumHeight(QWIDGETSIZE_MAX);
        table->setMinimumHeight(92);
        table->setMaximumHeight(QWIDGETSIZE_MAX);
        tableSplit->setMinimumHeight(0);
        tableSplit->setMaximumHeight(QWIDGETSIZE_MAX);
        table->verticalHeader()->setDefaultSectionSize(compact?32:45);
    }
    updateConfigContext();
}
void Window::updateConfigColumns() {
    const int page=currentPage();
    if(page!=Stimulus && page!=Instructions) return;
    auto* header=table->horizontalHeader();
    const int column=page==Stimulus?3:4;
    const int target=page==Stimulus?1:0;
    if (column<header->count() && header->visualIndex(column)!=target)
        header->moveSection(header->visualIndex(column),target);
    table->setColumnHidden(column,false);
}
void Window::updateConfigContext() {
    if(!configContext) return;
    const int page=currentPage();
    if (page!=Stimulus && page!=Instructions) return;
    const int selected=int(table->selectionModel()->selectedRows().size());
    const auto current=table->currentIndex().siblingAtColumn(0).data().toString();
    configContext->setText(page==Stimulus?QString("工程默认值"):
                            selected>1?QString("已选 %1 条").arg(selected):
                            current.isEmpty()?QString("请选择指令"):"当前指令   "+current);
    configAdd->setText(page==Stimulus?"＋ 新增信号配置":"＋ 新增指令");
    configAux->setText(page==Stimulus?"批量设置":configTimingOpen&&!rmOpen?"收起时序图":"展开时序图");
    configAdd->setEnabled(!root.isEmpty() && !busy);
    configAux->setEnabled(!root.isEmpty() && !busy);
    stimCount->setText(QString("%1 项").arg(rows->rowCount()));
    if (instrCount) {
        const int total=rows->rowCount();
        instrCount->setText(selected>1?QString("共 %1 条 · 已勾选 %2 条").arg(total).arg(selected):
                            QString("共 %1 条").arg(total));
    }
}
void Window::updateConfigSurface() {
    if(!configSurface) return;
    const auto page=currentPage();
    if(page!=Instructions && page!=Stimulus) return;
    const bool stim=page==Stimulus;
    const auto rail=sidebar->isVisibleTo(this)?sidebar->width():0;
    const auto edges=pageLayout->contentsMargins();
    const int available=width()-rail-edges.left()-edges.right();
    const auto minSide=stim?qMax(835,stimulusPanel->minimumSizeHint().width()+236):835;
    const bool horizontal=width()>=1050 && available>=minSide;
    const int rowHeight=compact?26:height()<610?30:32;
    table->verticalHeader()->setDefaultSectionSize(rowHeight);
    table->setMinimumHeight(56);
    table->setMaximumHeight(QWIDGETSIZE_MAX);
    tableSplit->setMaximumHeight(QWIDGETSIZE_MAX);
    tableSplit->setMinimumHeight(0);
    sampleBox->setMinimumHeight(0);

    if (stim) {
        auto* split=static_cast<WorkspaceSplit*>(configColumns);
        const bool compactWide=horizontal && height()<850;
        // The global HUD takes real vertical space. Retain the two-card
        // wide layout at medium height with slightly tighter padding, so
        // the table's own scrollbar reaches its last row inside the viewport.
        auto* editorLayout=stimulusPanel->layout();
        editorLayout->setContentsMargins(18,compactWide?9:18,18,compactWide?9:18);
        editorLayout->setSpacing(compactWide?7:12);
        split->setMinimumHeight(horizontal?0:940);
        stimulusPanel->setMinimumHeight(horizontal?(compactWide?500:570):590);
        const bool axisChanged=split->orientation()!=(horizontal?Qt::Horizontal:Qt::Vertical);
        split->configure("stimulus/cards",
                         horizontal?Qt::Horizontal:Qt::Vertical,width()<1050,
                         horizontal?4200:height()<610?2600:3300);
        configSurface->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        // Recalculate the real scroll content when switching axis rather
        // than retaining the previous horizontal card geometry.
        if(axisChanged && !horizontal && configSurface->widget()){
            if(auto* layout=configSurface->widget()->layout())layout->activate();
            configSurface->widget()->adjustSize();
            // The viewport is shorter than the mandatory editor min height.
            // After rotating a wide split Qt initially clamps the editor to
            // its minimum (590) and strands the grip below the viewport.
            // Establish the real vertical layout using the selected narrow
            // ratio immediately, not only after the queued restore.
            split->restoreNow();
            auto revealGrip=[this,split]{
                if(currentPage()!=Stimulus||split->orientation()!=Qt::Vertical)return;
                auto* grip=split->handle(1);
                if(!grip||!grip->isVisible())return;
                const auto center=grip->rect().center();
                const auto viewportCenter=grip->mapTo(configSurface->viewport(),center);
                const auto viewport=configSurface->viewport()->rect();
                if(!grip->visibleRegion().contains(center)||
                   !viewport.adjusted(0,60,0,-60).contains(viewportCenter))
                    configSurface->ensureWidgetVisible(grip,0,68);
            };
            revealGrip();
            // A queued splitter/layout restore may finish after the parent
            // resize. Recheck once, never poll or scroll during a divider drag.
            QTimer::singleShot(0,this,[revealGrip]{
                if(QApplication::mouseButtons()==Qt::NoButton)revealGrip();
            });
        }
    } else {
        const bool compactScreen=width()<1050 || height()<610;
        const int visibleRows=qBound(1,rows->rowCount(),3);
        const int idealListH=30+32+visibleRows*rowHeight+8;
        instructionListCard->setMinimumHeight(86);
        instructionListCard->setMaximumHeight(QWIDGETSIZE_MAX);
        auto* isplit=static_cast<WorkspaceSplit*>(instructionSplit);
        isplit->configure("instructions/list-workspace",Qt::Vertical,compactScreen,idealListH,true);
        configSurface->setVerticalScrollBarPolicy(compactScreen?Qt::ScrollBarAlwaysOn:Qt::ScrollBarAsNeeded);
        const int workspaceMin=compactScreen?420:170;
        instructionModes->setSizePolicy(QSizePolicy::Ignored,
                                        compactScreen?QSizePolicy::Ignored:QSizePolicy::Preferred);
        instructionModes->setMinimumHeight(workspaceMin);
        instructionPage->setMinimumHeight(compactScreen?workspaceMin+idealListH+140:0);
        if (compactScreen && configSurface->widget()) {
            instructionPage->updateGeometry();
            if (auto* l=configSurface->widget()->layout()) l->activate();
            configSurface->widget()->adjustSize();
        }
        if (conditionPanel && conditionPanel->globalSamplingSection())
            conditionPanel->globalSamplingSection()->setVisible(!root.isEmpty());
        instructionConditionsMode->setChecked(!rmOpen);
        instructionRmMode->setChecked(rmOpen);
        instructionModes->setCurrentWidget(rmOpen?codeBox:instructionConditionScroll);
        sampleBox->setVisible(!root.isEmpty());
        timing->setVisible(!root.isEmpty() && configTimingOpen);
    }
    updateConfigContext();
}
void Window::ensureInstructionVisible(QWidget* control) {
    if (!control || currentPage()!=Instructions) return;
    if (instructionConditionScroll && instructionConditionScroll->isAncestorOf(control))
        instructionConditionScroll->ensureWidgetVisible(control,0,12);
    if (configSurface) configSurface->ensureWidgetVisible(control,0,12);
}
void Window::switchInstructionMode(bool model) {
    if (currentPage()!=Instructions) return;
    rmOpen=model;
    updateConfigSurface();
    refreshCasePane();
}
void Window::openConfigRm(const QModelIndex& index,bool focusEditor) {
    if(!index.isValid() || currentPage()!=Instructions || root.isEmpty() || busy) return;
    if (!table->selectionModel()->isRowSelected(index.row(),{}))
        table->selectRow(index.row());
    switchInstructionMode(true);
    if (focusEditor && !code->isReadOnly()) code->setFocus(Qt::OtherFocusReason);
}
