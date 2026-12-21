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
            if (rmOpen) rmTools->click();
            configTimingOpen=!configTimingOpen;
            refreshCasePane();
            updateLayout();
        }
    });
    connect(configAdd,&QPushButton::clicked,add,&QPushButton::click);
    connect(table,&QTableView::clicked,this,[this](const QModelIndex& index){
        if(currentPage()==Instructions && index.column()==5) openConfigRm(index,false);
    });
    connect(table,&QTableView::activated,this,[this](const QModelIndex& index){
        if(currentPage()==Instructions && index.column()==5) openConfigRm(index,false);
    });

    configSurface=new QScrollArea;
    configSurface->setObjectName("configSurface");
    configSurface->setWidgetResizable(true);
    configSurface->setFrameShape(QFrame::NoFrame);
    configSurface->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    configSurface->setMinimumSize(0,0);
    configSurface->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
    configSurface->setFocusPolicy(Qt::NoFocus);
    auto stack=new QWidget;
    stack->setObjectName("configSurfaceBody");
    configColumns=new QBoxLayout(QBoxLayout::TopToBottom,stack);
    configColumns->setContentsMargins(0,0,0,0);
    configColumns->setSpacing(16);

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
    configColumns->addWidget(configLeft,414);
    configColumns->addWidget(sampleBox,1);
    configColumns->addWidget(stimulusPanel,574);
    configSurface->setWidget(stack);
    body->addWidget(configSurface,1);
    configSurface->hide();
    configContext->hide();configAdd->hide();configAux->hide();
}
void Window::swapConfigSurface(int page) {
    const bool active=page==Instructions || page==Stimulus;
    const bool stim=page==Stimulus;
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
    configAux->setText(page==Stimulus?"批量设置":configTimingOpen&&!rmOpen?"条件":"时序图");
    configAdd->setEnabled(!root.isEmpty() && !busy);
    configAux->setEnabled(!root.isEmpty() && !busy);
    stimCount->setText(QString("%1 项").arg(rows->rowCount()));
}
void Window::updateConfigSurface() {
    if(!configSurface) return;
    const auto page=currentPage();
    if(page!=Instructions && page!=Stimulus) return;
    const bool stim=page==Stimulus;
    const bool horizontal=stim && width()>=1050;
    const bool tableOnly=!stim && (rmOpen || configTimingOpen);
    const auto direction=horizontal?QBoxLayout::LeftToRight:QBoxLayout::TopToBottom;
    if(configColumns->direction()!=direction) configColumns->setDirection(direction);
    configColumns->setStretch(0,horizontal?414:tableOnly?1:0);
    configColumns->setStretch(1,tableOnly?0:1);
    configColumns->setStretch(2,horizontal?574:1);
    // Under the wide design reference a short list is exactly the height of
    // its contents; long lists scroll inside that card. The detail editor
    // and the tables remain reachable on short displays by outer scrolling.
    const int rowHeight=compact?29:height()<610?37:45;
    table->verticalHeader()->setDefaultSectionSize(rowHeight);
    if (tableOnly) {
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
    sampleBox->setMinimumHeight(height()<610?400:460);
    stimulusPanel->setMinimumHeight(horizontal?570:590);
    configLeftLayout->setStretch(0,tableOnly?1:0);
    configLeftLayout->setStretch(configLeftLayout->count()-1,tableOnly?0:1);
    updateConfigContext();
}
void Window::openConfigRm(const QModelIndex& index,bool editModel) {
    if(!index.isValid() || currentPage()!=Instructions || root.isEmpty() || busy) return;
    if(!table->selectionModel()->isRowSelected(index.row(),{}))
        table->selectRow(index.row());
    configTimingOpen=false;
    if(!rmOpen) rmTools->click();
    if(editModel && rmEdit->isEnabled()) rmEdit->click();
    refreshCasePane();
    updateLayout();
}
