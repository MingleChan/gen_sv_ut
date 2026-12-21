#include "gui/window.hpp"
#include "gui/overview_pane.hpp"
#include "gui/group_review.hpp"
#include "gui/review.hpp"
#include "core/sv_text.hpp"
#include "gui/studio.hpp"
#include <QtWidgets>
#include <QtConcurrentRun>
#include <atomic>
#include <QStringDecoder>
#include <memory>

namespace svut::desktop {
namespace {
QString cliPath() {
    return QCoreApplication::applicationDirPath()+"/gen_sv_ut"
#ifdef Q_OS_WIN
           ".exe"
#endif
    ;
}
QStringList recent() {
    return QSettings("SVUT","Studio").value("projects").toStringList();
}
QString quoted(QString arg) {
#ifdef Q_OS_WIN
    return "\""+arg+"\"";
#else
    return "'"+arg.replace("'","'\\''")+"'";
#endif
}
class FileDialog final : public QDialog {
public:
    using QDialog::QDialog;
    QPlainTextEdit* editor=nullptr;
    void reject() override {
        if (!editor->document()->isModified() || QMessageBox::question(this,"未保存的编辑",
            "放弃源文件的修改？",QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Discard)
            QDialog::reject();
    }
};

void editSource(QWidget* parent,const QString& path,int line=1,bool readOnly=false) {
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(parent,"无法打开源文件",path);
        return;
    }
    const auto original=file.readAll();
    QStringDecoder utf8(QStringDecoder::Utf8,QStringDecoder::Flag::Stateless);
    const QString decoded=utf8(original);
    if (file.error()!=QFile::NoError || utf8.hasError() || original.contains('\0')) {
        QMessageBox::warning(parent,"读取失败","请选择可读的 UTF-8 文本文件");
        return;
    }
    file.close();
    FileDialog dialog(parent);
    dialog.setWindowTitle(QDir::toNativeSeparators(path));
    sizeForScreen(dialog,940,690);
    auto layout=new QVBoxLayout(&dialog);
    auto editor=dialog.editor=new QPlainTextEdit;
    editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    const bool sv=path.endsWith(".sv") || path.endsWith(".svh") || path.endsWith(".v") || path.endsWith(".vh");
    if (sv) {
        editor->setObjectName("rmCode");
        highlightSv(editor);
    }
    editor->setPlainText(decoded);
    editor->setReadOnly(readOnly);
    editor->setTextCursor(QTextCursor(editor->document()->findBlockByNumber(line-1)));
    editor->centerCursor();
    layout->addWidget(editor);
    auto buttons=new QDialogButtonBox(readOnly?QDialogButtonBox::Close:QDialogButtonBox::Save|QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&FileDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        if (!editor->document()->isModified()) return dialog.accept();
        auto data=editor->toPlainText().toUtf8();
        if (original.startsWith("\xef\xbb\xbf")) data.prepend("\xef\xbb\xbf");
        if (original.contains("\r\n")) data.replace("\n","\r\n");
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly) || out.write(data)!=data.size()) {
            QMessageBox::warning(&dialog,"无法暂存",out.errorString());
            return;
        }
        if (!file.open(QIODevice::ReadOnly) || file.readAll()!=original || file.error()!=QFile::NoError) {
            QMessageBox::warning(&dialog,"源文件已变化","保留编辑，请复制后重新打开文件。");
            return;
        }
        file.close();
        if (!out.commit()) QMessageBox::warning(&dialog,"保存失败",out.errorString());
        else dialog.accept();
    });
    dialog.exec();
}

struct Hit {QString path; int line; QString text;};
void searchSource(QWidget* parent,const QString& root,const QString& rtl) {
    QDialog dialog(parent);
    dialog.setWindowTitle("搜索工程源文件");
    sizeForScreen(dialog,840,570);
    auto layout=new QVBoxLayout(&dialog);
    auto query=new QLineEdit;
    query->setPlaceholderText("输入关键字，回车搜索，双击结果定位");
    layout->addWidget(query);
    auto list=new QListWidget;
    layout->addWidget(list);
    auto count=new QLabel("搜索 RTL、tb、rtl 和 Makefile，最多显示 500 条");
    layout->addWidget(count);
    auto stop=std::make_shared<std::atomic_bool>(false);
    QFutureWatcher<QList<Hit>> watcher;
    QObject::connect(query,&QLineEdit::returnPressed,&dialog,[&]{
        auto needle=query->text().trimmed();
        if (needle.isEmpty() || watcher.isRunning()) return;
        list->clear();
        query->setEnabled(false);
        count->setText("正在搜索…");
        watcher.setFuture(QtConcurrent::run([root,rtl,needle,stop]{
            QList<Hit> hits;
            auto scan=[&](const QString& path){
                QFile f(path);
                if (!QFileInfo(path).isFile() || !f.open(QIODevice::ReadOnly)) return;
                int line=0;
                while (!*stop && hits.size()<500 && !f.atEnd()) {
                    auto s=QString::fromUtf8(f.readLine());
                    ++line;
                    if (s.contains(needle)) hits.append(Hit{path,line,s.trimmed().left(180)});
                }
            };
            scan(root+"/sim/Makefile");
            scan(rtl);
            for (auto folder:{"/tb","/rtl"}) {
                QDirIterator files(root+folder,{"*.v","*.sv","*.svh","*.vh","*.f"},
                    QDir::Files|QDir::NoSymLinks,QDirIterator::Subdirectories);
                while (!*stop && hits.size()<500 && files.hasNext()) scan(files.next());
            }
            return hits;
        }));
    });
    QObject::connect(&watcher,&QFutureWatcherBase::finished,&dialog,[&]{
        const auto hits=watcher.result();
        for (const auto& h:hits)
            list->addItem(QFileInfo(h.path).fileName()+":"+QString::number(h.line)+"    "+h.text);
        count->setText(QString("%1 项匹配    ·    最多 500 条").arg(hits.size()));
        query->setEnabled(true);
        query->setFocus();
    });
    QObject::connect(list,&QListWidget::itemActivated,&dialog,[&](QListWidgetItem* item){
        const auto hit=watcher.result().at(list->row(item));
        editSource(&dialog,hit.path,hit.line);
    });
    dialog.exec();
    *stop=true;
}

QString generate(QWidget* parent) {
    const auto rtl=QFileDialog::getOpenFileName(parent,"选择 DUT",{},"Verilog / SystemVerilog (*.v *.sv);;全部文件 (*)");
    if (rtl.isEmpty()) return {};
    QDialog setup(parent);
    setup.setWindowTitle("从 DUT 生成工程");
    auto layout=new QFormLayout(&setup);
    auto source=new QLineEdit(rtl); source->setReadOnly(true);
    layout->addRow("RTL",source);
    auto module=new QLineEdit;
    module->setPlaceholderText("留空自动识别");
    layout->addRow("顶层模块",module);
    QFileInfo input(rtl);
    auto path=new QLineEdit(input.absolutePath()+"/ut_"+input.completeBaseName());
    path->setMinimumWidth(390);
    layout->addRow("新工程目录",path);
    auto browse=new QPushButton("选择父目录");
    layout->addRow("",browse);
    QObject::connect(browse,&QPushButton::clicked,&setup,[&]{
        auto dir=QFileDialog::getExistingDirectory(&setup,"选择父目录",input.absolutePath());
        if (!dir.isEmpty()) path->setText(QDir(dir).filePath(QFileInfo(path->text()).fileName()));
    });
    auto status=new QLabel("只创建新目录，不覆盖已有工程。");
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addRow(status);
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout->addRow(buttons);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&setup,&QDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&setup,[&]{
        const auto out=path->text().trimmed();
        if (!QDir::isAbsolutePath(out) || QFileInfo::exists(out)) {
            status->setText("请指定尚不存在的绝对路径。");
            return;
        }
        setup.accept();
    });
    if (!setup.exec()) return {};
    const auto out=path->text().trimmed();
    QStringList args{"-f",rtl,"-o",out};
    if (!module->text().trimmed().isEmpty()) args<<"-m"<<module->text().trimmed();
    QProgressDialog progress("正在生成工程…",QString(),0,0,parent);
    progress.setWindowModality(Qt::WindowModal);
    progress.setCancelButton(nullptr);
    progress.setWindowTitle("SVUT");
    QProcess proc;
    QEventLoop loop;
    QObject::connect(&proc,&QProcess::finished,&loop,&QEventLoop::quit);
    QObject::connect(&proc,&QProcess::errorOccurred,&loop,[&](QProcess::ProcessError error){
        if (error==QProcess::FailedToStart) loop.quit();
    });
    progress.show();
    proc.start(cliPath(),args);
    if (proc.state()!=QProcess::NotRunning) loop.exec();
    progress.close();
    if (proc.error()==QProcess::FailedToStart || proc.exitStatus()!=QProcess::NormalExit || proc.exitCode()) {
        auto message=QString::fromUtf8(proc.readAllStandardError()).left(1500);
        QMessageBox::warning(parent,"生成失败",message.isEmpty()?proc.errorString():message);
        return {};
    }
    return out;
}
}

void Window::initProjectMenu(QMenu* fileMenu,QMenu* menu,QMenu* editMenu) {
    auto launch=[this](const QString& folder){
        if (folder.isEmpty()) return;
        if (busy) return report("当前任务仍在运行；请停止并等它结束后切换工程。");
        if (!root.isEmpty() && folder!=root) {
            QMessageBox choice(QMessageBox::Question,"打开工程","选择打开方式",QMessageBox::Cancel,this);
            auto same=choice.addButton("当前窗口",QMessageBox::AcceptRole);
            auto another=choice.addButton("新窗口",QMessageBox::ActionRole);
            choice.exec();
            if (choice.clickedButton()==another) {
                if (!QProcess::startDetached(QCoreApplication::applicationFilePath(),{folder}))
                    report("无法启动新窗口");
                return;
            }
            if (choice.clickedButton()!=same) return;
        }
        openProject(folder);
    };
    connect(open,&QPushButton::clicked,this,[this,launch]{
        if (busy) return report("当前任务仍在运行；请停止并等它结束后切换工程。");
        launch(QFileDialog::getExistingDirectory(this,"打开 UT 工程",root));
    });
    auto openAction=fileMenu->addAction("打开工程…",open,&QPushButton::click);
    openAction->setShortcut(QKeySequence::Open);
    auto create=fileMenu->addAction("从 DUT 新建工程…",this,[this,launch]{
        if (busy) return report("当前任务仍在运行；请停止并等它结束后新建工程。");
        launch(generate(this));
    });
    create->setShortcut(QKeySequence::New);
    connect(overview->createButton,&QPushButton::clicked,create,&QAction::trigger);
    auto projects=menu->addMenu("最近工程");
    overview->setRecentMenu(projects,recent(),launch);
    connect(projects,&QMenu::aboutToShow,this,[projects,launch]{
        projects->clear();
        for (const auto& dir:recent())
            projects->addAction(QString(dir).replace("&","&&"),[launch,dir]{launch(dir);});
    });
    auto active=menu->addSection("当前工程");
    auto rtl=[this]{return document.value("dut")["dut_file"].toString();};
    auto restore=menu->addAction("审阅并恢复上次回写…",this,[this]{
        if (!history->isClean()) return report("恢复前请先复制未保存的编辑，再重新加载工程。");
        perform(Operation::Restore,root);
    });
    restore->setObjectName("restore");
    auto backup=menu->addAction("打开上次备份目录",this,[this]{
        if (recovery) QDesktopServices::openUrl(QUrl::fromLocalFile(
            QString::fromStdString(sv::utf8(recovery->backup))));
    });
    menu->addAction("复制工程路径",this,[this]{QApplication::clipboard()->setText(root);});
    menu->addAction("复制生成命令",this,[this,rtl]{
        QApplication::clipboard()->setText("gen_sv_ut -f "+quoted(rtl())+" -m "+quoted(document.value("dut")["module"].toString()));
    });
    menu->addAction("重新检查配置",this,[this]{
        updateValidation();
        report(validation->text().isEmpty()?"当前编辑校验通过":validation->text());
    });
    auto sourceSearch=menu->addAction("搜索源文件…",this,[this,rtl]{
        if (root.isEmpty()) return;
        if (busy) return report("运行期间不能通过搜索打开可编辑的源文件。");
        searchSource(this,root,rtl());
    });
    sourceSearch->setObjectName("searchProjectSource");
    auto grouping=menu->addAction("预演指令分组（只读）…",this,[this]{
        if (!root.isEmpty() && !busy) showGroupingReview(this,root);
    });
    grouping->setObjectName("previewInstructionGrouping");
    menu->addAction("查看 DUT 源文件",this,&Window::showDutSource);
    editMenu->addSeparator();
    for (QString file:{"rtl/rtl.f","sim/Makefile","tb/env/dut_rm.sv"})
    {
        auto edit=[this,file]{
            if (busy) return report("运行期间暂不能修改仿真输入。");
            if (!root.isEmpty()) editSource(this,root+"/"+file);
        };
        auto source=editMenu->addAction("编辑 "+file,this,edit);
        connect(editMenu,&QMenu::aboutToShow,this,[this,source]{
            source->setEnabled(!root.isEmpty() && !busy);
        });
    }
    connect(menu,&QMenu::aboutToShow,this,[this,menu,active,restore,backup]{
        bool needsProject=false;
        for (auto a:menu->actions()) {
            if (a==active) needsProject=true;
            if (needsProject) a->setEnabled(!root.isEmpty() && ((a!=restore && a!=backup) || recovery));
        }
    });
}
void Window::showDutSource() {
    const auto rtl=document.value("dut")["dut_file"].toString();
    if (!rtl.isEmpty()) editSource(this,rtl,1,true);
}
}
