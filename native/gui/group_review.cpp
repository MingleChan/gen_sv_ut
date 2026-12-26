#include "gui/group_review.hpp"
#include "gui/review_ui.hpp"
#include "gui/studio.hpp"
#include "gui/table_widths.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "core/workbench/graph.hpp"

#include <QtConcurrentRun>
#include <QtWidgets>
#include <sstream>

namespace svut::desktop {
namespace {
struct ReviewFile {
    QString name, operation, diff;
};
struct GroupRow {
    QString instruction, original, candidate, model;
};

struct ReviewData {
    QString revision, digest;
    QStringList conflicts;
    QHash<QString,QStringList> conflictSources;
    QList<GroupRow> groups;
    QList<ReviewFile> files;
    qsizetype cases=0, definitions=0;
    int sourceVersion=0;
};

ReviewData readReview(const QString& root) {
    ReviewData data;
    try {
        const auto path=sv::path_from_utf8(root.toUtf8().toStdString());
        const auto review=prepare_grouping_review(path);
        const auto& preview=review.preview();
        data.revision=QString::fromStdString(preview.source_revision);
        data.digest=QString::fromStdString(review.review_digest());
        for (const auto& error:preview.conflicts) {
            const auto detail=QString::fromStdString(error);
            data.conflicts<<detail;
            const std::string suffix=": legacy RM definitions differ; no automatic winner";
            if (!error.ends_with(suffix)) continue;
            const auto instruction=error.substr(0,error.size()-suffix.size());
            const auto& instructions=preview.graph.instructions;
            const auto group=std::find_if(instructions.begin(),instructions.end(),
                                          [&](const auto& node){return node.name==instruction;});
            if (group==instructions.end()) continue;
            auto& paths=data.conflictSources[detail];
            for (const auto& tc:preview.graph.cases)
                if (tc.instruction_id==group->id && !tc.file.empty()) {
                    const auto path=QString::fromStdString(tc.file);
                    if (!paths.contains(path)) paths<<path;
                }
        }
        if (!data.conflicts.isEmpty()) return data;
        data.cases=static_cast<qsizetype>(preview.graph.cases.size());
        // Resolve original paths and class names from the exact reviewed
        // candidate metadata, never from a second read or a guessed filename.
        constexpr auto config="ut_gui_config.json";
        const auto proposed=QJsonDocument::fromJson(QByteArray::fromStdString(preview.changes.at(config).value())).object();
        const auto source=QJsonDocument::fromJson(QByteArray::fromStdString(review.reviewed_original(config).value_or("")));
        data.sourceVersion=source.object().value("sync_version").toInt();
        const auto ownership=proposed.value("ownership").toObject();
        QHash<QString,QString> originalPaths;
        for (auto entry:proposed.value("group_conversion_source").toArray()) {
            const auto record=entry.toObject();
            originalPaths.insert(record.value("caseId").toString(),record.value("path").toString());
        }
        for (const auto& group:preview.graph.instructions) {
            if (group.model_file.empty()) continue;
            ++data.definitions;
            const auto instruction=QString::fromStdString(group.name);
            const auto path=QString::fromStdString(group.model_file);
            const auto model=ownership.value(QString::fromStdString(group.id)).toObject().value("rmClass").toString();
            for (const auto& tc:preview.graph.cases) {
                if (tc.instruction_id!=group.id) continue;
                const auto oldPath=originalPaths.value(QString::fromStdString(tc.id));
                data.groups.push_back({instruction,oldPath,path,model});
            }
        }
        for (const auto& [name,next]:preview.changes) {
            const auto before=review.reviewed_original(name);
            auto& line=data.files.emplaceBack(ReviewFile{QString::fromStdString(name),
                !before ? "拟新增" : !next ? "副本排除" : "拟修改",{}});
            constexpr size_t displayLimit=256*1024;
            if ((before && before->size()>displayLimit) || (next && next->size()>displayLimit)) {
                line.diff="文件较大，只显示变更摘要。未写入或导出任何文件。";
                continue;
            }
            std::ostringstream text;
            unified_diff(text,before.value_or(""),next.value_or(""),before ? "old/"+name : "/dev/null",
                         next ? "trial/"+name : "/dev/null");
            line.diff=QString::fromStdString(text.str());
        }
    } catch (const std::exception& e) {
        data.files.clear();
        data.groups.clear();
        data.digest.clear();
        data.conflicts<<QString::fromUtf8(e.what());
    }
    return data;
}

QString localized(const QString& reason) {
    if (reason=="No recognized generated testcase to group") return "当前工程没有可验证的已生成业务用例。";
    if (reason=="Commit or discard the v4 draft before grouping") return "工程有未回写的旧版草稿。";
    if (reason.contains("legacy RM definitions differ")) return "旧模型的算法不同，不能自动选择共用模型。";
    if (reason.contains("not byte-identical")) return "磁盘源文件与已知生成结果不同，需要人工核对。";
    if (reason.contains("not a single generated case")) return "不是绑定到已识别指令的单个托管用例。";
    if (reason.contains("refers to legacy testcase/model")) return "仍引用旧用例或模型，需要先人工核对引用。";
    return reason;
}

void checkLine(QVBoxLayout* layout,const QString& title,const QString& state,const char* role) {
    if (layout->count()>0) {
        auto line=new QFrame;
        line->setFixedHeight(1);
        line->setObjectName("reviewRule");
        layout->addWidget(line);
    }
    auto entry=new QHBoxLayout;
    entry->addWidget(reviewui::label(title,"context",true),1);
    entry->addWidget(reviewui::label(state,role));
    layout->addLayout(entry);
}
} // namespace

void showGroupingReview(QWidget* owner,const QString& root) {
    using namespace reviewui;
    if (root.isEmpty()) return;
    for (auto pane:owner->findChildren<QDialog*>("groupingReview",Qt::FindDirectChildrenOnly))
        if (pane->property("reviewRoot").toString()==root && pane->isVisible()) {
            pane->raise();
            pane->activateWindow();
            return;
        }
    auto pane=new QDialog(owner);
    pane->setObjectName("groupingReview");
    pane->setProperty("reviewSurface",true);
    pane->setProperty("reviewRoot",root);
    pane->setWindowTitle("指令分组预演（只读）");
    pane->setAttribute(Qt::WA_DeleteOnClose);
    const auto dark=isDark(owner);
    appearance(pane,dark);
    sizeForScreen(*pane,1128,698);

    auto body=new QVBoxLayout(pane);
    body->setContentsMargins(24,21,24,20);
    body->setSpacing(15);
    auto head=new QHBoxLayout;
    head->setSpacing(12);
    head->addWidget(label("回写审阅","title"));
    const auto project=QFileInfo(root).fileName();
    auto context=label(project+" / 指令分组 / 只读","context");
    context->setToolTip(QDir::toNativeSeparators(root).toHtmlEscaped());
    head->addWidget(context);
    head->addStretch();
    auto open=new QPushButton("查看文件差异");
    open->setObjectName("groupingReviewToggle");
    open->setEnabled(false);
    head->addWidget(open);
    body->addLayout(head);

    auto status=label("正在读取已落盘的配置和源文件…","notice",true);
    status->setObjectName("groupingReviewStatus");
    body->addWidget(status);
    auto pages=new QStackedWidget;
    pages->setObjectName("reviewStack");
    body->addWidget(pages,1);

    auto main=new QWidget;
    main->setObjectName("reviewPage");
    auto mainBody=new QVBoxLayout(main);
    mainBody->setContentsMargins(0,0,0,0);
    mainBody->setSpacing(15);
    pages->addWidget(main);

    auto overview=card(mainBody);
    auto overviewTitle=new QHBoxLayout;
    overviewTitle->setSpacing(9);
    auto tableTitle=label("按指令分组","heading");
    overviewTitle->addWidget(tableTitle);
    auto chip=label("旧工程 · 仅预览","chip");
    overviewTitle->addWidget(chip);
    overviewTitle->addStretch();
    auto counts=label({},"context");
    overviewTitle->addWidget(counts);
    overview->addLayout(overviewTitle);
    auto groups=table({"所属指令","原 TC 文件","拟生成文件","模型定义"});
    groups->setObjectName("groupReviewGroups");
    groups->setAccessibleName("按指令分组");
    groups->setSelectionMode(QAbstractItemView::NoSelection);
    groups->setFixedHeight(36);
    TableWidths::attach(groups,groups->horizontalHeader())->configure("groupReview/groups",{"instruction","source","path","model"},false);
    overview->addWidget(groups);
    auto issues=table({"需要核对","发现的问题","处理"});
    issues->setObjectName("groupReviewIssues");
    issues->setAccessibleName("需要人工核对的来源");
    issues->setSelectionMode(QAbstractItemView::NoSelection);
    issues->setFixedHeight(36);
    TableWidths::attach(issues,issues->horizontalHeader())->configure("groupReview/issues",{"source","message","handling"},false);
    issues->hide();
    overview->addWidget(issues);
    auto tableHint=label("所有路径均相对于 tb/tests/。分组只在内存分析，不会影响已落盘的文件。","context",true);
    overview->addWidget(tableHint);

    auto validation=card(mainBody,1);
    auto checkTitle=new QHBoxLayout;
    auto title=label("切换前检查","heading");
    checkTitle->addWidget(title);
    checkTitle->addStretch();
    auto showNotes=new QPushButton("审阅摘要");
    showNotes->setCheckable(true);
    checkTitle->addWidget(showNotes);
    validation->addLayout(checkTitle);
    auto checkRows=new QVBoxLayout;
    checkRows->setSpacing(7);
    validation->addLayout(checkRows);
    auto summary=new QPlainTextEdit;
    summary->setObjectName("groupingReviewSummary");
    summary->setProperty("reviewRole","notes");
    summary->setReadOnly(true);
    summary->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    summary->setMinimumHeight(92);
    summary->hide();
    validation->addWidget(summary);
    QObject::connect(showNotes,&QPushButton::toggled,summary,&QWidget::setVisible);
    validation->addStretch();

    auto diffPage=new QWidget;
    diffPage->setObjectName("reviewPage");
    auto diffBody=new QVBoxLayout(diffPage);
    diffBody->setContentsMargins(0,0,0,0);
    diffBody->setSpacing(15);
    pages->addWidget(diffPage);
    auto fileCard=card(diffBody);
    fileCard->addWidget(label("拟议文件变更","heading"));
    auto files=table({"操作","相对路径"});
    files->setObjectName("groupReviewFiles");
    files->setAccessibleName("拟议文件变更");
    files->setProperty("groupingReviewFiles",true);
    files->setFixedHeight(36);
    TableWidths::attach(files,files->horizontalHeader())->configure("groupReview/files",{"action","path"},false);
    fileCard->addWidget(files);
    auto diffCard=card(diffBody,1);
    auto fileTitle=label({},"heading");
    diffCard->addWidget(fileTitle);
    auto diff=fileDiff(dark,"groupingReviewDiff");
    diff->setMinimumHeight(100);
    diffCard->addWidget(diff,1);
    QObject::connect(open,&QPushButton::clicked,pane,[=]{
        const bool showDiff=pages->currentIndex()==0;
        pages->setCurrentIndex(showDiff?1:0);
        open->setText(showDiff?"←  返回分组预览":"查看文件差异");
    });
    QObject::connect(files,&QTableWidget::currentCellChanged,pane,[=](int i,int,int,int){
        const auto item=i>=0?files->item(i,1):nullptr;
        fileTitle->setText(item?item->text():QString{});
        showFileDiff(diff,item?item->data(Qt::UserRole).toString():QString{});
    });

    auto buttons=new QDialogButtonBox(QDialogButtonBox::Close,pane);
    buttons->button(QDialogButtonBox::Close)->setText("关闭预览");
    QObject::connect(buttons,&QDialogButtonBox::rejected,pane,&QDialog::close);
    auto footer=new QHBoxLayout;
    footer->addWidget(label("仅查看当前快照 · 不写入原工程，不创建副本","context",true),1);
    footer->addWidget(buttons);
    body->addLayout(footer);

    auto watcher=new QFutureWatcher<ReviewData>(pane);
    QObject::connect(watcher,&QFutureWatcherBase::finished,pane,[=]{
        const auto result=watcher->result();
        QStringList notes{"当前工程： "+QDir::toNativeSeparators(root)};
        if (!result.revision.isEmpty()) notes<<"源快照 SHA-256： "+result.revision;
        if (!result.digest.isEmpty()) notes<<"审阅摘要 SHA-256： "+result.digest;
        if (!result.conflicts.isEmpty()) {
            status->setProperty("reviewRole","danger");
            status->style()->unpolish(status);
            status->style()->polish(status);
            status->setText(QString("×   预演被阻断 · %1 项需要处理，原文件没有变化。").arg(result.conflicts.size()));
            context->setText(project+" / 旧工程 / 分组受阻");
            tableTitle->setText("需要人工核对的来源");
            chip->setText("只读");
            groups->hide();
            issues->show();
            for (const auto& reason:result.conflicts) {
                const auto split=reason.indexOf(": ");
                const auto paths=result.conflictSources.value(reason);
                if (paths.isEmpty()) row(issues,{split<0?QString("工程"):reason.left(split),localized(reason),"保留原文件"});
                else for (const auto& path:paths)
                    row(issues,{path,localized(reason),"等待人工核对"},{0});
                notes<<"• "+reason;
            }
            tableHint->setText("以下只能核对检测信息；在没有可证明的共同模型前，不提供自动生成的差异副本。");
            checkLine(checkRows,"源文件和用例归属","人工核对","chip");
            summary->show();
            showNotes->setChecked(true);
        } else {
            status->setText(QString("△   检测到按用例生成的旧文件。%1 个用例 · %2 个分组 · %3 项拟议变更，未写入。")
                .arg(result.cases).arg(result.definitions).arg(result.files.size()));
            context->setText(project+(result.sourceVersion>0?
                QString(" / 旧工程 / sync_version %1").arg(result.sourceVersion):" / 旧工程 / 兼容模式"));
            counts->setText(QString("%1 个业务用例    /    %2 份 RM").arg(result.cases).arg(result.definitions));
            QString prior;
            for (const auto& g:result.groups) {
                // Fold the repeated label only if the previous row is in
                // this exact shared file. The full class is always in metadata.
                row(groups,{g.instruction,QFileInfo(g.original).fileName(),QFileInfo(g.candidate).fileName(),
                            g.candidate==prior?QString("共用上一项"):g.model},{1,2,3});
                prior=g.candidate;
            }
            checkLine(checkRows,"旧模型定义、签名和托管源文件一致性","✓  已核对","success");
            checkLine(checkRows,"工程自改文件与名称冲突","✓  校验通过","success");
            open->setEnabled(!result.files.isEmpty());
            for (const auto& f:result.files) {
                row(files,{f.operation,f.name},{1});
                files->item(files->rowCount()-1,1)->setData(Qt::UserRole,f.diff);
            }
            if (!result.files.isEmpty()) files->setCurrentCell(0,0);
        }
        checkLine(checkRows,"分组文件的 UVS 编译、注册与 UVD 打开","尚未验证","chip");
        notes<<"这是读取时刻的快照。更改后请关闭并重新预演。";
        summary->setPlainText(notes.join('\n'));
        pane->setProperty("reviewReady",true);
        watcher->deleteLater();
    });
    pane->show();
    watcher->setFuture(QtConcurrent::run([root]{return readReview(root);}));
}
}
