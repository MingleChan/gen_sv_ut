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
class Verdict final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void initStyleOption(QStyleOptionViewItem* opt,const QModelIndex& idx) const override {
        QStyledItemDelegate::initStyleOption(opt,idx);
        if (opt->text.isEmpty()) return;
        const bool dark=opt->palette.color(QPalette::Base).lightness()<128;
        const bool pass=opt->text=="PASS";
        opt->palette.setColor(QPalette::Text,QColor(pass?(dark?"#68d8b8":"#087459"):(dark?"#ff999f":"#b32642")));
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
    if (line.contains("TASKS=") && line.contains("回归开始")) total=tasks.match(line).captured(1).toInt();
    if (line.contains("SEED=")) {
        auto m=result.match(line);
        if (m.hasMatch()) {
            ++completed;
            if (m.captured(3)=="PASS") ++passed;
            else failed=true;
            if (outcomes.size()<rowLimit) outcomes.append({m.captured(1),m.captured(2),m.captured(3)});
            else limited=true;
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
    results->setItemDelegateForColumn(2,new Verdict(results));
    results->setAccessibleName("本次回归结果，选择任务查看磁盘日志");
    layout->addWidget(results,3);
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
    connect(results,&QTreeWidget::currentItemChanged,this,[this]{selectLog();});
    connect(failures,&QCheckBox::toggled,this,[this](bool checked){
        if (auto row=results->currentItem();checked && row && row->text(2)=="PASS") live->click();
        for (int i=0;i<results->topLevelItemCount();++i) {
            auto row=results->topLevelItem(i);
            row->setHidden(checked && row->text(2)=="PASS");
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
        source->setEnabled(item && !item->mismatch && item->cells[2].toInt()>0);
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

QString Diagnostics::testcase() const {
    return results->currentItem()?results->currentItem()->text(0):record.testcase;
}
QString Diagnostics::seed() const {
    return results->currentItem()?results->currentItem()->text(1):record.seed;
}

void Diagnostics::selectLog() {
    auto row=results->currentItem();
    if (!row) return;
    issues->clear();
    disk={};
    live->show();
    stack->setCurrentWidget(evidence);
    evidence->setExtraSelections({});
    const auto path=row->text(3);
    file->setText("磁盘  /  "+path);
    file->setToolTip(file->text());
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
            file->setText("末尾 512 KiB  /  "+path);
            bytes.remove(0,bytes.indexOf('\n')+1);
        }
        auto text=QString::fromUtf8(bytes).replace("\r\n","\n").replace('\r','\n');
        evidence->setPlainText(text);
        int n=0;
        for (const auto& line:QStringTokenizer{text,u'\n'}) disk.parse(line.left(lineLimit).toString(),++n);
    }
    displayIssues();
    for (int i=0;i<issues->topLevelItemCount();++i) {
        if (disk.issues[i].mismatch) {issues->setCurrentItem(issues->topLevelItem(i));break;}
    }
}

void Diagnostics::viewSource() {
    const auto issue=selected();
    if (!issue || issue->mismatch) return;
    auto info=QFileInfo(QDir(root+"/sim"),QDir::fromNativeSeparators(issue->cells[1]));
    const auto path=info.canonicalFilePath();
    const int line=issue->cells[2].toInt();
    QFile input(path);
    if (!info.isFile() || (!path.startsWith(root+"/tb/") && !path.startsWith(root+"/rtl/")) ||
        info.size()>8*1024*1024 || !input.open(QIODevice::ReadOnly)) {
        file->setText("仅定位工程内 tb / rtl 的可读源码");
        return;
    }
    QDialog dialog(this);
    sizeForScreen(dialog,850,580);
    dialog.setWindowTitle("定位源码  ·  只读");
    auto layout=new QVBoxLayout(&dialog);
    auto title=new QLabel(QDir(root).relativeFilePath(path)+"    /    第 "+QString::number(line)+" 行");
    title->setTextFormat(Qt::PlainText);
    title->setObjectName("module");
    layout->addWidget(title);
    auto text=terminal("sourceView");
    text->setPlainText(QString::fromUtf8(input.read(8*1024*1024)));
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
    results->clear();
    issues->clear();
    onlyDiff->setChecked(false);
    failures->setChecked(false);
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
    const bool regression=record.completed || record.total;
    QString text=regression?QString("回归    %1 / %2     通过 %3     未通过 %4")
        .arg(record.completed).arg(record.total?QString::number(record.total):"—")
        .arg(record.passed).arg(record.completed-record.passed):"运行日志";
    if (record.limited) text+="    ·    部分显示";
    summary->setText(text);
    summary->setToolTip(text);
    failures->setVisible(regression);
    for (int i=results->topLevelItemCount();i<record.outcomes.size();++i) {
        const auto& cells=record.outcomes.at(i);
        auto row=new QTreeWidgetItem(results,cells);
        row->setText(3,"sim_"+cells[0]+"_"+cells[1]+".log");
        row->setHidden(failures->isChecked() && cells[2]=="PASS");
    }
    results->setVisible(!record.outcomes.empty());
    if (stack->currentWidget()==console) displayIssues();
}

void Diagnostics::finish() {
    timer.stop();
    if (!partial.isEmpty()) record.parse(partial);
    flush();
    record.tail=console->toPlainText().right(tailLimit);
}
} // namespace svut::desktop
