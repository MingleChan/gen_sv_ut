#include "gui/window.hpp"
#include "gui/case_form.hpp"
#include <algorithm>
#include "gui/pages/conditions.hpp"
#include "gui/view_state.hpp"
#include "gui/editor.hpp"
#include "core/workbench.hpp"
#include "gui/review.hpp"
#include "core/sv_text.hpp"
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
        }
        if (op==Operation::Preview || op==Operation::Restore) {
            result.plan=std::make_shared<Pending>(dir);
            if (op==Operation::Preview) result.plan->prepare(request);
            else if (recovery) result.plan->restore(*recovery);
            else throw std::runtime_error("没有可恢复的写入");
            return result;
        }
        if (op==Operation::Apply) {
            // The tree owns both the reviewed bytes and the original snapshots.
            // No re-planning or second choice of shared RM targets at commit.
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
                result.plan=std::make_shared<Pending>(sv::path_from_utf8(folder.toStdString()));
                EditRequest accept;
                accept.accept_disk=true;
                accept.include_case_identities=true;
                result.plan->prepare(accept);
                result.error.clear();
            } catch (const std::exception& problem) {
                result.error=QString::fromUtf8(problem.what());
            }
        }
    }
    return result;
}
}

void Window::report(const QString& text) {
    status->setText(text);
    status->setToolTip(text.toHtmlEscaped());
}

bool Window::discardChanges(std::function<void()> saved) {
    if (auto focus=focusWidget()) focus->clearFocus();
    if (pendingCaseInput() || configPanelEditing()) {
        const auto pending=conditionPanel?conditionPanel->pendingEntries():QStringList{};
        report(pending.isEmpty()?"有未应用的页面编辑；请先应用到草稿或取消。":
               "以下条件尚未应用："+pending.join("、")+"。请先应用或逐项取消。");
        return false;
    }
    if (history->isClean()) return true;
    QMessageBox box(QMessageBox::Question,"未保存的编辑","要保留当前编辑吗？",
                    QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,this);
    box.setInformativeText("保存草稿只更新配置，磁盘上的 SV 保持不变。");
    box.button(QMessageBox::Save)->setText("保存草稿");
    box.button(QMessageBox::Discard)->setText("放弃编辑");
    box.button(QMessageBox::Cancel)->setText("取消");
    box.setDefaultButton(QMessageBox::Cancel);
    const auto decision=box.exec();
    if (decision==QMessageBox::Save) perform(Operation::Draft,root,{},std::move(saved));
    return decision==QMessageBox::Discard;
}
void Window::closeEvent(QCloseEvent* event) {
    if (!busy && resolveStimulusEdit([this]{close();})) {event->ignore();return;}
    if (busy || !discardChanges([this]{close();})) event->ignore();
    else { rememberView(); viewState->flush(); event->accept(); }
}
void Window::openProject(const QString& folder) {
    if (busy || folder.isEmpty()) return;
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
    for (auto name : {"/ut_gui_config.json","/.ut-state.json"})
        if (QFileInfo::exists(root+name)) paths<<root+name;
    for (const auto& key : document["file_hashes"].toObject().keys()) paths<<root+"/"+key;
    watcher->addPaths(paths);
}

void Window::perform(Operation op,const QString& dir,std::shared_ptr<Pending> pending,
                     std::function<void()> completed) {
    const bool poll=op==Operation::Poll;
    if (busy || dir.isEmpty()) return;
    if ((op==Operation::Open || op==Operation::Draft || op==Operation::Preview) &&
        resolveStimulusEdit([this,op,dir,completed]{perform(op,dir,{},completed);})) return;
    if ((op==Operation::Open || op==Operation::Draft || op==Operation::Preview) && (pendingCaseInput() || configPanelEditing())) {
        const auto entries=conditionPanel?conditionPanel->pendingEntries():QStringList{};
        if (entries.isEmpty()) return report("有未应用的页面编辑；请先应用到草稿或取消。");
        if (op==Operation::Draft || op==Operation::Preview) {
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
    if (poll) {
        if (polling || QApplication::activeModalWidget()) return;
        polling=true;
    } else {
        ++generation;
        busy=true;
        centralWidget()->setEnabled(false);
        report(op==Operation::Open?"正在读取工程…":"正在检查工程…");
    }
    auto watch=new QFutureWatcher<Result>(this);
    connect(watch,&QFutureWatcher<Result>::finished,this,[this,dir,op,poll,revision,watch,pending,completed,epoch=generation]{
        const auto result=watch->result();
        watch->deleteLater();
        if (poll) {
            polling=false;
            if (busy || epoch!=generation || dir!=root || revision!=document.value("_revision") || QApplication::activeModalWidget()) return;
            if (result.error.isEmpty() && result.data.value("_revision")==revision) {
                if (stale) { stale=false; updateVersion(); report("磁盘与已载入的版本一致"); }
                return;
            }
            if (!history->isClean() || table->findChild<QLineEdit*>() || configPanelEditing() || pendingCaseInput() || sample->hasFocus()) {
                stale=true;
                updateVersion();
                report("磁盘已变化，保留当前编辑。请复制未保存的内容后重新加载，过期版本无法回写。");
                return;
            }
        } else {
            centralWidget()->setEnabled(true);
            busy=false;
        }
        if (result.undo) recovery=result.undo;
        if (!result.error.isEmpty()) {
            const bool outdated=result.error.contains("Stale") || result.error.contains("changed") ||
                result.error.contains("conflicts with disk");
            if (dir==root && (outdated || result.undo)) { stale=true; updateVersion(); }
            if (result.undo) report("文件已恢复，重新读取失败。按 F5 核对工程    "+result.error);
            else if (outdated) report("磁盘版本冲突，未写入。请复制配置后按 F5 核对    "+result.error);
            else report("操作失败  ·  "+result.error);
            return;
        }
        if (result.plan) {
            busy=true;
            const bool approved=result.plan->review(this);
            busy=false;
            if (approved) perform(Operation::Apply,dir,result.plan);
            else report("已关闭审阅，文件未改变");
            return;
        }
        stale=false;
        const bool changed=root!=dir;
        root=dir;
        if (changed) {
            lastRun.reset();
            recovery=result.undo;
            QSettings settings("SVUT","Studio");
            auto recent=settings.value("projects").toStringList();
            recent.removeAll(root);
            recent.prepend(root);
            settings.setValue("projects",recent.mid(0,10));
        }
        document=result.data;
        caseIdentities=document.take("_case_identities").toObject();
        warnings=result.warnings;
        if (op==Operation::Draft) history->setClean();
        else {
            history->clear();
            caseRemovals.clear();
            absentDiskCasesAtLoad.clear();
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
        setWindowTitle(name+"  ·  gen_sv_ut[*]");
        path->setText("工程目录  ·  "+QFileInfo(root).fileName());
        path->setToolTip(QDir::toNativeSeparators(root).toHtmlEscaped());
        QString state=document.value("gui")["draft"].toBool()?"已载入草稿":"已同步";
        if (op==Operation::Apply)
            state=pending->kind==Pending::Restore?"已恢复上次写入前的版本":
                  pending->kind==Pending::Resolve?"已解决草稿冲突":
                  QString("已回写 %1 个文件").arg(pending->files.size());
        if (op==Operation::Draft) state="草稿已保存，SV 未修改";
        report(QString("%1   ·   %2 个 SV 源文件   ·   %3 条同步提示")
            .arg(state).arg(document["file_hashes"].toObject().size()).arg(warnings.size())+
            (result.backup.isEmpty()?QString():"   ·   备份 "+result.backup));
        reload->setEnabled(true);
        if (changed && currentPage()!=Overview) selectPage(Overview);
        else showPage(currentPage());
        monitor();
        if (completed) completed();
    });
    watch->setFuture(QtConcurrent::run(process,dir,op,document,pending,recovery));
}
} // namespace svut::desktop
