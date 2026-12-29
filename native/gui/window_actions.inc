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
    auto* a=menu->addAction(oldLabel);
    a->setObjectName(name);
    a->setVisible(true);
    bindAction(id,a,std::move(dispatch),true,menu->title()+" / "+oldLabel);
    return a;
}
void Window::showModelRoute(int tab){
    selectPage(Overview);refreshTrustHUD();
    if(dpiModel)dpiModel->hide();
    if(aiAssist)aiAssist->hide();
    overview->revealValidationTools(validationTools);
    if(tab>=0)if(auto* tabs=validationTools->findChild<QTabWidget*>("validationToolsTabs"))tabs->setCurrentIndex(tab);
}
QString Window::actionBlockedReason(const QString& id) const {
    const auto found=actionBindings.constFind(id);
    if(found==actionBindings.cend()||!found->surface||!found->dispatch)return "此入口尚未完成 GUI 迁移";
    if(busy&&id!="run.open")return "当前任务正在运行或读取工程";
    const bool noProjectAllowed=id=="case.scene"||id=="project.examples"||id=="project.import";
    if(root.isEmpty()&&!noProjectAllowed)return "尚未打开适用工程";
    if(id=="project.examples"&&!root.isEmpty())return "经典示例当前仅从空工作台创建";
    if(id=="run.source"&&history&&history->isClean()&&!stale&&!configPanelEditing()&&!pendingCaseInput()&&
       !document.value("gui").toObject().value("draft").toBool())return "当前没有可试跑的草稿或磁盘差异";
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
    if(id=="result.export"||id=="result.first"){
        if(!taskWorkspace)return "尚未选择原始任务";
        const auto c=taskWorkspace->selection();
        const auto origin=c.value("origin").toString();
        if(c.value("run").toString().isEmpty()||c.value("task").toString().isEmpty())return "尚未选择具体的原始运行和任务";
        if(id=="result.export"&&origin!="history")return "尚未在回归历史选定具体任务";
        if(id=="result.first"){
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
    if(reason.contains("空工作台"))return "另开 Studio 空窗口体验经典示例，不关闭当前工程。";
    if(reason.contains("没有可试跑"))return "先配置用例或激励，再从运行页面明确选择草稿试跑。";
    if(reason.contains("源文件"))return "重新读取工程，核实磁盘变更和草稿，再重试。";
    if(reason.contains("仅支持固定延迟"))return "当前握手工程从激励场景和握手黄金模型配置检查。";
    if(reason.contains("未保存"))return "应用或放弃未提交的表单，在回写审阅确认后重试。";
    if(reason.contains("手写激励"))return "在原始受管或用户自有的 SV 中核对手写约束；使用普通配置时选择非保护输入。";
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
        const bool delivered=bound&&it->surface.data()!=nav;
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
    if(auto* a=findChild<QAction*>("reviewRouteAlias"))a->setEnabled(actionBlockedReason("project.review").isEmpty());
}
