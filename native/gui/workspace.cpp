#include "gui/table_widths.hpp"
#include "gui/workspace_split.hpp"
#include "gui/window.hpp"
#include "gui/review.hpp"
#include "gui/simulation.hpp"
#include "gui/editor.hpp"
#include "gui/case_form.hpp"
#include "gui/quick_values.hpp"
#include "gui/studio.hpp"
#include "gui/overview_pane.hpp"
#include "gui/port_details.hpp"
#include <QtWidgets>
#include <algorithm>

namespace svut::desktop {
namespace {
bool darkTheme(int theme) {
    return theme==1 || (theme==2 && qApp->palette().color(QPalette::Window).lightness()<128);
}
}
void Window::appearance() {
    themeButton->setText(theme==0?"☼":theme==1?"☾":"◐");
    themeButton->setAccessibleName("切换主题");
    themeButton->setToolTip(theme==0?"浅色 · 点击切换":theme==1?"深色 · 点击切换":"跟随系统 · 点击切换");
    const bool dark=darkTheme(theme);
    styleStudio(this,nav,dark,fontSize);
    if (reviewPane) reviewPane->refreshTheme();
    if (auto code=findChild<QPlainTextEdit*>("parameterRtlCode"))
        static_cast<RmCodeView*>(code)->setCodeTheme(dark);
    updateVersion();
    updateLayout();
}
void Window::showEvent(QShowEvent* e) {
    QMainWindow::showEvent(e);
    if(!responsiveScreenBound&&windowHandle()){
        responsiveScreenBound=true;responsiveScreen=screen();responsiveDpr=devicePixelRatioF();responsiveLogicalSize=size();
        connect(windowHandle(),&QWindow::screenChanged,this,&Window::bindResponsiveScreen);
        bindResponsiveScreen(screen());
        refreshStudioGlyphs(this,nav,darkTheme(theme));
    }
}
void Window::bindResponsiveScreen(QScreen* target){
    if(responsiveDpiChange)disconnect(responsiveDpiChange);
    if(responsiveGeometryChange)disconnect(responsiveGeometryChange);
    if(target){
        responsiveDpiChange=connect(target,&QScreen::logicalDotsPerInchChanged,this,[this]{queueResponsiveScreen();});
        responsiveGeometryChange=connect(target,&QScreen::availableGeometryChanged,this,[this]{queueResponsiveScreen();});
    }
    if(target!=responsiveScreen)queueResponsiveScreen();
}
bool Window::event(QEvent* e){
    const auto type=e->type();const bool handled=QMainWindow::event(e);
    // Qt 6.2 fallback is QWindow::screenChanged plus QScreen DPI/geometry.
#if QT_VERSION >= QT_VERSION_CHECK(6,6,0)
    if(type==QEvent::DevicePixelRatioChange&&responsiveScreenBound)queueResponsiveScreen();
#else
    (void)type;
#endif
    return handled;
}
void Window::queueResponsiveScreen(){
    if(!responsiveScreenBound||responsiveScreenQueued)return;
    responsiveScreenQueued=true;
    QTimer::singleShot(0,this,[this]{
        responsiveScreenQueued=false;auto* target=screen();if(!target)return;
        const auto scale=devicePixelRatioF();const bool changed=responsiveScreen!=target||qAbs(scale-responsiveDpr)>0.001;
        // Preserve the useful logical viewport across mixed-DPI moves instead
        // of silently inheriting the old physical pixel size as a tiny client.
        // Clamp only on a real screen/DPI change or changed available area,
        // never fight a user's ordinary resize or programmatic test viewport.
        const auto avail=target->availableGeometry();
        if(!isMaximized()&&!isFullScreen()&&!isMinimized()&&(changed||!avail.contains(frameGeometry()))){
            const auto extra=frameGeometry().size()-size();const auto cap=avail.size()-extra;
            if(cap.width()>=minimumWidth()&&cap.height()>=minimumHeight()){
                auto wanted=(changed&&responsiveLogicalSize.isValid()?responsiveLogicalSize:size()).expandedTo(minimumSize()).boundedTo(cap);
                // Temporarily retain prior screen identity until Qt settles.
                if(wanted!=size())resize(wanted);
                const auto frame=frameGeometry();
                const QPoint at(qBound(avail.left(),frame.left(),qMax(avail.left(),avail.right()-frame.width()+1)),
                                qBound(avail.top(),frame.top(),qMax(avail.top(),avail.bottom()-frame.height()+1)));
                if(at!=frame.topLeft())move(pos()+at-frame.topLeft());
            }
        }
        responsiveScreen=target;responsiveDpr=scale;responsiveLogicalSize=size();
        if(changed)refreshStudioGlyphs(this,nav,darkTheme(theme));
        updateLayout();updateViewLayout();
    });
}
void Window::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
    if(responsiveScreenBound&&!responsiveScreenQueued&&screen()==responsiveScreen&&qAbs(devicePixelRatioF()-responsiveDpr)<0.001&&!isMaximized()&&!isFullScreen()&&!isMinimized())responsiveLogicalSize=size();
    updateLayout();
    updateViewLayout();
}
void Window::updateLayout() {
    if (!contentSplit || !inspector) return;
    const bool small=width()<1050;
    const bool medium=!small&&width()<1500;
    setProperty("responsiveTier",small?"compact":medium?"medium":"wide");
    const bool shortScreen=height()<610;
    const int page=currentPage();
    const bool landing=page==Overview;
    const bool ports=page==Ports;
    const bool runSurface=!root.isEmpty() && (page==Regression || page==History);
    const bool parameters=page==Parameters;
    const bool noSharedDetails=page==Cases || page==Instructions || page==Stimulus || page==Review || parameters;
    if (auto top=findChild<QWidget*>("studioTopBar")) {
        top->setFixedHeight(small?43:48);
        top->layout()->setContentsMargins(small?12:16,0,12,0);
    }
    if (cmdTrigger) cmdTrigger->setVisible(!small && width()>=1180);
    if (topUndo) topUndo->setVisible(!small);
    if (topRedo) topRedo->setVisible(!small);
    if (auto ver=findChild<QWidget*>("brandVersion")) ver->setVisible(!small);
    if (auto bottom=findChild<QFrame*>("footer")) bottom->setFixedHeight(small?28:32);
    if (auto help=findChild<QMenu*>("studioHelpMenu")) help->menuAction()->setVisible(!small);
    if (ports) {
        auto* host=findChild<QWidget*>("sharedSearch");
        auto* grid=host?qobject_cast<QGridLayout*>(host->layout()):nullptr;
        auto comboWidth=[](QComboBox* box) {
            int text=0;
            for (int i=0;i<box->count();++i)
                text=qMax(text,box->fontMetrics().horizontalAdvance(box->itemText(i)));
            QStyleOptionComboBox option;
            option.initFrom(box);
            option.rect=QRect(0,0,qMax(120,box->width()),box->height());
            const auto area=box->style()->subControlRect(QStyle::CC_ComboBox,&option,QStyle::SC_ComboBoxEditField,box);
            const auto preferred=box->style()->sizeFromContents(QStyle::CT_ComboBox,&option,
                QSize(text,box->fontMetrics().height()),box).width();
            return qMax(preferred,text+option.rect.width()-area.width()+5);
        };
        if (grid) {
            portDirection->setMinimumWidth(comboWidth(portDirection));
            portPurpose->setMinimumWidth(comboWidth(portPurpose));
            auto* columns=findChild<QPushButton*>("portColumns");
            if (columns) columns->setMinimumWidth(columns->sizeHint().width()+4);
            const int available=width()-(sidebar->isVisibleTo(this)?sidebar->width()+7:0)-
                                (shortScreen?32:48);
            const bool stacked=available<portFilters->sizeHint().width()+324;
            if (host->property("portsStacked").toBool()!=stacked || !host->property("portsStacked").isValid()) {
                host->setProperty("portsStacked",stacked);
                grid->removeWidget(filter);
                grid->removeWidget(portFilters);
                grid->addWidget(filter,0,0,1,stacked?2:1);
                grid->addWidget(portFilters,stacked?1:0,stacked?0:1,1,stacked?2:1,
                                stacked?Qt::AlignLeft:Qt::Alignment{});
            }
        }
    }
    if (auto h=findChild<QWidget*>("parameterHeader")) h->setVisible(parameters);
    if (auto b=findChild<QWidget*>("parameterSourcePane")) b->setVisible(parameters);
    if (auto b=findChild<QPushButton*>("parameterSearch")) {
        b->setVisible(parameters);
        b->setEnabled(!root.isEmpty() && !busy);
    }
    pageLayout->setContentsMargins(shortScreen?QMargins(16,12,16,12):QMargins(24,21,24,20));
    pageLayout->setSpacing(shortScreen?10:15);
    heading->setMinimumHeight(small?34:36);
    if (heading->property("compactHeading").toBool()!=small) {
        heading->setProperty("compactHeading",small);
        heading->style()->unpolish(heading);
        heading->style()->polish(heading);
    }
    timing->setMinimumHeight(shortScreen?135:185);
    if (auto* rail=dynamic_cast<WorkspaceSplit*>(sidebar->parentWidget())) {
        // On the narrow breakpoint navigation is a temporary full-height
        // page, not 192 pixels stolen from an already constrained main pane.
        const bool keyboardRail=small&&narrowNavOpen&&narrowKeyboardRail;
        sidebar->setMinimumWidth(small?(keyboardRail?192:0):160);
        sidebar->setMaximumWidth(small?(keyboardRail?192:QWIDGETSIZE_MAX):360);
        sidebar->setVisible(small?narrowNavOpen:!collapsed);
        if(auto* main=findChild<QWidget*>("workspacePane")){
            main->setMinimumWidth(small?0:590);main->setVisible(!small||!narrowNavOpen||keyboardRail);
        }
        rail->configure("shell/navigation",Qt::Horizontal,small,192,true);
    }
    if (foldNav) foldNav->setVisible(small || medium || collapsed);
    if (shortcutsBtn) shortcutsBtn->setVisible(!small);
    if (quickFilesDock) quickFilesDock->setVisible(!root.isEmpty());
    if (editRtlfBtn) editRtlfBtn->setEnabled(!root.isEmpty() && !busy);
    if (editMakefileBtn) editMakefileBtn->setEnabled(!root.isEmpty() && !busy);
    const bool overviewActions=landing && !root.isEmpty() && !small;
    findChild<QPushButton*>("simulate")->setVisible(overviewActions);
    open->setVisible(overviewActions);
    preview->setVisible(!small);
    if (brand) brand->setVisible(true);
    if (auto b=findChild<QPushButton*>("reload")) b->setVisible(ports && !small);
    if (auto b=findChild<QPushButton*>("portSample")) b->setVisible(ports);
    if (auto b=findChild<QPushButton*>("portStimulus")) b->setVisible(ports);
    if (auto b=findChild<QPushButton*>("toggleInfo")) {
        b->setVisible(ports);
        b->setText(small?(narrowPortDetailsOpen?"返回端口列表":"查看端口详情"):(medium?(hideInfo?"打开详情抽屉":"关闭详情抽屉"):(hideInfo?"显示详情":"收起详情")));
    }
    module->setTextFormat(Qt::PlainText);
    const QString projectName=QFileInfo(root).fileName();
    const auto dut=document["dut"].toObject();
    railProject->setProperty("responsiveFullText",root.isEmpty()?"验证工作台":"▱  "+projectName);
    module->setProperty("responsiveFullText",root.isEmpty()?QString("未打开工程"):dut["module"].toString());
    overviewCrumb->setVisible((landing || parameters) && !root.isEmpty());
    overviewCrumb->setProperty("responsiveFullText",parameters?dut["module"].toString():projectName+"   /   "+dut["module"].toString());
    if (overview) overview->compact(small);
    auto source=dut["dut_file"].toString();
    if (!source.isEmpty() && !root.isEmpty()) {
        source=QDir(root).relativeFilePath(source);
        if (source.startsWith("../") || QDir::isAbsolutePath(source)) source=QFileInfo(source).fileName();
    }
    if (footerPath) {
        footerPath->setProperty("responsiveFullText",root.isEmpty()?QString{}:page==Overview?projectName+" / ut_gui_config.json"
            :runSurface?QString("sim/Makefile")
            :page==Instructions?QString("tb/env/dut_protocol.sv")
            :page==Stimulus?QString("tb/env/dut_txn.sv"):source);
        footerPath->setVisible(!root.isEmpty());
    }
    if (footerNote) footerNote->setVisible(!small);
    const bool stacked=small && ports;
    const bool useInspector=!landing && !runSurface && !noSharedDetails && (stacked?narrowPortDetailsOpen:!hideInfo);
    if(auto* list=findChild<QWidget*>("workspaceTablePane"))list->setVisible(!stacked||!narrowPortDetailsOpen);
    if(ports)if(auto* search=findChild<QWidget*>("sharedSearch"))search->setVisible(!stacked||!narrowPortDetailsOpen);
    const auto direction=stacked?Qt::Vertical:Qt::Horizontal;
    if (contentSplit->orientation()!=direction) contentSplit->setOrientation(direction);
    contentSplit->setHandleWidth(small?12:16);
    inspector->setMinimumWidth(stacked?50:medium?220:250);
    inspector->setMaximumWidth(stacked?QWIDGETSIZE_MAX:medium?340:430);
    inspector->setMinimumHeight(0);
    table->setMinimumHeight(stacked?80:92);
    table->verticalHeader()->setDefaultSectionSize(qMax(fontMetrics().height()+6,compact?32:stacked?40:45));
    auto margins=inspector->layout();
    margins->setContentsMargins(stacked?16:18,stacked?14:18,stacked?16:18,stacked?12:16);
    margins->setSpacing(0);
    objectNameLabel->setFixedHeight(42);
    for(auto* w:{static_cast<QWidget*>(context),static_cast<QWidget*>(details),static_cast<QWidget*>(objectNameLabel),
                 static_cast<QWidget*>(info),static_cast<QWidget*>(follow)}) w->setVisible(!ports);
    if (portDetails) portDetails->setVisible(ports);
    if(auto* scroll=findChild<QScrollArea*>("portDetailsScroll"))scroll->setVisible(ports);
    inspector->setVisible(useInspector);
    if (auto* split=dynamic_cast<WorkspaceSplit*>(contentSplit))
        split->configure(ports?"ports/inspector":"workspace/inspector",direction,small,
                         stacked?4800:6800);
    objectNameLabel->setMinimumWidth(48);
    objectNameLabel->setMaximumWidth(QWIDGETSIZE_MAX);
    if (ports) refreshPortDetails();
    if(caseStack) fitCasePane();
    updateConfigSurface();
    if (runPage && page==Regression) {
        setRunResponsive(runPage,small||height()<800);
        if (auto* leftCol=runPage->findChild<QWidget*>("runLeftColumn"))
            if (auto* box=qobject_cast<QBoxLayout*>(leftCol->layout()))
                box->setDirection(small?QBoxLayout::LeftToRight:QBoxLayout::TopToBottom);
        if (auto* guardTable=runPage->findChild<QWidget*>("runGuardSources"))
            guardTable->setVisible(!small && !shortScreen);
        if (auto* split=dynamic_cast<WorkspaceSplit*>(runPage->findChild<QSplitter*>("runUpperConsoleSplit")))
            split->configure("run/upper-console",Qt::Vertical,small,small?7200:6700);
        if (auto* split=dynamic_cast<WorkspaceSplit*>(runPage->findChild<QSplitter*>("runSettingsSplit"))) {
            auto* settings=split->widget(0);
            settings->setMinimumWidth(small?0:320);
            settings->setMaximumWidth(small?QWIDGETSIZE_MAX:460);
            split->configure("run/settings-content",small?Qt::Vertical:Qt::Horizontal,small,small?3600:3300);
        }
        if (auto* split=dynamic_cast<WorkspaceSplit*>(runPage->findChild<QSplitter*>("runQueueContentSplit")))
            split->configure("run/queue-content",small?Qt::Vertical:Qt::Horizontal,small,4800);
        if (auto* split=dynamic_cast<WorkspaceSplit*>(runPage->findChild<QSplitter*>("runPresentationCanvas")))
            split->configure("run/results-diagnostics",small?Qt::Vertical:Qt::Horizontal,small,4600);
    }
    if (runHistory && page==History)
        if (auto* split=dynamic_cast<WorkspaceSplit*>(runHistory->findChild<QSplitter*>("historyCards")))
            split->configure("history/list-details",Qt::Vertical,small,4000);
    if (auto host=findChild<QWidget*>("workspaceTablePane")) {
        if (parameters) {
            // Fit parameter rows dynamically while leaving room for the RTL code card below.
            const int rowH=table->verticalHeader()->defaultSectionSize();
            const int headerH=qMax(32,table->horizontalHeader()->height());
            const int paramRows=qBound(1,table->model()?table->model()->rowCount():1,6);
            const int idealH=53+headerH+paramRows*rowH+6;
            const int targetH=qMin(idealH,qMax(138,height()/3));
            host->setFixedHeight(targetH);
            contentSplit->setFixedHeight(targetH);
        } else if (host->maximumHeight()!=QWIDGETSIZE_MAX) {
            host->setMinimumHeight(0);
            host->setMaximumHeight(QWIDGETSIZE_MAX);
            contentSplit->setMinimumHeight(0);
            contentSplit->setMaximumHeight(QWIDGETSIZE_MAX);
        }
    }
    static const QHash<QString,QStringList> tableKeys{
        {"conditionPins",{"name","width"}},{"conditionSources",{"name","condition","source"}},
        {"caseValues",{"name","value","source","status"}},{"caseLocalOverrides",{"name","source","value","action"}},
        {"runQueue",{"name","seed","status"}},{"results",{"name","seed","status","path","evidence"}},
        {"diagnostics",{"source","name","expected","actual","message"}},
        {"runHistoryList",{"kind","time","verdict","cases","tasks","seeds","passed","failed",
                           "stopped","cancelled","unknown","elapsed","running","queued"}},
        {"historyComparison",{"name","seed","prior","current","evidence"}},
        {"runHistoryTasks",{"name","seed","status","source"}},
        {"guardTable",{"source","path","message","status"}},
        {"runGuardSources",{"source","path","message","status"}}
    };
    for (auto* view:findChildren<QAbstractItemView*>()) {
        const auto id=view->objectName();
        if (!tableKeys.contains(id)) continue;
        auto* tab=qobject_cast<QTableView*>(view);
        auto* tree=qobject_cast<QTreeView*>(view);
        auto* head=tab?tab->horizontalHeader():tree?tree->header():nullptr;
        if (!head || view==table || !view->model()) continue;
        auto* policy=TableWidths::lookup(view);
        if (!policy) policy=TableWidths::attach(view,head,false,id=="diagnostics");
        auto keys=tableKeys.value(id);
        while (keys.size()<head->count()) keys<<"extra"+QString::number(keys.size());
        policy->configure(id,keys,small);
    }

}
void Window::updateVersion() {
    refreshTrustHUD();
    if (runPage && runPage->isVisible() && runRoot==root) refreshRunPage(runPage,{document,!history->isClean() || configPanelEditing() || pendingCaseInput(),stale});
    const bool dark=darkTheme(theme);
    const bool dirty=!history->isClean() || document.value("gui")["draft"].toBool();
    version->setProperty("empty",root.isEmpty());
    version->setProperty("dirty",stale || dirty);
    version->setProperty("stale",stale);
    version->style()->unpolish(version);
    version->style()->polish(version);
    if (stale) {
        version->setStyleSheet(dark?"color:#FB7185":"color:#BE123C");
        version->setText("●  磁盘有变化");
        version->setToolTip("先复制当前配置，再按 F5 核对磁盘版本。");
        return;
    }
    version->setStyleSheet(dirty?(dark?"color:#FBBF24":"color:#B45309"):(dark?"color:#34D399":"color:#047857"));
    version->setText(root.isEmpty()?"":dirty?"●  待回写":"✓  已同步");
    version->setToolTip(dirty?"GUI 修改已自动暂存，确认审阅回写后才会更新磁盘 SV":"当前配置与磁盘 SV 一致");
}
void Window::followSelection() {
    auto idx=table->currentIndex();
    const int page=currentPage();
    if (page==Overview) return activateOverviewPrimary();
    if (page==Regression || page==History) return findChild<QPushButton*>("simulate")->click();
    const auto target=idx.siblingAtColumn(page==Cases?1:0).data().toString();
    selectPage(page==Instructions?Cases:page==Cases?Instructions:page==Ports?Stimulus:Ports);
    if (page==Parameters) return;
    auto m=table->model();
    for (int r=0;r<m->rowCount();++r) {
        auto match=m->index(r,page==Instructions?1:0);
        if (!target.isEmpty() && match.data().toString()==target) {
            table->selectRow(r);
            table->scrollTo(match);
            return;
        }
    }
    table->setCurrentIndex({});
    report("没有对应记录    "+target);
}
} // namespace svut::desktop
