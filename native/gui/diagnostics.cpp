#include "gui/diagnostics.hpp"
#include "gui/studio.hpp"

namespace svut::desktop {
namespace {
constexpr int tailLimit=512*1024, lineLimit=8192, rowLimit=2000;
QPlainTextEdit* terminal(const QString& id) {
    auto text=new QPlainTextEdit;
    text->setObjectName(id);
    text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    text->setReadOnly(true);
    return text;
}
void locate(QPlainTextEdit* text,int line) {
    const auto block=text->document()->findBlockByNumber(line-1);
    if (!block.isValid()) return;
    QTextEdit::ExtraSelection s;
    s.cursor=QTextCursor(block);
    s.format.setProperty(QTextFormat::FullWidthSelection,true);
    s.format.setBackground(QColor("#473b28"));
    s.format.setForeground(QColor("#ffdb93"));
    text->setExtraSelections({s});
    text->setTextCursor(s.cursor);
    text->centerCursor();
}
// A line number in a diagnostic is only a hint. Recheck the current file
// when opening the viewer, even if the action was enabled earlier.
QString readSource(const QString& root,const Issue* issue,QString& path) {
    if (!issue || issue->mismatch || issue->cells[1].isEmpty()) return {};
    const int line=issue->cells[2].toInt();
    if (line<=0) return {};
    const QFileInfo info(QDir(root+"/sim"),QDir::fromNativeSeparators(issue->cells[1]));
    path=info.canonicalFilePath();
    QFile input(path);
    constexpr int limit=8*1024*1024;
    if (!info.isFile() || (!path.startsWith(root+"/tb/") && !path.startsWith(root+"/rtl/")) ||
        info.size()>limit || !input.open(QIODevice::ReadOnly)) return {};
    const auto bytes=input.read(limit+1);
    if (bytes.size()>limit || input.error()!=QFile::NoError) return {};
    auto text=QString::fromUtf8(bytes).replace("\r\n","\n").replace('\r','\n');
    if (line>text.count('\n')+!text.endsWith('\n')) return {};
    return text;
}
class Verdict final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void initStyleOption(QStyleOptionViewItem* opt,const QModelIndex& idx) const override {
        QStyledItemDelegate::initStyleOption(opt,idx);
        if (opt->text.isEmpty()) return;
        const bool dark=opt->palette.color(QPalette::Base).lightness()<128;
        const bool pass=opt->text=="PASS";
        const QColor ink(pass?(dark?"#68d8b8":"#087459"):(dark?"#ff999f":"#b32642"));
        opt->palette.setColor(QPalette::Text,ink);
        if (idx.column()==2) {
            opt->text.prepend(pass?"✓  ":"×  ");
            opt->palette.setColor(QPalette::HighlightedText,ink);
        }
    }
};
QTreeWidget* grid(const QString& id,const QStringList& columns,const QList<int>& widths) {
    auto tree=new QTreeWidget;
    tree->setObjectName(id);
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setHeaderLabels(columns);
    tree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    for (int i=0;i<widths.size();++i) tree->setColumnWidth(i,widths[i]);
    tree->setMinimumHeight(76);
    tree->setMaximumHeight(158);
    return tree;
}
}

void RunRecord::parse(const QString& line,int number) {
    static const QRegularExpression tasks(R"(\bTASKS=(\d+))"),
        result(R"(^\s*([A-Za-z_][A-Za-z0-9_]*)\s+SEED=(\d+)\s*:\s*(PASS|FAIL|ERROR|TIMEOUT|UNCHECKED)\s*$)"),
        header(R"(\[SCB MISMATCH\]\[ch=([^\]]*)\] RM txn_id=(\d+))"),
        diff(R"(\[DIFF\]\s+([^|]+)\|\s*EXP:\s*([^|]*)\|\s*ACT:\s*(.*))"),
        error(R"(\b(error|fatal|warning|timeout|fail|unchecked)\b)",QRegularExpression::CaseInsensitiveOption),
        location(R"rx(([^\s"(),]+?\.(?:svh?|vh?))\s*["]?\s*[:(,]\s*(\d+))rx",QRegularExpression::CaseInsensitiveOption);
    if (line.isEmpty()) return;
    auto& reg=regression;
    if (replayDir.isEmpty() && line.contains("TASKS=") && line.contains("回归开始")) reg.total=tasks.match(line).captured(1).toInt();
    if (line.contains("SEED=")) {
        auto m=result.match(line);
        if (m.hasMatch()) {
            const bool pass=m.captured(3)=="PASS";
            if (!pass) failed=true;
            if (!replayDir.isEmpty()) return;
            ++reg.completed;
            if (pass) ++reg.passed;
            else if (reg.requested) {
                const RunPair pair{m.captured(1),m.captured(2)};
                if (!reg.seen.contains(pair)) {
                    reg.seen.insert(pair);
                    reg.retries.append(pair);
                }
            }
            if (reg.outcomes.size()<rowLimit) reg.outcomes.append({m.captured(1),m.captured(2),m.captured(3)});
            else {
                limited=true;
                if (!pass && reg.unpassed()<=rowLimit)
                    reg.laterFailures.append({m.captured(1),m.captured(2),m.captured(3)});
            }
            channel.clear();
            inputs.clear();
            return;
        }
    }
    if (line.contains("SIMULATION FAIL") || line.contains("BYPASS_SCB UNCHECKED") ||
        line.contains("WATCHDOG TIMEOUT") || line.contains("DRAIN TIMEOUT")) failed=true;
    if (line.contains("[SCB MISMATCH]")) {
        auto m=header.match(line);
        channel=m.hasMatch()?m.captured(1)+"  #"+m.captured(2):QString();
        inputs.clear();
        failed=true;
        return;
    }
    const auto snapshot=line.indexOf("Trigger Input Snapshot");
    if (snapshot>=0) {
        inputs=line.mid(snapshot).section(':',1).trimmed();
        return;
    }
    const auto mismatch=line.contains("[DIFF]")?diff.match(line):QRegularExpressionMatch();
    if (mismatch.hasMatch()) failed=true;
    if (issues.size()>=rowLimit) { limited=true; return; }
    if (mismatch.hasMatch()) {
        issues.append({{channel,mismatch.captured(1).trimmed(),mismatch.captured(2).trimmed(),
                        mismatch.captured(3).trimmed(),inputs},line,number,true});
    } else if (!line.contains("回归汇总") && error.match(line).hasMatch()) {
        auto m=location.match(line);
        issues.append({{"诊断",m.captured(1),m.captured(2),{},line.trimmed()},line,number});
    }
}

Diagnostics::Diagnostics(const QString& dir,RunRecord& last):root(dir),record(last) {
    auto layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(8);
    auto bar=new QHBoxLayout;
    summary=new QLabel;
    summary->setObjectName("module");
    summary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bar->addWidget(summary,1);
    failures=new QCheckBox("仅未通过");
    failures->setObjectName("failures");
    bar->addWidget(failures);
    auto history=new QPushButton("运行记录");
    history->setObjectName("runHistory");
    bar->addWidget(history);
    connect(history,&QPushButton::clicked,this,[this]{
        QDialog dialog(this);
        dialog.setWindowTitle("本工程运行记录");
        sizeForScreen(dialog,860,530);
        auto layout=new QVBoxLayout(&dialog);
        layout->addWidget(new QLabel("当前窗口最近 8 次执行的命令及终端摘录。完整仿真日志可在日志目录中查看。"));
        auto records=new QComboBox;
        auto text=terminal("evidence");
        const auto entries=record.history;
        for (const auto& entry:entries) records->addItem(entry.section('\n',0,0));
        records->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        layout->addWidget(records);
        layout->addWidget(text);
        text->setPlaceholderText("还没有结束的运行任务");
        if (!entries.empty()) text->setPlainText(entries.first());
        connect(records,&QComboBox::currentIndexChanged,&dialog,[&](int i){
            text->setPlainText(entries.value(i));
        });
        dialog.exec();
    });
    auto copy=new QPushButton("复制命令");
    copy->setObjectName("copyCommand");
    bar->addWidget(copy);
    layout->addLayout(bar);
    results=grid("results",{"用例","种子","结果","磁盘日志"},{160,90,100});
    results->setMinimumHeight(90);
    results->setItemDelegateForColumn(2,new Verdict(results));
    results->setAccessibleName("本次回归结果，选择任务查看磁盘日志");
    layout->addWidget(results,3);
    auto actions=new QHBoxLayout;
    replayNote=new QLabel("调试日志与波形单独保存");
    replayNote->setObjectName("summary");
    replayNote->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    replayLog=new QPushButton("查看调试日志");
    replayLog->setObjectName("replayLog");
    replayLog->setAutoDefault(false);
    replayLog->setCheckable(true);
    actions->addWidget(replayLog);
    actions->addWidget(replayNote,1);
    connect(replayLog,&QPushButton::clicked,this,&Diagnostics::selectLog);
    debugSelected=new QPushButton("调试选中项");
    debugSelected->setObjectName("debugSelected");
    debugSelected->setToolTip("按原种子和事务数运行选中项 · make all MODE=debug");
    retryFailed=new QPushButton("重跑未通过项");
    retryFailed->setObjectName("retryFailed");
    retryFailed->setToolTip("依次调试非 PASS 的用例与种子组合，自动去重并跳过失效用例");
    for (auto button:{debugSelected,retryFailed}) {
        button->setAutoDefault(false);
        actions->addWidget(button);
    }
    layout->addLayout(actions);
    auto tools=new QHBoxLayout;
    file=new QLabel("运行输出");
    file->setObjectName("summary");
    file->setTextFormat(Qt::PlainText);
    file->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    tools->addWidget(file,1);
    live=new QPushButton("返回终端");
    live->setObjectName("live");
    tools->addWidget(live);
    onlyDiff=new QCheckBox("仅差异");
    onlyDiff->setObjectName("onlyDiff");
    tools->addWidget(onlyDiff);
    source=new QPushButton("定位源码");
    source->setObjectName("source");
    source->setToolTip("选择含有效文件与行号的诊断，仅支持工程内 tb / rtl 可读源码");
    tools->addWidget(source);
    auto extract=new QPushButton("复制诊断");
    tools->addWidget(extract);
    layout->addLayout(tools);
    issues=grid("diagnostics",{"通道 / 事务","字段 / 文件","期望 / 行","实际","输入 / 消息"},{128,132,96,76});
    issues->setItemDelegateForColumn(3,new Verdict(issues));
    issues->setAccessibleName("诊断和比对差异");
    layout->addWidget(issues,2);
    stack=new QStackedWidget;
    console=terminal("console");
    console->setMaximumBlockCount(5000);
    console->setPlaceholderText("执行后在此查看 make 输出");
    evidence=terminal("evidence");
    stack->addWidget(console);
    stack->addWidget(evidence);
    layout->addWidget(stack,4);
    live->hide();
    source->setEnabled(false);
    connect(copy,&QPushButton::clicked,this,[this]{
        if (!record.command.isEmpty()) QApplication::clipboard()->setText(record.command);
    });
    connect(extract,&QPushButton::clicked,this,[this]{
        if (auto item=selected()) QApplication::clipboard()->setText(item->cells.join("\t")+"\n"+item->raw);
    });
    connect(results,&QTreeWidget::currentItemChanged,this,[this]{updateReplay();selectLog();});
    connect(results,&QTreeWidget::itemSelectionChanged,this,&Diagnostics::updateReplay);
    connect(failures,&QCheckBox::toggled,this,[this](bool checked){
        if (auto row=results->currentItem();checked && row && row->text(2)=="PASS") live->click();
        const auto limit=record.regression.outcomes.size();
        if (!checked && results->indexOfTopLevelItem(results->currentItem())>=limit) live->click();
        for (int i=0;i<results->topLevelItemCount();++i) {
            auto row=results->topLevelItem(i);
            row->setHidden(checked ? row->text(2)=="PASS" : i>=limit);
        }
    });
    connect(live,&QPushButton::clicked,this,[this]{
        results->setCurrentItem(nullptr);
        stack->setCurrentWidget(console);
        file->setText("运行输出");
        file->setToolTip({});
        live->hide();
        issues->clear();
        displayIssues();
    });
    connect(issues,&QTreeWidget::currentItemChanged,this,[this]{
        const auto item=selected();
        QString path;
        source->setEnabled(!readSource(root,item,path).isEmpty());
        if (!item) return;
        if (item->line) locate(evidence,item->line);
        else {
            const auto found=console->document()->find(item->raw,0,QTextDocument::FindCaseSensitively);
            if (!found.isNull()) locate(console,found.blockNumber()+1);
            else { file->setText("终端已滚动，原始摘录见提示"); file->setToolTip(item->raw.toHtmlEscaped()); }
        }
    });
    connect(onlyDiff,&QCheckBox::toggled,this,[this]{issues->clear();displayIssues();});
    connect(source,&QPushButton::clicked,this,&Diagnostics::viewSource);
    timer.setSingleShot(true);
    connect(&timer,&QTimer::timeout,this,&Diagnostics::flush);
    console->setPlainText(record.tail);
    console->moveCursor(QTextCursor::End);
    flush();
}

const Issue* Diagnostics::selected() const {
    auto item=issues->currentItem();
    if (!item) return nullptr;
    const auto& list=stack->currentWidget()==console?record.issues:disk.issues;
    const auto index=issues->indexOfTopLevelItem(item);
    return index>=0 && index<list.size()?&list.at(index):nullptr;
}

void Diagnostics::displayIssues() {
    const auto& list=stack->currentWidget()==console?record.issues:disk.issues;
    for (int i=issues->topLevelItemCount();i<list.size();++i) {
        const auto& issue=list[i];
        auto row=new QTreeWidgetItem(issues,issue.cells);
        for (int col=0;col<issue.cells.size();++col) row->setToolTip(col,issue.cells[col].toHtmlEscaped());
        if (!issue.mismatch) row->setHidden(onlyDiff->isChecked());
    }
    issues->setVisible(!list.empty());
}

bool Diagnostics::hasSelection() const {
    auto row=results->currentItem();
    return row && !row->isHidden() && row->isSelected();
}

void Diagnostics::allowReplay(bool enabled) {
    idle=enabled;
    updateReplay();
}

void Diagnostics::updateReplay() {
    const auto& reg=record.regression;
    const bool visible=reg.requested && !reg.outcomes.isEmpty();
    const bool canCompare=visible && hasSelection() && reg.debugDirs.contains({testcase(),seed()});
    replayLog->setVisible(canCompare);
    replayLog->setEnabled(idle);
    auto row=results->currentItem();
    if (hasSelection() && row->text(2)!="PASS") {
        replayNote->setText(disk.issues.empty() ? "实际失败拍未采集 · 诊断未采集" :
                            "实际失败拍未采集 · 定位源码需选中含有效文件与行号的诊断");
    } else replayNote->setText(canCompare ? "" : "调试日志与波形单独保存");
    replayNote->setVisible(visible);
    debugSelected->setVisible(visible);
    retryFailed->setVisible(visible);
    debugSelected->setEnabled(visible && idle && hasSelection());
    retryFailed->setEnabled(visible && idle && !reg.retries.empty());
}

QString Diagnostics::testcase() const {
    return results->currentItem()?results->currentItem()->text(0):record.testcase;
}
QString Diagnostics::seed() const {
    return results->currentItem()?results->currentItem()->text(1):record.seed;
}

void Diagnostics::rememberSelection() {
    auto& reg=record.regression;
    reg.selectedRow=hasSelection()?results->indexOfTopLevelItem(results->currentItem()):-1;
    reg.selectedIssue=selected()?selected()->raw:QString();
    reg.debugLog=replayLog->isChecked();
}

void Diagnostics::restoreSelection(bool failuresOnly) {
    const auto& reg=record.regression;
    failures->setChecked(failuresOnly || reg.selectedRow>=reg.outcomes.size());
    auto row=results->topLevelItem(reg.selectedRow);
    const bool restore=row && !row->isHidden();
    if (!restore && !failuresOnly) return;
    if (!restore) {
        for (int i=0;i<results->topLevelItemCount();++i) {
            row=results->topLevelItem(i);
            if (!row->isHidden()) break;
        }
    }
    if (!row || row->isHidden()) return;
    results->setCurrentItem(row);
    results->scrollToItem(row);
    if (!restore) return;
    if (reg.debugLog && reg.debugDirs.contains({testcase(),seed()})) selectLog(true);
    for (int i=0;i<disk.issues.size();++i) {
        if (disk.issues[i].raw==reg.selectedIssue) {
            issues->setCurrentItem(issues->topLevelItem(i));
            break;
        }
    }
}

QString Diagnostics::failureContext() const {
    auto row=results->currentItem();
    if (!hasSelection() || row->text(2)=="PASS") return {};
    QStringList parts{row->text(2),testcase(),"SEED="+seed(),"实际失败拍未采集"};
    const auto item=selected();
    const Issue* diff=item && item->mismatch?item:nullptr;
    if (!diff) {
        // A source diagnostic need not belong to any particular transaction.
        for (const auto& issue:disk.issues) {
            if (!issue.mismatch) continue;
            if (diff) {diff=nullptr;break;}
            diff=&issue;
        }
    }
    if (diff) {
        const auto& c=diff->cells;
        if (!c[0].isEmpty()) parts<<"通道 / 事务 "+c[0];
        parts<<c[1]+"  期望 "+c[2]+"  实际 "+c[3];
        if (!c[4].isEmpty()) parts<<c[4];
    }
    if (item && !item->mismatch) parts<<item->raw.trimmed();
    if (disk.issues.empty()) parts<<"诊断未采集";
    return parts.join("   ·   ");
}

void Diagnostics::selectLog(bool debug) {
    replayLog->setChecked(debug);
    replayLog->setText(debug ? "查看原始日志" : "查看调试日志");
    auto row=results->currentItem();
    if (!row) return;
    issues->clear();
    source->setEnabled(false);
    disk={};
    live->show();
    stack->setCurrentWidget(evidence);
    evidence->setExtraSelections({});
    const auto path=debug ? record.regression.debugDirs.value({testcase(),seed()})+"/"+row->text(3) : row->text(3);
    file->setText((debug ? "调试  /  " : "磁盘  /  ")+row->text(3));
    file->setToolTip(path);
    QFile log(root+"/sim/log/"+path);
    const auto info=QFileInfo(log);
    if (!info.isFile() || info.canonicalFilePath()!=QDir(root).absoluteFilePath("sim/log/"+path) ||
        !log.open(QIODevice::ReadOnly)) {
        evidence->setPlainText("未找到可读取的工程日志。请返回终端查看原始输出。");
    } else {
        const bool tail=log.size()>tailLimit;
        if (tail) log.seek(log.size()-tailLimit);
        auto bytes=log.read(tailLimit);
        if (tail) {
            file->setText((debug ? "调试  /  " : "磁盘  /  ")+QString("末尾 512 KiB  /  ")+row->text(3));
            bytes.remove(0,bytes.indexOf('\n')+1);
        }
        auto text=QString::fromUtf8(bytes).replace("\r\n","\n").replace('\r','\n');
        evidence->setPlainText(text);
        int n=0;
        for (const auto& line:QStringTokenizer{text,u'\n'}) disk.parse(line.left(lineLimit).toString(),++n);
    }
    displayIssues();
    updateReplay();
    for (int i=0;i<issues->topLevelItemCount();++i) {
        if (disk.issues[i].mismatch) {issues->setCurrentItem(issues->topLevelItem(i));break;}
    }
}

void Diagnostics::viewSource() {
    const auto issue=selected();
    QString path;
    const auto contents=readSource(root,issue,path);
    if (contents.isEmpty()) {
        source->setEnabled(false);
        file->setText("无法定位，请检查源码文件与行号");
        return;
    }
    const int line=issue->cells[2].toInt();
    QDialog dialog(this);
    sizeForScreen(dialog,850,580);
    dialog.setWindowTitle("定位源码  ·  只读");
    auto layout=new QVBoxLayout(&dialog);
    auto title=new QLabel(QDir(root).relativeFilePath(path)+"    /    第 "+QString::number(line)+" 行");
    title->setTextFormat(Qt::PlainText);
    title->setObjectName("module");
    layout->addWidget(title);
    if (const auto context=failureContext();!context.isEmpty()) {
        auto note=new QLabel;
        note->setTextFormat(Qt::PlainText);
        note->setWordWrap(true);
        note->setTextInteractionFlags(Qt::TextSelectableByMouse);
        note->setText(context);
        layout->addWidget(note);
    }
    auto text=terminal("sourceView");
    text->setPlainText(contents);
    highlightSv(text);
    layout->addWidget(text);
    QTimer::singleShot(0,&dialog,[=]{locate(text,line);});
    dialog.exec();
}

void Diagnostics::begin() {
    timer.stop();
    pending.clear();
    partial.clear();
    clipped=false;
    if (record.replayDir.isEmpty()) results->clear();
    issues->clear();
    onlyDiff->setChecked(false);
    if (record.replayDir.isEmpty()) failures->setChecked(false);
    console->setExtraSelections({});
    console->clear();
    live->click();
    pending="$ "+record.command+"\n";
    flush();
}

void Diagnostics::feed(QString text) {
    if (text.isEmpty()) return;
    pending+=text;
    if (pending.size()>tailLimit) {
        pending=pending.right(tailLimit);
        clipped=record.limited=true;
    }
    // Parse before truncating the display, including records split between reads.
    qsizetype pos=0;
    while (pos<text.size()) {
        const auto end=text.indexOf('\n',pos);
        auto part=QStringView(text).mid(pos,end<0?-1:end-pos);
        if (part.size()+partial.size()>lineLimit) record.limited=true;
        partial+=part.left(lineLimit-partial.size());
        if (end<0) break;
        record.parse(partial);
        partial.clear();
        pos=end+1;
    }
    if (!timer.isActive()) timer.start(48);
}

void Diagnostics::flush() {
    if (!pending.isEmpty()) {
        const auto scroll=console->verticalScrollBar();
        const bool follow=scroll->value()==scroll->maximum();
        const int former=scroll->value();
        // Discard blocks which Qt would immediately evict before laying them
        // out. The parser has already seen the entire stream.
        if (pending.count('\n')>=console->maximumBlockCount()) {
            qsizetype at=pending.size();
            for (int i=0;i<console->maximumBlockCount();++i)
                at=pending.lastIndexOf('\n',at-1);
            pending.remove(0,at+1);
            console->clear();
            record.limited=true;
        }
        QTextCursor cursor(console->document());
        cursor.movePosition(QTextCursor::End);
        if (clipped) {
            cursor.insertText("\n… 输出过快，仅显示末尾 …\n");
            clipped=false;
        }
        cursor.insertText(pending);
        pending.clear();
        if (console->document()->characterCount()>2*tailLimit) {
            console->setPlainText(console->toPlainText().right(tailLimit));
            record.limited=true;
        }
        scroll->setValue(follow?scroll->maximum():former);
    }
    const auto& reg=record.regression;
    const bool regression=reg.completed || reg.total;
    QString text=regression?QString("回归    %1 / %2     通过 %3     未通过 %4")
        .arg(reg.completed).arg(reg.total?QString::number(reg.total):"—")
        .arg(reg.passed).arg(reg.unpassed()):"运行日志";
    if (!record.replayDir.isEmpty()) text.prepend("原");
    if (record.limited || reg.completed>rowLimit) text+="    ·    部分显示";
    summary->setText(text);
    summary->setToolTip(text);
    failures->setVisible(regression);
    const auto limit=reg.outcomes.size();
    for (int i=results->topLevelItemCount();i<limit+reg.laterFailures.size();++i) {
        const auto& cells=i<limit?reg.outcomes.at(i):reg.laterFailures.at(i-limit);
        auto row=new QTreeWidgetItem(results,cells);
        row->setText(3,"sim_"+cells[0]+"_"+cells[1]+".log");
        row->setHidden(failures->isChecked() ? cells[2]=="PASS" : i>=limit);
    }
    results->setVisible(!reg.outcomes.empty());
    updateReplay();
    if (stack->currentWidget()==console) displayIssues();
}

void Diagnostics::finish() {
    timer.stop();
    if (!partial.isEmpty()) record.parse(partial);
    flush();
    record.tail=console->toPlainText().right(tailLimit);
}
} // namespace svut::desktop
