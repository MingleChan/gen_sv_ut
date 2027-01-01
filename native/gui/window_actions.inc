// Included after production window/panel definitions. Every registered
// alias, including palette and toolbar, dispatches through the same guard.
void Window::bindAction(const QString& id,QObject* surface,std::function<void()> dispatch,
                        bool wireControl,const QString& mousePath) {
    const auto& catalog=actionRoutes();
    if(!surface||!dispatch||surface->objectName().isEmpty()||actionBindings.contains(id)||
       std::none_of(catalog.cbegin(),catalog.cend(),[&](const auto& entry){return entry.id==id;})){
        // The exporter must expose real attempted duplicate/invalid bindings;
        // quietly overwriting or ignoring them would validate a damaged registry.
        auto failures=property("svutInvalidActionBindings").toStringList();
        failures.append(id);setProperty("svutInvalidActionBindings",failures);
        qWarning()<<"invalid or duplicate action binding"<<id;
        return;
    }
    actionBindings.insert(id,ActionBinding{surface,mousePath.isEmpty()?surface->objectName():mousePath,std::move(dispatch)});
    if(!wireControl)return;
    surface->setProperty("svutActionId",id);
    if(auto* a=qobject_cast<QAction*>(surface))
        connect(a,&QAction::triggered,this,[this,id]{invokeAction(id);});
    else if(auto* b=qobject_cast<QAbstractButton*>(surface))
        connect(b,&QAbstractButton::clicked,this,[this,id]{invokeAction(id);});
}
QAction* Window::addTaskAction(QMenu* menu,const QString& id,const QString& oldLabel,const QString& name,
                               std::function<void()> dispatch){
    auto* a=new QAction(oldLabel,this);
    if(menu)menu->addAction(a);
    a->setObjectName(name);
    a->setVisible(true);
    const auto& catalog=actionRoutes();
    const auto entry=std::find_if(catalog.cbegin(),catalog.cend(),[&](const auto& r){return r.id==id;});
    const auto path=entry==catalog.cend()?oldLabel:entry->primary;
    bindAction(id,a,std::move(dispatch),true,menu?menu->title()+" / "+oldLabel:path);
    return a;
}
void Window::showModelRoute(int tab){
    revealAdvancedPanel(validationTools,Cases);
    refreshTrustHUD();
    if(advancedPanel!=validationTools)return;
    if(tab==4)validationTools->refreshRuleBindings();
    if(tab>=0)if(auto* tabs=validationTools->findChild<QTabWidget*>("validationToolsTabs"))tabs->setCurrentIndex(tab);
}
ShrinkSelection Window::selectedShrinkTask() const {
    ShrinkSelection selection;
    if(!taskWorkspace)return selection;
    const auto context=taskWorkspace->selection();
    selection.run=context.value("run").toString();
    selection.task=context.value("task").toString();
    selection.testcase=context.value("case").toString();
    selection.seed=context.value("seed").toString();
    if(!selection.bound())return {};
    const RunPair pair{selection.testcase,selection.seed};
    const RunSummary* summary=nullptr;
    if(context.value("origin").toString()=="history"&&runHistory&&runRoot==root){
        const auto* board=static_cast<RunHistoryBoard*>(runHistory);
        const auto* original=board->trustEntry();
        if(original&&board->trustPair()==pair&&original->summary.request.runId==selection.run)
            summary=&original->summary;
    }else if(lastRun&&runRoot==root&&lastRun->ledger.active()&&
            lastRun->ledger.summary().request.runId==selection.run)summary=&lastRun->ledger.summary();
    if(!summary||pair.first.isEmpty()||pair.second.isEmpty()||selection.task!=pair.first+"_"+pair.second){
        selection.problem="所选任务身份尚未核验";return selection;
    }
    const auto it=std::find_if(summary->tasks.cbegin(),summary->tasks.cend(),[&](const auto& task){return task.pair==pair;});
    if(it==summary->tasks.cend()||it->state!=TaskState::Failed){
        selection.problem="所选任务不是已记录的失败任务，不能作为失败缩减来源";return selection;
    }
    // Ordinary run history currently stores verified log/source digests,
    // not an immutable scenario-layout receipt with a source directory.
    // A matching current file, task name, or seed alone is not provenance.
    return selection;
}
ResultSummary* Window::activeResultSummary() const {
    return currentPage()==History&&runRoot==root&&runHistory?
        static_cast<RunHistoryBoard*>(runHistory)->summaryView():nullptr;
}
QString Window::actionBlockedReason(const QString& id) const {
    const auto found=actionBindings.constFind(id);
    if(found==actionBindings.cend()||!found->surface||!found->dispatch)return "此入口尚未完成 GUI 迁移";
    if(busy&&id!="run.open")return "当前任务正在运行或读取工程";
    const bool noProjectAllowed=id=="case.scene"||id=="project.examples"||
        id=="project.import"||id=="result.verify"||id=="result.audit";
    if(root.isEmpty()&&!noProjectAllowed)return "尚未打开适用工程";
    if(id=="project.examples"&&!root.isEmpty()&&
       (!history||!history->isClean()||configPanelEditing()||pendingCaseInput()||
        document.value("gui").toObject().value("draft").toBool()))
        return "存在未保存或未应用的配置，请先处理草稿再切换示例";
    if(id=="run.source"&&history&&history->isClean()&&!stale&&!configPanelEditing()&&!pendingCaseInput()&&
       !document.value("gui").toObject().value("draft").toBool())return "当前没有可试跑的草稿或磁盘差异";
    if(id=="result.shrink"){
        const auto selected=selectedShrinkTask();
        if(!selected.problem.isEmpty())return selected.problem;
    }
    if(id=="run.sweep"||id=="result.shrink"||id=="check.table"){
        if(stale)return "磁盘源文件已变化，当前配置已过期";
        if(!history||!history->isClean()||configPanelEditing()||pendingCaseInput()||
           document.value("gui").toObject().value("draft").toBool())return "存在未保存或未应用的配置";
    }
    if(id=="check.table"&&!document.value("elastic_protocol").toObject().isEmpty())return "表格输入与期望当前仅支持固定延迟接口";
    if(id=="project.filelist"||id=="project.makefile"){
        if(stale)return "磁盘源文件已变化，当前配置已过期";
    }
    if(id=="input.sample"||id=="input.drive"){
        const auto p=currentPage();
        if(p!=Ports&&(id!="input.drive"||p!=Stimulus))return "当前页未选择适用的输入信号";
        const auto selected=table->selectionModel()->selectedRows();
        if(selected.isEmpty())return "没有选择输入信号";
        const auto dut=document.value("dut").toObject();
        const auto external=document.value("sync_meta").toObject().value("stim_external").toArray();
        for(const auto& r:selected){
            const auto pin=r.siblingAtColumn(0).data().toString();
            if(!eligibleInput(dut,pin))return "选择包含不可驱动的输出、时钟或复位信号";
            if(id=="input.drive"&&external.contains(pin))return "选择包含受保护的手写激励约束";
        }
    }
    if(id=="result.first"||id=="result.retest"){
        if(auto* summary=activeResultSummary();summary&&summary->local()){
            if(summary->hasTableFailure())return {};
            return "请选择可核验的表格失败记录或失败的单例与回归任务";
        }
    }
    if(id=="result.export"||id=="result.first"){
        if(!taskWorkspace)return "尚未选择原始任务";
        const auto c=taskWorkspace->selection();
        const auto origin=c.value("origin").toString();
        if(c.value("run").toString().isEmpty()||c.value("task").toString().isEmpty())return "尚未选择具体的原始运行和任务";
        if(id=="result.export"&&origin!="history")return "尚未在回归历史选定具体任务";
        if(id=="result.first"){
            if(origin=="history"&&activeResultSummary()&&
               static_cast<RunHistoryBoard*>(runHistory)->canFocusFirst())return {};
            auto* pane=origin=="history"?runHistory:runPage;
            auto* first=pane?pane->findChild<QPushButton*>("eventTimelineFirst"):nullptr;
            if(!first||!first->isEnabled())return "所选任务没有可用的原始首错事件";
        }
    }
    return {};
}
QString Window::actionNextStep(const QString& id) const {
    const auto reason=actionBlockedReason(id);
    if(reason.isEmpty())return {};
    if(reason.contains("尚未完成"))return "待相应实施包落实真实 GUI 主路径；不要把 CLI 当成 GUI 已交付。";
    if(reason.contains("正在运行"))return "等待当前操作结束，或在运行区明确停止后重试。";
    if(reason.contains("尚未打开"))return "通过文件菜单或工程概览打开工程，再选择相应对象。";
    if(reason.contains("没有可试跑"))return "先配置用例或激励，再从运行页面明确选择草稿试跑。";
    if(reason.contains("源文件"))return "重新读取工程，核实磁盘变更和草稿，再重试。";
    if(reason.contains("仅支持固定延迟"))return "当前握手工程从激励场景和握手黄金模型配置检查。";
    if(reason.contains("未保存"))return "应用或放弃未提交的表单，在回写审阅确认后重试。";
    if(reason.contains("手写激励"))return "在原始受管或用户自有的 SV 中核对手写约束；使用普通配置时选择非保护输入。";
    if(id=="result.shrink"&&reason.contains("任务"))return "从结果区选择原始失败任务；成功、未知或未核验任务不可绑定。独立场景核验须先取消当前历史任务选择。";
    if(id=="input.sample"||id=="input.drive")return "打开 DUT 端口，选数据或控制输入（排除时钟、复位、输出）；配置激励也可从激励表选行。";
    return "打开运行或回归历史，选定对应原始任务与 seed；没有可核验证据时先采集证据。";
}
QSet<QString> Window::actionTargets() const {
    QSet<QString> targets;
    for(auto it=actionBindings.cbegin();it!=actionBindings.cend();++it)
        if(it->surface&&it->dispatch)targets.insert(it.key());
    return targets;
}
QJsonArray Window::actionInventory() const {
    QJsonArray all;
    for(const auto& route:actionRoutes()){
        auto row=actionRouteJson(route);
        const auto it=actionBindings.constFind(route.id);
        const bool bound=it!=actionBindings.cend()&&it->surface&&bool(it->dispatch);
        // A historical navigation callback can be useful now, but a lazy
        // page's nav list is not proof that its actual business control is
        // the unique primary GUI surface. UX02 / later owners close that.
        bool navPrimary=false;
        if(bound&&it->surface.data()==nav)
            for(int n=0;n<nav->count();++n)if(nav->item(n)->data(RouteIdRole).toString()==route.id)navPrimary=true;
        const bool delivered=bound&&(it->surface.data()!=nav||navPrimary);
        row["delivered"]=delivered;
        // The actual object and mouse path come from mounted GUI bindings.
        // Do not substitute the intended primary-path prose for a widget.
        row["objectName"]=bound?it->surface->objectName():QString{};
        row["surface"]=bound?it->mousePath:QString{};
        row["target"]=bound?route.id:QString{};
        row["status"]=delivered?"bound":"pending";
        if(bound&&!delivered)row["exclusion_reason"]="原导航可达；真实业务主控件及受限态待迁移、复验";
        row["disabled_reason"]=actionBlockedReason(route.id);
        row["next_step"]=actionNextStep(route.id);
        all.append(row);
    }
    for(const auto& id:property("svutInvalidActionBindings").toStringList())
        all.append(QJsonObject{{"task_id",id},{"status","invalid binding"}});
    return all;
}
QByteArray Window::actionContextStamp() const {
    // A palette is modal to the user, not to queued I/O, file watchers,
    // or async project loading. Freeze the actual selected identity and
    // current project generation; don't run a formerly permitted action
    // against a different project or a different selection after closing.
    QJsonObject c{{"project",root},{"generation",QString::number(generation)},
                  {"editEpoch",QString::number(editEpoch)},{"revision",document.value("_revision")},
                  {"dirty",history&&!history->isClean()},{"stale",stale},{"busy",busy},{"page",currentPage()}};
    if(taskWorkspace)c["selection"]=QJsonObject::fromVariantMap(taskWorkspace->selection());
    if(auto* summary=activeResultSummary();summary&&summary->local())
        if(auto* view=summary->findChild<QComboBox*>("on04ResultSelection"))
            c["localReceipt"]=view->currentData().toString();
    QJsonArray selected;
    if(table&&table->selectionModel())for(const auto& index:table->selectionModel()->selectedRows())
        selected.append(index.siblingAtColumn(0).data().toString());
    c["rows"]=selected;
    return QJsonDocument(c).toJson(QJsonDocument::Compact);
}
bool Window::invokeAction(const QString& id){
    const auto reason=actionBlockedReason(id);
    if(!reason.isEmpty()){
        report(reason+"。"+actionNextStep(id));return false;
    }
    if(QApplication::activeModalWidget()){
        report("先关闭当前对话框，再使用新的任务入口。");return false;
    }
    const auto dispatch=actionBindings.value(id).dispatch;
    if(!dispatch)return false;
    dispatch();return true;
}
void Window::refreshActionRoutes(){
    for(auto it=actionBindings.begin();it!=actionBindings.end();++it){
        if(auto* a=qobject_cast<QAction*>(it->surface.data())){
            const auto why=actionBlockedReason(it.key());
            a->setEnabled(why.isEmpty());
            const auto& catalog=actionRoutes();
            const auto route=std::find_if(catalog.cbegin(),catalog.cend(),[&](const auto& r){return r.id==it.key();});
            const auto description=route==catalog.cend()?it->mousePath:route->context+" · "+it->mousePath;
            a->setToolTip(why.isEmpty()?description:why+"。"+actionNextStep(it.key()));
            a->setStatusTip(a->toolTip());
        }
    }
    if(auto* a=findChild<QAction*>("runOpenAction"))a->setEnabled(actionBlockedReason("run.open").isEmpty());
    if(nav)for(int i=0;i<nav->count();++i){
        auto* row=nav->item(i);
        if(row->data(RouteIdRole).toString()!="run.open")continue;
        const auto reason=actionBlockedReason("run.open");
        row->setToolTip(reason.isEmpty()?"打开当前运行任务；不会启动仿真":reason+"。"+actionNextStep("run.open"));
        row->setData(Qt::AccessibleDescriptionRole,"运行 · "+row->toolTip());
    }
    // Actual project/read and run state transitions already refresh route
    // enablement. Publish the same current overview reason on that event
    // rather than waiting for the next periodic HUD tick.
    refreshOverviewWhenChanged();
}


void Window::refreshZoneMenu(){
    if(!zoneActions||!zoneMenu||!taskWorkspace)return;
    const int zone=taskWorkspace->zone();
    static const QStringList names{"工程操作","用例与检查操作","运行方式","结果工具"};
    zoneActions->setText(names.value(zone,"任务操作"));
    zoneActions->setToolTip(TaskWorkspace::zoneName(zone)+" · 仅当前任务区相关操作；Ctrl+K 可搜索旧名");
    if(zoneMenu->isVisible()||(zoneMenu->property("workspaceZone").toInt()==zone&&zoneMenu->property("workspaceZone").isValid()))return;
    zoneMenu->clear();
    zoneMenu->setProperty("workspaceZone",zone);
    auto section=[&](int area,const QString& title,std::initializer_list<const char*> ids){
        if(area==zone)zoneMenu->addSection(title);
        for(auto id:ids){
            auto route=actionBindings.find(id);
            if(route==actionBindings.end())continue;
            if(auto* a=qobject_cast<QAction*>(route->surface.data())){
                // Evidence records the actual mounted control, not just
                // the intended prose in routes.psv.
                route->mousePath=TaskWorkspace::zoneName(area)+" / "+names.value(area)+" / "+title+" / "+a->text();
                if(area==zone)zoneMenu->addAction(a);
            }
        }
    };
    section(0,"工程变更",{"project.review"});
    if(zone==0){
        if(auto* evo=findChild<QAction*>("ev01EvolutionAction"))zoneMenu->addAction(evo);
        if(auto* env=findChild<QAction*>("envCheckAction"))zoneMenu->addAction(env);
    }
    section(0,"高级 · 直接保存落盘",{"project.filelist","project.makefile"});
    section(1,"激励",{"case.scene","input.drive"});
    section(1,"期望与协议",{"check.models","check.dpi","check.sva"});
    if(zone==1){
        auto* rulesAct=zoneMenu->addAction("受限规则与 FIFO 模板",[this]{
            showModelRoute(4);
        });
        rulesAct->setEnabled(!root.isEmpty()&&!busy);
    }
    section(2,"运行方式",{"run.quick","run.policy","run.source","run.sweep"});
    if(zone==2){
        auto* selAct=zoneMenu->addAction("缩减回归与按影响选测…",[this]{
            if(!root.isEmpty()&&!busy)showEv03RegressionDialog(this,root);
        });
        selAct->setEnabled(!root.isEmpty()&&!busy);
    }
    section(3,"首错与历史",{"result.first","result.history","result.shrink"});
    section(3,"覆盖与波形",{"result.scenes","result.rtlcov","result.gap","result.merge","result.clocks"});
    if(zone==3){
        auto* unvAct=zoneMenu->addAction("未验证行为与缺口",[this]{
            selectWorkspaceStage(5);showCoverageSurface(6);
        });
        unvAct->setEnabled(!root.isEmpty()&&!busy);
    }
    section(3,"外部日志",{"result.audit"});
    section(3,"移交与辅助",{"result.export","result.verify","result.assist"});
    refreshActionRoutes();
}
void Window::revealAdvancedPanel(QWidget* panel,int page){
    if(!panel||!advancedDock||!finishPageEditor())return;
    selectPage(page);
    if(currentPage()!=page)return;
    advancedPanel=panel;
    if(auto* title=advancedDock->findChild<QLabel*>("advancedPanelTitle")){
        if(panel==validationTools)title->setText("参考模型与协议断言");
        else if(panel==dpiModel)title->setText("C/C++ 参考模型 (DPI)");
        else if(panel==aiAssist)title->setText("离线辅助分析");
        else title->setText("高级工具");
    }
    for(auto* other:{static_cast<QWidget*>(validationTools),static_cast<QWidget*>(dpiModel),static_cast<QWidget*>(aiAssist)})
        if(other&&other!=panel)other->hide();
    panel->show();
    advancedDock->show();
    enforceAdvancedSurface();
    advancedDock->verticalScrollBar()->setValue(0);
}
void Window::closeAdvancedPanel(bool restore){
    if(!advancedPanel)return;
    advancedPanel->hide();advancedPanel=nullptr;
    if(advancedDock)advancedDock->hide();
    for(const auto& w:hiddenForAdvanced)if(w)w->show();
    hiddenForAdvanced.clear();
    if(restore&&currentPage()>=0)showPage(currentPage());
}
void Window::enforceAdvancedSurface(){
    if(!advancedPanel||!advancedDock||!pageLayout)return;
    for(int i=0;i<pageLayout->count();++i){
        auto* w=pageLayout->itemAt(i)->widget();
        if(w&&w!=advancedDock&&!w->isHidden()){
            if(!hiddenForAdvanced.contains(w))hiddenForAdvanced.append(w);
            w->hide();
        }
    }
    if(inspector)inspector->hide();
    advancedDock->show();advancedPanel->show();
}
