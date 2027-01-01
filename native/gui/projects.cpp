#include "gui/window.hpp"
#include "gui/protocol_dialog.hpp"
#include "gui/overview_pane.hpp"
#include "gui/group_review.hpp"
#include "gui/elastic_form.hpp"
#include "gui/auxiliary_form.hpp"
#include "gui/ev01_evolution_dialog.hpp"
#include "gui/env_check_dialog.hpp"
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

class ImportDialog final:public QDialog {
public:
    using QDialog::QDialog;
    bool generating=false;
    void reject() override {
        // A create transaction has already been explicitly requested; do
        // not release its UI or strand a half-created output on Esc/X.
        if(!generating)QDialog::reject();
    }
};

// Keep source-chain diagnostics readable in the form's scrollable review
// region. Long absolute paths remain intact in the selectable detail view,
// but their repeated directory prefixes must not conceal the source:line
// and actual missing filename in the summary.
QString importDiagnosticSummary(const QString& full){
    auto lines=full.split('\n');
    for(auto& line:lines){
        auto locations=line.split(": ");
        for(auto& location:locations){
            if(!QDir::isAbsolutePath(location))continue;
            const auto path=QDir::fromNativeSeparators(location);
            const auto slash=path.lastIndexOf('/');
            if(slash>=0&&slash+1<path.size())location=path.mid(slash+1);
        }
        line=locations.join(": ");
    }
    return lines.join('\n');
}
// In read-only mode Qt may scroll to the last wrapped line without
// moving the text cursor. Keep keyboard navigation and copy/selection
// anchored to the displayed end of long paths on all supported platforms.
class ImportDetails final : public QPlainTextEdit {
protected:
    void keyPressEvent(QKeyEvent* event) override {
        const bool first=event->matches(QKeySequence::MoveToStartOfDocument);
        const bool last=event->matches(QKeySequence::MoveToEndOfDocument);
        if(!first&&!last){QPlainTextEdit::keyPressEvent(event);return;}
        moveCursor(first?QTextCursor::Start:QTextCursor::End);
        auto* bar=verticalScrollBar();
        bar->setValue(first?bar->minimum():bar->maximum());
        event->accept();
    }
};

class ImportStatusLabel final:public QLabel {
public:
    using QLabel::QLabel;
    void setText(const QString& message){
        QLabel::setText(message);
        reflow(width());
    }
protected:
    void resizeEvent(QResizeEvent* event) override {
        QLabel::resizeEvent(event);
        reflow(event->size().width());
    }
private:
    void reflow(int width){
        if(width<1)return;
        // The form is scrollable; a wrapped reason may grow rather than
        // being clipped by the fixed Create/Cancel footer.
        const int height=heightForWidth(width);
        if(height>0&&minimumHeight()!=height)setMinimumHeight(height);
    }
};

struct ImportFiles {
    QTemporaryFile elastic,csr,responders,burst;
};
struct ImportAttempt {
    QStringList args;
    std::shared_ptr<ImportFiles> files;
    QString output;
};
struct ImportInspection {
    QJsonObject report;
    QString error;
};

QString generateForRtl(QWidget* parent, const QString& rtl) {
    if(rtl.isEmpty())return {};
    ImportDialog setup(parent);
    setup.setWindowTitle("从 DUT 生成工程");
    setup.setObjectName("newProjectSetup");
    auto* shell=new QVBoxLayout(&setup);
    auto* scroll=new QScrollArea;scroll->setObjectName("newProjectSetupScroll");scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* body=new QWidget;auto* layout=new QGridLayout(body);
    layout->setContentsMargins(0,0,0,0);layout->setColumnStretch(1,1);
    int bodyRow=0;
    auto addBodyRow=[&](const QString& label,QWidget* w){
        layout->addWidget(new QLabel(label,body),bodyRow,0);layout->addWidget(w,bodyRow,1);++bodyRow;
    };
    auto addBodyLayoutRow=[&](const QString& label,QLayout* l){
        layout->addWidget(new QLabel(label,body),bodyRow,0);layout->addLayout(l,bodyRow,1);++bodyRow;
    };
    auto addBodySpan=[&](QWidget* w){layout->addWidget(w,bodyRow,0,1,2);++bodyRow;};
    auto addBodyLayoutSpan=[&](QLayout* l){layout->addLayout(l,bodyRow,0,1,2);++bodyRow;};
    scroll->setWidget(body);shell->addWidget(scroll,1);
    sizeForScreen(setup,720,440);
    if(auto* screen=setup.screen()){
        const auto available=screen->availableGeometry().size();
        setup.setMinimumSize(qMin(620,qMax(320,available.width()-24)),
                             qMin(330,qMax(180,available.height()-48)));
    }

    auto* source=new QLineEdit(rtl);source->setReadOnly(true);source->setObjectName("newProjectSource");
    addBodyRow("RTL",source);
    auto filelist=[=]{return QFileInfo(source->text()).suffix().compare("f",Qt::CaseInsensitive)==0;};
    bool withProtocol=false;
    if(!filelist()){
        auto* quick=new QPushButton("已有 RM / Checker？自动配置协议、运行仿真与覆盖补测 →");
        quick->setObjectName("importProtocol");quick->setAutoDefault(false);addBodySpan(quick);
        quick->setToolTip("单文件 DUT 使用协议工程。下方高级导入用于文件清单、手动配置或固定延迟表格。");
        QObject::connect(quick,&QPushButton::clicked,&setup,[&]{
            if(!setup.generating){withProtocol=true;setup.accept();}
        });
    }
    auto candidateRow=[&setup](QLineEdit* edit,const char* id,QComboBox*& choice){
        auto* row=new QHBoxLayout;
        row->addWidget(edit,1);
        choice=new QComboBox;choice->setObjectName(id);choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        choice->setMinimumContentsLength(10);row->addWidget(choice);choice->hide();
        auto* box=choice;
        QObject::connect(box,qOverload<int>(&QComboBox::activated),&setup,[box,edit](int i){
            if(i>0)edit->setText(box->itemData(i).toString());
        });
        return row;
    };
    auto* module=new QLineEdit;module->setObjectName("newProjectModule");
    module->setPlaceholderText("留空自动识别");
    QComboBox *topChoice=nullptr,*clockChoice=nullptr,*resetChoice=nullptr;
    addBodyLayoutRow("顶层模块",candidateRow(module,"newProjectTopCandidates",topChoice));
    const QFileInfo input(rtl);
    auto* path=new QLineEdit(input.absolutePath()+"/ut_"+input.completeBaseName());
    path->setObjectName("newProjectPath");
    auto* destinationRow=new QHBoxLayout;destinationRow->addWidget(path,1);
    auto* browse=new QPushButton("选择父目录");browse->setAutoDefault(false);
    destinationRow->addWidget(browse);addBodyLayoutRow("新工程目录",destinationRow);
    QObject::connect(browse,&QPushButton::clicked,&setup,[&]{
        auto dir=QFileDialog::getExistingDirectory(&setup,"选择父目录",input.absolutePath());
        if(!dir.isEmpty())path->setText(QDir(dir).filePath(QFileInfo(path->text()).fileName()));
    });

    auto* importSummary=new QLabel("正在读取 RTL 依赖与绑定建议…");
    importSummary->setObjectName("newProjectImportSummary");importSummary->setWordWrap(true);
    importSummary->setTextFormat(Qt::PlainText);importSummary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    addBodySpan(importSummary);
    auto* status=new ImportStatusLabel("只创建新目录，不覆盖已有工程。");status->setObjectName("newProjectStatus");
    status->setTextFormat(Qt::PlainText);status->setWordWrap(true);status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    status->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Minimum);
    addBodySpan(status);
    auto* reviewRow=new QHBoxLayout;
    auto* inspectMore=new QToolButton;inspectMore->setObjectName("newProjectImportDetailsToggle");
    const QString reviewText="查看源文件顺序与绑定依据";
    const QString errorText="查看完整错误路径与详情";
    inspectMore->setText(reviewText);inspectMore->setCheckable(true);
    inspectMore->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);inspectMore->setArrowType(Qt::RightArrow);
    reviewRow->addWidget(inspectMore);
    auto* recheck=new QPushButton("重新检查");recheck->setObjectName("newProjectRecheck");recheck->setAutoDefault(false);
    reviewRow->addWidget(recheck);reviewRow->addStretch();addBodyLayoutSpan(reviewRow);
    auto* details=new ImportDetails;details->setObjectName("newProjectImportDetails");details->setReadOnly(true);
    details->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
    details->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    details->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    details->setMinimumHeight(175);details->setMaximumHeight(255);addBodySpan(details);details->hide();
    auto enlarge=[&setup](int height){
        if(!setup.isVisible()||setup.isMaximized())return;
        sizeForScreen(setup,setup.width(),height);
        if(auto* screen=setup.screen()){
            const auto available=screen->availableGeometry();const auto frame=setup.frameGeometry();
            if(frame.bottom()>available.bottom())setup.move(frame.left(),qMax(available.top(),available.bottom()-frame.height()+1));
        }
    };
    QObject::connect(inspectMore,&QToolButton::toggled,&setup,[=,&setup](bool on){
        details->setVisible(on);inspectMore->setArrowType(on?Qt::DownArrow:Qt::RightArrow);
        if(on&&setup.height()<620)enlarge(620);
    });

    // Folding is a presentation-only operation. Manual values stay local
    // to this dialog, even on failed inspection, failed create, or repair.
    auto* advanced=new QToolButton;
    advanced->setObjectName("newProjectAdvancedToggle");
    advanced->setText("高级配置 · 时钟、复位、编译选项与验证协议");
    advanced->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);advanced->setCheckable(true);advanced->setArrowType(Qt::RightArrow);
    addBodySpan(advanced);
    auto* summary=new QLabel;summary->setObjectName("newProjectAdvancedSummary");
    summary->setTextFormat(Qt::PlainText);summary->setWordWrap(true);summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    addBodySpan(summary);
    auto* settings=new QWidget;settings->setObjectName("newProjectAdvancedFields");
    auto* fields=new QGridLayout(settings);fields->setContentsMargins(10,2,0,4);fields->setColumnStretch(1,1);
    int fieldRow=0;
    auto addFieldRow=[&](const QString& label,QWidget* w){
        fields->addWidget(new QLabel(label,settings),fieldRow,0);fields->addWidget(w,fieldRow,1);++fieldRow;
    };
    auto addFieldLayoutRow=[&](const QString& label,QLayout* l){
        fields->addWidget(new QLabel(label,settings),fieldRow,0);fields->addLayout(l,fieldRow,1);++fieldRow;
    };
    auto* canonical=new QCheckBox("统一工程 IR（推荐）");canonical->setObjectName("newProjectCanonical");
    canonical->setChecked(true);canonical->setEnabled(!filelist());canonical->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Preferred);
    addFieldRow("工程格式",canonical);
    auto* clock=new QLineEdit;clock->setObjectName("newProjectClock");clock->setPlaceholderText("留空自动识别");
    auto* edge=new QComboBox;edge->setObjectName("newProjectEdge");edge->addItems({"posedge","negedge"});
    bool explicitEdge=false;
    QObject::connect(edge,qOverload<int>(&QComboBox::activated),&setup,[&]{explicitEdge=true;});
    auto* reset=new QLineEdit;reset->setObjectName("newProjectReset");reset->setPlaceholderText("留空自动识别");
    auto* polarity=new QComboBox;polarity->setObjectName("newProjectPolarity");polarity->addItems({"自动","low","high"});
    addFieldLayoutRow("时钟",candidateRow(clock,"newProjectClockCandidates",clockChoice));addFieldRow("采样沿",edge);
    addFieldLayoutRow("复位",candidateRow(reset,"newProjectResetCandidates",resetChoice));addFieldRow("复位有效电平",polarity);
    auto* elastic=new ElasticForm;addFieldRow("验证协议",elastic);
    auto* auxiliary=new AuxiliaryForm;fields->addWidget(auxiliary,fieldRow,0,1,2);++fieldRow;
    auto multiLine=[&](const char* id,const QString& title,const QString& hint){
        auto* w=new QPlainTextEdit;w->setObjectName(id);w->setPlaceholderText(hint);
        w->setMinimumHeight(56);w->setMaximumHeight(76);addFieldRow(title,w);return w;
    };
    // Each line is one literal argument, not shell syntax. Quoted filelist
    // handling and exact macro/include semantics remain in the core importer.
    auto* includes=multiLine("newProjectIncludeDirs","额外 include (-I)","每行一个目录（绝对路径）");
    auto* defines=multiLine("newProjectDefines","额外宏 (-D)","每行 NAME 或 NAME=VALUE");
    auto* parameters=multiLine("newProjectParameters","参数覆盖 (-P)","每行 NAME=十进制整数");
    auto lines=[](QPlainTextEdit* edit){
        QStringList out;for(const auto& line:edit->toPlainText().split('\n'))if(!line.trimmed().isEmpty())out<<line.trimmed();
        return out;
    };
    addBodySpan(settings);
    QObject::connect(canonical,&QCheckBox::toggled,&setup,[=](bool enabled){
        for(auto* widget:{static_cast<QWidget*>(clock),static_cast<QWidget*>(edge),static_cast<QWidget*>(reset),
                static_cast<QWidget*>(polarity),static_cast<QWidget*>(includes),static_cast<QWidget*>(defines),static_cast<QWidget*>(parameters)})
            widget->setEnabled(enabled);
        elastic->canonical(enabled);auxiliary->canonical(enabled);
    });
    const auto updateFold=[=](bool expanded){
        settings->setVisible(expanded);advanced->setArrowType(expanded?Qt::DownArrow:Qt::RightArrow);
        QStringList changed;
        if(!canonical->isChecked())changed<<"旧版工程格式（无统一 IR）";
        else{
            if(!clock->text().trimmed().isEmpty())changed<<"时钟 "+clock->text().trimmed();
            if(edge->currentIndex()!=0)changed<<"采样沿 "+edge->currentText();
            if(!reset->text().trimmed().isEmpty())changed<<"复位 "+reset->text().trimmed();
            if(polarity->currentIndex()!=0)changed<<"有效电平 "+polarity->currentText();
            changed<<elastic->summary()<<auxiliary->summary();
            if(auto n=lines(includes).size();n)changed<<QString("%1 个额外 include 目录").arg(n);
            if(auto n=lines(defines).size();n)changed<<QString("%1 个宏").arg(n);
            if(auto n=lines(parameters).size();n)changed<<QString("%1 个参数覆盖").arg(n);
        }
        summary->setText(changed.isEmpty()?QString():QString("非默认配置：%1").arg(changed.join("；")));
        summary->setVisible(!expanded&&!changed.isEmpty());
    };
    QObject::connect(advanced,&QToolButton::toggled,&setup,updateFold);
    QObject::connect(advanced,&QToolButton::toggled,&setup,[&setup,enlarge,foldedHeight=440,expandedHeight=740](bool on) mutable {
        if(!setup.isVisible()||setup.isMaximized())return;
        (on?foldedHeight:expandedHeight)=setup.height();enlarge(on?expandedHeight:foldedHeight);
    });
    updateFold(false);

    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    auto* create=buttons->button(QDialogButtonBox::Ok);auto* cancel=buttons->button(QDialogButtonBox::Cancel);
    create->setText("创建工程");cancel->setText("取消");create->setAutoDefault(false);create->setEnabled(false);
    shell->addWidget(buttons);
    auto showMessage=[&](const QString& full,bool problem){
        status->setText(importDiagnosticSummary(full));
        status->setToolTip(full);
        inspectMore->setText(problem?errorText:reviewText);
        if(problem)inspectMore->setEnabled(true);
    };

    // Temporary auxiliary JSONs retain the exact reviewed bytes until
    // generation completes, including across worker/GUI ownership transfer.
    auto attempt=[&]()->ImportAttempt {
        ImportAttempt next;
        next.output=QDir::cleanPath(path->text().trimmed());
        if(!QDir::isAbsolutePath(next.output))throw std::invalid_argument("请指定绝对的新工程目录。");
        if(!canonical->isChecked()){
            next.args={"-f",source->text(),"-o",next.output};
            if(!module->text().trimmed().isEmpty())next.args<<"-m"<<module->text().trimmed();
            return next;
        }
        if(auto issue=elastic->problem();!issue.isEmpty())throw std::invalid_argument(issue.toStdString());
        if(auto issue=auxiliary->problem(elastic->enabled(),elastic->isIdOrdered(),elastic->usesWitness());!issue.isEmpty())
            throw std::invalid_argument(issue.toStdString());
        next.args={"project-ir","inspect-import",source->text(),next.output};
        if(!module->text().trimmed().isEmpty())next.args<<"-m"<<module->text().trimmed();
        if(!clock->text().trimmed().isEmpty())next.args<<"--clk"<<clock->text().trimmed();
        if(explicitEdge||edge->currentIndex()!=0)next.args<<"--edge"<<edge->currentText();
        if(!reset->text().trimmed().isEmpty())next.args<<"--rst"<<reset->text().trimmed();
        if(polarity->currentIndex())next.args<<"--rst_pol"<<polarity->currentText();
        for(const auto& value:lines(includes)){
            if(!QDir::isAbsolutePath(value))throw std::invalid_argument("额外 include 目录需要逐行填写绝对路径。");
            next.args<<"-I"<<value;
        }
        for(const auto& value:lines(defines))next.args<<"-D"<<value;
        for(const auto& value:lines(parameters))next.args<<"-P"<<value;
        next.files=std::make_shared<ImportFiles>();
        auto attach=[&](QTemporaryFile& file,const QByteArray& bytes,const QString& option){
            if(bytes.isEmpty())return;
            if(!file.open()||file.write(bytes)!=bytes.size()||!file.flush())throw std::runtime_error("无法暂存已审阅的验证配置。");
            file.close();next.args<<option<<file.fileName();
        };
        if(elastic->enabled())attach(next.files->elastic,QJsonDocument(elastic->declaration()).toJson(QJsonDocument::Compact),"--elastic");
        attach(next.files->csr,auxiliary->csrBytes(),"--csr");attach(next.files->responders,auxiliary->respondersBytes(),"--responders");
        attach(next.files->burst,auxiliary->burstBytes(),"--burst");
        return next;
    };
    auto showCandidates=[](QComboBox* box,const QJsonArray& candidates,const char* key,bool required){
        QSignalBlocker hold(box);box->clear();box->addItem("请选择…",QString());
        for(const auto& value:candidates){
            const auto name=value.toObject().value(key).toString();
            if(!name.isEmpty()&&box->findData(name)<0)box->addItem(name,name);
        }
        box->setCurrentIndex(0);box->setVisible(required&&box->count()>1);
    };

    quint64 revision=0,workingRevision=0;bool inspecting=false;
    QTimer debounce;debounce.setSingleShot(true);debounce.setInterval(180);
    QFutureWatcher<ImportInspection> inspector;
    QProcess generator;
    ImportAttempt inFlight,reviewed,running;
    QString digest,completed;
    auto clearReview=[&]{
        reviewed={};digest.clear();details->clear();
        create->setEnabled(false);
    };
    std::function<void()> inspectNow;
    auto invalidate=[&]{
        ++revision;clearReview();
        if(!advanced->isChecked())updateFold(false);
        importSummary->setText("输入已修改，正在重新核对 RTL 与目标目录…");
        status->setText("预审完成前不创建工程。");status->setToolTip({});inspectMore->setText(reviewText);
        debounce.start();
    };
    inspectNow=[&]{
        debounce.stop();
        if(setup.generating||inspecting)return;
        clearReview();
        try{
            inFlight=attempt();
            workingRevision=revision;
            if(!canonical->isChecked()){
                // Compatibility escape hatch, never claim a canonical preview.
                const QFileInfo target(inFlight.output);
                if(target.exists()||!target.absoluteDir().exists()||!QFileInfo(target.absoluteDir().absolutePath()).isWritable())
                    throw std::invalid_argument("请选择不存在的新目录，其父目录须可写。");
                reviewed=inFlight;
                importSummary->setText("旧版格式 · 无统一 IR 预审，不代表已验证功能；只创建新目录。");
                status->setText("旧版兼容生成，保留原有配置路径。");
                inspectMore->setChecked(false);inspectMore->setEnabled(false);create->setEnabled(true);return;
            }
            inspectMore->setEnabled(true);
            inspecting=true;
            inspector.setFuture(QtConcurrent::run([captured=inFlight]{
                ImportInspection outcome;
                try{
                    std::vector<std::string> args;
                    for(const auto& part:captured.args)args.push_back(part.toUtf8().toStdString());
                    const auto doc=svut::ir::inspect_import(args);
                    auto object=QJsonDocument::fromJson(QByteArray::fromStdString(doc.dump(2)));
                    if(!object.isObject()||object.object()["schema"]!="svut.import.v1")
                        throw std::runtime_error("无法识别 RTL 预审结果。");
                    outcome.report=object.object();
                }catch(const std::exception& e){outcome.error=QString::fromUtf8(e.what());}
                return outcome;
            }));
        }catch(const std::exception& e){
            importSummary->setText("预审暂不可用，修正后可重新检查。");
            const auto error=QString::fromUtf8(e.what());
            details->setPlainText(error);showMessage(error,true);
        }
    };
    QObject::connect(&debounce,&QTimer::timeout,&setup,[&]{inspectNow();});
    QObject::connect(recheck,&QPushButton::clicked,&setup,[&]{++revision;clearReview();inspectNow();});
    QObject::connect(&inspector,&QFutureWatcherBase::finished,&setup,[&]{
        // A just-completed worker may still have a queued GUI callback.
        // Keep ownership until that exact callback is consumed.
        inspecting=false;
        if(workingRevision!=revision){inspectNow();return;}
        auto inspected=inspector.result();
        if(!inspected.error.isEmpty()){
            importSummary->setText("无法完成 RTL 预审，输入已保留。修正问题后点击重新检查。");
            details->setPlainText(inspected.error);showMessage(inspected.error,true);return;
        }
        const auto result=inspected.report;
        details->setPlainText(QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Indented)));
        const auto top=result["top"].toObject(),binding=result["binding"].toObject();
        const auto clk=binding["clock"].toObject(),rst=binding["reset"].toObject(),out=result["output"].toObject();
        auto pinText=[](const QJsonObject& item,const char* option){
            const auto selected=item["selected"].toObject();const auto port=selected["port"].toString();
            if(port.isEmpty())return QString("待确认/无物理候选");
            const auto source=selected["source"].toString(),valueSource=selected[QString::fromLatin1(option)+"_source"].toString();
            const auto pinBasis=source=="user"?"手工确认":source=="state"?"解析提示":"命名与方向建议";
            const auto valueBasis=valueSource=="user"?"手工确认":valueSource=="name"?"命名推断":
                valueSource=="template_default"?"模板默认，须核对":"默认，须核对";
            return QString("%1（%2） · %3（%4）").arg(port,pinBasis,selected[option].toString(),valueBasis);
        };
        const auto selectedTop=top["selected"].toString();
        module->setPlaceholderText(selectedTop.isEmpty()?"必须明确选择顶层模块":"建议："+selectedTop);
        clock->setPlaceholderText(clk["selected"].toObject()["port"].toString().isEmpty()?"留空自动识别":"建议："+clk["selected"].toObject()["port"].toString());
        reset->setPlaceholderText(rst["selected"].toObject()["port"].toString().isEmpty()?"留空自动识别":"建议："+rst["selected"].toObject()["port"].toString());
        showCandidates(topChoice,top["candidates"].toArray(),"module",top["requires_confirmation"].toBool());
        showCandidates(clockChoice,clk["candidates"].toArray(),"port",clk["requires_confirmation"].toBool());
        showCandidates(resetChoice,rst["candidates"].toArray(),"port",rst["requires_confirmation"].toBool());
        QStringList reasons;
        auto ambiguity=[&](const QJsonObject& value,const char* key,const QString& label){
            if(!value["requires_confirmation"].toBool())return;
            QStringList names;for(const auto& c:value["candidates"].toArray())names<<c.toObject()[key].toString();
            reasons<<QString("%1有多候选，需要确认：%2").arg(label,names.join("、"));
        };
        ambiguity(top,"module","顶层模块");ambiguity(clk,"port","时钟");ambiguity(rst,"port","复位");
        if(out["status"]=="blocked")reasons<<out["reason"].toString();
        if(auto blocked=result["blocked_reason"].toString();!blocked.isEmpty())reasons<<blocked;
        for(const auto& why:result["warnings"].toArray())if(why.isString())reasons<<why.toString();
        QStringList channels;
        for(const auto& channel:binding["channels"].toArray()){
            const auto row=channel.toObject();const auto name=row["name"].toString(),valid=row["valid"].toString();
            if(!valid.isEmpty())channels<<name+"="+valid;
        }
        const QString topText=selectedTop.isEmpty()?"待选择":selectedTop+
            (top["status"]=="confirmed"?"（手工确认）":"（唯一静态候选，非仿真展开）");
        importSummary->setText(QString("RTL %1 个 · 顶层 %2\n时钟 %3；复位 %4\n信号分组建议：%5\n尚未验证功能、生产类台、正式断言及覆盖率。")
            .arg(result["source_order"].toArray().size()).arg(topText,
            pinText(clk,"edge"),pinText(rst,"polarity"),channels.isEmpty()?"未确认":channels.join("、")));
        const bool ready=result["ready"].toBool()&&result["review_digest"].toString().size()==64;
        if(!ready){
            const auto message=reasons.isEmpty()?QString("需要确认必要绑定或修正目标目录。"):reasons.join("；");
            showMessage(message,true);
            if(clk["requires_confirmation"].toBool()||rst["requires_confirmation"].toBool()){
                // The required choices are not allowed to stay in a collapsed
                // advanced region. Do not alter raw user edits or bindings.
                if(!advanced->isChecked())advanced->setChecked(true);
            }
        }else{
            const auto message=reasons.isEmpty()?QString("预审就绪，只创建新目录，不覆盖已有工程。"):
                QString("预审就绪 · %1").arg(reasons.join("；"));
            showMessage(message,false);
            reviewed=inFlight;digest=result["review_digest"].toString();create->setEnabled(true);
        }
    });
    auto generationFailed=[&](const QString& error){
        setup.generating=false;body->setEnabled(true);cancel->setEnabled(true);clearReview();
        importSummary->setText("创建未完成，原输入保留。重新检查后可重试。");
        const auto message=error.isEmpty()?QString("原生工具未能创建工程。"):error;
        details->setPlainText(message);showMessage(message,true);
        running={};
    };
    QObject::connect(&generator,&QProcess::errorOccurred,&setup,[&](QProcess::ProcessError error){
        if(error==QProcess::FailedToStart)generationFailed(generator.errorString());
    });
    QObject::connect(&generator,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),&setup,[&](int code,QProcess::ExitStatus exit){
        const auto error=QString::fromUtf8(generator.readAllStandardError()).left(8000);
        if(exit!=QProcess::NormalExit||code||!QFileInfo(running.output+"/.ut-state.json").isFile()||
           (canonical->isChecked()&&!QFileInfo(running.output+"/svut.project.json").isFile())){
            generationFailed(error);return;
        }
        completed=running.output;setup.generating=false;setup.accept();
    });
    QObject::connect(buttons,&QDialogButtonBox::rejected,&setup,&ImportDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&setup,[&]{
        if(setup.generating||reviewed.args.isEmpty()||!create->isEnabled())return;
        // Do not silently re-review at commit time. The source/option/target
        // digest from the actual visible preview is revalidated by the same
        // native create path before it is allowed to publish any files.
        running=reviewed;
        if(canonical->isChecked()){
            if(digest.isEmpty())return;
            try{
                if(auto issue=auxiliary->problem(elastic->enabled(),elastic->isIdOrdered(),elastic->usesWitness());!issue.isEmpty())
                    throw std::runtime_error(issue.toStdString());
            }catch(const std::exception& e){generationFailed(QString::fromUtf8(e.what()));return;}
            running.args[1]="create";running.args<<"--accept-inputs"<<digest;
        }
        setup.generating=true;body->setEnabled(false);create->setEnabled(false);cancel->setEnabled(false);
        status->setText("正在按已审阅的输入创建新工程…");
        generator.start(cliPath(),running.args);
    });

    QObject::connect(module,&QLineEdit::textChanged,&setup,invalidate);
    QObject::connect(path,&QLineEdit::textChanged,&setup,invalidate);
    for(auto* box:settings->findChildren<QComboBox*>())
        if(box!=clockChoice&&box!=resetChoice)QObject::connect(box,qOverload<int>(&QComboBox::currentIndexChanged),&setup,invalidate);
    QObject::connect(edge,qOverload<int>(&QComboBox::activated),&setup,invalidate);
    for(auto* edit:settings->findChildren<QLineEdit*>())QObject::connect(edit,&QLineEdit::textChanged,&setup,invalidate);
    for(auto* box:settings->findChildren<QCheckBox*>())QObject::connect(box,&QCheckBox::toggled,&setup,invalidate);
    for(auto* spin:settings->findChildren<QSpinBox*>())QObject::connect(spin,qOverload<int>(&QSpinBox::valueChanged),&setup,invalidate);
    for(auto* edit:{includes,defines,parameters})QObject::connect(edit,&QPlainTextEdit::textChanged,&setup,invalidate);
    if(auto* reload=auxiliary->findChild<QPushButton*>("auxiliaryReview"))QObject::connect(reload,&QPushButton::clicked,&setup,invalidate);
    // No external tool launch is needed for a new dialog or cancellation.
    invalidate();
    setup.exec();
    debounce.stop();
    inspector.disconnect();
    if(inspector.isRunning())inspector.waitForFinished();
    if(generator.state()!=QProcess::NotRunning){
        generator.kill();
        generator.waitForFinished(1000);
    }
    if(withProtocol){
        ProtocolDialog wizard(parent,rtl);
        wizard.exec();
        return {};
    }
    return completed;
}
QString generate(QWidget* parent) {
    const auto rtl=QFileDialog::getOpenFileName(parent,"选择 DUT",{},"RTL / Filelist (*.v *.sv *.f);;全部文件 (*)");
    return generateForRtl(parent,rtl);
}
}

QString runImportDialogForRtl(QWidget* parent, const QString& rtlPath) {
    return generateForRtl(parent, rtlPath);
}

void Window::initProjectMenu(QMenu* fileMenu,QMenu* menu,QMenu* editMenu) {
    auto launch=[this](const QString& folder){
        if (folder.isEmpty()) return;
        if (busy) return report("当前任务仍在运行；请停止并等它结束后切换工程。");
        if(QFileInfo::exists(folder+"/studio.json")&&QFileInfo::exists(folder+"/protocol.json")){
            ProtocolDialog wizard(this,{},folder);wizard.exec();return;
        }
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
    auto envCheck=menu->addAction("环境检查…",this,[this]{
        showEnvCheckDialog(this,cliPath(),root);
    });
    envCheck->setObjectName("envCheckAction");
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
    auto evolveAction=menu->addAction("接口演进与 CSR / 外设配置…",this,[this]{
        if (root.isEmpty()) return report("请先打开工程。");
        if (busy) return report("当前任务正在运行，请结束后再配置接口或外设。");
        if (!history->isClean()) return report("请先保存或放弃当前草稿，再进行接口演进或 CSR/外设配置。");
        showEv01EvolutionDialog(this,root,[this]{perform(Operation::Open,root);});
    });
    evolveAction->setObjectName("ev01EvolutionAction");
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
