#include "gui/table_widths.hpp"
#include "gui/workspace_split.hpp"
#include "gui/review.hpp"
#include "gui/review_ui.hpp"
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

// Align the actual modal sheet with the workbench on compositors that
// support positioning top-level windows. No styling trick makes it a second
// writer: QDialog::exec, Escape, the owner's busy flag and commit guards stay
// unchanged. Compact workbenches and Wayland retain ordinary window chrome.
class ReviewAnchor final : public QObject {
    QPointer<QWidget> owner, workspace;
    QDialog& dialog;
    QSize minimum;
    QRect bounds() const {
        QRect target(workspace->mapToGlobal(QPoint{}),workspace->size());
        // Cover the workspace and its obsolete inspector, but keep the genuine
        // top bar, rail and footer visible while the modal guard owns focus.
        if (const auto shell=qobject_cast<const QMainWindow*>(owner.data()))
            if (auto central=shell->centralWidget())
                target.setRight(central->mapToGlobal(QPoint(central->width()-1,0)).x());
        // mapToGlobal returns logical screen coordinates, including a negative
        // left-hand screen origin and fractional display scaling.
        if (auto screen=workspace->screen()) target=target.intersected(screen->availableGeometry());
        return target;
    }
    void align() {
        if (!owner || !workspace || !dialog.isVisible()) return;
        const auto target=bounds();
        if (target.size().expandedTo(minimum)!=target.size() || dialog.geometry()==target) return;
        dialog.setGeometry(target);
    }
    bool eventFilter(QObject*,QEvent* event) override {
        switch (event->type()) {
        case QEvent::Move:
        case QEvent::Resize:
        case QEvent::Show:
        case QEvent::WindowStateChange:
            QTimer::singleShot(0,this,[this]{align();});
            break;
        default: break;
        }
        return false;
    }
public:
    ReviewAnchor(QDialog& dlg,QWidget* parent) : owner(parent),dialog(dlg) {
        if (!owner || !owner->isVisible() || QGuiApplication::platformName().startsWith("wayland")) return;
        workspace=owner->findChild<QWidget*>("workspacePane");
        // Earlier workbench builds provided the same well-scoped heading
        // without a workspace name. Its immediate parent is the existing pane.
        if (!workspace) {
            auto heading=owner->findChild<QLabel*>("heading");
            if (heading) workspace=heading->parentWidget();
        }
        if (!workspace || !workspace->isVisible() || !workspace->screen()) return;
        minimum=dialog.minimumSizeHint().expandedTo({700,490});
        const auto target=bounds();
        if (target.size().expandedTo(minimum)!=target.size()) return;
        dialog.setWindowFlag(Qt::FramelessWindowHint,true);
        dialog.setGeometry(target);
        dialog.setProperty("anchoredReview",true);
        dialog.installEventFilter(this);
        owner->installEventFilter(this);
        workspace->installEventFilter(this);
    }
};

class DiffView final : public QPlainTextEdit {
    QWidget* gutter=new QWidget(this);
    QList<DiffLine> lines;
    int column=0;
    bool dark=false;
    void placeGutter() {
        const auto area=viewport()->geometry();
        gutter->setGeometry(area.x()-2*column,area.y(),2*column,area.height());
    }
    bool eventFilter(QObject* obj,QEvent* event) override {
        if (obj!=gutter || event->type()!=QEvent::Paint)
            return QPlainTextEdit::eventFilter(obj,event);
        QPainter p(gutter);
        p.fillRect(gutter->rect(),QColor(dark?"#162439":"#EEF3F9"));
        p.setPen(QColor(dark?"#364A66":"#D0DDED"));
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
            p.setPen(QColor(dark ?
                (heading?"#BFB4FF":oldLine && newLine?"#ACBDD5":oldLine?"#FFB1B8":"#8CF3C8") :
                (heading?"#526B86":oldLine && newLine?"#526B86":oldLine?"#B61835":"#006D58")));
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
            if (text.startsWith("@@") || text.startsWith("--- old/") || (text.startsWith("+++ new/") || text.startsWith("+++ trial/")) ||
                text=="--- /dev/null" || text=="+++ /dev/null") {
                fg=dark?"#BFB4FF":"#526B86"; bg=dark?"#242D46":"#EAF0F8";
            } else if (text.startsWith('+')) {
                fg=dark?"#8CF3C8":"#006D58"; bg=dark?"#143B39":"#E1F4EE";
            } else if (text.startsWith('-')) {
                fg=dark?"#FFB1B8":"#B61835"; bg=dark?"#482937":"#FDE8EB";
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
    explicit DiffView(bool useDark) : dark(useDark) {
        setProperty("reviewRole","code");
        setAccessibleName("文件差异");
        setReadOnly(true);
        setFont(reviewui::mono());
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
        verticalScrollBar()->setValue(0);
        horizontalScrollBar()->setValue(0);
        highlight();
    }
};

}

QPlainTextEdit* reviewui::fileDiff(bool dark,const QString& name) {
    auto view=new DiffView(dark);
    view->setObjectName(name);
    return view;
}

void reviewui::showFileDiff(QPlainTextEdit* view,const QString& text) {
    static_cast<DiffView*>(view)->showText(text);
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
    using namespace reviewui;
    QDialog dialog(owner);
    dialog.setProperty("reviewSurface",true);
    const bool restoring=kind==Restore, conflict=kind==Resolve;
    dialog.setWindowTitle(restoring?"恢复上次写入":conflict?"草稿与磁盘冲突":"回写预览");
    const auto dark=isDark(owner);
    appearance(&dialog,dark);
    sizeForScreen(dialog,1128,698);
    auto body=new QVBoxLayout(&dialog);
    body->setContentsMargins(24,21,24,20);
    body->setSpacing(15);

    auto head=new QHBoxLayout;
    head->setSpacing(12);
    head->addWidget(label("回写审阅","title"));
    head->addWidget(label(restoring?"备份恢复 / 待确认":conflict?"草稿与磁盘 / 冲突":"待确认","context"));
    head->addStretch();
    auto path=label(QString::fromStdString(sv::utf8(tree.root())),"context");
    path->setToolTip(path->text().toHtmlEscaped());
    path->setText(QFileInfo(path->text()).fileName());
    head->addWidget(path);
    body->addLayout(head);

    if (conflict) body->addWidget(label("×   磁盘与草稿中的字段不同。确认前不会更新配置；磁盘源文件不会被改写。","danger",true));
    else if (restoring) body->addWidget(label("△   恢复原文件并移除上次新增的文件；当前版本也会备份。","notice",true));

    auto split=new WorkspaceSplit("reviewFilesDiff");
    auto splitHost=[split] {
        auto panel=new QWidget;
        auto layout=new QVBoxLayout(panel);
        layout->setContentsMargins(0,0,0,0);
        split->addWidget(panel);
        return layout;
    };
    split->setHandleWidth(12);
    body->addWidget(split,1);
    auto indexCard=card(splitHost(),1,0);
    auto indexTitle=new QHBoxLayout;
    indexTitle->setContentsMargins(16,0,16,0);
    indexTitle->setSpacing(9);
    indexTitle->addWidget(label(conflict?"需要核对的文件":restoring?"将恢复的文件":"将修改的文件","heading"));
    const auto count=QString::number(files.size())+" 项";
    indexTitle->addWidget(label(count,"chip"));
    indexTitle->addStretch();
    int sv=0,config=0;
    for (const auto& f:files) {
        if (f.name.endsWith(".sv",Qt::CaseInsensitive) || f.name.endsWith(".svh",Qt::CaseInsensitive)) ++sv;
        else if (f.name.endsWith(".json",Qt::CaseInsensitive)) ++config;
    }
    QString scope=QString("%1 SV + %2 配置").arg(sv).arg(config);
    if (const auto other=files.size()-sv-config;other) scope+=QString(" + %1 其他").arg(other);
    auto scopeLabel=label(scope,"context");
    scopeLabel->setObjectName("count");
    indexTitle->addWidget(scopeLabel);
    indexCard->addLayout(indexTitle);

    auto index=table({"操作","相对路径","变更","影响范围"});
    index->setObjectName("reviewTable");
    index->setAccessibleName("变更文件");
    index->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Fixed);
    index->setColumnWidth(0,145);
    index->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Fixed);
    index->setColumnWidth(2,146);
    index->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Fixed);
    index->setColumnWidth(3,130);
    for (const auto& f:files) {
        QString impact;
        const auto match=" ("+f.name+"): ";
        for (const auto& note:shared)
            if (const auto comma=note.indexOf(match);comma>=0) {
                const auto names=note.mid(comma+match.size());
                impact=QString("%1 个用例").arg(names.count(',')+1);
                break;
            }
        if (impact.isEmpty()) impact=f.name.endsWith(".json")?"工作区":"文件";
        row(index,{f.kind,f.name,QString("+%1  /  −%2").arg(f.added).arg(f.removed),impact},{1});
    }
    if (files.isEmpty()) index->setFixedHeight(36);
    indexCard->addWidget(index);
    TableWidths::attach(index,index->horizontalHeader())->configure("review/files",
        {"action","path","count","impact"},dialog.width()<950);

    auto detail=card(splitHost(),1);
    split->configure("review/files-diff",Qt::Vertical,dialog.width()<950,3850);
    auto detailHead=new QHBoxLayout;
    auto name=label({},"heading");
    name->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    detailHead->addWidget(name,1);
    auto state=label({},"context");
    detailHead->addWidget(state);
    detail->addLayout(detailHead);
    auto diff=fileDiff(dark);
    diff->setMinimumHeight(100);
    detail->addWidget(diff,1);
    auto show=[&](int row){
        const auto f=row>=0 && row<files.size()?&files.at(row):nullptr;
        name->setText(conflict?"草稿与磁盘   /   冲突字段":f?QFileInfo(f->name).fileName():"无待写入变更");
        name->setToolTip(f?f->name.toHtmlEscaped():QString{});
        state->setText(conflict?"− 草稿   /   + 磁盘":f?"旧行号   /   新行号":"当前工程已是最新版本");
        showFileDiff(diff,conflict?conflicts:f?f->text:QString{});
    };
    QObject::connect(index,&QTableWidget::currentCellChanged,&dialog,
                     [&](int current,int,int,int){show(current);});
    if (!files.isEmpty()) index->setCurrentCell(0,0);
    show(files.isEmpty()?-1:0);

    if (!shared.empty()) {
        auto impact=label("△   共享影响   "+shared.join("； "),"notice",true);
        impact->setObjectName("impact");
        impact->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto rail=new QScrollArea;
        rail->setWidgetResizable(true);
        rail->setWidget(impact);
        rail->setMaximumHeight(76);
        rail->setMinimumHeight(48);
        rail->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        detail->addWidget(rail);
    }
    auto footer=new QHBoxLayout;
    footer->setSpacing(10);
    auto confirm=new QCheckBox(conflict?"确认用磁盘版本解决冲突":restoring?"确认恢复以上文件":"已核对共享影响和差异");
    confirm->setObjectName("confirmImpact");
    const bool required=conflict || restoring || !shared.empty();
    confirm->setVisible(required);
    if (restoring && !shared.empty()) confirm->setText("确认恢复共享 RM 及以上关联用例");
    footer->addWidget(confirm);
    footer->addStretch();
    auto cancel=new QPushButton(files.empty()?"关闭":conflict?"保留草稿":restoring?"取消恢复":"取消回写");
    cancel->setObjectName("reviewCancel");
    auto apply=new QPushButton(restoring?"恢复备份":conflict?"更新配置":"确认回写");
    if (!files.empty()) apply->setText(apply->text()+QString(" %1 项").arg(files.size()));
    apply->setObjectName("apply");
    apply->setEnabled(!required && !files.empty());
    apply->setAutoDefault(false);
    cancel->setDefault(true);
    footer->addWidget(cancel);
    footer->addWidget(apply);
    detail->addLayout(footer);
    QObject::connect(confirm,&QCheckBox::toggled,apply,[&](bool checked){apply->setEnabled(checked && !files.empty());});
    QObject::connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    QObject::connect(apply,&QPushButton::clicked,&dialog,&QDialog::accept);
    const ReviewAnchor anchor(dialog,owner);
    return dialog.exec()==QDialog::Accepted && (!required || confirm->isChecked()) && !files.empty();
}
} // namespace svut::desktop
