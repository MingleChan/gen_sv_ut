#include "gui/window.hpp"
#include "gui/overview_pane.hpp"
#include "gui/group_review.hpp"
#include "gui/elastic_form.hpp"
#include "gui/auxiliary_form.hpp"
#include "gui/review.hpp"
#include "core/sv_text.hpp"
#include "core/project_ir.hpp"
#include "gui/studio.hpp"
#include <QtWidgets>
#include <QtConcurrentRun>
#include <QTemporaryFile>
#include <QJsonDocument>
#include <atomic>
#include <QStringDecoder>
#include <memory>

namespace svut::desktop {
namespace {
QString cliPath() {
    return QCoreApplication::applicationDirPath()+"/svut"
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

bool editSource(QWidget* parent,const QString& path,int line=1,bool readOnly=false,bool directSave=false) {
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(parent,"无法打开源文件",path);
        return false;
    }
    const auto original=file.readAll();
    QStringDecoder utf8(QStringDecoder::Utf8,QStringDecoder::Flag::Stateless);
    const QString decoded=utf8(original);
    if (file.error()!=QFile::NoError || utf8.hasError() || original.contains('\0')) {
        QMessageBox::warning(parent,"读取失败","请选择可读的 UTF-8 文本文件");
        return false;
    }
    file.close();
    FileDialog dialog(parent);
    dialog.setObjectName(directSave?"directFileEditorDialog":"sourceEditorDialog");
    dialog.setWindowTitle(QDir::toNativeSeparators(path));
    sizeForScreen(dialog,940,690);
    auto layout=new QVBoxLayout(&dialog);
    layout->setSpacing(8);
    QLabel* dirtyBadge=nullptr;
    if (directSave && !readOnly) {
        auto topBar=new QHBoxLayout;
        topBar->setSpacing(8);
        auto pathLabel=new QLabel(QDir::toNativeSeparators(path));
        pathLabel->setObjectName("module");
        pathLabel->setTextFormat(Qt::PlainText);
        pathLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto modeTag=new QLabel("直接保存落盘 · 免回写审阅");
        modeTag->setObjectName("overviewBadge");
        modeTag->setProperty("ready",true);
        dirtyBadge=new QLabel("已同步");
        dirtyBadge->setObjectName("overviewBadge");
        topBar->addWidget(pathLabel,1);
        topBar->addWidget(modeTag);
        topBar->addWidget(dirtyBadge);
        layout->addLayout(topBar);
    }
    auto editor=dialog.editor=new QPlainTextEdit;
    editor->setObjectName("directFileEditor");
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
    if (directSave && !readOnly) {
        const bool isRtlf=path.endsWith("rtl.f");
        const bool isMake=QFileInfo(path).fileName().compare("Makefile",Qt::CaseInsensitive)==0;
        QStringList snippets;
        if (isRtlf) snippets={"+incdir+../rtl/inc","../rtl/sub_module.sv","+define+SYNTHESIS"};
        else if (isMake) snippets={"WAVE ?= 1","COV ?= 1","UVS_OPTS += +define+SVUT_DEBUG"};
        if (!snippets.isEmpty()) {
            auto chipRow=new QHBoxLayout;
            chipRow->setSpacing(6);
            auto lbl=new QLabel("快捷插入：");
            lbl->setObjectName("summary");
            chipRow->addWidget(lbl);
            for (const auto& sn:snippets) {
                auto btn=new QPushButton("+ "+sn);
                btn->setAutoDefault(false);
                QObject::connect(btn,&QPushButton::clicked,&dialog,[editor,sn]{
                    auto c=editor->textCursor();
                    c.movePosition(QTextCursor::End);
                    c.beginEditBlock();
                    const auto cur=editor->toPlainText();
                    if (!cur.isEmpty() && !cur.endsWith('\n')) c.insertText("\n");
                    c.insertText(sn+"\n");
                    c.endEditBlock();
                    editor->setTextCursor(c);
                    editor->setFocus();
                });
                chipRow->addWidget(btn);
            }
            chipRow->addStretch();
            layout->addLayout(chipRow);
        }
    }
    layout->addWidget(editor,1);
    bool saved=false;
    auto footer=new QHBoxLayout;
    if (directSave && !readOnly) {
        auto note=new QLabel("直接写入磁盘文件，不进入回写审阅流程；源文件变化时拒绝覆盖，保留当前编辑。");
        note->setObjectName("summary");
        footer->addWidget(note,1);
    }
    auto buttons=new QDialogButtonBox(readOnly?QDialogButtonBox::Close:QDialogButtonBox::Save|QDialogButtonBox::Cancel);
    if (!readOnly && directSave) {
        if (auto saveBtn=buttons->button(QDialogButtonBox::Save)) {
            saveBtn->setText("直接保存落盘 (Ctrl+S)");
            saveBtn->setObjectName("directFileSave");
        }
        if (auto cancelBtn=buttons->button(QDialogButtonBox::Cancel)) cancelBtn->setText("关闭");
    }
    footer->addWidget(buttons);
    layout->addLayout(footer);
    if (dirtyBadge) {
        QObject::connect(editor->document(),&QTextDocument::modificationChanged,&dialog,[dirtyBadge](bool mod){
            dirtyBadge->setText(mod?"未保存更改":"已同步");
        });
    }
    auto commitDisk=[&]{
        if (!editor->document()->isModified()) return dialog.accept();
        auto data=editor->toPlainText().toUtf8();
        if (original.startsWith("\xef\xbb\xbf")) data.prepend("\xef\xbb\xbf");
        if (original.contains("\r\n")) data.replace("\n","\r\n");
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly) || out.write(data)!=data.size()) {
            QMessageBox::warning(&dialog,"无法暂存",out.errorString());
            return;
        }
        // “直接保存” only skips generated-configuration review. It never
        // means permission to overwrite another writer's source. The window
        // can have been open for minutes while the user's editor or checkout
        // updates this file; re-check the exact original bytes just before
        // atomic publication, for both ordinary and direct editors.
        const bool current=file.open(QIODevice::ReadOnly) &&
            file.readAll()==original && file.error()==QFile::NoError;
        file.close();
        if (!current) {
            out.cancelWriting();
            QMessageBox::warning(&dialog,"源文件已变化",
                "源文件已变化或无法核对，未保存、未覆盖磁盘文件。保留当前编辑，请复制后重新打开文件。");
            return;
        }
        if (!out.commit()) QMessageBox::warning(&dialog,"保存失败",out.errorString());
        else {
            saved=true;
            editor->document()->setModified(false);
            dialog.accept();
        }
    };
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&FileDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,commitDisk);
    if (!readOnly) {
        auto sc=new QShortcut(QKeySequence::Save,&dialog);
        QObject::connect(sc,&QShortcut::activated,&dialog,commitDisk);
    }
    dialog.exec();
    return saved;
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
    const auto rtl=QFileDialog::getOpenFileName(parent,"选择 DUT",{},"RTL / Filelist (*.v *.sv *.f);;全部文件 (*)");
    if (rtl.isEmpty()) return {};
    QDialog setup(parent);
    setup.setWindowTitle("从 DUT 生成工程");
    setup.setObjectName("newProjectSetup");
    auto* shell=new QVBoxLayout(&setup);
    auto* scroll=new QScrollArea;scroll->setObjectName("newProjectSetupScroll");scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* body=new QWidget;auto* layout=new QFormLayout(body);
    layout->setContentsMargins(0,0,0,0);scroll->setWidget(body);shell->addWidget(scroll,1);
    sizeForScreen(setup,660,330);
    // A small initial task should not separate its three fields from the
    // confirmation with a page of blank space. Expanded forms can scroll.
    if(auto* screen=setup.screen()){
        const auto available=screen->availableGeometry().size();
        setup.setMinimumSize(qMin(620,qMax(320,available.width()-24)),
                             qMin(290,qMax(160,available.height()-48)));
    }
    auto source=new QLineEdit(rtl); source->setReadOnly(true);
    source->setObjectName("newProjectSource");
    layout->addRow("RTL",source);
    auto module=new QLineEdit;
    module->setObjectName("newProjectModule");
    module->setPlaceholderText("留空自动识别");
    layout->addRow("顶层模块",module);
    const QFileInfo input(rtl);
    const bool filelist=input.suffix().compare("f",Qt::CaseInsensitive)==0;
    if(filelist) module->setPlaceholderText("必须指定顶层模块");
    auto path=new QLineEdit(input.absolutePath()+"/ut_"+input.completeBaseName());
    path->setObjectName("newProjectPath");
    auto destinationRow=new QHBoxLayout;
    destinationRow->addWidget(path,1);
    auto browse=new QPushButton("选择父目录");
    browse->setAutoDefault(false);
    destinationRow->addWidget(browse);
    layout->addRow("新工程目录",destinationRow);
    QObject::connect(browse,&QPushButton::clicked,&setup,[&]{
        auto dir=QFileDialog::getExistingDirectory(&setup,"选择父目录",input.absolutePath());
        if (!dir.isEmpty()) path->setText(QDir(dir).filePath(QFileInfo(path->text()).fileName()));
    });

    // All controls belong to this import attempt. Folding changes visibility
    // only: it must not rebuild forms, choose a protocol or persist a draft.
    auto advanced=new QToolButton;
    advanced->setObjectName("newProjectAdvancedToggle");
    advanced->setText("高级配置 · 时钟、复位与验证协议");
    advanced->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    advanced->setCheckable(true);advanced->setArrowType(Qt::RightArrow);
    layout->addRow(advanced);
    auto summary=new QLabel;
    summary->setObjectName("newProjectAdvancedSummary");
    summary->setTextFormat(Qt::PlainText);summary->setWordWrap(true);
    summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addRow(summary);
    auto settings=new QWidget;
    settings->setObjectName("newProjectAdvancedFields");
    auto fields=new QFormLayout(settings);
    fields->setContentsMargins(10,2,0,4);
    auto canonical=new QCheckBox("统一工程 IR（推荐）");
    canonical->setObjectName("newProjectCanonical");
    canonical->setChecked(true);canonical->setEnabled(!filelist);
    canonical->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Preferred);
    fields->addRow("工程格式",canonical);
    auto clock=new QLineEdit;clock->setObjectName("newProjectClock");clock->setPlaceholderText("留空自动识别");
    auto edge=new QComboBox;edge->setObjectName("newProjectEdge");edge->addItems({"posedge","negedge"});
    auto reset=new QLineEdit;reset->setObjectName("newProjectReset");reset->setPlaceholderText("留空自动识别");
    auto polarity=new QComboBox;polarity->setObjectName("newProjectPolarity");polarity->addItems({"自动","low","high"});
    fields->addRow("时钟",clock);fields->addRow("采样沿",edge);
    fields->addRow("复位",reset);fields->addRow("复位有效电平",polarity);
    auto* elastic=new ElasticForm;fields->addRow("验证协议",elastic);
    auto* auxiliary=new AuxiliaryForm;fields->addRow(auxiliary);
    layout->addRow(settings);
    QObject::connect(canonical,&QCheckBox::toggled,&setup,[=](bool enabled){
        clock->setEnabled(enabled);edge->setEnabled(enabled);reset->setEnabled(enabled);polarity->setEnabled(enabled);
        elastic->canonical(enabled);auxiliary->canonical(enabled);
    });
    const auto updateFold=[=](bool expanded){
        settings->setVisible(expanded);
        advanced->setArrowType(expanded?Qt::DownArrow:Qt::RightArrow);
        QStringList changed;
        if(!canonical->isChecked()) changed<<"旧版工程格式（无统一 IR）";
        else {
            if(!clock->text().trimmed().isEmpty()) changed<<"时钟 "+clock->text().trimmed();
            if(edge->currentIndex()!=0) changed<<"采样沿 "+edge->currentText();
            if(!reset->text().trimmed().isEmpty()) changed<<"复位 "+reset->text().trimmed();
            if(polarity->currentIndex()!=0) changed<<"有效电平 "+polarity->currentText();
            changed<<elastic->summary()<<auxiliary->summary();
        }
        summary->setText(changed.isEmpty()?QString():QString("非默认配置：%1").arg(changed.join("；")));
        summary->setVisible(!expanded&&!changed.isEmpty());
    };
    QObject::connect(advanced,&QToolButton::toggled,&setup,updateFold);
    QObject::connect(advanced,&QToolButton::toggled,&setup,
        [&setup,foldedHeight=330,expandedHeight=740](bool expanded) mutable {
            if(!setup.isVisible()||setup.isMaximized())return;
            (expanded?foldedHeight:expandedHeight)=setup.height();
            sizeForScreen(setup,setup.width(),expanded?expandedHeight:foldedHeight);
            if(auto* screen=setup.screen()){
                const auto available=screen->availableGeometry();
                const auto frame=setup.frameGeometry();
                if(frame.bottom()>available.bottom())
                    setup.move(frame.left(),qMax(available.top(),available.bottom()-frame.height()+1));
            }
        });
    updateFold(false);
    auto status=new QLabel("只创建新目录，不覆盖已有工程。");
    status->setObjectName("newProjectStatus");
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    shell->addWidget(status);
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("创建工程");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    shell->addWidget(buttons);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&setup,&QDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&setup,[&]{
        const auto out=path->text().trimmed();
        if (!QDir::isAbsolutePath(out) || QFileInfo::exists(out)) {
            status->setText("请指定尚不存在的绝对路径。");
            return;
        }
        if(filelist&&module->text().trimmed().isEmpty()) {
            status->setText("多文件工程需要明确的顶层模块。");return;
        }
        if(auto problem=elastic->problem();!problem.isEmpty()){advanced->setChecked(true);status->setText(problem);return;}
        if(auto problem=auxiliary->problem(elastic->enabled(),elastic->isIdOrdered(),elastic->usesWitness());!problem.isEmpty()){advanced->setChecked(true);status->setText(problem);return;}
        setup.accept();
    });
    if (!setup.exec()) return {};
    const auto out=path->text().trimmed();
    QStringList args;
    QTemporaryFile elasticConfig,csrConfig,respondersConfig,burstConfig;
    if(canonical->isChecked()) {
        if(elastic->enabled()){
            const auto bytes=QJsonDocument(elastic->declaration()).toJson(QJsonDocument::Compact);
            if(!elasticConfig.open()||elasticConfig.write(bytes)!=bytes.size()){
                QMessageBox::warning(parent,"生成失败","无法暂存弹性握手配置。");return {};
            }
            elasticConfig.close();
            args<<"project-ir"<<"create"<<rtl<<out<<"--edge"<<edge->currentText()<<"--elastic"<<elasticConfig.fileName();
        }else args<<"project-ir"<<"create"<<rtl<<out<<"--edge"<<edge->currentText();
        auto attachConfig=[&](QTemporaryFile& file,const QByteArray& bytes,const QString& option){
            if(bytes.isEmpty())return true;
            if(!file.open()||file.write(bytes)!=bytes.size()||!file.flush())return false;
            file.close();args<<option<<file.fileName();return true;
        };
        if(!attachConfig(csrConfig,auxiliary->csrBytes(),"--csr")||
           !attachConfig(respondersConfig,auxiliary->respondersBytes(),"--responders")||
           !attachConfig(burstConfig,auxiliary->burstBytes(),"--burst")){
            QMessageBox::warning(parent,"生成失败","无法暂存已审阅的验证配置。");return {};
        }
        if(!clock->text().trimmed().isEmpty())args<<"--clk"<<clock->text().trimmed();
        if(!reset->text().trimmed().isEmpty())args<<"--rst"<<reset->text().trimmed();
        if(polarity->currentIndex())args<<"--rst_pol"<<polarity->currentText();
    }else args<<"-f"<<rtl<<"-o"<<out;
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
    auto create=addTaskAction(fileMenu,"project.import","从 DUT 新建工程…","newProjectAction",[this,launch]{
        if(busy)return report("当前任务仍在运行；请等待结束后再导入。");
        launch(generate(this));
    });
    connect(fileMenu,&QMenu::aboutToShow,this,&Window::refreshActionRoutes);
    create->setShortcut(QKeySequence::New);
    connect(overview->createButton,&QPushButton::clicked,this,[this]{invokeAction("project.import");});
    auto projects=menu->addMenu("最近工程");
    projects->setObjectName("recentProjectsMenu");
    connect(projects,&QMenu::aboutToShow,this,[this,projects,launch]{
        projects->clear();
        QSet<QString> seen;
        for(const auto& entry:recent()) {
            if(entry.trimmed().isEmpty())continue;
            const QString dir=QDir::cleanPath(QFileInfo(entry).absoluteFilePath());
            if(seen.contains(dir))continue;
            seen.insert(dir);
            auto* item=projects->addAction(QString(dir).replace("&","&&"),[launch,dir]{launch(dir);});
            item->setObjectName("recentProjectAction");
            item->setData(dir);item->setToolTip(QDir::toNativeSeparators(dir));item->setEnabled(!busy);
        }
        if(projects->isEmpty())projects->addAction("暂无最近工程")->setEnabled(false);
    });
    auto active=menu->addSection("当前工程");
    menu->addAction("迁移到统一工程 IR…",this,[this]{
        if(root.isEmpty()||busy)return report("请先打开闲置工程。");
        if(!history->isClean()||autoDraftDirty||autoDraftInFlight||pendingCaseInput()||configPanelEditing())
            return report("请先保存或取消当前未提交的编辑，迁移不会自动写回草稿。");
        try {
            svut::ProjectTree tree(svut::sv::path_from_utf8(root.toStdString()));
            if(tree.bytes(svut::ir::filename)){report("工程已具有统一 IR，无需二次迁移。");return;}
            auto review=svut::ir::plan_migration(tree);
            QDialog dialog(this);dialog.setWindowTitle("统一工程 IR：迁移预览");
            auto box=new QVBoxLayout(&dialog);
            box->addWidget(new QLabel("仅增加 svut.project.json。原 SV、模型、草稿和历史不修改。"));
            auto json=new QPlainTextEdit(QString::fromStdString(review.document.dump(2)));
            json->setReadOnly(true);box->addWidget(json);
            auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
            box->addWidget(buttons);
            connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
            connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
            dialog.resize(850,620);
            if(dialog.exec()!=QDialog::Accepted)return;
            // Re-check the snapshot immediately before transactional publication.
            svut::ir::check_editor_sources(tree,review.document,false);
            tree.verify();tree.commit();
            report("工程 IR 已迁移；原用户文件保持不变。");
            perform(Operation::Open,root);
        }catch(const std::exception& e){report(QString::fromUtf8(e.what()));}
    });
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
        QApplication::clipboard()->setText("svut -f "+quoted(rtl())+" -m "+quoted(document.value("dut")["module"].toString()));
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
    {
        const QString file="tb/env/dut_rm.sv";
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
void Window::editProjectFileDirect(const QString& relPath) {
    if (root.isEmpty()) return report("请先打开工程。");
    if (busy) return report("运行期间暂不能修改仿真输入。");
    if (editSource(this,root+"/"+relPath,1,false,true)) {
        report("已直接保存落盘 "+relPath+"（免回写审阅）");
    }
}
void Window::showDutSource() {
    const auto rtl=document.value("dut")["dut_file"].toString();
    if (!rtl.isEmpty()) editSource(this,rtl,1,true);
}
}
