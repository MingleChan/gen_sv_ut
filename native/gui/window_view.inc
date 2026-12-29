// Included by window.cpp: implementation of the shell's view-state adapters.
// Window retains its existing document, command and write/rollback ownership.

void Window::updateOverview() {
    if (!overview || currentPage()!=Overview) return;
    const auto dut=document["dut"].toObject(), gui=document["gui"].toObject();
    const auto elastic=document["elastic_protocol"].toObject();
    const bool p08=!elastic.isEmpty();
    const auto auxiliary=document["auxiliary_config"].toObject();
    const auto control=auxiliary["control_plane"].toObject();
    const auto responders=auxiliary["p10_responders"].toObject()["responders"].toArray();
    const auto phases=control["phases"].toArray().size();
    OverviewPane::Data d;
    d.loaded=!root.isEmpty();
    const auto totalPorts=dut["ports"].toArray().size();
    qsizetype inputs=0, outputs=0, inouts=0;
    for (QJsonValue p:dut["ports"].toArray()) {
        const auto direction=p["direction"].toString();
        if (direction=="input") ++inputs;
        else if (direction=="output") ++outputs;
        else if (direction=="inout") ++inouts;
    }
    const auto instructions=gui["instrs"].toArray().size();
    const auto stimulus=gui["stim"].toArray().size(), cases=gui["cases"].toArray().size();
    // The same frozen summary drives run, history and overview. Reading the
    // newest persisted record is only needed after a process/project restart.
    const auto historic=(!lastRun || !lastRun->ledger.active()) && d.loaded?readRunHistory(root,1):RunHistoryPage{};
    const auto* result=lastRun && lastRun->ledger.active()?&lastRun->ledger.summary():
        historic.entries.isEmpty()?nullptr:&historic.entries.first().summary;
    const auto failures=result && result->counts.applicable?result->counts.unpassed:0;
    d.history=result && (!historic.entries.isEmpty() || result->process!=ProcessDisposition::Pending);
    d.failed=failures>0 && !stale && history->isClean() && !gui["draft"].toBool();
    d.title="可以运行验证";
    d.note="运行前会核对磁盘上的 SV 版本。";
    d.action="运行与结果";
    if(!auxiliary.isEmpty()){
        if(phases){
            d.title="声明式验证已配置";
            d.note=QString("已生成 %1 个 CSR 阶段与 %2 个外设响应器，尚未运行。终判必须有各自的实际执行证明。").arg(phases).arg(responders.size());
        }else{
            d.title="外设响应器已配置";
            d.note="独立外设已生成；请在受保护的源文件流程中配置业务激励和参考模型。";
        }
    }
    overviewTarget=Regression;
    if (stale) {
        d.title="先核对磁盘内容";
        d.note="工程文件有外部变化，仍保留上次成功读取的内容。";
        d.action="核对当前工程";
        overviewTarget=-2;
    } else if (!history->isClean() || gui["draft"].toBool()) {
        d.title="配置待回写";
        d.note="GUI 修改已自动暂存。确认审阅回写后才会更新磁盘 SV。";
        d.action="审阅回写";
        overviewTarget=-3;
    } else if (failures) {
        d.title=QString("最近运行有 %1 项未通过").arg(failures);
        RunPair outcome;
        for (const auto& task:result->tasks) if (isRetryableVerdict(task.state)) {outcome=task.pair;break;}
        d.note=outcome.first.isEmpty()?QString("查看实际执行记录、种子与日志。"):
            outcome.first+"    ·    seed "+outcome.second;
        const bool canOpenLive=lastRun && result==&lastRun->ledger.summary() &&
            result->request.kind==RunKind::Regression && !lastRun->regression.retries.isEmpty();
        d.action=canOpenLive?"定位失败":"查看历史";
        overviewTarget=canOpenLive?-4:History;
    } else if (auxiliary.isEmpty() && ((!p08&&!instructions) || !cases)) {
        d.title="先完成验证配置";
        d.note=!p08&&!instructions?"添加指令并设置首拍条件。":"添加至少一条业务用例。";
        d.action=!p08&&!instructions?"配置指令":"查看用例";
        overviewTarget=!p08&&!instructions?Instructions:Cases;
    }
    QStringList instrNames;
    for (QJsonValue i:gui["instrs"].toArray()) instrNames<<i["name"].toString();
    const auto rtlPath=dut["dut_file"].toString();
    auto rtlDisplay=QDir(root).relativeFilePath(rtlPath);
    if (rtlDisplay.startsWith("../") || QDir::isAbsolutePath(rtlDisplay)) rtlDisplay=QFileInfo(rtlPath).fileName();
    const auto projectName=QFileInfo(root).fileName();
    QString recent="暂无";
    if (d.history) recent=!result->counts.applicable?"不适用":!result->counts.collected?"未采集":
                           QString("%1 / %2").arg(result->counts.passed).arg(result->counts.tasks);
    d.counts={QString::number(totalPorts),QString::number(instructions),QString::number(cases),recent};
    d.countDetails={QString("%1 输入 / %2 输出").arg(inputs).arg(outputs)+(inouts?QString(" / %1 双向").arg(inouts):QString()),
        instrNames.join("  ·  "),QString{},d.history && result->counts.collected?QString("通过 / 请求"):QString{}};
    d.states={totalPorts?QString("顶层与参数已读取"):QString("未读取端口"),
        QString("%1 条指令，%2").arg(instructions).arg(gui["in_cond"].toString().isEmpty()?"默认采样":"自定义采样"),
        QString("%1 条项目约束").arg(stimulus),QString("%1 条业务用例").arg(cases)};
    d.badges={totalPorts?QString("✓ 已解析"):QString("待解析"),instructions?QString("✓ 已配置"):QString("待配置"),
        stimulus?QString("✓ 已配置"):QString("待配置"),cases?QString("✓ 已配置"):QString("待配置")};
    d.projectWarning=actionableProjectWarnings(warnings);
    if(p08) {
        d.states[1]=QString("%1 · %2/%3 → %4/%5").arg(elastic["mode"].toString(),
            elastic["request_valid"].toString(),elastic["request_ready"].toString(),
            elastic["response_valid"].toString(),elastic["response_ready"].toString());
        d.badges[1]="✓ 真实握手";
        d.countDetails[1]="弹性验证 · ACCEPT 建立独立应检";
        if(elastic["mode"].toString()=="id_ordered"){
            d.countDetails[1]="按物理 ID 独立保序 · 跨 ID 可乱序 · ACCEPT 建立应检";
            if(!d.projectWarning.isEmpty())d.projectWarning+="\n";
            d.projectWarning+=elastic.contains("request_seq")?"ID 与物理四线见证已声明；实际回归核验独立 ID 队列。":"仅 ID：同 ID 相同载荷的越序不可观测；不能冒称完整物理见证。";
        }
        if(elastic["mode"].toString()=="ordered_untagged"){
            if(!d.projectWarning.isEmpty())d.projectWarning+="\n";
            d.projectWarning+="无标签有序：相同载荷不能证明事务身份；不签核 GAP/REPLAY/STALE。";
        }
    }
    if(!auxiliary.isEmpty()){
        d.countDetails[2]=phases?QString("生成 tc_sanity · %1 阶段").arg(phases):QString("外设响应器 · %1 个").arg(responders.size());
        if(phases){d.states[3]=QString("%1 个声明阶段 · tc_sanity").arg(phases);d.badges[3]="✓ 已生成";}
        if(!d.projectWarning.isEmpty())d.projectWarning+="\n";
        d.projectWarning+="独立适配器由统一 IR 管理；普通表格回写受保护，禁止遗漏执行证明后判 PASS。";
    }
    d.project={dut["module"].toString(),QDir::toNativeSeparators(rtlDisplay),
        !auxiliary.isEmpty()?QString("统一 IR · 独立适配器"):p08?QString("统一 IR · 弹性握手"):QString("工程文件（v4）"),QString("UVS / UVD")};
    d.projectFile="▤  "+projectName+"/sim/Makefile";
    overview->updateSession(d);
}

void Window::refreshPortDetails() {
    if (!portDetails || currentPage()!=Ports) return;
    const auto index=table->currentIndex();
    const auto name=index.siblingAtColumn(0).data().toString();
    const auto dut=document["dut"].toObject();
    const bool bound=(dut["has_clk_port"].toBool()&&name==dut["clk_name"].toString()) ||
        (dut["has_rst_port"].toBool()&&name==dut["rst_name"].toString());
    QStringList values;
    for (int c=1;c<=4;++c) values<<index.siblingAtColumn(c).data().toString();
    auto source=dut["dut_file"].toString();
    source=QDir(root).relativeFilePath(source);
    if (source.startsWith("../") || QDir::isAbsolutePath(source)) source=QFileInfo(source).fileName();
    portDetails->setPort(name,values,index.data(Qt::UserRole).toString(),source,width()<1050&&!narrowPortDetailsOpen,
        !busy && !name.isEmpty() && !bound);
}

void Window::showPortPurposeMenu(const QString& pin,const QPoint& position) {
    if (busy || currentPage()!=Ports || pin.isEmpty()) return;
    auto menu=new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    for (const auto& role:QStringList{"使用推断值","握手 · 有效","握手 · 就绪","指令选择","数据","追踪标记"}) {
        menu->addAction(role,this,[this,pin,role]{
            if (busy || currentPage()!=Ports) return;
            ViewStateStore::setPurpose(root,pin,role=="使用推断值"?QString{}:role);
            showPage(Ports);
            report("已更新本机端口标注，未修改 RTL 或工程配置。");
        });
    }
    menu->popup(position);
}

void Window::activateOverviewPrimary() {
    if (busy || root.isEmpty()) return;
    if (overviewTarget==-2) return reload->click();
    if(overviewTarget==-3){invokeAction("project.review");return;}
    if (overviewTarget==-4) {
        selectPage(Regression);
        if (runPage) selectRunFailures(runPage,true);
        return;
    }
    if(overviewTarget==Regression){invokeAction("run.open");return;}
    selectPage(overviewTarget);
}

void Window::rememberView(bool saveLayout) {
    if (restoringView || !viewState || viewPage<0 || viewPage==Overview || viewPage==History || viewPage==Review) return;
    const auto page=pageKey(viewPage);
    const auto keys=columnKeys(viewPage);
    auto header=table->horizontalHeader();
    const int total=qMin(int(keys.size()),header->count());
    if (total<=0) return;
    if (saveLayout) {
        ViewStateStore::Layout layout;
        // Hiding a column reports size zero in Qt; its persisted width remains the
        // last explicit width, not zero. Never hide the stable row key.
        const auto prior=viewState->layout(page,viewNarrow);
        for (int c=0;c<total;++c) {
            const auto& col=keys.at(c);
            if (prior.widths.contains(col)) layout.widths.insert(col,prior.widths.value(col));
            const bool condensed=caseAutoHiddenColumns.contains(c);
            if (c && (condensed?prior.hidden.contains(col):header->isSectionHidden(c))) layout.hidden<<col;
            const int logical=header->logicalIndex(c);
            if (logical>=0 && logical<keys.size()) layout.order<<keys.at(logical);
        }
        layout.sort=keys.value(header->sortIndicatorSection());
        layout.descending=header->sortIndicatorOrder()==Qt::DescendingOrder;
        // Preserve legacy settings for rollback. Version 3 splitters manage
        // their own proportions independently of automatic table resizing.
        layout.sections=prior.sections;
        layout.inspector=prior.inspector;
        viewState->stageLayout(page,viewNarrow,layout);
    }
    const bool ports=viewPage==Ports;
    viewState->stageFilter(page,viewRoot,{filter->text(),ports?portDirection->currentData().toString():QString{},
                                          ports?portPurpose->currentData().toString():QString{}});
    ViewStateStore::Session state;
    state.exists=true;
    state.hadRows=rows->rowCount()>0;
    state.current=rowKey(table->currentIndex(),viewPage);
    state.top=rowKey(table->indexAt(QPoint(1,1)),viewPage);
    state.vertical=table->verticalScrollBar()->value();
    state.horizontal=table->horizontalScrollBar()->value();
    for (const auto& r:table->selectionModel()->selectedRows()) {
        const auto key=rowKey(r,viewPage);
        if (!key.isEmpty()) state.selected<<key;
    }
    viewState->setSession(page,state);
    viewSaveTimer->start();
}

void Window::restoreView(int page) {
    const auto key=pageKey(page);
    const auto keys=columnKeys(page);
    const bool previous=restoringView;
    restoringView=true;
    auto header=table->horizontalHeader();
    auto selection=table->selectionModel();
    const QSignalBlocker blockHeader(header), blockSelection(selection);
    const auto prefs=viewState->layout(key,viewNarrow);
    auto* policy=TableWidths::lookup(table);
    if (policy) policy->configure(key,keys,viewNarrow,prefs.widths);
    const int total=qMin(int(keys.size()),header->count());
    for (int c=0;c<total;++c) {
        const int visual=header->visualIndex(c);
        if (visual!=c && visual>=0) header->moveSection(visual,c);
    }
    QSet<int> applied;
    int target=0;
    for (const auto& col:prefs.order) {
        const int c=keys.indexOf(col);
        if (c<0 || c>=total || applied.contains(c)) continue;
        applied.insert(c);
        header->moveSection(header->visualIndex(c),target++);
    }
    for (int c=0;c<total;++c) {
        const int normal=page==Ports?QList<int>{307,82,73,145,123}.value(c,145):
                         page==Parameters?QList<int>{145,178,123,472,140}.value(c,120):
                         page==Cases?QList<int>{160,99,146,132,56}.value(c,120):
                         page==Instructions?QList<int>{114,162,162,qMax(210,width()-929),87}.value(c,112):
                         page==Stimulus?QList<int>{124,102,145,70}.value(c,105):c==0?205:c==total-1?245:128;
        const int narrow=page==Ports?QList<int>{322,84,76,153,121}.value(c,130):
                         page==Parameters?QList<int>{122,113,91,285,140}.value(c,106):
                         page==Cases?QList<int>{165,94,124,112,56}.value(c,108):
                         page==Instructions?QList<int>{83,91,91,qMax(155,width()-(narrowNavOpen?638:465)),62}.value(c,100):
                         page==Stimulus?QList<int>{124,112,205,70}.value(c,105):c==0?165:c==total-1?195:104;
        const auto col=keys.at(c);
        const bool hide=c && prefs.hidden.contains(col);
        // Explicitly reset Qt's hidden/restored width before replaying view state.
        header->setSectionHidden(c,false);
        const auto fallback=prefs.widths.value(col,viewNarrow?narrow:normal);
        header->resizeSection(c,policy?policy->fixedWidth(c,fallback):fallback);
        header->setSectionHidden(c,hide);
    }
    const int sort=keys.indexOf(prefs.sort);
    const auto dir=prefs.descending?Qt::DescendingOrder:Qt::AscendingOrder;
    header->setSortIndicator(sort<total?sort:-1,dir);
    proxy->sort(sort<total?sort:-1,dir);
    const auto prefFilter=viewState->filter(key,viewRoot);
    filter->setText(prefFilter.query);
    if (page==Stimulus) stimulusFilterApplied=prefFilter.query;
    portDirection->setCurrentIndex(qMax(0,portDirection->findData(prefFilter.direction)));
    portPurpose->setCurrentIndex(qMax(0,portPurpose->findData(prefFilter.purpose)));
    proxy->search(prefFilter.query,page==Ports?portDirection->currentData().toString():QString{},
                   page==Ports?portPurpose->currentData().toString():QString{});
    const auto session=viewState->sessionFor(key);
    selection->clearSelection();
    QModelIndex current, top;
    if (session.exists && (!session.selected.isEmpty() || !session.current.isEmpty() || !session.top.isEmpty())) {
        QSet<QString> selected(session.selected.begin(),session.selected.end());
        QItemSelection highlights;
        for (int r=0;r<proxy->rowCount();++r) {
            const auto item=proxy->index(r,0);
            const QString id=rowKey(item,page);
            if (!id.isEmpty() && id==session.current) current=item;
            if (!id.isEmpty() && id==session.top) top=item;
            if (selected.remove(id)) highlights.select(item,item.siblingAtColumn(total-1));
        }
        selection->select(highlights,QItemSelectionModel::Select|QItemSelectionModel::Rows);
    } else if ((!session.exists || !session.hadRows) && proxy->rowCount()>0) {
        current=proxy->index(0,0);
        selection->select(current,QItemSelectionModel::Select|QItemSelectionModel::Rows);
    }
    selection->setCurrentIndex(current,QItemSelectionModel::NoUpdate);
    if (top.isValid()) table->scrollTo(top,QAbstractItemView::PositionAtTop);
    else table->verticalScrollBar()->setValue(session.vertical);
    table->horizontalScrollBar()->setValue(session.horizontal);
    restoringView=previous;
}

void Window::updateViewLayout() {
    if (!viewState || viewPage<0 || restoringView) return;
    const bool narrow=width()<1050;
    if (viewNarrow==narrow) return;
    rememberView();
    viewNarrow=narrow;
    filtering=true;
    restoreView(viewPage);
    updateConfigColumns();
    filtering=false;
    refreshDetails();
    updateActions();
}

void Window::resetCurrentView() {
    if (viewPage<0 || viewPage==Overview || viewPage==History || viewPage==Review) return;
    rememberView();
    viewState->resetLayout(pageKey(viewPage),viewNarrow);
    if (auto* policy=TableWidths::lookup(table)) policy->adaptAll();
    filtering=true;
    restoreView(viewPage);
    updateConfigColumns();
    filtering=false;
    refreshDetails();
    updateActions();
    report("此表格已恢复默认列宽、次序与排序。筛选条件保留。");
}

void Window::updateFilter() {
    if (restoringView || viewPage<0) return;
    if (viewPage==Stimulus) {
        const auto wanted=filter->text();
        if (stimulusFilterApplied!=wanted && stimulusPanel && stimulusPanel->editing()) {
            const auto project=root;
            {
                const QSignalBlocker blocked(filter);
                filter->setText(stimulusFilterApplied);
            }
            stimulusPanel->requestTransition([this,project,wanted]{
                if (root==project && currentPage()==Stimulus) filter->setText(wanted);
            });
            return;
        }
        stimulusFilterApplied=wanted;
    }
    filtering=true;
    const bool ports=viewPage==Ports;
    const auto previous=table->currentIndex();
    const auto selected=table->selectionModel()->selectedRows();
    proxy->search(filter->text().trimmed(),ports?portDirection->currentData().toString():QString{},
                   ports?portPurpose->currentData().toString():QString{});
    // Never select an unrelated row implicitly when filtering hiding the
    // selected set, especially before a destructive or simulation action.
    if (!table->currentIndex().isValid() && proxy->rowCount() &&
        (ports || (viewPage!=Cases && selected.isEmpty() && !previous.isValid()))) table->selectRow(0);
    filtering=false;
    rememberView();
    updateActions();
    refreshDetails();
}

void Window::showTableMenu(const QPoint& pos) {
    if (busy || root.isEmpty()) return;
    const auto index=table->indexAt(pos);
    const int page=currentPage();
    if (index.isValid() && !table->selectionModel()->isRowSelected(index.row(),{})) {
        const auto row=index.siblingAtColumn(0);
        table->selectionModel()->setCurrentIndex(row,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
    }
    auto menu=new QMenu(this);
    menu->setObjectName("tableContextMenu");
    connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);
    const auto copyNames=[this]{
        QStringList values;
        for (const auto& item:table->selectionModel()->selectedRows()) values<<item.data().toString();
        QApplication::clipboard()->setText(values.join(u'\n'));
    };
    if (page==Cases) appendCaseActions(*menu,index);
    else if (!index.isValid()) {
        if (editableTable(page)) {
            menu->addAction("新增记录",add,&QPushButton::click);
            if (page!=Stimulus) menu->addAction("粘贴并校验",paste,&QPushButton::click);
        }
        menu->addAction("清除筛选",this,[this]{
            filter->clear(); portDirection->setCurrentIndex(0); portPurpose->setCurrentIndex(0);
        });
        if (page==Ports) menu->addAction("重新读取工程",reload,&QPushButton::click);
    } else if (page==Ports) {
        const auto dut=document["dut"].toObject();
        const auto name=index.siblingAtColumn(0).data().toString();
        const auto selection=table->selectionModel()->selectedRows();
        const auto inputs=portNames(dut,true);
        const QSet<QString> eligible(inputs.cbegin(),inputs.cend());
        const bool allInputs=!selection.isEmpty()&&std::all_of(selection.begin(),selection.end(),
            [&](const auto& r){return eligible.contains(r.data().toString());});
        auto setup=menu->addAction("配置随机激励",findChild<QPushButton*>("portStimulus"),&QPushButton::click);
        auto sampling=menu->addAction("设置采样条件",this,[this]{invokeAction("input.sample");});
        for (auto a:{setup,sampling}) {
            a->setEnabled(allInputs);
            a->setToolTip(allInputs?"仅应用所选数据或控制输入":"请选择输入信号（不含时钟、复位）");
        }
        if (allInputs && selection.size()==1) {
            auto target=menu->addMenu("前往指令首拍");
            for (QJsonValue v:document.value("gui")["instrs"].toArray()) {
                const auto instruction=v["name"].toString();
                if (instruction.isEmpty()) continue;
                target->addAction(QString(instruction).replace("&","&&"),this,[this,name,instruction]{
                    selectPage(Instructions);
                    for (int r=0;r<proxy->rowCount();++r) {
                        const auto index=proxy->index(r,0);
                        if (index.data().toString()!=instruction) continue;
                        table->selectionModel()->setCurrentIndex(index,
                            QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
                        table->scrollTo(index);
                        signalsMenu(true,{name});
                        return;
                    }
                    report("目标指令被筛选隐藏：请清除筛选后选择 "+instruction);
                });
            }
            if (target->isEmpty()) target->addAction("先新增指令",this,[this]{selectPage(Instructions);});
        }
        menu->addSeparator();
        const bool bound=(dut["has_clk_port"].toBool()&&name==dut["clk_name"].toString()) ||
            (dut["has_rst_port"].toBool()&&name==dut["rst_name"].toString());
        if (selection.size()==1 && !bound) {
            auto purposes=menu->addMenu("修改本机用途标注");
            for (const auto& role:QStringList{"使用推断值","握手 · 有效","握手 · 就绪","指令选择","数据","追踪标记"}) {
                purposes->addAction(role,this,[this,name,role]{
                    if (busy || currentPage()!=Ports) return;
                    ViewStateStore::setPurpose(root,name,role=="使用推断值"?QString{}:role);
                    showPage(Ports);
                    report("已更新本机端口标注，未修改 RTL 或工程配置。");
                });
            }
        }
        menu->addAction("查看 RTL 声明（只读）",this,&Window::showDutSource);
        menu->addAction("复制所选端口名称",this,copyNames);
    } else if (page==Parameters) {
        menu->addAction("查看 RTL 声明（只读）",this,&Window::showDutSource);
        const auto declaration=index.data(Qt::UserRole).toString();
        menu->addAction("复制参数声明",this,[declaration]{QApplication::clipboard()->setText(declaration);});
    } else if (page==Instructions) {
        const QPersistentModelIndex target(index.siblingAtColumn(0));
        menu->addAction("编辑所选指令首拍",this,[this,target]{
            if (!target.isValid() || currentPage()!=Instructions || busy) return;
            table->selectionModel()->setCurrentIndex(target,QItemSelectionModel::NoUpdate);
            signalsMenu(true);
        });
        menu->addAction("查看关联用例",this,&Window::followSelection);
        menu->addAction("复制指令",this,&Window::copyRows);
    } else if (page==Stimulus) {
        for (const auto& [id,label]:std::array<std::pair<const char*,const char*>,2>{{
                 {"stimRange","常见范围…"},{"stimProbability","常见概率…"}}})
            if (auto button=findChild<QPushButton*>(id)) {
                const auto clicked=index.siblingAtColumn(0).data().toString();
                menu->addAction(label,this,[this,button,clicked]{
                    if (currentPage()==Stimulus && table->currentIndex().siblingAtColumn(0).data().toString()==clicked)
                        button->click();
                });
            }
        if (auto button=findChild<QPushButton*>("batch")) menu->addAction("批量设置…",button,&QPushButton::click);
        menu->addAction("复制激励配置",this,&Window::copyRows);
    } else {
        const auto detail=index.data(Qt::UserRole).toString();
        menu->addAction("复制说明",this,[detail]{QApplication::clipboard()->setText(detail);});
    }
    if (menu->actions().empty()) {delete menu; return;}
    menu->setToolTipsVisible(true);
    if (index.isValid() && deleteSelection && editableTable(page)) {
        menu->addSeparator();
        menu->addAction(deleteSelection);
    }
    menu->popup(table->viewport()->mapToGlobal(pos));
}
