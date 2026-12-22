#include "gui/project_warnings.hpp"
#include "gui/table_widths.hpp"
#include "gui/workspace_split.hpp"
#include "gui/review.hpp"
#include "gui/review_ui.hpp"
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
    bool dark=false;
    void placeGutter() {
        const auto area=viewport()->geometry();
        gutter->setGeometry(area.x()-2*column,area.y(),2*column,area.height());
    }
    bool eventFilter(QObject* obj,QEvent* event) override {
        if (obj!=gutter || event->type()!=QEvent::Paint)
            return QPlainTextEdit::eventFilter(obj,event);
        QPainter p(gutter);
        p.fillRect(gutter->rect(),QColor(dark?"#101929":"#EEF2F7"));
        p.setPen(QColor(dark?"#1E2C42":"#E2E7F0"));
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
                (heading?"#7DD3FC":oldLine && newLine?"#768CAB":oldLine?"#FB7185":"#34D399") :
                (heading?"#1D4ED8":oldLine && newLine?"#64748B":oldLine?"#BE123C":"#047857")));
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
                fg=dark?"#7DD3FC":"#1D4ED8"; bg=dark?"#14243D":"#EBF2FF";
            } else if (text.startsWith('+')) {
                fg=dark?"#34D399":"#047857"; bg=dark?"#0D2C26":"#ECFDF5";
            } else if (text.startsWith('-')) {
                fg=dark?"#FB7185":"#BE123C"; bg=dark?"#331520":"#FFF1F2";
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
    void setDark(bool value) {
        if (dark==value) return;
        dark=value;
        gutter->update();
        highlight();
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

void reviewui::setDiffDark(QPlainTextEdit* view,bool dark) {
    static_cast<DiffView*>(view)->setDark(dark);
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

struct ReviewPane::View {
    QVBoxLayout* page=nullptr;
    QLabel *title=nullptr,*context=nullptr,*root=nullptr,*notice=nullptr;
    QLabel *indexHeading=nullptr,*count=nullptr,*scope=nullptr,*name=nullptr,*lines=nullptr,*impact=nullptr;
    WorkspaceSplit* split=nullptr;
    QTableWidget* index=nullptr;
    QPlainTextEdit* diff=nullptr;
    QScrollArea* impactRail=nullptr;
    QCheckBox* confirm=nullptr;
    QPushButton *apply=nullptr,*cancel=nullptr,*regenerate=nullptr,*jumpInput=nullptr;
    QBoxLayout* actions=nullptr;
    TableWidths* widths=nullptr;
    std::shared_ptr<const Pending> pending;
    bool stale=false,applying=false,required=false,blocked=false;
    bool dark=false,themeQueued=false;
    QPointer<QWidget> themeShell;
};

ReviewPane::ReviewPane(QWidget* parent):QWidget(parent),view(std::make_unique<View>()) {
    using namespace reviewui;
    setObjectName("reviewPage");
    setProperty("reviewSurface",true);
    auto& v=*view;
    v.dark=isDark(this);
    v.page=new QVBoxLayout(this);
    v.page->setContentsMargins(16,14,16,14);
    v.page->setSpacing(10);
    auto head=new QHBoxLayout;
    v.title=label("回写审阅","title",true);
    v.title->setObjectName("reviewTitle");
    v.context=label({},"context",true);
    v.root=label({},"context");
    v.root->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    v.root->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
    head->addWidget(v.title,2);
    head->addWidget(v.context,1);
    head->addWidget(v.root,1);
    v.page->addLayout(head);

    v.notice=label({},"notice",true);
    v.notice->setObjectName("reviewStatus");
    v.notice->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);
    v.notice->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v.page->addWidget(v.notice);
    v.split=new WorkspaceSplit("reviewFilesDiff");
    auto splitHost=[&v] {
        auto panel=new QWidget;
        auto layout=new QVBoxLayout(panel);
        layout->setContentsMargins(0,0,0,0);
        v.split->addWidget(panel);
        return layout;
    };
    v.page->addWidget(v.split,1);
    auto* spacer=new QWidget;
    spacer->setObjectName("reviewStatusSpacer");
    spacer->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
    v.page->addWidget(spacer,1);
    auto indexCard=card(splitHost(),1,0);
    auto indexTitle=new QHBoxLayout;
    indexTitle->setContentsMargins(12,0,12,0);
    indexTitle->addWidget(v.indexHeading=label({},"heading"));
    indexTitle->addWidget(v.count=label({},"chip"));
    indexTitle->addStretch();
    indexTitle->addWidget(v.scope=label({},"context"));
    v.scope->setObjectName("count");
    indexCard->addLayout(indexTitle);
    v.index=table({"操作","相对路径","变更","影响范围"});
    v.index->setAccessibleName("变更文件");
    v.index->setMinimumHeight(87);
    v.index->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    auto header=v.index->horizontalHeader();
    for (const auto& [col,width]:{std::pair{0,62},{2,95},{3,96}}) {
        header->setSectionResizeMode(col,QHeaderView::Fixed);
        v.index->setColumnWidth(col,width);
    }
    indexCard->addWidget(v.index,1);
    v.widths=TableWidths::attach(v.index,header);

    auto detail=card(splitHost(),1,12);
    auto detailHead=new QHBoxLayout;
    v.name=label({},"heading");
    v.name->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    detailHead->addWidget(v.name,1);
    detailHead->addWidget(v.lines=label({},"context"));
    detail->addLayout(detailHead);
    v.diff=fileDiff(v.dark);
    v.diff->setMinimumHeight(92);
    detail->addWidget(v.diff,1);

    v.impact=label({},"notice",true);
    v.impact->setObjectName("impact");
    v.impact->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v.impactRail=new QScrollArea;
    v.impactRail->setWidgetResizable(true);
    v.impactRail->setWidget(v.impact);
    v.impactRail->setMinimumHeight(46);
    v.impactRail->setMaximumHeight(68);
    v.impactRail->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    detail->addWidget(v.impactRail);

    v.actions=new QBoxLayout(QBoxLayout::LeftToRight);
    v.confirm=new QCheckBox;
    v.confirm->setObjectName("confirmImpact");
    v.actions->addWidget(v.confirm);
    v.actions->addStretch();
    auto buttons=new QHBoxLayout;
    v.regenerate=new QPushButton("重新生成差异");
    v.regenerate->setObjectName("reviewRegenerate");
    v.jumpInput=new QPushButton("处理未应用输入");
    v.jumpInput->setObjectName("reviewJumpInput");
    v.cancel=new QPushButton;
    v.cancel->setObjectName("reviewCancel");
    v.apply=new QPushButton;
    v.apply->setObjectName("apply");
    for (auto button:{v.jumpInput,v.regenerate,v.cancel,v.apply}) {
        button->setAutoDefault(false);
        buttons->addWidget(button);
    }
    v.actions->addLayout(buttons);
    v.page->addLayout(v.actions);
    connect(v.index,&QTableWidget::currentCellChanged,this,[this](int selected,int,int,int){
        auto& v=*view;
        if (!v.pending) return;
        const bool conflict=v.pending->kind==Pending::Resolve;
        const auto& files=v.pending->files;
        const auto f=selected>=0 && selected<files.size()?&files.at(selected):nullptr;
        v.name->setText(conflict?"草稿与磁盘 / 冲突字段":f?QFileInfo(f->name).fileName():"");
        v.name->setToolTip(f?f->name.toHtmlEscaped():QString{});
        v.lines->setText(conflict?"− 草稿 / + 磁盘":f?"旧行号 / 新行号":"");
        showFileDiff(v.diff,conflict?v.pending->conflicts:f?f->text:QString{});
    });
    connect(v.confirm,&QCheckBox::toggled,this,[this]{view->apply->setEnabled(approved());});
    connect(v.apply,&QPushButton::clicked,this,[this]{
        if (!approved()) return;
        if (auto action=onApply) action();
    });
    connect(v.cancel,&QPushButton::clicked,this,[this]{if (auto action=onCancel) action();});
    connect(v.regenerate,&QPushButton::clicked,this,[this]{if (auto action=onRegenerate) action();});
    connect(v.jumpInput,&QPushButton::clicked,this,[this]{if (auto action=onJumpInput) action();});
    appearance(this,v.dark);
    showStatus("回写审阅","暂无待审阅的变更。");
}

ReviewPane::~ReviewPane()=default;

void ReviewPane::showPending(std::shared_ptr<Pending> incoming) {
    using namespace reviewui;
    auto& v=*view;
    const auto actionable=incoming?actionableProjectWarnings(incoming->warnings):QString{};
    if (!incoming || incoming->files.empty()) {
        showStatus("无待写入变更","当前工程没有需要应用的差异。"+
            (actionable.isEmpty()?QString():"\n"+actionable),true);
        return;
    }
    v.pending=std::move(incoming);
    const auto* pending=v.pending.get();
    v.stale=v.applying=false;
    const bool restoring=pending->kind==Pending::Restore, conflict=pending->kind==Pending::Resolve;
    v.required=conflict || restoring || !pending->shared.empty();
    v.context->setText(restoring?"备份恢复 / 待确认":conflict?"草稿与磁盘 / 冲突":"待确认");
    v.title->setText(restoring?"恢复上次写入":conflict?"草稿与磁盘冲突":"回写审阅");
    const auto root=QString::fromStdString(sv::utf8(pending->tree.root()));
    v.root->setText(QFileInfo(root).fileName());
    v.root->setToolTip(root.toHtmlEscaped());
    v.notice->setText(conflict?QString("磁盘与草稿不同。确认只更新配置，不改写源文件。目的工程：%1").arg(root):
                      restoring?"恢复原文件并移除上次新增的文件；当前版本也会备份。":"");
    if (!actionable.isEmpty())
        v.notice->setText(v.notice->text().isEmpty()?actionable:v.notice->text()+"\n"+actionable);
    v.notice->setVisible(!v.notice->text().isEmpty());
    v.indexHeading->setText(conflict?"需要核对的文件":restoring?"将恢复的文件":"将修改的文件");
    v.count->setText(QString("%1 项").arg(pending->files.size()));
    int sv=0,config=0;
    {
        const QSignalBlocker block(v.index);
        v.index->setRowCount(0);
        for (const auto& f:pending->files) {
            if (f.name.endsWith(".sv",Qt::CaseInsensitive) || f.name.endsWith(".svh",Qt::CaseInsensitive)) ++sv;
            else if (f.name.endsWith(".json",Qt::CaseInsensitive)) ++config;
            QString impact;
            const auto match=" ("+f.name+"): ";
            for (const auto& note:pending->shared)
                if (const auto pos=note.indexOf(match);pos>=0) {
                    impact=QString("%1 个用例").arg(note.mid(pos+match.size()).count(',')+1);
                    break;
                }
            if (impact.isEmpty()) impact=f.name.endsWith(".json")?"工作区":"文件";
            row(v.index,{f.kind,f.name,QString("+%1 / −%2").arg(f.added).arg(f.removed),impact},{1},false);
        }
    }
    const auto other=pending->files.size()-sv-config;
    v.scope->setText(QString("%1 SV + %2 配置").arg(sv).arg(config)+(other?QString(" + %1 其他").arg(other):QString{}));
    v.impact->setText("共享影响   "+pending->shared.join("； "));
    v.impactRail->setVisible(!pending->shared.empty());
    v.confirm->setText(conflict?"确认用磁盘版本解决冲突":restoring?
        (pending->shared.empty()?"确认恢复以上文件":"确认恢复共享 RM 及以上关联用例"):"已核对共享影响和差异");
    v.confirm->setChecked(false);
    v.confirm->setVisible(v.required);
    v.confirm->setEnabled(true);
    v.regenerate->show();
    v.regenerate->setEnabled(!v.blocked);
    v.jumpInput->hide();
    v.cancel->setText(conflict?"保留草稿":restoring?"取消恢复":"取消回写");
    v.cancel->setEnabled(true);
    v.cancel->show();
    v.apply->setText(QString("%1 %2 项").arg(restoring?"恢复备份":conflict?"更新配置":"确认回写").arg(pending->files.size()));
    v.apply->setEnabled(approved());
    v.apply->show();
    if (auto* spacer=findChild<QWidget*>("reviewStatusSpacer")) spacer->hide();
    v.split->show();
    v.index->setCurrentCell(0,0);
    reflow();
}

void ReviewPane::showStatus(const QString& title,const QString& message,bool regen) {
    auto& v=*view;
    v.pending.reset();
    v.stale=v.applying=v.required=false;
    v.title->setText(title);
    v.context->clear();
    v.root->clear();
    v.root->setToolTip({});
    v.notice->setText(message);
    v.notice->show();
    v.split->hide();
    if (auto* spacer=findChild<QWidget*>("reviewStatusSpacer")) spacer->show();
    v.confirm->setChecked(false);
    v.confirm->hide();
    v.apply->setEnabled(false);
    v.apply->hide();
    v.cancel->setText("取消审阅");
    v.cancel->setEnabled(true);
    v.cancel->show();
    v.regenerate->show();
    v.regenerate->setEnabled(regen && !v.blocked);
    v.jumpInput->hide();
}

void ReviewPane::markStale(const QString& reason) {
    auto& v=*view;
    v.stale=true;
    v.applying=false;
    v.context->setText("差异已过期");
    v.notice->setText(reason);
    v.notice->show();
    v.confirm->setChecked(false);
    v.confirm->setEnabled(false);
    v.apply->setEnabled(false);
    v.cancel->setEnabled(true);
    v.regenerate->show();
    v.regenerate->setEnabled(!v.blocked);
}

void ReviewPane::setApplying() {
    auto& v=*view;
    v.applying=true;
    v.context->setText("正在应用");
    v.confirm->setEnabled(false);
    v.apply->setEnabled(false);
    v.cancel->setEnabled(false);
    v.regenerate->show();
    v.regenerate->setEnabled(false);
    v.jumpInput->hide();
}

void ReviewPane::setJumpInputVisible(bool visible) {
    view->jumpInput->setVisible(visible);
}

void ReviewPane::setBlocked(bool blocked) {
    view->blocked=blocked;
    view->apply->setEnabled(approved());
    if (view->regenerate)
        view->regenerate->setEnabled(!blocked && !view->applying && (view->pending || view->stale || view->regenerate->isEnabled()));
}

bool ReviewPane::approved() const {
    const auto& v=*view;
    return v.pending && !v.pending->files.empty() && !v.stale && !v.applying && !v.blocked && (!v.required || v.confirm->isChecked());
}

void ReviewPane::refreshTheme() {
    if (!view->diff) return;
    const auto dark=reviewui::isDark(this);
    if (dark==view->dark) return;
    view->dark=dark;
    reviewui::setDiffDark(view->diff,dark);
    reviewui::appearance(this,dark);
}

void ReviewPane::reflow() {
    auto& v=*view;
    if (!v.split) return;
    const bool narrow=width()<950;
    v.split->configure("review/files-diff",narrow?Qt::Vertical:Qt::Horizontal,narrow,3850);
    v.widths->configure("review/files",{"action","path","count","impact"},narrow,
                        {{"action",70},{"count",108},{"impact",94}});
    v.actions->setDirection(width()<615?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
}

void ReviewPane::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    reflow();
}

void ReviewPane::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    trackTheme();
    queueTheme();
    reflow();
}

void ReviewPane::trackTheme() {
    auto* shell=window();
    if (shell==this) shell=nullptr; // The pane already receives its own events.
    if (shell==view->themeShell) return;
    if (view->themeShell) view->themeShell->removeEventFilter(this);
    view->themeShell=shell;
    if (shell) shell->installEventFilter(this);
}

void ReviewPane::queueTheme() {
    if (!view || view->themeQueued) return;
    // Update after polish and reparenting, not inside style propagation.
    view->themeQueued=true;
    QTimer::singleShot(0,this,[this]{
        view->themeQueued=false;
        trackTheme();
        refreshTheme();
    });
}

namespace {
bool reviewThemeEvent(QEvent* event) {
    return event->type()==QEvent::PaletteChange || event->type()==QEvent::StyleChange ||
        (event->type()==QEvent::DynamicPropertyChange &&
         static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName()=="studioDark");
}
}

bool ReviewPane::event(QEvent* e) {
    if (e->type()==QEvent::ParentChange || reviewThemeEvent(e)) queueTheme();
    return QWidget::event(e);
}

bool ReviewPane::eventFilter(QObject* target,QEvent* e) {
    if (view && target==view->themeShell && reviewThemeEvent(e)) queueTheme();
    return QWidget::eventFilter(target,e);
}
} // namespace svut::desktop
