// Page-specific layout adapters for the real Conditions and Stimulus models.
// Shared Qt tables are reparented, never cloned or rendered as mock images.
void Window::initConfigSurface(QVBoxLayout* body,QHBoxLayout* headingTools) {
    configContext=label("configContext");
    configContext->setProperty("configMuted",true);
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
    auto stack=new WorkspaceSplit("configSurfaceBody");
    configColumns=stack;
    configColumns->setHandleWidth(16);

    configLeft=new QWidget;
    configLeft->setObjectName("configSurfaceLeft");
    configLeftLayout=new QVBoxLayout(configLeft);
    configLeftLayout->setContentsMargins(0,0,0,0);
    configLeftLayout->setSpacing(14);
    auto configured=new QFrame;
    configured->setProperty("configCard",true);
    stimListCard=configured;
    auto configuredLayout=new QVBoxLayout(configured);
    configuredLayout->setContentsMargins(0,0,0,15);
    configuredLayout->setSpacing(0);
    auto configuredTitle=new QWidget;
    configuredTitle->setProperty("configClear",true);
    auto configuredHeader=new QHBoxLayout(configuredTitle);
    configuredHeader->setContentsMargins(16,0,16,0);
    configuredTitle->setFixedHeight(54);
    auto configuredLabel=label("stimConfiguredHeading");
    configuredLabel->setProperty("configTitle",true);
    configuredLabel->setText("已配置信号");
    configuredHeader->addWidget(configuredLabel,1);
    stimCount=label("stimConfiguredCount");
    stimCount->setProperty("configMuted",true);
    configuredHeader->addWidget(stimCount);
    configuredLayout->addWidget(configuredTitle);
    auto configuredFooter=label("stimConfiguredFooter");
    configuredFooter->setProperty("configMuted",true);
    configuredFooter->setText("选中一行即可修改。");
    configuredFooter->setContentsMargins(16,10,0,0);
    configuredFooter->setMinimumHeight(35);
    configuredLayout->addWidget(configuredFooter);
    configLeftLayout->addWidget(configured);
    auto order=new QFrame;
    order->setProperty("configCard",true);
    stimOrderCard=order;
    auto orderBox=new QVBoxLayout(order);
    orderBox->setContentsMargins(18,18,18,12);
    orderBox->setSpacing(0);
    auto orderTitle=label("stimOrderHeading");
    orderTitle->setText("应用顺序");
    orderTitle->setProperty("configTitle",true);
    orderBox->addWidget(orderTitle);
    orderBox->addSpacing(14);
    const QStringList orderTitles={"1    事务随机化","2    协议默认值","3    用例自定义信号"};
    const QStringList orderDescriptions={"应用范围和权重","按协议规整","覆盖对应字段"};
    for (int i=0;i<orderTitles.size();++i) {
        auto columns=new QHBoxLayout;
        auto name=label("stimOrderStep");
        name->setProperty("configMuted",true);
        name->setText(orderTitles.at(i));
        auto detail=label("stimOrderDetail");
        detail->setText(orderDescriptions.at(i));
        columns->addWidget(name,1);
        columns->addWidget(detail);
        auto row=new QWidget;
        row->setProperty("configClear",true);
        row->setFixedHeight(43);
        row->setLayout(columns);
        columns->setContentsMargins(0,0,0,0);
        orderBox->addWidget(row);
        if(i<orderTitles.size()-1) {
            auto rule=new QFrame;
            rule->setFixedHeight(1);
            rule->setProperty("configRule",true);
            orderBox->addWidget(rule);
        }
    }
    auto caseLink=new QPushButton("› 查看用例设置");
    caseLink->setObjectName("stimCaseSettings");
    caseLink->setProperty("configAction","link");
    orderBox->addWidget(caseLink,0,Qt::AlignLeft);
    connect(caseLink,&QPushButton::clicked,this,[this]{selectPage(Cases);});
    configLeftLayout->addWidget(order);
    configLeftLayout->addStretch(1);
    configColumns->addWidget(configLeft);
    instructionWork=new QWidget;
    instructionWork->setObjectName("instructionWorkspace");
    instructionWork->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    auto work=new QVBoxLayout(instructionWork);
    work->setContentsMargins(0,0,0,0);
    work->setSpacing(12);
    auto modes=new QHBoxLayout;
    instructionConditionsMode=new QPushButton("条件与时序");
    instructionConditionsMode->setObjectName("instructionConditionsMode");
    instructionRmMode=new QPushButton("编辑 RM");
    instructionRmMode->setObjectName("instructionRmMode");
    auto choices=new QButtonGroup(instructionWork);
    for (auto* button:{instructionConditionsMode,instructionRmMode}) {
        button->setProperty("configAction","choice");
        button->setCheckable(true);
        button->setMinimumHeight(35);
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
    conditionLayout->setSpacing(12);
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
    configColumns->addWidget(instructionWork);
    configColumns->addWidget(stimulusPanel);
    configSurface->setWidget(stack);
    body->addWidget(configSurface,1);
    configSurface->hide();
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
    instructionWork->setVisible(instruction);
    if (!instruction) configSurface->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    if (active) {
        if (stim) {
            if (tableSplit->parentWidget()!=stimListCard)
                static_cast<QVBoxLayout*>(stimListCard->layout())->insertWidget(1,tableSplit);
        } else if (tableSplit->parentWidget()!=configLeft) configLeftLayout->insertWidget(0,tableSplit,1);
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
    stimOrderCard->setVisible(stim);
    stimulusPanel->setVisible(stim);
    table->setProperty("configTable",active?(stim?"stimulus":"instruction"):"");
    table->style()->unpolish(table);table->style()->polish(table);
    if(active) table->horizontalHeader()->setFixedHeight(37);
    else {
        table->horizontalHeader()->setMinimumHeight(0);
        table->horizontalHeader()->setMaximumHeight(QWIDGETSIZE_MAX);
        table->setMinimumHeight(92);
        table->setMaximumHeight(QWIDGETSIZE_MAX);
        tableSplit->setMinimumHeight(0);
        tableSplit->setMaximumHeight(QWIDGETSIZE_MAX);
        tableSplit->setMinimumHeight(0);
        table->setMinimumHeight(92);
        table->verticalHeader()->setDefaultSectionSize(compact?34:45);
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
}
void Window::updateConfigSurface() {
    if(!configSurface) return;
    const auto page=currentPage();
    if(page!=Instructions && page!=Stimulus) return;
    const bool stim=page==Stimulus;
    const auto rail=sidebar->isVisibleTo(this)?sidebar->width():0;
    const auto edges=pageLayout->contentsMargins();
    const bool horizontal=width()>=1050 && (stim || width()-rail-edges.left()-edges.right()>=835);
    auto* split=static_cast<WorkspaceSplit*>(configColumns);
    if (stim) split->setMinimumHeight(0);
    split->configure(stim?"stimulus/cards":"instructions/conditions",
                     horizontal?Qt::Horizontal:Qt::Vertical,width()<1050,
                     stim?(horizontal?4200:3300):(horizontal?3150:2250));
    // Under the wide design reference a short list is exactly the height of
    // its contents; long lists scroll inside that card. The detail editor
    // and the tables remain reachable on short displays by outer scrolling.
    const int rowHeight=compact?29:height()<610?37:45;
    table->verticalHeader()->setDefaultSectionSize(rowHeight);
    if (!stim) {
        table->setMinimumHeight(92);
        table->setMaximumHeight(QWIDGETSIZE_MAX);
        tableSplit->setMaximumHeight(QWIDGETSIZE_MAX);
        tableSplit->setMinimumHeight(0);
    } else {
        const int listHeight=37+qBound(1,rows->rowCount(),stim?5:3)*rowHeight+2;
        table->setMinimumHeight(listHeight);
        table->setMaximumHeight(listHeight);
        tableSplit->setMaximumHeight(listHeight);
        tableSplit->setMinimumHeight(listHeight);
    }
    // Allow the condition layout's intrinsic minimum to determine the inner
    // scroll extent. A fixed minimum here replaces Qt's natural size hints
    // and compresses stacked fields until buttons overlap the candidate rows.
    sampleBox->setMinimumHeight(0);
    stimulusPanel->setMinimumHeight(horizontal?570:590);
    configLeftLayout->setStretch(0,stim?0:1);
    configLeftLayout->setStretch(configLeftLayout->count()-1,stim?1:0);
    if (!stim) {
        // Keep the outer split stable. On wide screens only the right
        // editor scrolls; on narrow screens the list remains stacked above
        // the controls and both retain their own usable height.
        configSurface->setVerticalScrollBarPolicy(horizontal?Qt::ScrollBarAlwaysOff:Qt::ScrollBarAlwaysOn);
        const int rightReserve=horizontal?0:510;
        instructionModes->setSizePolicy(QSizePolicy::Ignored,
                                        horizontal?QSizePolicy::Preferred:QSizePolicy::Ignored);
        instructionModes->setMinimumHeight(rightReserve);
        split->setMinimumHeight(horizontal?0:rightReserve+260);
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
