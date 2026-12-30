// Included by window.cpp: implementation of the shell's view-state adapters.
// Window retains its existing document, command and write/rollback ownership.

QString Window::overviewFactsIdentity() const {
    QString key=root+"\n"+QString::number(generation)+"\n"+QString::number(editEpoch)+"\n"+QString::number(overviewInvalidation)+"\n"+document.value("_revision").toString();
    if(lastRun&&lastRun->ledger.active()) {
        const auto& run=lastRun->ledger.summary();
        key+="\n"+run.request.runId+"\n"+processDispositionKey(run.process);
    }
    return key;
}

void Window::refreshOverviewWhenChanged(){
    if(!overview||!nav||currentPage()!=Overview)return;
    const auto key=overviewFactsIdentity()+"\n"+QString::number(busy)+"\n"+QString::number(stale)+
        QString::number(configPanelEditing())+QString::number(pendingCaseInput())+
        (history?QString::number(history->isClean()):QString{})+
        (hotReverify?hotReverify->property("hotState").toString():QString{})+
        (trustHud?trustHud->property("applicability").toString():QString{});
    if(key==overviewUiState&&!overviewUpdateQueued)return;
    overviewUiState=key;
    if(overviewUpdateQueued)return;
    overviewUpdateQueued=true;
    QTimer::singleShot(0,this,[this]{overviewUpdateQueued=false;updateOverview();});
}

void Window::invalidateOverviewFacts(){
    ++overviewInvalidation;
    refreshOverviewWhenChanged();
}

void Window::requestOverviewFacts(){
    if(root.isEmpty()||busy||currentPage()!=Overview)return;
    const auto key=overviewFactsIdentity();
    if(overviewFacts&&overviewFacts->key==key)return;
    overviewWanted=key;
    if(overviewReading)return;
    overviewReading=true;
    QString requestedRun;
    if(lastRun&&lastRun->ledger.active()){
        const auto& run=lastRun->ledger.summary();
        if(run.request.kind!=RunKind::Tool&&run.process!=ProcessDisposition::Pending)requestedRun=run.request.runId;
    }
    auto* worker=new QFutureWatcher<OverviewFacts>(this);
    connect(worker,&QFutureWatcher<OverviewFacts>::finished,this,[this,worker]{
        auto facts=worker->result();worker->deleteLater();overviewReading=false;
        if(facts.project==root&&facts.key==overviewFactsIdentity()){
            overviewFacts=std::make_shared<OverviewFacts>(std::move(facts));
            const auto paths=overviewWatcher->files()+overviewWatcher->directories();
            if(!paths.isEmpty())overviewWatcher->removePaths(paths);
            QStringList observed;
            for(const auto& path:overviewFacts->observedPaths)
                if(QFileInfo::exists(path)&&!observed.contains(path))observed<<path;
            if(!observed.isEmpty())overviewWatcher->addPaths(observed);
            // The actual HUD and the overview share the original evidence.
            refreshTrustHUD();
        }
        if(currentPage()==Overview){updateOverview();requestOverviewFacts();}
    });
    worker->setFuture(QtConcurrent::run([project=root,key,doc=document,requestedRun]{
        try{return readOverviewFacts(project,key,doc,requestedRun);}
        catch(const std::exception& e){
            OverviewFacts facts;facts.project=project;facts.key=key;
            facts.bindingReason="工程核对失败："+QString::fromUtf8(e.what());return facts;
        }
    }));
}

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
    d.loaded=!root.isEmpty();d.root=root;
    d.startEnabled=!busy;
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
    requestOverviewFacts();
    const auto facts=overviewFacts&&overviewFacts->key==overviewFactsIdentity()?overviewFacts.get():nullptr;
    const auto* result=lastRun&&lastRun->ledger.active()&&lastRun->ledger.summary().request.kind!=RunKind::Tool?
        &lastRun->ledger.summary():facts&&facts->archive?&facts->archive->summary:nullptr;
    const bool recorded=facts&&facts->archive.has_value();
    const bool pending=history&&(!history->isClean()||gui["draft"].toBool()||configPanelEditing()||pendingCaseInput());
    const auto hot=hotReverify?hotReverify->property("hotState").toString():QString{};
    const auto validity=trustHud?trustHud->property("applicability").toString():QString{};
    auto choose=[&](QString state,QString title,QString note,QString action,OverviewIntent intent){
        d.state=std::move(state);d.title=std::move(title);d.note=std::move(note);d.action=std::move(action);overviewIntent=intent;
    };
    auto extra=[&](QString label,OverviewIntent intent){d.secondaryAction=std::move(label);overviewExtra=intent;};
    overviewIntent=overviewExtra=OverviewIntent::None;
    const bool running=(result&&result->process==ProcessDisposition::Pending&&busy)||backendQuickBusy;
    // A completed hot retest may explicitly retain an older IR without
    // granting current formal trust. Only the monitored, unchanged exact
    // child run is eligible for this completed diagnostic state.
    const bool currentHotReceipt=hot=="DONE"&&facts&&facts->archive&&facts->archive->retryMode=="热复测"&&facts->complete;
    if(!d.loaded){
        choose(busy?"CHECKING":"EMPTY",busy?"正在读取工程":"开始验证",
            busy?"正在核对工程或等待实际示例任务；当前没有可执行的重复启动项。":"导入 RTL、打开已有工程或体验示例。",{},OverviewIntent::None);
    }else if(busy){
        choose(running?"RUNNING":"CHECKING",running?"正在执行验证":"正在读取或核对工程",
            running?"此运行已启动，打开当前进度即可停止；不能并发重复启动。":"正在等待实际后台任务完成；暂时没有可以执行的主动作。",
            running?"查看进度":QString{},running?OverviewIntent::Progress:OverviewIntent::None);
    }else if(facts&&!facts->bindingReason.isEmpty()){
        choose("INCOMPLETE","工程绑定尚未确认",facts->bindingReason,"完成绑定",OverviewIntent::Bind);
        extra("重新导入并确认绑定",OverviewIntent::Import);
    }else if(hot=="INTERFACE"||(stale&&pending)){
        choose("CONFLICT","接口变化或配置冲突",
            "外部接口或工作区输入已经变化。保留手改内容，先审阅变更；当前不允许热复测。","审阅变更",OverviewIntent::Review);
    }else if(pending){
        choose("DRAFT","有未保存的配置","工作区输入与原磁盘版本不同。先审阅再确认回写，不静默写盘。","审阅变更",OverviewIntent::Review);
        if(!stale&&!configPanelEditing()&&!pendingCaseInput())extra("草稿试跑",OverviewIntent::Trial);
    }else if(!facts){
        choose("CHECKING","正在核对当前工程","正在读取实际配置及原始证据；尚未确认是否可运行。",{},OverviewIntent::None);
    }else if(!facts->checksDeclared){
        choose("NO_CHECK","尚无有效功能检查",
            facts->tableReason.isEmpty()?"用例数量、生成文件或编译成功不能证明存在有效的业务比较。请先添加独立期望。":
                "独立期望尚不能使用："+facts->tableReason,"添加期望",OverviewIntent::Expectation);
        extra("仅编译或协议诊断",OverviewIntent::Compile);
    }else if(hot=="READY"){
        choose("RETEST","源文件已保存，旧结果过期","现有历史原判不变；使用当前磁盘版本复测，不等同于原样重放。","复测当前版本",OverviewIntent::Retest);
    }else if(!currentHotReceipt&&(stale||validity=="STALE"||validity=="HISTORICAL_STALE")){
        choose("CONFLICT","当前版本需核对","旧结果保留原判但已不适用于当前工程；先审阅实际文件与配置，不能直接签核。","审阅变更",OverviewIntent::Review);
    }else if(facts->error){
        choose("ERROR","执行错误或证据不可核对",facts->resultReason+
            "。查看原始运行记录后修复或重新采集；不得虚构首错。","查看原因",OverviewIntent::Error);
        extra("重新配置运行",OverviewIntent::Run);
    }else if(facts->failed){
        d.failed=true;
        choose("FAILED","功能比较失败",facts->selectedPair.first+" · seed "+facts->selectedPair.second+
            (facts->firstSourceLine.isEmpty()?"；请查看已采集的实际首错，缺失字段与时间轴不作推断。":"\n"+facts->firstSourceLine),
            "查看首错",OverviewIntent::First);
    }else if(facts->complete){
        choose("COMPLETE","本次检查已结束",QString("已核对 %1 项原始比较记录。保留实际执行和比较范围，资格与未检查项单独核对；完成不等于正式签核。").arg(facts->archive->summary.tasks.size()),
            "查看未测项",OverviewIntent::Unmeasured);
    }else {
        choose("READY","可以运行所选检查",facts->checkReason+
            (facts->tableReady?" 请在独立期望表中确认所选输入与期望后运行。":" 请在运行区确认用例、原始种子、后端与范围，再使用唯一启动操作。"),
            "运行所选用例",facts->tableReady?OverviewIntent::TableRun:OverviewIntent::Run);
    }
    d.history=recorded&&!busy&&overviewIntent!=OverviewIntent::First&&overviewIntent!=OverviewIntent::Error&&
        overviewIntent!=OverviewIntent::Retest&&overviewIntent!=OverviewIntent::Summary;
    if(d.loaded){
        d.risk=facts&&facts->archive?QString("原始记录：执行 %1 · 审计 %2 · 资格 %3 · %4。")
            .arg(facts->hud.execution,facts->hud.audit,facts->hud.qualification,facts->hud.verdict):QString{};
        if(!d.risk.isEmpty())d.risk+="\n";
        d.risk+="仅编译、未采集比较及 LIMITED 不能作为正式功能签核；以实际执行、独立审计及后端资格为准。";
        if(hot=="READY"||hot=="INTERFACE"||stale||validity=="STALE"||validity=="HISTORICAL_STALE")
            d.risk+=" 当前版本可能已变化，历史原判保持，只能按当前证据判断。";
    }
    QStringList instrNames;
    for (QJsonValue i:gui["instrs"].toArray()) instrNames<<i["name"].toString();
    const auto rtlPath=dut["dut_file"].toString();
    auto rtlDisplay=QDir(root).relativeFilePath(rtlPath);
    if (rtlDisplay.startsWith("../") || QDir::isAbsolutePath(rtlDisplay)) rtlDisplay=QFileInfo(rtlPath).fileName();
    const auto projectName=QFileInfo(root).fileName();
    QString recent="暂无";
    if (result) recent=!result->counts.applicable?"不适用":!result->counts.collected?"未采集":
                           QString("%1 / %2").arg(result->counts.passed).arg(result->counts.tasks);
    d.counts={QString::number(totalPorts),QString::number(instructions),QString::number(cases),recent};
    d.countDetails={QString("%1 输入 / %2 输出").arg(inputs).arg(outputs)+(inouts?QString(" / %1 双向").arg(inouts):QString()),
        instrNames.join("  ·  "),QString{},result && result->counts.collected?QString("通过 / 请求"):QString{}};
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
        // Configuration presence is independent of the current main task
        // or the execution verdict. Keep both declared adapter counts in
        // the visible state card (not a competing primary/action).
        const auto declared=QString("%1：%2 个 CSR 阶段 · %3 个外设响应器；%4实际执行范围与独立证据待核验。")
            .arg(phases?QString("声明式验证已配置"):QString("外设响应器已配置"))
            .arg(phases).arg(responders.size())
            .arg(!result||result->request.kind==RunKind::Tool?QString("尚未运行，"):QString{});
        d.risk=declared+(d.risk.isEmpty()?QString{}:"\n"+d.risk);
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

bool Window::openOverviewResult(bool firstError){
    if(root.isEmpty()||busy)return false;
    const auto origin=currentPage()==Overview?root:QString{};
    const auto facts=overviewFacts&&overviewFacts->key==overviewFactsIdentity()?overviewFacts:nullptr;
    if(!facts||!facts->archive){
        if(lastRun&&lastRun->ledger.active()){invokeAction("run.open");return true;}
        if(facts&&facts->error){
            // Invalid/skipped archive metadata has no legitimate task
            // identity to select; the real history scope explains skipped
            // records without borrowing a different record as its result.
            selectWorkspaceStage(4);
            report(facts->resultReason);
            if(currentPage()==History&&!origin.isEmpty()&&root==origin)overviewReturnRoot=origin;
            return currentPage()==History;
        }
        report("原始记录尚未核对，无法定位特定历史任务。");return false;
    }
    const auto run=facts->archive->summary.request.runId;
    const auto pair=facts->selectedPair;
    selectWorkspaceStage(4);
    if(currentPage()!=History||!runHistory)return false;
    // Even if a subsequent immutable identity check refuses selection,
    // the user really reached History from Overview and may return.
    if(!origin.isEmpty()&&root==origin)overviewReturnRoot=origin;
    auto* board=static_cast<RunHistoryBoard*>(runHistory);
    const auto* e=board->trustEntry();
    if(pair.first.isEmpty()){
        if(!e||e->summary.request.runId!=run){report("原始记录尚未找到，不能借用别的运行结果。");return false;}
    }else if(!board->selectArchivedTask(run,pair)){
        report("未找到原运行、用例与种子的精确记录；不使用其他任务替代。");return false;
    }
    if(firstError){
        const auto relative=facts->archive->proof.directory+"/sim_"+pair.first+"_"+pair.second+".log";
        board->focusOriginalFirstError(facts->firstLogLine,facts->archive->proof.logs.value(relative));
    }
    return true;
}

void Window::revealOverviewBinding(){
    if(!overviewFacts||overviewFacts->key!=overviewFactsIdentity())return;
    const auto facts=overviewFacts;
    selectPage(Ports);
    if(currentPage()!=Ports)return;
    filter->clear();
    portDirection->setCurrentIndex(0);portPurpose->setCurrentIndex(0);
    auto* model=table->model();
    if(model&&table->selectionModel()){
        table->clearSelection();
        for(int row=0;row<model->rowCount();++row){
            const auto i=model->index(row,0);
            if(!facts->bindingCandidates.contains(i.data().toString()))continue;
            if(table->selectionModel()->selectedRows().isEmpty()){
                table->setCurrentIndex(i);table->scrollTo(i,QAbstractItemView::PositionAtCenter);
            }
            table->selectionModel()->select(i,QItemSelectionModel::Select|QItemSelectionModel::Rows);
        }
    }
    report(facts->bindingReason+" 绑定需经工程导入确认；修改端口标注不会改实际 RTL 绑定。");
}

void Window::activateOverviewPrimary() {
    if(root.isEmpty())return;
    const auto shown=overviewIntent;
    updateOverview();
    if(shown!=overviewIntent||shown==OverviewIntent::None)return;
    if(busy&&shown!=OverviewIntent::Progress)return;
    switch(shown){
    case OverviewIntent::Bind:revealOverviewBinding();break;
    case OverviewIntent::Expectation:
        if(overviewFacts&&overviewFacts->key==overviewFactsIdentity()&&overviewFacts->tableAvailable&&!stale){
            invokeAction("check.table");break;
        }
        if(document.value("gui").toObject().value("instrs").toArray().isEmpty())selectPage(Instructions);
        else {selectPage(Cases);report("请关联实际用例与独立期望；仅存在 RM 文件不代表有效比较。");}
        break;
    case OverviewIntent::Review:
        // Review does not silently reload/rebase externally edited source.
        // The existing guard reports the actual blocked input.
        invokeAction("project.review");
        if(currentPage()!=Review&&!busy)selectPage(Review);
        break;
    case OverviewIntent::TableRun:invokeAction("check.table");break;
    case OverviewIntent::Run:case OverviewIntent::Progress:invokeAction("run.open");break;
    case OverviewIntent::Error:case OverviewIntent::Summary:openOverviewResult();break;
    case OverviewIntent::First:openOverviewResult(true);break;
    case OverviewIntent::Retest:
        if(openOverviewResult()&&hotReverify){
            // Navigate to the one guarded current-source retest control. Keep
            // the original historical record/seed and never launch on route.
            if(auto* t=taskWorkspace->findChild<QAbstractButton*>("hotReverifyToggle");t&&!t->isChecked())t->click();
        }
        break;
    case OverviewIntent::Unmeasured:
        if(openOverviewResult())selectWorkspaceStage(5);
        break;
    default:break;
    }
}

void Window::activateOverviewSecondary(){
    if(root.isEmpty()||busy)return;
    const auto shown=overviewExtra;
    updateOverview();
    if(shown!=overviewExtra)return;
    switch(shown){
    case OverviewIntent::Compile:
        invokeAction("run.open");
        if(runPage&&currentPage()==Regression)
            if(auto* target=runPage->findChild<QComboBox*>("target")){
                const auto index=target->findText("comp");
                if(index>=0)target->setCurrentIndex(index);
            }
        break;
    case OverviewIntent::Trial:invokeAction("run.source");break;
    case OverviewIntent::Import:invokeAction("project.import");break;
    case OverviewIntent::Run:invokeAction("run.open");break;
    default:break;
    }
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
