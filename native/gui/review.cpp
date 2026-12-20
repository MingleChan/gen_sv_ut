#include "gui/review.hpp"
#include "gui/studio.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <QtWidgets>
#include <sstream>

namespace svut::desktop {
QList<DiffLine> diffLineNumbers(QStringView text) {
    static const QRegularExpression hunk(R"(^@@ -(\d+)(?:,\d+)? \+(\d+)(?:,\d+)? @@)");
    QList<DiffLine> result;
    int oldLine=0,newLine=0;
    for (auto line:QStringTokenizer{text,u'\n'}) {
        DiffLine numbers;
        if (line.startsWith(u"@@ ")) {
            const auto match=hunk.match(line.toString());
            oldLine=match.capturedView(1).toInt();
            newLine=match.capturedView(2).toInt();
        } else if (line.isEmpty()) {
            oldLine=newLine=0; // Separator between files in the combined view.
        } else if ((oldLine || newLine) && line.sliced(1)!=u"\\ 文件末尾无换行") {
            const auto prefix=line.front();
            if (prefix==' ' || prefix=='-') numbers.oldLine=oldLine++;
            if (prefix==' ' || prefix=='+') numbers.newLine=newLine++;
        }
        result.append(numbers);
    }
    return result;
}

namespace {
FileImage digest(const FileImage& image) {
    return image ? FileImage{sha256(*image)} : std::nullopt;
}

// Include unmodified sources and set membership. An absent file and a file
// containing zero bytes have different fingerprints.
Images fingerprints(ProjectTree& tree) {
    Images hashes;
    for (const auto& path:tree.track_sources()) hashes[path]=digest(tree.bytes(path));
    for (const auto& key:{state_file,"ut_gui_config.json"}) hashes[key]=digest(tree.bytes(key));
    return hashes;
}

class DiffView final : public QPlainTextEdit {
    QWidget* gutter=new QWidget(this);
    QList<DiffLine> lines;
    int column=0;
    void placeGutter() {
        const auto area=viewport()->geometry();
        gutter->setGeometry(area.x()-2*column,area.y(),2*column,area.height());
    }
    bool eventFilter(QObject* obj,QEvent* event) override {
        if (obj!=gutter || event->type()!=QEvent::Paint)
            return QPlainTextEdit::eventFilter(obj,event);
        QPainter p(gutter);
        p.fillRect(gutter->rect(),QColor("#101827"));
        p.setPen(QColor("#34425a"));
        for (int x:{column-1,2*column-1}) p.drawLine(x,0,x,gutter->height());
        p.setFont(font());
        const auto offset=contentOffset();
        for (auto b=firstVisibleBlock();b.isValid();b=b.next()) {
            const auto top=blockBoundingGeometry(b).translated(offset).top();
            if (top>=gutter->height()) break;
            const auto [oldLine,newLine]=lines.value(b.blockNumber());
            const bool heading=!oldLine && !newLine && b.text().startsWith("@@ ");
            if (!heading && !oldLine && !newLine) continue;
            const auto baseline=qRound(top+fontMetrics().ascent());
            auto draw=[&](int right,const QString& text) {
                p.drawText(right-8-fontMetrics().horizontalAdvance(text),baseline,text);
            };
            p.setPen(QColor(heading?"#bfb4ff":oldLine && newLine?"#acbdd5":oldLine?"#ffb1b8":"#8cf3c8"));
            if (heading || oldLine) draw(column,heading?QString("旧"):QString::number(oldLine));
            if (heading || newLine) draw(2*column,heading?QString("新"):QString::number(newLine));
        }
        return true;
    }
    void highlight() {
        QList<QTextEdit::ExtraSelection> highlights;
        const auto offset=contentOffset();
        for (auto b=firstVisibleBlock();b.isValid();b=b.next()) {
            if (blockBoundingGeometry(b).translated(offset).top()>viewport()->height()) break;
            const auto text=b.text();
            QColor fg,bg;
            if (text.startsWith("@@") || text.startsWith("--- old/") || text.startsWith("+++ new/") ||
                text=="--- /dev/null" || text=="+++ /dev/null") {
                fg="#bfb4ff"; bg="#242d46";
            } else if (text.startsWith('+')) {
                fg="#8cf3c8"; bg="#143b39";
            } else if (text.startsWith('-')) {
                fg="#ffb1b8"; bg="#482937";
            } else continue;
            QTextEdit::ExtraSelection s;
            s.cursor=QTextCursor(b);
            s.format.setProperty(QTextFormat::FullWidthSelection,true);
            s.format.setForeground(fg);
            s.format.setBackground(bg);
            highlights.append(s);
        }
        setExtraSelections(highlights);
    }
    void resizeEvent(QResizeEvent* e) override {
        QPlainTextEdit::resizeEvent(e);
        placeGutter();
        highlight();
    }
public:
    DiffView() {
        setObjectName("diff");
        setAccessibleName("文件差异");
        setReadOnly(true);
        setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        setLineWrapMode(NoWrap);
        gutter->setObjectName("diffNumbers");
        gutter->setAccessibleName("旧行号和新行号");
        gutter->installEventFilter(this);
        connect(this,&QPlainTextEdit::updateRequest,gutter,[this]{gutter->update();});
        connect(verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{highlight();});
    }
    void showText(const QString& text) {
        lines=diffLineNumbers(text);
        int largest=0;
        for (const auto& n:std::as_const(lines)) largest=qMax(largest,qMax(n.oldLine,n.newLine));
        column=qMax(fontMetrics().horizontalAdvance("000"),fontMetrics().horizontalAdvance(QString::number(largest)))+16;
        setViewportMargins(2*column,0,0,0);
        setPlainText(text);
        placeGutter();
        gutter->update();
        highlight();
    }
};
}

void Pending::prepare(const EditRequest& request) {
    const auto edit=plan_edit(tree,request);
    data=QJsonDocument::fromJson(QByteArray::fromStdString(edit.document)).object();
    if (data.isEmpty()) throw std::runtime_error("Invalid workbench document");
    if (request.accept_disk) kind=Resolve;
    for (const auto& w:edit.warnings) warnings<<QString::fromStdString(w);
    if (kind==Resolve) {
        const auto before=QJsonDocument::fromJson(QByteArray::fromStdString(
            tree.bytes("ut_gui_config.json").value_or(""))).object().value("gui").toObject();
        const auto after=data.value("gui").toObject();
        QJsonObject local, disk;
        for (const auto& warning:warnings) {
            if (!warning.startsWith("Accepted disk changes to ")) continue;
            const auto key=warning.section(' ',-1);
            local.insert(key,before.value(key));
            disk.insert(key,after.value(key));
        }
        if (disk.isEmpty()) throw std::runtime_error("磁盘状态已改变，请重新加载。");
        std::ostringstream out;
        unified_diff(out,QJsonDocument(local).toJson().toStdString(),QJsonDocument(disk).toJson().toStdString(),
                     "old/草稿","new/磁盘");
        conflicts=QString::fromStdString(out.str());
    }
    for (const auto& s:edit.shared) shared<<QString::fromStdString(s);
    describe();
}

void Pending::restore(const Recovery& previous) {
    kind=Restore;
    shared=previous.shared;
    if (fingerprints(tree)!=previous.expected)
        throw std::runtime_error("Stale backup: 工程已变化，无法安全恢复。");
    ProjectTree saved(previous.backup);
    if (!saved.exists()) throw std::runtime_error("找不到备份目录");
    for (const auto& [key,hash]:previous.originals) {
        const auto& original=saved.bytes(key);
        if (digest(original)!=hash) throw std::runtime_error("备份文件有变化："+key);
        tree.set(key,original);
    }
    tree.verify();
    describe();
}

void Pending::describe() {
    if (tree.changes().empty()) return;
    undo=std::make_shared<Recovery>();
    undo->shared=shared;
    undo->expected=fingerprints(tree);
    for (const auto& [key,next]:tree.changes()) {
        const auto& old=tree.bytes(key);
        undo->originals[key]=digest(old);
        if (!next && key!="ut_gui_config.json") undo->expected.erase(key);
        else undo->expected[key]=digest(next);
        FileDiff item;
        item.name=QString::fromStdString(key);
        item.kind=!old?"新增":!next?"删除":"修改";
        std::ostringstream out;
        // Separate newline conversions from code edits. Always terminate the
        // lines sent to the renderer so adjacent +/- records cannot run together.
        auto lines=[](const FileImage& image) {
            auto text=QString::fromStdString(image.value_or(""));
            text.replace("\r\n","\n").replace('\r','\n');
            if (!text.isEmpty() && !text.endsWith('\n')) text+="\n\\ 文件末尾无换行\n";
            return text.toStdString();
        };
        const auto ends=[](const FileImage& image){
            return image && image->find("\r\n")!=std::string::npos?"CRLF":"LF";
        };
        if (old && next && std::string_view(ends(old))!=ends(next))
            out<<"行尾格式    "<<ends(old)<<" → "<<ends(next)<<"\n";
        unified_diff(out,lines(old),lines(next),old?"old/"+key:"/dev/null",next?"new/"+key:"/dev/null");
        item.text=QString::fromStdString(out.str());
        const auto hunk=item.text.indexOf("\n@@");
        if (hunk>=0) {
            auto edits=QStringView(item.text).mid(hunk);
            item.added=edits.count(u"\n+");
            item.removed=edits.count(u"\n-");
        }
        files<<item;
    }
}

bool Pending::review(QWidget* owner) const {
    QDialog dialog(owner);
    dialog.setObjectName("activity");
    const bool restoring=kind==Restore, conflict=kind==Resolve;
    dialog.setWindowTitle(restoring?"恢复上次写入":conflict?"草稿与磁盘冲突":"回写预览");
    sizeForScreen(dialog,1060,704);
    auto body=new QVBoxLayout(&dialog);
    body->setContentsMargins(20,16,20,16);
    body->setSpacing(12);
    auto head=new QHBoxLayout;
    head->setSpacing(12);
    auto title=new QLabel(dialog.windowTitle());
    title->setObjectName("heading");
    head->addWidget(title);
    int sv=0,config=0,created=0,removed=0;
    for (const auto& f:files) {
        if (f.name.endsWith(".sv",Qt::CaseInsensitive) || f.name.endsWith(".svh",Qt::CaseInsensitive)) ++sv;
        else if (f.name.endsWith(".json",Qt::CaseInsensitive)) ++config;
        if (f.kind=="新增") ++created;
        else if (f.kind=="删除") ++removed;
    }
    QString scope=QString("%1 SV + %2 配置").arg(sv).arg(config);
    if (const auto other=files.size()-sv-config;other) scope+=QString(" + %1 其他").arg(other);
    auto tag=new QLabel(scope);
    tag->setObjectName("count");
    head->addWidget(tag);
    auto path=new QLabel(QString::fromStdString(sv::utf8(tree.root())));
    path->setObjectName("path");
    path->setTextFormat(Qt::PlainText);
    path->setToolTip(path->text().toHtmlEscaped());
    path->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
    path->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    head->addWidget(path,1);
    body->addLayout(head);
    auto hint=new QLabel(restoring?"将恢复原文件并移除上次新增的文件。当前版本也会备份。":
        conflict?"以下草稿字段与磁盘冲突。确认后按磁盘内容更新配置，原草稿将备份。":
        files.empty()?"当前工程已是最新版本。":"选中文件查看差异。确认后将一次写入全部变更，并备份原文件。");
    hint->setObjectName(restoring || conflict?"pending":"summary");
    hint->setWordWrap(true);
    body->addWidget(hint);
    auto split=new QSplitter;
    auto index=new QListWidget;
    index->setObjectName("changedFiles");
    index->setAccessibleName("变更文件");
    index->setTextElideMode(Qt::ElideLeft);
    index->setMinimumWidth(145);
    auto viewer=new QWidget;
    auto layout=new QVBoxLayout(viewer);
    layout->setContentsMargins(12,0,0,0);
    layout->setSpacing(8);
    auto line=new QHBoxLayout;
    auto name=new QLabel;
    name->setTextFormat(Qt::PlainText);
    name->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    name->setObjectName("module");
    line->addWidget(name,1);
    auto plus=new QLabel, minus=new QLabel;
    plus->setObjectName("positive");
    minus->setObjectName("validation");
    line->addWidget(plus);
    line->addSpacing(8);
    line->addWidget(minus);
    layout->addLayout(line);
    auto diff=new DiffView;
    layout->addWidget(diff);
    split->addWidget(index);
    split->addWidget(viewer);
    split->setChildrenCollapsible(false);
    split->setSizes({240,770});
    body->addWidget(split,1);
    int adds=0, removes=0;
    qsizetype bytes=0;
    index->addItem(conflict?"冲突字段":"全部变更");
    for (const auto& f:files) {
        auto row=new QListWidgetItem(f.kind+"    "+QFileInfo(f.name).fileName(),index);
        row->setToolTip(f.name.toHtmlEscaped());
        adds+=f.added;
        removes+=f.removed;
        bytes+=f.text.size();
    }
    QObject::connect(index,&QListWidget::currentRowChanged,&dialog,[&](int i){
        const auto f=i>0?&files.at(i-1):nullptr;
        name->setText(f?f->name:conflict?"草稿与磁盘    /    冲突字段":"全部变更");
        name->setToolTip(name->text().toHtmlEscaped());
        plus->setText(QString("+ %1").arg(f?f->added:adds));
        minus->setText(QString("− %1").arg(f?f->removed:removes));
        QString text;
        if (f) text=f->text;
        else if (conflict) {
            text=conflicts;
            plus->setText("＋ 磁盘");
            minus->setText("− 草稿");
        } else for (const auto& item:files) text+=item.text+"\n";
        diff->showText(text);
    });
    index->setCurrentRow(!conflict && bytes>150000 ? 1 : 0);
    if (!shared.empty()) {
        auto impact=new QPlainTextEdit;
        impact->setObjectName("impact");
        impact->setReadOnly(true);
        impact->setPlainText("共享 RM  关联用例\n"+shared.join("\n"));
        impact->setMaximumHeight(74);
        body->addWidget(impact);
    }
    auto footer=new QHBoxLayout;
    footer->setSpacing(8);
    auto confirm=new QCheckBox(conflict?"确认用磁盘版本解决冲突":restoring?"确认恢复以上文件":"确认修改共享 RM 及以上关联用例");
    confirm->setObjectName("confirmImpact");
    const bool required=conflict || restoring || !shared.empty();
    confirm->setVisible(required);
    if (restoring && !shared.empty()) confirm->setText("确认恢复共享 RM 及以上关联用例");
    footer->addWidget(confirm);
    footer->addStretch();
    if (!files.empty()) {
        auto changes=QString("新增 %1   ·   修改 %2").arg(created).arg(files.size()-created-removed);
        if (removed) changes+=QString("   ·   删除 %1").arg(removed);
        auto summary=new QLabel(changes);
        summary->setObjectName("summary");
        footer->addWidget(summary);
        footer->addSpacing(8);
    }
    auto cancel=new QPushButton(files.empty()?"关闭":"取消");
    cancel->setObjectName("reviewCancel");
    auto apply=new QPushButton(restoring?"恢复备份":conflict?"更新配置":"确认回写");
    if (!files.empty()) apply->setText(apply->text()+QString("（%1 个文件）").arg(files.size()));
    apply->setObjectName("apply");
    apply->setEnabled(!required && !files.empty());
    apply->setAutoDefault(false);
    cancel->setDefault(true);
    footer->addWidget(cancel);
    footer->addWidget(apply);
    body->addLayout(footer);
    QObject::connect(confirm,&QCheckBox::toggled,apply,&QPushButton::setEnabled);
    QObject::connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    QObject::connect(apply,&QPushButton::clicked,&dialog,&QDialog::accept);
    return dialog.exec()==QDialog::Accepted && (!required || confirm->isChecked()) && !files.empty();
}
} // namespace svut::desktop
