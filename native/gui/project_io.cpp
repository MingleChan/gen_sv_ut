#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "core/workbench.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <QtWidgets>
#include <QtConcurrentRun>
#include <sstream>

namespace svut::desktop {
namespace {
struct Result {
    QJsonObject data;
    QStringList warnings, shared;
    QString error, diff, backup;
    int files=0;
};

Result process(const QString& folder,Operation op,const QJsonObject& document) {
    Result result;
    try {
        const auto dir=sv::path_from_utf8(folder.toStdString());
        EditRequest request;
        if (op==Operation::Draft || op==Operation::Preview || op==Operation::Apply) {
            request.action=op==Operation::Draft?EditAction::draft:EditAction::patch;
            request.write=op!=Operation::Preview;
            request.allow_shared_rm=op==Operation::Apply;
            const QJsonObject input{{"gui",document["gui"]},{"_revision",document["_revision"]}};
            request.document=QJsonDocument(input).toJson(QJsonDocument::Compact).toStdString();
        }
        const auto edit=edit_project(dir,request);
        const auto doc=QJsonDocument::fromJson(QByteArray::fromStdString(edit.document));
        if (!doc.isObject()) throw std::runtime_error("Invalid workbench document");
        result.data=doc.object();
        result.files=edit.changes.size();
        result.backup=QString::fromStdString(sv::utf8(edit.backup));
        for (const auto& w : edit.warnings) result.warnings << QString::fromStdString(w);
        for (const auto& s : edit.shared) result.shared << QString::fromStdString(s);
        if (op==Operation::Preview) {
            ProjectTree tree(dir);
            std::ostringstream out;
            const auto hashes=document["file_hashes"].toObject();
            for (const auto& [key,next] : edit.changes) {
                const auto before=tree.text(key);
                const auto hash=hashes.value(QString::fromStdString(key));
                if (before ? sha256(*before)!=hash.toString().toStdString() : !hash.isUndefined())
                    throw std::runtime_error("Source changed during preview: "+key);
                unified_diff(out,before.value_or(""),next.value_or(""),before?"old/"+key:"/dev/null",
                             next?"new/"+key:"/dev/null");
            }
            tree.verify();
            result.diff=QString::fromStdString(out.str());
        }
    } catch (const std::exception& e) { result.error=QString::fromUtf8(e.what()); }
    return result;
}

bool review(QWidget* owner,const Result& result) {
    QDialog dialog(owner);
    dialog.setWindowTitle("回写预览");
    dialog.resize(900,640);
    auto layout=new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(QString("将更新 %1 个 SV 文件，并保存工程配置").arg(result.files)));
    auto diff=new QPlainTextEdit;
    diff->setObjectName("diff");
    diff->setReadOnly(true);
    diff->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    diff->setLineWrapMode(QPlainTextEdit::NoWrap);
    diff->setPlainText(result.diff.isEmpty()?"没有 SV 内容变化":result.diff);
    layout->addWidget(diff);
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto apply=buttons->addButton("确认回写",QDialogButtonBox::AcceptRole);
    apply->setObjectName("apply");
    apply->setAutoDefault(false);
    if (!result.shared.empty()) {
        auto list=new QPlainTextEdit;
        list->setPlainText(result.shared.join("\n"));
        list->setReadOnly(true);
        list->setMaximumHeight(95);
        layout->addWidget(list);
        auto confirm=new QCheckBox("确认修改以上共享 RM 及受影响的用例");
        layout->addWidget(confirm);
        apply->setEnabled(false);
        QObject::connect(confirm,&QCheckBox::toggled,apply,&QPushButton::setEnabled);
    }
    layout->addWidget(buttons);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    return dialog.exec()==QDialog::Accepted;
}
}

void Window::report(const QString& text) {
    status->setText(text);
    status->setToolTip(text.toHtmlEscaped());
}

bool Window::discardChanges() {
    if (auto focus=focusWidget()) focus->clearFocus();
    return history->isClean() || QMessageBox::question(this,"未保存的编辑",
        "放弃当前未保存的编辑？",QMessageBox::Discard|QMessageBox::Cancel,
        QMessageBox::Cancel)==QMessageBox::Discard;
}
void Window::closeEvent(QCloseEvent* event) {
    if (busy || !discardChanges()) event->ignore();
    else event->accept();
}
void Window::openProject(const QString& folder) {
    if (!busy && !folder.isEmpty() && discardChanges())
        perform(Operation::Open,QDir(folder).absolutePath());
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

void Window::perform(Operation op,const QString& dir) {
    const bool poll=op==Operation::Poll;
    if (busy || dir.isEmpty()) return;
    const auto revision=document.value("_revision");
    if (poll) {
        if (polling || QApplication::activeModalWidget()) return;
        polling=true;
    } else {
        busy=true;
        centralWidget()->setEnabled(false);
        report(op==Operation::Open?"正在读取工程…":"正在检查工程…");
    }
    auto watch=new QFutureWatcher<Result>(this);
    connect(watch,&QFutureWatcher<Result>::finished,this,[this,dir,op,poll,revision,watch]{
        const auto result=watch->result();
        watch->deleteLater();
        if (poll) {
            polling=false;
            if (busy || dir!=root || revision!=document.value("_revision") || QApplication::activeModalWidget()) return;
            if (result.error.isEmpty() && result.data.value("_revision")==revision) return;
            if (!history->isClean() || table->findChild<QLineEdit*>() || sample->hasFocus()) {
                report("磁盘已变化，保留当前编辑。请复制未保存的内容后重新加载，过期版本无法回写。");
                return;
            }
        } else {
            centralWidget()->setEnabled(true);
            busy=false;
        }
        if (!result.error.isEmpty()) {
            report("操作失败  ·  "+result.error);
            return;
        }
        if (op==Operation::Preview) {
            report("已取消回写，文件未改变");
            if (review(this,result)) perform(Operation::Apply,dir);
            return;
        }
        const bool changed=root!=dir;
        root=dir;
        if (changed) {
            QSettings settings("SVUT","Studio");
            auto recent=settings.value("projects").toStringList();
            recent.removeAll(root);
            recent.prepend(root);
            settings.setValue("projects",recent.mid(0,10));
        }
        document=result.data;
        warnings=result.warnings;
        if (op==Operation::Draft) history->setClean();
        else history->clear();
        const auto dut=document.value("dut").toObject();
        delegate->inputs=portNames(dut,true);
        completeExpression(sample,portNames(dut,false));
        const auto name=dut["module"].toString();
        module->setText(name);
        module->setToolTip(name.toHtmlEscaped());
        setWindowTitle(name+"  ·  gen_sv_ut[*]");
        path->setText(QDir::toNativeSeparators(root));
        path->setToolTip(path->text().toHtmlEscaped());
        QString state=document.value("gui")["draft"].toBool()?"已载入草稿":"已同步";
        if (op==Operation::Apply) state=QString("已回写 %1 个 SV 文件").arg(result.files);
        if (op==Operation::Draft) state="草稿已保存，SV 未修改";
        report(QString("%1   ·   %2 个 SV 源文件   ·   %3 条同步提示")
            .arg(state).arg(document["file_hashes"].toObject().size()).arg(warnings.size())+
            (result.backup.isEmpty()?QString():"   ·   备份 "+result.backup));
        reload->setEnabled(true);
        if (changed && nav->currentRow()!=Ports) nav->setCurrentRow(Ports);
        else showPage(nav->currentRow());
        monitor();
    });
    watch->setFuture(QtConcurrent::run(process,dir,op,document));
}
} // namespace svut::desktop
