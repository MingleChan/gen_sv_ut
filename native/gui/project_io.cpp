#include "gui/window.hpp"
#include "gui/case_form.hpp"
#include <algorithm>
#include "gui/pages/conditions.hpp"
#include "gui/pages/stimulus.hpp"
#include "gui/view_state.hpp"
#include "gui/editor.hpp"
#include "core/workbench.hpp"
#include "gui/review.hpp"
#include "core/sv_text.hpp"
#include <QCryptographicHash>
#include <QScopedValueRollback>
#include <QtWidgets>
#include <QtConcurrentRun>

namespace svut::desktop {
namespace {
struct Result {
    QJsonObject data;
    QStringList warnings;
    QString error, backup;
    std::shared_ptr<Pending> plan;
    std::shared_ptr<Recovery> undo;
};

Result process(const QString& folder,Operation op,const QJsonObject& document,
               std::shared_ptr<Pending> plan,std::shared_ptr<Recovery> recovery) {
    Result result;
    try {
        const auto dir=sv::path_from_utf8(folder.toStdString());
        EditRequest request;
        request.include_case_identities=true;
        request.keep_external_stimulus=true;
        if (op==Operation::Draft || op==Operation::Preview) {
            request.action=op==Operation::Draft?EditAction::draft:EditAction::patch;
            request.write=op==Operation::Draft;
            const QJsonObject input{{"gui",document["gui"]},{"_revision",document["_revision"]}};
            request.document=QJsonDocument(input).toJson(QJsonDocument::Compact).toStdString();
        } else if (op==Operation::Discard) {
            request.action=EditAction::sync;
            request.discard_draft=true;
            request.write=true;
        }
        if (op==Operation::Preview || op==Operation::Restore || op==Operation::Resolve) {
            auto plan=std::make_shared<Pending>(dir);
            if (op==Operation::Resolve) request.accept_disk=true;
            if (op!=Operation::Restore) plan->prepare(request);
            else if (recovery) plan->restore(*recovery);
            else throw std::runtime_error("没有可恢复的写入");
            result.plan=std::move(plan);
            return result;
        }
        if (op==Operation::Apply) {
            // The tree owns both the reviewed bytes and the original snapshots.
            // No re-planning or second choice of shared RM targets at commit.
            if (!plan || !plan->undo || plan->files.isEmpty())
                throw std::runtime_error("没有已经确认的事务");
            plan->undo->backup=plan->tree.commit();
            result.undo=plan->undo;
            result.backup=QString::fromStdString(sv::utf8(result.undo->backup));
            if (plan->kind!=Pending::Restore) {
                result.data=plan->data;
                result.warnings=plan->warnings;
                return result;
            }
        }
        const auto edit=edit_project(dir,request);
        const auto doc=QJsonDocument::fromJson(QByteArray::fromStdString(edit.document));
        if (!doc.isObject()) throw std::runtime_error("Invalid workbench document");
        result.data=doc.object();
        for (const auto& w : edit.warnings) result.warnings << QString::fromStdString(w);
    } catch (const std::exception& e) {
        result.error=QString::fromUtf8(e.what());
        if (op==Operation::Open && result.error.startsWith("Draft conflicts with disk")) {
            try {
                auto resolving=std::make_shared<Pending>(sv::path_from_utf8(folder.toStdString()));
                EditRequest accept;
                accept.accept_disk=true;
                accept.include_case_identities=true;
                accept.keep_external_stimulus=true;
                resolving->prepare(accept);
                result.plan=std::move(resolving);
                result.error.clear();
            } catch (const std::exception& problem) {
                result.error=QString::fromUtf8(problem.what());
            }
        }
    }
    return result;
}
}


QByteArray Window::reviewInputDigest() const {
    const auto bytes=QJsonDocument(QJsonObject{{"gui",document.value("gui")},
        {"revision",document.value("_revision")}}).toJson(QJsonDocument::Compact);
    return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256);
}

bool Window::reviewInputCurrent() const {
    return reviewSession.sourceRoot==root && reviewSession.editEpoch==editEpoch &&
           reviewSession.revision==document.value("_revision") &&
           reviewSession.inputDigest==reviewInputDigest();
}

QString Window::reviewPendingReason() const {
    const auto fields=conditionPanel?conditionPanel->pendingEntries():QStringList{};
    if (!fields.isEmpty()) return "以下条件尚未应用："+fields.join("、")+"。";
    if (stimulusPanel && stimulusPanel->editing()) return "随机激励有未应用的输入。";
    if (caseFormOpen && caseForm && caseForm->isDirty()) return "测试用例表单有未应用的输入。";
    if (!rmDrafts.isEmpty()) return "参考模型有未应用的输入。";
    if (table && table->findChild<QLineEdit*>()) return "表格有未提交的单元格输入。";
    return {};
}

void Window::jumpToReviewInput() {
    auto locate=[this](const QString& name){
        for (int attempt=0;attempt<2;++attempt) {
            for (int r=0;r<table->model()->rowCount();++r) {
                const auto idx=table->model()->index(r,0);
                if (idx.data().toString()!=name) continue;
                table->selectRow(r);
                table->scrollTo(idx);
                return true;
            }
            if (attempt==0) filter->clear();
        }
        return false;
    };
    if (conditionPanel && conditionPanel->editing()) {
        const auto instruction=conditionPanel->firstPendingInstruction();
        if (conditionPanel->hasSamplingDraft() || instruction.isEmpty()) signalsMenu(false);
        else {
            selectPage(Instructions);
            if (locate(instruction)) signalsMenu(true);
            else report("目标指令已不存在。请恢复该指令，或在条件区处理未绑定的草稿。");
        }
    } else if (stimulusPanel && stimulusPanel->editing()) {
        selectPage(Stimulus);
        focusStimulusEditor();
    } else if (caseFormOpen && caseForm && caseForm->isDirty()) {
        selectPage(Cases);
    } else if (!rmDrafts.isEmpty()) {
        selectPage(Instructions);
        if (locate(rmDrafts.constBegin().key())) openConfigRm(table->currentIndex(),true);
        else report("参考模型的目标指令已不存在；请恢复该指令并核对草稿。");
    }
}

void Window::initReviewPane(QVBoxLayout* host) {
    reviewPane=new ReviewPane;
    host->addWidget(reviewPane,1);
    reviewPane->hide();
    reviewPane->onApply=[this]{applyReview();};
    reviewPane->onCancel=[this]{cancelReview(true);};
    reviewPane->onRegenerate=[this]{
        if (reviewSession.state==ReviewState::Applying) return;
        beginReview(reviewSession.request,reviewSession.targetRoot.isEmpty()?root:reviewSession.targetRoot);
    };
    reviewPane->onJumpInput=[this]{jumpToReviewInput();};
    auto* targetWatch=new QFileSystemWatcher(reviewPane);
    targetWatch->setObjectName("reviewTargetWatch");
    auto* targetDebounce=new QTimer(targetWatch);
    targetDebounce->setSingleShot(true);
    targetDebounce->setInterval(200);
    connect(targetWatch,&QFileSystemWatcher::fileChanged,targetDebounce,[targetDebounce]{targetDebounce->start();});
    connect(targetWatch,&QFileSystemWatcher::directoryChanged,targetDebounce,[targetDebounce]{targetDebounce->start();});
    connect(targetDebounce,&QTimer::timeout,reviewPane,[this]{verifyReview();});
    autoDraftTimer=new QTimer(this);
    autoDraftTimer->setSingleShot(true);
    autoDraftTimer->setInterval(120);
    connect(autoDraftTimer,&QTimer::timeout,this,&Window::runAutoDraft);
    connect(history,&QUndoStack::indexChanged,reviewPane,[this]{
        if (installingProjectSnapshot) return;
        ++editEpoch;
        invalidateReview("工作区编辑、撤销或重做使原差异过期。");
        scheduleAutoDraft();
    });
    const auto provisional=[this]{refreshReviewActions();};
    // Connect after the editors have constructed their own handlers so dirty
    // state has already been recomputed when the review guards observe it.
    for (auto* edit:centralWidget()->findChildren<QLineEdit*>())
        connect(edit,&QLineEdit::textEdited,reviewPane,provisional);
    for (auto* combo:centralWidget()->findChildren<QComboBox*>())
        connect(combo,&QComboBox::activated,reviewPane,provisional);
    connect(code,&QPlainTextEdit::textChanged,reviewPane,provisional);
    auto* ongoing=new QTimer(reviewPane);
    ongoing->setObjectName("reviewOngoingTimer");
    ongoing->setInterval(100);
    connect(ongoing,&QTimer::timeout,reviewPane,[this,ongoing]{
        const auto s=reviewSession.state;
        const bool active=s==ReviewState::Preparing || s==ReviewState::Ready ||
                          (currentPage()==Review && (s==ReviewState::Stale || s==ReviewState::Error));
        if (!active) { ongoing->stop(); return; }
        refreshReviewActions();
    });
}

void Window::scheduleAutoDraft() {
    if (root.isEmpty() || stale || installingProjectSnapshot) return;
    autoDraftDirty=true;
    if (autoDraftTimer) autoDraftTimer->start();
}

void Window::runAutoDraft() {
    if (busy || root.isEmpty() || stale || autoDraftInFlight || !autoDraftDirty) return;
    if (history->isClean() && !document.value("gui")["draft"].toBool()) {
        autoDraftDirty=false;
        return;
    }
    if (validation && !validation->text().isEmpty()) return;
    const QString dir=root;
    const quint64 epoch=editEpoch, gen=++generation;
    const QJsonObject snap=document;
    autoDraftInFlight=true;
    autoDraftDirty=false;
    auto* watch=new QFutureWatcher<Result>(this);
    connect(watch,&QFutureWatcher<Result>::finished,this,[this,watch,dir,epoch,gen]{
        const auto result=watch->result();
        watch->deleteLater();
        autoDraftInFlight=false;
        auto continuation=std::move(afterAutoDraft);
        if (gen==generation && dir==root) {
            if (!result.error.isEmpty()) {
                const bool outdated=result.error.contains("Stale") || result.error.contains("changed") ||
                    result.error.contains("conflicts with disk");
                if (outdated) {
                    stale=true;
                    updateVersion();
                    report("磁盘已变化，保留当前编辑。请复制当前配置后重新加载，过期版本无法回写。");
                }
            } else {
                const auto oldRev=document.value("_revision");
                const auto newRev=result.data.value("_revision");
                document["_revision"]=newRev;
                if (stimulusPanel) stimulusPanel->advanceRevision(oldRev,newRev);
                if (conditionPanel) conditionPanel->advanceRevision(oldRev,newRev);
                if (formRevision==oldRev) formRevision=newRev;
                for (auto& b : rmDraftBases) if (b.revision==oldRev) b.revision=newRev;
                for (auto& r : caseRemovals) if (r.revision==oldRev) r.revision=newRev;
                document["file_hashes"]=result.data.value("file_hashes");
                document["sync_meta"]=result.data.value("sync_meta");
                auto gui=document.value("gui").toObject();
                gui["draft"]=true;
                document["gui"]=gui;
                monitor();
                if (debounce) debounce->stop();
                updateVersion();
                if (editEpoch!=epoch || autoDraftDirty) scheduleAutoDraft();
            }
        }
        if (continuation) continuation();
    });
    watch->setFuture(QtConcurrent::run(process,dir,Operation::Draft,snap,
                                       std::shared_ptr<Pending>{},std::shared_ptr<Recovery>{}));
}

void Window::flushAutoDraftSync() {
    if (autoDraftTimer) autoDraftTimer->stop();
    if (root.isEmpty() || stale) return;
    if (autoDraftInFlight) {
        QElapsedTimer waited;
        waited.start();
        while (autoDraftInFlight && waited.elapsed()<2000)
            QCoreApplication::processEvents(QEventLoop::AllEvents,20);
    }
    if (autoDraftDirty && (!validation || validation->text().isEmpty())) {
        ++generation;
        autoDraftDirty=false;
        const auto result=process(root,Operation::Draft,document,{},{});
        if (result.error.isEmpty()) {
            const auto oldRev=document.value("_revision");
            const auto newRev=result.data.value("_revision");
            document["_revision"]=newRev;
            if (stimulusPanel) stimulusPanel->advanceRevision(oldRev,newRev);
            if (conditionPanel) conditionPanel->advanceRevision(oldRev,newRev);
            if (formRevision==oldRev) formRevision=newRev;
            for (auto& b : rmDraftBases) if (b.revision==oldRev) b.revision=newRev;
            for (auto& r : caseRemovals) if (r.revision==oldRev) r.revision=newRev;
            document["file_hashes"]=result.data.value("file_hashes");
            document["sync_meta"]=result.data.value("sync_meta");
            auto gui=document.value("gui").toObject();
            gui["draft"]=true;
            document["gui"]=gui;
            monitor();
            if (debounce) debounce->stop();
            updateVersion();
        }
    }
}

void Window::requestReview() {
    const auto state=reviewSession.state;
    const bool autoGen=state==ReviewState::Idle || state==ReviewState::Done ||
                       state==ReviewState::Cancelled || state==ReviewState::Empty ||
                       ((state==ReviewState::Stale || state==ReviewState::Error) &&
                        reviewSession.request!=Operation::Resolve);
    if (autoGen) beginReview(Operation::Preview,root);
    else selectPage(Review);
}

void Window::beginReview(Operation op,const QString& target) {
    if (!reviewPane || reviewSession.state==ReviewState::Applying) return;
    if (autoDraftTimer) autoDraftTimer->stop();
    const QString subject=op==Operation::Restore?"恢复上次写入":
                          op==Operation::Resolve?"草稿与磁盘冲突":"回写审阅";
    if (currentPage()!=Review) selectPage(Review);
    const auto pending=reviewPendingReason();
    if (target.isEmpty() || !pending.isEmpty() ||
        (op==Operation::Preview && !validation->text().isEmpty())) {
        reviewSession={++nextReviewId,editEpoch,root,target,op,document.value("_revision"),
                       reviewInputDigest(),{},ReviewState::Error};
        reviewPane->showStatus(subject,target.isEmpty()?"请先打开验证工程。":!pending.isEmpty()?
            pending+"处理后可重新生成差异。":"校验未通过，未准备事务。\n"+validation->text(),!target.isEmpty());
        refreshReviewActions();
        return;
    }
    if (autoDraftInFlight) {
        reviewPane->showStatus(subject,"正在读取并准备差异。准备期间可离开此页，不会写入工程。");
        afterAutoDraft=[this,op,target]{ beginReview(op,target); };
        return;
    }
    reviewSession={++nextReviewId,editEpoch,root,target,op,document.value("_revision"),
                   reviewInputDigest(),{},ReviewState::Preparing};
    const auto id=reviewSession.id;
    if (reviewSession.id!=id || reviewSession.state!=ReviewState::Preparing) return;
    reviewPane->showStatus(subject,"正在读取并准备差异。准备期间可离开此页，不会写入工程。");
    refreshReviewActions();
    auto* watch=new QFutureWatcher<Result>(this);
    connect(watch,&QFutureWatcher<Result>::finished,this,[this,id,watch,subject]{
        const auto result=watch->result();
        watch->deleteLater();
        if (reviewSession.id!=id || reviewSession.state!=ReviewState::Preparing) return;
        if (!reviewInputCurrent() || !reviewPendingReason().isEmpty()) {
            invalidateReview("准备期间工程或编辑已经变化，请重新生成差异。");
            return;
        }
        if (!result.error.isEmpty() || !result.plan) {
            reviewSession.state=ReviewState::Error;
            reviewPane->showStatus(subject,"无法准备差异： "+result.error,true);
            if (currentPage()==Review) report("无法准备差异："+result.error);
            refreshReviewActions();
            return;
        }
        finishReview(result.plan);
    });
    watch->setFuture(QtConcurrent::run(process,target,op,document,std::shared_ptr<Pending>{},recovery));
}

void Window::finishReview(std::shared_ptr<Pending> prepared) {
    if (!prepared || !reviewPane) return;
    reviewSession.prepared=std::move(prepared);
    reviewSession.state=reviewSession.prepared->files.isEmpty()?ReviewState::Empty:ReviewState::Ready;
    reviewPane->showPending(reviewSession.prepared);
    if (reviewSession.state==ReviewState::Ready && reviewSession.targetRoot!=root) {
        auto* targetWatch=reviewPane->findChild<QFileSystemWatcher*>("reviewTargetWatch");
        QStringList paths;
        const auto target=reviewSession.targetRoot;
        for (const auto* rel:{"","/tb","/tb/env","/tb/tests","/rtl","/ut_gui_config.json","/.ut-state.json"})
            if (QFileInfo::exists(target+rel)) paths<<target+rel;
        const auto hashes=reviewSession.prepared->data.value("file_hashes").toObject();
        for (auto it=hashes.constBegin();it!=hashes.constEnd();++it)
            if (QFileInfo::exists(target+"/"+it.key())) paths<<target+"/"+it.key();
        paths.removeDuplicates();
        if (!paths.empty()) targetWatch->addPaths(paths);
    }
    if (reviewSession.state==ReviewState::Empty) reviewSession.prepared.reset();
    refreshReviewActions();
    verifyReview();
}

void Window::applyReview() {
    if (!reviewPane || reviewSession.state!=ReviewState::Ready || busy ||
        !reviewPane->approved() || !reviewSession.prepared) return;
    if (!reviewInputCurrent() || !reviewPendingReason().isEmpty()) {
        invalidateReview("工程、版本或未应用的输入有变，旧差异不会写入。");
        return;
    }
    // Only this transition can send a reviewed plan to the writer. Lock
    // synchronously before the queued worker so duplicate clicks are inert.
    reviewSession.state=ReviewState::Applying;
    reviewPane->setApplying();
    refreshReviewActions();
    perform(Operation::Apply,reviewSession.targetRoot,reviewSession.prepared);
}

void Window::cancelReview(bool pageMessage) {
    if (!reviewPane || reviewSession.state==ReviewState::Applying) return;
    const auto prevRequest=reviewSession.request;
    reviewSession={};
    reviewSession.id=++nextReviewId;
    if (pageMessage) {
        reviewSession.state=ReviewState::Cancelled;
        reviewSession.targetRoot=root;
    }
    if (pageMessage && prevRequest==Operation::Preview && !root.isEmpty()) {
        if (autoDraftTimer) autoDraftTimer->stop();
        autoDraftDirty=false;
        rmDrafts.clear();
        rmDraftBases.clear();
        caseFormOpen=false;
        const bool hadEdits=!history->isClean() || document.value("gui")["draft"].toBool() || !absentDiskCasesAtLoad.isEmpty();
        if (hadEdits) {
            perform(Operation::Discard,root);
            return;
        }
        reviewPane->showStatus("回写审阅","已取消本次审阅，当前配置与磁盘 SV 一致。",true);
        refreshReviewActions();
        report("已关闭审阅");
        return;
    }
    reviewPane->showStatus("回写审阅",pageMessage?"已取消本次审阅。工程草稿和磁盘文件未改变。":
                          "选择工程后可预览回写差异。",pageMessage && !root.isEmpty());
    refreshReviewActions();
    if (pageMessage) report("已关闭审阅，文件未改变");
}

void Window::invalidateReview(const QString& reason) {
    if (!reviewPane || (reviewSession.state!=ReviewState::Preparing &&
        reviewSession.state!=ReviewState::Ready && reviewSession.state!=ReviewState::Empty)) return;
    reviewSession.state=ReviewState::Stale;
    reviewSession.prepared.reset();
    reviewPane->markStale(reason);
    refreshReviewActions();
}

void Window::refreshReviewActions() {
    refreshActionRoutes();
    if (!reviewPane) return;
    const auto current=reviewSession.state;
    const QString pending=(current==ReviewState::Ready || current==ReviewState::Preparing ||
                           current==ReviewState::Error || current==ReviewState::Stale ||
                           current==ReviewState::Empty)?reviewPendingReason():QString{};
    if (!pending.isEmpty() && (current==ReviewState::Ready || current==ReviewState::Preparing ||
                               current==ReviewState::Empty)) {
        invalidateReview(pending+"处理后请重新生成差异。");
        return;
    }
    if (current!=ReviewState::Ready) {
        auto* targetWatch=reviewPane->findChild<QFileSystemWatcher*>("reviewTargetWatch");
        const auto watched=targetWatch->files()+targetWatch->directories();
        if (!watched.empty()) targetWatch->removePaths(watched);
    }
    if (auto* ongoing=reviewPane->findChild<QTimer*>("reviewOngoingTimer")) {
        const bool activeReview=current==ReviewState::Preparing || current==ReviewState::Ready ||
                                (currentPage()==Review && (current==ReviewState::Stale || current==ReviewState::Error));
        if (activeReview && !ongoing->isActive()) ongoing->start();
        else if (!activeReview && ongoing->isActive()) ongoing->stop();
    }
    reviewPane->setBlocked(busy);
    reviewPane->setJumpInputVisible(!pending.isEmpty());
    for (int row=0;row<nav->count();++row) {
        auto* item=nav->item(row);
        if (item->data(Qt::UserRole).toInt()!=Review) continue;
        const bool queued=current==ReviewState::Preparing || current==ReviewState::Ready || current==ReviewState::Stale;
        item->setData(Qt::UserRole+3,queued);
        item->setData(Qt::AccessibleDescriptionRole,queued?"工程 · 待审阅":"工程");
        item->setToolTip(queued?"待审阅 · 未写入磁盘":"回写审阅");
        break;
    }
}

void Window::verifyReview() {
    if (reviewSession.state!=ReviewState::Ready || !reviewSession.prepared ||
        verifyingReviewId==reviewSession.id || busy) return;
    // Verify the actual target: while resolving a second project's conflict,
    // the ordinary document poll is still observing the original project.
    const auto id=reviewSession.id;
    verifyingReviewId=id;
    const std::shared_ptr<const Pending> plan=reviewSession.prepared;
    auto* watch=new QFutureWatcher<QString>(this);
    connect(watch,&QFutureWatcher<QString>::finished,this,[this,watch,id]{
        const auto error=watch->result();
        watch->deleteLater();
        if (verifyingReviewId==id) verifyingReviewId=0;
        if (!error.isEmpty() && reviewSession.id==id && reviewSession.state==ReviewState::Ready)
            invalidateReview("磁盘文件变化，旧差异不会写入。请重新生成差异。\n"+error);
    });
    watch->setFuture(QtConcurrent::run([plan]{
        try {plan->tree.verify();}
        catch (const std::exception& e) {return QString::fromUtf8(e.what());}
        return QString{};
    }));
}

void Window::report(const QString& text) {
    status->setText(text);
    status->setToolTip(text.toHtmlEscaped());
}

bool Window::discardChanges(std::function<void()> saved) {
    (void)saved;
    if(!finishPageEditor())return false;
    if (auto focus=focusWidget()) focus->clearFocus();
    if (pendingCaseInput() || configPanelEditing()) {
        const auto pending=conditionPanel?conditionPanel->pendingEntries():QStringList{};
        report(pending.isEmpty()?"有未应用的页面编辑；请先应用或取消。":
               "以下条件尚未应用："+pending.join("、")+"。请先应用或逐项取消。");
        return false;
    }
    flushAutoDraftSync();
    return true;
}
void Window::closeEvent(QCloseEvent* event) {
    if (!busy && resolveStimulusEdit([this]{close();})) {event->ignore();return;}
    if (busy || !discardChanges([this]{close();})) event->ignore();
    else { cancelReview(false); rememberView(); viewState->flush(); event->accept(); }
}
void Window::openProject(const QString& folder) {
    if(busy||folder.isEmpty()||!finishPageEditor())return;
    if (resolveStimulusEdit([this,folder]{openProject(folder);})) return;
    auto open=[this,dir=QDir(folder).absolutePath()]{perform(Operation::Open,dir);};
    if (discardChanges(open)) open();
}

void Window::monitor() {
    // Atomic file replacement invalidates file watches. Re-arm them after
    // reads and keep a periodic full scan for dropped or coalesced events.
    const auto old=watcher->files()+watcher->directories();
    if (!old.isEmpty()) watcher->removePaths(old);
    QStringList paths{root,root+"/tb/env",root+"/tb/tests"};
    for (auto name : {"/ut_gui_config.json","/.ut-state.json","/svut.project.json"})
        if (QFileInfo::exists(root+name)) paths<<root+name;
    for (const auto& key : document["file_hashes"].toObject().keys()) paths<<root+"/"+key;
    watcher->addPaths(paths);
}

void Window::perform(Operation op,const QString& dir,std::shared_ptr<Pending> pending,
                     std::function<void()> completed) {
    const bool poll=op==Operation::Poll;
    if (op==Operation::Preview || op==Operation::Restore || op==Operation::Resolve) return beginReview(op,dir);
    if (busy || dir.isEmpty()) return;
    if (poll && (autoDraftInFlight || autoDraftDirty)) return;
    if (!poll) {
        if (autoDraftTimer) autoDraftTimer->stop();
        if (autoDraftInFlight) {
            afterAutoDraft=[this,op,dir,pending,completed]{ perform(op,dir,pending,completed); };
            return;
        }
    }
    if (op==Operation::Apply && (reviewSession.state!=ReviewState::Applying ||
        !pending || reviewSession.prepared!=pending || dir!=reviewSession.targetRoot)) return;
    if ((op==Operation::Open || op==Operation::Draft) &&
        resolveStimulusEdit([this,op,dir,completed]{perform(op,dir,{},completed);})) return;
    if ((op==Operation::Open || op==Operation::Draft) && (pendingCaseInput() || configPanelEditing())) {
        const auto entries=conditionPanel?conditionPanel->pendingEntries():QStringList{};
        if (entries.isEmpty()) return report("有未应用的页面编辑；请先应用或取消。");
        if (op==Operation::Draft) {
            // The blocked command leads back to the unresolved owner,
            // not whichever table row happened to be selected.
            const auto pendingInstruction=conditionPanel->firstPendingInstruction();
            if (conditionPanel->hasSamplingDraft() || pendingInstruction.isEmpty()) signalsMenu(false);
            else {
                selectPage(Instructions);
                auto locate=[&]{
                    for (int r=0;r<table->model()->rowCount();++r) {
                        const auto index=table->model()->index(r,0);
                        if (index.data().toString()!=pendingInstruction) continue;
                        table->selectRow(r);table->scrollTo(index);
                        return true;
                    }
                    return false;
                };
                if (!locate()) {filter->clear();locate();}
                signalsMenu(true);
            }
        }
        return report("以下条件尚未应用："+entries.join("、")+"。请先应用或逐项取消。");
    }
    const auto revision=document.value("_revision");
    if (op==Operation::Open && root!=dir) cancelReview(false);
    if (op==Operation::Draft) {
        ++editEpoch;
        invalidateReview("已暂存草稿，旧差异不可再确认。");
    }
    if (poll) {
        if (polling || QApplication::activeModalWidget()) return;
        // Installing a fresh project snapshot hides and remounts its page.
        // Keep a live item selection stable until the user closes the popup.
        if (QApplication::activePopupWidget()) { debounce->start(250); return; }
        polling=true;
    } else {
        ++generation;
        busy=true;
        centralWidget()->setEnabled(false);
        refreshReviewActions();
        report(op==Operation::Open?"正在读取工程…":
               op==Operation::Discard?"正在恢复磁盘 SV 配置…":"正在检查工程…");
    }
    auto watch=new QFutureWatcher<Result>(this);
    connect(watch,&QFutureWatcher<Result>::finished,this,[this,dir,op,poll,revision,watch,pending,completed,epoch=generation]{
        const auto result=watch->result();
        watch->deleteLater();
        if (poll) {
            polling=false;
            if (busy || autoDraftInFlight || autoDraftDirty || epoch!=generation || dir!=root || revision!=document.value("_revision") || QApplication::activeModalWidget()) return;
            if (result.error.isEmpty() && result.data.value("_revision")==revision) {
                if (stale) { stale=false; updateVersion(); report("磁盘与已载入的版本一致"); }
                return;
            }
            invalidateReview("监测到工程源文件或配置版本变化，旧差异不会写入。");
            if (QApplication::activePopupWidget()) {
                stale=true;
                updateVersion();
                debounce->start(250);
                return;
            }
            if (!history->isClean() || table->findChild<QLineEdit*>() || configPanelEditing() || pendingCaseInput() || sample->hasFocus()) {
                stale=true;
                updateVersion();
                report("磁盘已变化，保留当前编辑。请复制当前配置后重新加载，过期版本无法回写。");
                return;
            }
        } else {
            centralWidget()->setEnabled(true);
            busy=false;
            refreshReviewActions();
        }
        if (result.undo) recovery=result.undo;
        if (!result.error.isEmpty()) {
            const bool outdated=result.error.contains("Stale") || result.error.contains("changed") ||
                result.error.contains("conflicts with disk");
            if (dir==root && (outdated || result.undo)) { stale=true; updateVersion(); }
            if (op==Operation::Apply) {
                reviewSession.prepared.reset();
                reviewSession.state=outdated?ReviewState::Stale:ReviewState::Error;
                reviewPane->markStale(result.undo?
                    "文件已写入，但重新读取失败。请先按 F5 核对，勿重复确认。\n"+result.error:
                    "无法完成此事务，旧确认已失效。请核对后重新生成差异。\n"+result.error);
                refreshReviewActions();
            }
            if (result.undo) report("文件已恢复，重新读取失败。按 F5 核对工程    "+result.error);
            else if (outdated) report("磁盘版本冲突，未写入。请复制配置后按 F5 核对    "+result.error);
            else report("操作失败  ·  "+result.error);
            return;
        }
        if (result.plan) {
            reviewSession={++nextReviewId,editEpoch,root,dir,Operation::Resolve,document.value("_revision"),
                           reviewInputDigest(),{},ReviewState::Preparing};
            finishReview(result.plan);
            selectPage(Review);
            return;
        }
        if (op==Operation::Apply) reviewSession.state=ReviewState::Done;
        if (op==Operation::Open && result.data.value("_revision")!=revision)
            invalidateReview("工程版本已重新读取，旧差异不可再确认。");
        stale=false;
        autoDraftDirty=false;
        const bool changed=root!=dir;
        root=dir;
        if (changed) {
            resetWorkspaceProject();
            lastRun.reset();
            recovery=result.undo;
            QSettings settings("SVUT","Studio");
            auto recent=settings.value("projects").toStringList();
            recent.removeAll(root);
            recent.prepend(root);
            settings.setValue("projects",recent.mid(0,10));
        }
        const bool hasReview=reviewSession.state==ReviewState::Ready ||
                             reviewSession.state==ReviewState::Preparing ||
                             reviewSession.state==ReviewState::Empty;
        document=result.data;
        syncWorkspaceParameterGroup();
        caseIdentities=document.take("_case_identities").toObject();
        warnings=result.warnings;
        if (hasReview && !reviewInputCurrent())
            invalidateReview("工程内容已经变化，旧差异不可再确认。");
        {
            // Replacing UI bookkeeping (including clearing an unchanged
            // clean undo stack on F5) is not itself a user edit.
            const QScopedValueRollback guard(installingProjectSnapshot,true);
            if (op==Operation::Draft) history->setClean();
            else history->clear();
        }
        if (op!=Operation::Draft) {
            caseRemovals.clear();
            absentDiskCasesAtLoad.clear();
            if (op==Operation::Discard) {
                rmDrafts.clear();
                rmDraftBases.clear();
                caseFormOpen=false;
            }
            if (document.value("gui")["draft"].toBool()) {
                const auto cases=document.value("gui")["cases"].toArray();
                for (auto it=caseIdentities.constBegin();it!=caseIdentities.constEnd();++it) {
                    const auto identity=it.value().toObject();
                    if (!identity.value("managed_v4").toBool() || !identity.value("rebuild_safe").toBool()) continue;
                    if (std::none_of(cases.begin(),cases.end(),[&](const auto& row){
                        return caseRegistration(row.toObject()).compare(it.key(),Qt::CaseInsensitive)==0;
                    })) absentDiskCasesAtLoad.insert(it.key());
                }
            }
        }
        const auto dut=document.value("dut").toObject();
        delegate->inputs=portNames(dut,true);
        const auto name=dut["module"].toString();
        module->setText(QFileInfo(root).fileName()+"  /  "+name);
        module->setToolTip(module->text().toHtmlEscaped());
        setWindowTitle(name+"  ·  SVUT Studio[*]");
        QString state=document.value("gui")["draft"].toBool()?"待回写":"已同步";
        if (op==Operation::Apply)
            state=pending->kind==Pending::Restore?"已恢复上次写入前的版本":
                  pending->kind==Pending::Resolve?"已解决草稿冲突":
                  QString("已回写 %1 个文件").arg(pending->files.size());
        if (op==Operation::Draft) state="修改已暂存，SV 未修改";
        if (op==Operation::Discard) state="已取消回写，GUI 修改已恢复";
        report(QString("%1   ·   %2 个 SV 源文件")
            .arg(state).arg(document["file_hashes"].toObject().size())+
            (result.backup.isEmpty()?QString():"   ·   备份 "+result.backup));
        if (op==Operation::Apply) {
            reviewSession.prepared.reset();
            reviewSession.sourceRoot=root;
            reviewSession.targetRoot=root;
            reviewSession.request=Operation::Preview;
            reviewPane->showStatus(state,result.backup.isEmpty()?"事务成功。":"事务成功，备份： "+result.backup,true);
            refreshReviewActions();
        } else if (op==Operation::Discard) {
            reviewSession.prepared.reset();
            reviewSession.sourceRoot=root;
            reviewSession.targetRoot=root;
            reviewSession.request=Operation::Preview;
            reviewPane->showStatus("回写审阅","已取消回写，GUI 修改已恢复为磁盘 SV 配置。",!root.isEmpty());
            refreshReviewActions();
        }
        reload->setEnabled(true);
        if (changed && op!=Operation::Apply && currentPage()!=Overview) selectPage(Overview);
        else showPage(currentPage());
        monitor();
        if (completed) completed();
    });
    watch->setFuture(QtConcurrent::run(process,dir,op,document,pending,recovery));
}
} // namespace svut::desktop
