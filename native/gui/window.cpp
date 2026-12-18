#include "gui/simulation.hpp"
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtWidgets>

namespace svut::desktop {
namespace {
const QStringList pages{"DUT 端口","指令时序","随机激励","测试用例","回归管理","工程概览","问题定位","模块参数"};
struct Row {
    QStringList cells;
    QString detail;
    QString search=cells.join(' ').toCaseFolded();
};

Row caseRow(const QJsonObject& item) {
    const auto meta=item["meta"].toObject();
    const auto custom=caseSummary(item);
    auto code=item["rm_code"].toString();
    if (code.isEmpty()) code="未配置自定义 RM 代码";
    return {{item["name"].toString(),item["kind"].toString(),meta["origin"]=="external"?"手写":"托管",
             QString(custom).replace("\n",", ")},
            QStringList{meta["source_file"].toString(),meta["rm_file"].toString(),
                        custom,code}.join("\n").trimmed()};
}
QLabel* label(const QString& name) {
    auto w=new QLabel;
    w->setObjectName(name);
    w->setTextFormat(Qt::PlainText);
    w->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return w;
}
}

class Change final : public QUndoCommand {
    std::function<void(bool)> apply;
public:
    explicit Change(std::function<void(bool)> fn):apply(std::move(fn)) {}
    void undo() override { apply(false); }
    void redo() override { apply(true); }
};

class Rows final : public QAbstractTableModel {
    QStringList headers;
    QList<Row> items;
public:
    using QAbstractTableModel::QAbstractTableModel;
    std::function<bool(int,int)> editable;
    std::function<void(int,int,QString)> commit;
    Qt::ItemFlags flags(const QModelIndex& index) const override {
        auto flags=QAbstractTableModel::flags(index);
        if (index.isValid() && editable && editable(index.row(),index.column())) flags|=Qt::ItemIsEditable;
        return flags;
    }
    bool setData(const QModelIndex& index,const QVariant& value,int role) override {
        if (role!=Qt::EditRole || !(flags(index)&Qt::ItemIsEditable)) return false;
        commit(index.row(),index.column(),value.toString().trimmed());
        return true;
    }
    bool matches(int row,const QString& needle) const {
        return items.at(row).search.contains(needle);
    }
    void updateRow(int row,Row item) {
        items[row]=std::move(item);
        if (items[row].detail.isEmpty()) for (int i=0;i<headers.size();++i)
            items[row].detail+=headers.at(i)+"    "+items.at(row).cells.value(i)+"\n";
        emit dataChanged(index(row,0),index(row,headers.size()-1));
    }
    int rowCount(const QModelIndex& p={}) const override { return p.isValid()?0:items.size(); }
    int columnCount(const QModelIndex& p={}) const override { return p.isValid()?0:headers.size(); }
    QVariant headerData(int i,Qt::Orientation o,int role) const override {
        if (o==Qt::Horizontal && role==Qt::DisplayRole) return headers.value(i);
        return QAbstractTableModel::headerData(i,o,role);
    }
    QVariant data(const QModelIndex& index,int role) const override {
        if (!index.isValid()) return {};
        const auto& item=items.at(index.row());
        if (role==Qt::DisplayRole || role==Qt::EditRole) return item.cells.value(index.column());
        if (role==Qt::UserRole) return item.detail;
        return {};
    }
    void replace(QStringList columns,QList<Row> values) {
        beginResetModel();
        headers=std::move(columns);
        items=std::move(values);
        endResetModel();
    }
};

// Cache one folded string per row to avoid converting every cell to a
// QVariant and running a regular expression on each keystroke.
class Search final : public QSortFilterProxyModel {
    QString needle;
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    void search(const QString& text) {
        needle=text.toCaseFolded();
        invalidateFilter();
    }
    bool filterAcceptsRow(int row,const QModelIndex&) const override {
        return needle.isEmpty() || static_cast<Rows*>(sourceModel())->matches(row,needle);
    }
};

Window::Window() {
    setWindowTitle("gen_sv_ut  ·  验证工作台");
    resize(1180,810);
    setMinimumSize(790,550);
    auto shell=new QWidget;
    setCentralWidget(shell);
    auto layout=new QHBoxLayout(shell);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(0);
    auto side=new QFrame;
    side->setObjectName("side");
    side->setFixedWidth(192);
    layout->addWidget(side);
    auto rail=new QVBoxLayout(side);
    rail->setContentsMargins(14,24,14,18);
    rail->setSpacing(16);
    auto logo=label("brand");
    logo->setText("  gen_sv_ut");
    rail->addWidget(logo);
    nav=new QListWidget;
    nav->addItems(pages);
    nav->setAccessibleName("工作区导航");
    rail->addWidget(nav,1);
    auto simulateButton=new QPushButton("仿真与回归");
    simulateButton->setObjectName("simulate");
    rail->addWidget(simulateButton);
    connect(simulateButton,&QPushButton::clicked,this,[this]{
        if (!busy && !root.isEmpty()) simulate(this,root,document,!history->isClean());
    });
    auto mode=label("mode");
    mode->setText("   验证工作台    /    Qt 6");
    rail->addWidget(mode);

    auto body=new QVBoxLayout;
    body->setContentsMargins(24,20,24,16);
    body->setSpacing(12);
    layout->addLayout(body,1);
    auto bar=new QHBoxLayout;
    body->addLayout(bar);
    module=label("module");
    module->setText("验证工作台");
    module->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bar->addWidget(module,1);
    save=new QPushButton("保存草稿");
    save->setObjectName("draft");
    preview=new QPushButton("预览回写");
    preview->setObjectName("preview");
    bar->addWidget(save);
    bar->addWidget(preview);
    reload=new QPushButton("重新加载");
    reload->setShortcut(QKeySequence::Refresh);
    reload->setEnabled(false);
    bar->addWidget(reload);
    open=new QPushButton("打开工程");
    open->setObjectName("open");
    open->setShortcut(QKeySequence::Open);
    bar->addWidget(open);
    path=label("path");
    path->setText("选择生成的 UT 工程目录，或按 Ctrl+O 打开");
    path->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    body->addWidget(path);
    auto tools=new QHBoxLayout;
    body->addLayout(tools);
    heading=label("heading");
    tools->addWidget(heading);
    count=label("count");
    tools->addWidget(count);
    tools->addStretch();
    filter=new QLineEdit;
    filter->setClearButtonEnabled(true);
    filter->setPlaceholderText("筛选当前表格   Ctrl+F");
    filter->setAccessibleName("筛选当前表格");
    filter->setMinimumWidth(205);
    tools->addWidget(filter);
    summary=label("summary");
    summary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    summary->setMaximumHeight(55);
    summary->setWordWrap(true);
    body->addWidget(summary);
    auto split=new QSplitter(Qt::Vertical);
    body->addWidget(split,1);
    table=new QTableView;
    rows=new Rows(this);
    proxy=new Search(this);
    proxy->setSourceModel(rows);
    table->setModel(proxy);
    table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->setWordWrap(false);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(38);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->horizontalHeader()->setStretchLastSection(true);
    table->horizontalHeader()->setMinimumSectionSize(100);
    table->horizontalHeader()->setDefaultSectionSize(145);
    table->horizontalHeader()->setSortIndicator(-1,Qt::AscendingOrder);
    table->horizontalHeader()->setSortIndicatorClearable(true);
    table->setSortingEnabled(true);
    split->addWidget(table);
    details=new QPlainTextEdit;
    details->setReadOnly(true);
    details->setAccessibleName("行详情");
    details->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    split->addWidget(details);
    split->setChildrenCollapsible(false);
    split->setSizes({425,120});
    status=label("status");
    status->setWordWrap(true);
    status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    status->setMaximumHeight(58);
    body->addWidget(status);

    initEditing(body);
    setStyleSheet(R"(
        QWidget { background:#f4f7fa; color:#192f47; font-size:14px; }
        #side, QListWidget, #brand, #mode { background:#142942; color:#d6e1ed; border:none; }
        #brand { font-size:21px; font-weight:700; color:white; }
        #mode { color:#92b5cc; font-size:12px; }
        QListWidget::item { padding:12px; margin:2px 0; border-radius:6px; }
        QListWidget::item:hover { background:#213f5a; }
        QListWidget::item:selected { background:#126b72; color:white; }
        #module { font-size:23px; font-weight:700; }
        #heading { font-size:18px; font-weight:600; }
        #path, #summary, #count, #status { color:#4c657b; }
        #count { padding:2px 8px; color:#07666b; background:#dcefeb; border-radius:5px; }
        QPushButton, QLineEdit, QTableView, QPlainTextEdit {
            background:white; border:1px solid #d3dee7; border-radius:6px; padding:6px;
            selection-background-color:#cdece9; selection-color:#103745;
        }
        QPushButton { padding:7px 15px; }
        #editorTools { border:none; spacing:4px; }
        #editorTools QPushButton { padding:5px 9px; }
        QPushButton:hover { background:#e2ecf2; }
        #open, #preview:enabled { background:#08756f; border-color:#08756f; color:white; }
        #open:hover, #preview:hover:enabled { background:#09605e; }
        QPushButton:disabled { color:#8c9cad; }
        QLineEdit:focus, QPushButton:focus, QTableView:focus { border:1px solid #168d89; }
        QTableView { alternate-background-color:#f6f9fb; padding:0; }
        QTableView::item { padding:0 8px; }
        QHeaderView::section { background:#e5edf4; border:none; padding:9px; color:#354f66; }
        QPlainTextEdit { padding:10px; }
    )");
    connect(open,&QPushButton::clicked,this,[this] {
        const auto folder=QFileDialog::getExistingDirectory(this,"打开 UT 工程",root);
        if (!folder.isEmpty()) openProject(folder);
    });
    connect(reload,&QPushButton::clicked,this,[this]{ openProject(root); });
    connect(nav,&QListWidget::currentRowChanged,this,&Window::showPage);
    connect(new QShortcut(QKeySequence::Find,this),&QShortcut::activated,this,[this]{
        filter->setFocus(); filter->selectAll();
    });
    connect(filter,&QLineEdit::textChanged,this,[this](const QString& text){
        proxy->search(text);
        table->selectRow(0);
        refreshDetails();
    });
    connect(table->selectionModel(),&QItemSelectionModel::currentRowChanged,this,&Window::refreshDetails);
    connect(table->selectionModel(),&QItemSelectionModel::selectionChanged,this,&Window::updateActions);
    nav->setCurrentRow(Ports);
}

void Window::showPage(int page) {
    if (page<0) return;
    delegate->page=page;
    heading->setText(pages.at(page));
    table->setAccessibleName(heading->text());
    filter->clear();
    table->sortByColumn(-1,Qt::AscendingOrder);
    QStringList columns;
    QList<Row> values;
    QString hint;
    const auto dut=document["dut"].toObject(), gui=document["gui"].toObject();
    const auto meta=document["sync_meta"].toObject();
    const auto sampling=gui["in_cond"].toString();
    sample->setVisible(page==Instructions && !root.isEmpty());
    sample->setText(sampling);
    delegate->kinds.clear();
    for (QJsonValue v : gui["instrs"].toArray()) delegate->kinds<<v["name"].toString();
    const auto add=[&](QStringList cells,QString detail={}) {
        if (detail.isEmpty()) {
            for (int i=0;i<cells.size();++i)
                detail+=columns.value(i)+"    "+cells.at(i)+"\n";
        }
        values.push_back({std::move(cells),std::move(detail)});
    };
    switch (page) {
    case Ports:
        columns={"端口名称","方向","角色","SystemVerilog 声明"};
        hint="选择端口查看完整声明";
        for (QJsonValue p : dut["ports"].toArray()) {
            const auto name=p["name"].toString();
            const auto role=dut["has_clk_port"].toBool() && name==dut["clk_name"].toString()?"时钟":
                dut["has_rst_port"].toBool() && name==dut["rst_name"].toString()?"复位":"信号";
            add({name,p["direction"].toString(),role,p["text"].toString()},p["text"].toString());
        }
        break;
    case Parameters:
        columns={"参数","类型","声明"};
        for (QJsonValue p : dut["params"].toArray())
            add({p["name"].toString(),p["kind"].toString(),p["text"].toString()});
        break;
    case Instructions:
        columns={"指令","输入拍数","输出延迟","首拍条件"};
        hint="多输出延迟用空格分隔，条件中直接使用输入信号名";
        for (QJsonValue v : gui["instrs"].toArray())
            add({v["name"].toString(),v["beats"].toString(),v["lat"].toString(),v["cond"].toString()});
        break;
    case Stimulus:
        hint="类型可填 fixed、rand、inside 或 dist，例如 (0:10,1:90)";
        columns={"信号","约束类型","取值"};
        for (QJsonValue v : gui["stim"].toArray())
            add({v["sig"].toString(),v["typ"].toString(),v["val"].toString()});
        break;
    case Cases:
        columns={"用例","指令","来源","自定义信号"};
        hint="选择用例查看参考模型代码和信号覆盖";
        for (QJsonValue name : meta["builtin_cases"].toArray())
            add({name.toString(),"","内置",""});
        for (QJsonValue v : gui["cases"].toArray()) values.append(caseRow(v.toObject()));
        break;
    case Regression:
        columns={"用例","种子","事务数"};
        hint="编辑默认运行设置，点击左侧“仿真与回归”启动 make";
        if (!root.isEmpty()) {
            const auto run=gui["run"].toObject();
            add({run["case"].toString(),run["seed"].toString(),run["txn_num"].toString()});
        }
        break;
    case Overview:
        columns={"项目","内容"};
        if (!root.isEmpty()) {
            add({"顶层模块",dut["module"].toString()});
            add({"RTL 文件",dut["dut_file"].toString()});
            add({"端口数量",QString::number(dut["ports"].toArray().size())});
            add({"参数数量",QString::number(dut["params"].toArray().size())});
            add({"输入采样",sampling.isEmpty()?QString("默认采样条件"):sampling});
            add({"配置状态",gui["draft"].toBool()?"草稿":"已同步"});
        }
        break;
    case Issues:
        columns={"来源","提示"};
        hint="本次读取工程时的同步提示";
        for (const auto& message : warnings) add({"SV 同步",message},message);
        break;
    }
    summary->setText(hint);
    summary->setToolTip(hint.toHtmlEscaped());
    summary->setVisible(!hint.isEmpty() && !root.isEmpty());
    rows->replace(std::move(columns),std::move(values));
    table->selectRow(0);
    refreshDetails();
    updateActions();
    updateValidation();
}

void Window::refreshDetails() {
    count->setText(QString("%1 / %2").arg(proxy->rowCount()).arg(rows->rowCount()));
    const auto current=table->currentIndex();
    if (current.isValid()) details->setPlainText(current.data(Qt::UserRole).toString());
    else if (root.isEmpty()) details->setPlainText("打开工程后可浏览 DUT 端口、指令、激励和测试用例。");
    else details->setPlainText(rows->rowCount()?"没有匹配的记录":"当前工程没有此类记录");
}

void Window::initEditing(QVBoxLayout* body) {
    history=new QUndoStack(this);
    history->setUndoLimit(80);
    delegate=new Delegate(table);
    table->setItemDelegate(delegate);
    auto tools=new QToolBar;
    tools->setObjectName("editorTools");
    body->insertWidget(4,tools);
    auto button=[&](QString title,QString name) {
        auto b=new QPushButton(title);
        b->setObjectName(name);
        tools->addWidget(b);
        return b;
    };
    add=button("新增","add");
    remove=button("删除","remove");
    auto copy=button("复制","copy");
    paste=button("粘贴","paste");
    edit=button("信号 / RM","editCase");
    tools->addSeparator();
    auto undo=history->createUndoAction(this,"撤销");
    auto redo=history->createRedoAction(this,"重做");
    undo->setShortcuts(QKeySequence::Undo);
    redo->setShortcuts(QKeySequence::Redo);
    tools->addAction(undo);
    tools->addAction(redo);
    tools->addSeparator();
    save->setShortcut(QKeySequence::Save);
    preview->setShortcut(QKeySequence("Ctrl+Return"));
    auto snapshot=button("复制配置","copyConfig");
    snapshot->setToolTip("复制完整 JSON 文档，便于在冲突时保留本地编辑");
    connect(snapshot,&QPushButton::clicked,this,[this]{
        if (!root.isEmpty()) {
            QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(document).toJson()));
            report("工程配置已复制到剪贴板");
        }
    });
    sample=new QLineEdit;
    sample->setObjectName("sampling");
    sample->setPlaceholderText("输入采样条件    留空使用默认条件");
    body->insertWidget(5,sample);
    validation=label("validation");
    validation->setStyleSheet("color:#a12c1a");
    body->insertWidget(6,validation);

    // The stack emits cleanChanged during destruction, after the central
    // widget may be gone. Tie the callback to the status label's lifetime.
    connect(history,&QUndoStack::cleanChanged,status,[this](bool clean){
        setWindowModified(!clean);
        report(clean?"无未保存的编辑":"有未保存的编辑    Ctrl+S 保存草稿    Ctrl+Enter 预览回写");
    });
    connect(sample,&QLineEdit::editingFinished,this,[this]{
        if (nav->currentRow()==Instructions) change(Instructions,"in_cond",sample->text().trimmed());
    });
    connect(add,&QPushButton::clicked,this,[this]{ alterRows(false,false); });
    connect(remove,&QPushButton::clicked,this,[this]{ alterRows(true,false); });
    connect(paste,&QPushButton::clicked,this,[this]{ alterRows(false,true); });
    connect(copy,&QPushButton::clicked,this,&Window::copyRows);
    connect(edit,&QPushButton::clicked,this,&Window::caseEditor);
    auto shortcut=[this](const QKeySequence& key,QPushButton* button) {
        auto action=new QShortcut(key,table);
        action->setContext(Qt::WidgetShortcut);
        connect(action,&QShortcut::activated,button,&QPushButton::click);
    };
    shortcut(QKeySequence::Delete,remove);
    shortcut(QKeySequence(Qt::Key_Insert),add);
    shortcut(QKeySequence::Paste,paste);
    shortcut(QKeySequence::Copy,copy);
    connect(save,&QPushButton::clicked,this,[this]{
        save->setFocus();
        perform(Operation::Draft,root);
    });
    connect(preview,&QPushButton::clicked,this,[this]{
        preview->setFocus();
        if (validation->text().isEmpty()) perform(Operation::Preview,root);
    });

    rows->editable=[this](int row,int col) {
        const int page=nav->currentRow(), i=row-offset();
        if (busy || root.isEmpty() || i<0 || col>=fields(page).size()) return false;
        if (page!=Cases) return true;
        const QJsonValue item=document.value("gui")["cases"].toArray().at(i);
        const auto m=item["meta"].toObject();
        return m["origin"]!="external" || (col==1 && !m["multi_kind"].toBool() &&
               !m["multi_rm"].toBool() && !m["rm_inherited_from_tc"].toBool());
    };
    rows->commit=[this](int r,int c,const QString& text){ editCell(r,c,text); };
    watcher=new QFileSystemWatcher(this);
    debounce=new QTimer(this);
    debounce->setSingleShot(true);
    auto schedule=[this]{ debounce->start(350); };
    connect(watcher,&QFileSystemWatcher::fileChanged,this,schedule);
    connect(watcher,&QFileSystemWatcher::directoryChanged,this,schedule);
    auto timer=new QTimer(this);
    timer->start(15000);
    for (auto t : {timer,debounce})
        connect(t,&QTimer::timeout,this,[this]{ perform(Operation::Poll,root); });
}

int Window::offset() const {
    return nav->currentRow()==Cases?document.value("sync_meta")["builtin_cases"].toArray().size():0;
}

void Window::updateActions() {
    const int page=nav->currentRow();
    const bool active=!root.isEmpty();
    const bool canAdd=active && page>=Instructions && page<=Cases;
    add->setEnabled(canAdd);
    paste->setEnabled(canAdd);
    const auto selection=table->selectionModel()->selectedRows();
    bool deletable=canAdd && !selection.isEmpty();
    bool configurable=false;
    if (page==Cases) {
        const auto cases=document.value("gui")["cases"].toArray();
        for (const auto& index : selection) {
            const int i=proxy->mapToSource(index).row()-offset();
            configurable=selection.size()==1 && i>=0 && i<cases.size();
            if (i<0 || i>=cases.size() || cases.at(i)["meta"]["origin"]=="external") deletable=false;
        }
    }
    edit->setEnabled(configurable);
    remove->setEnabled(deletable);
    save->setEnabled(active);
    findChild<QPushButton*>("simulate")->setEnabled(active);
    findChild<QPushButton*>("copyConfig")->setEnabled(active);
}

void Window::updateValidation() {
    const auto message=validate(document.value("gui").toObject(),delegate->inputs);
    validation->setText(message);
    validation->setVisible(!message.isEmpty());
    preview->setEnabled(!root.isEmpty() && message.isEmpty());
}

void Window::change(int page,const QString& key,const QJsonValue& next,int changedRow) {
    const auto before=document.value("gui")[key];
    if (before==next) return;
    history->push(new Change([this,page,key,before,next,changedRow](bool forward){
        const auto value=forward?next:before;
        auto gui=document.value("gui").toObject();
        gui[key]=value;
        document["gui"]=gui;
        if (nav->currentRow()!=page) nav->setCurrentRow(page);
        else if (key=="in_cond") sample->setText(value.toString());
        else if (changedRow>=0) {
            const auto item=page==Regression?value.toObject():value.toArray().at(changedRow).toObject();
            QStringList cells;
            for (const auto& k : fields(page)) cells<<item[k].toString();
            rows->updateRow(changedRow+offset(),page==Cases?caseRow(item):Row{cells,{}});
            refreshDetails();
        } else {
            showPage(page);
            return;
        }
        updateValidation();
    }));
}

void Window::editCell(int row,int col,const QString& text) {
    const auto page=nav->currentRow();
    const auto key=fieldKey(page), field=fields(page).at(col);
    const auto old=document.value("gui")[key];
    if (page==Regression) {
        auto data=old.toObject();
        data[field]=text;
        change(page,key,data,row);
    } else {
        const int i=row-offset();
        auto data=old.toArray();
        auto item=data.at(i).toObject();
        item[field]=text;
        if (page==Stimulus && field=="typ" && text=="rand") item["val"]="";
        data[i]=item;
        change(page,key,data,i);
    }
}

void Window::copyRows() {
    auto selection=table->selectionModel()->selectedRows();
    std::sort(selection.begin(),selection.end(),[](const auto& a,const auto& b){return a.row()<b.row();});
    QStringList lines;
    QJsonArray copies;
    const int page=nav->currentRow();
    for (const auto& index : selection) {
        QStringList cells;
        const int n=page==Cases?2:proxy->columnCount();
        for (int c=0;c<n;++c) cells<<index.siblingAtColumn(c).data().toString();
        lines<<cells.join('\t');
        if (page==Cases) {
            const int i=proxy->mapToSource(index).row()-offset();
            if (i<0) continue;
            auto data=document.value("gui")["cases"].toArray().at(i).toObject();
            data.remove("meta");
            copies.append(data);
        }
    }
    if (lines.isEmpty()) return;
    auto mime=new QMimeData;
    mime->setText(lines.join('\n'));
    if (copies.size()==lines.size()) mime->setData("application/x-svut-cases",QJsonDocument(copies).toJson());
    QApplication::clipboard()->setMimeData(mime);
}

void Window::alterRows(bool erase,bool fromClipboard) {
    const int page=nav->currentRow();
    const auto key=fieldKey(page);
    const auto keys=fields(page);
    auto data=document.value("gui")[key].toArray();
    int target=data.size();
    if (erase) {
        QList<int> indices;
        for (const auto& index : table->selectionModel()->selectedRows()) {
            const int i=proxy->mapToSource(index).row()-offset();
            if (i<0 || data.at(i)["meta"]["origin"]=="external") return;
            indices<<i;
        }
        if (indices.empty()) return;
        std::sort(indices.begin(),indices.end(),std::greater<int>());
        target=indices.last();
        for (auto i : indices) data.removeAt(i);
    } else if (fromClipboard) {
        const auto mime=QApplication::clipboard()->mimeData();
        if (!mime) return;
        const auto copied=QJsonDocument::fromJson(mime->data("application/x-svut-cases")).array();
        if (page==Cases && !copied.isEmpty()) {
            for (QJsonValue row : copied) {
                auto item=row.toObject();
                item.remove("meta");
                data.append(item);
            }
        } else {
            for (const auto& line : mime->text().split('\n',Qt::SkipEmptyParts)) {
                if (line.trimmed().isEmpty()) continue;
                const auto parts=line.split('\t');
                if (parts.size()>keys.size()) { report("粘贴失败，请按表格列顺序使用制表符分隔"); return; }
                QJsonObject item;
                for (int i=0;i<keys.size();++i) item[keys[i]]=parts.value(i).trimmed();
                if (page==Cases) { item["custom"]=QJsonArray{}; item["rm_code"]=""; }
                data.append(item);
            }
        }
    } else {
        QJsonObject item;
        for (const auto& k : keys) item[k]="";
        if (page==Instructions) { item["beats"]="1"; item["lat"]="0"; }
        if (page==Stimulus) item["typ"]="rand";
        if (page==Cases) { item["custom"]=QJsonArray{}; item["rm_code"]=""; }
        data.append(item);
    }
    change(page,key,data);
    if (rows->rowCount()) {
        const auto index=proxy->index(std::min<int>(target+offset(),rows->rowCount()-1),0);
        table->selectRow(index.row());
        table->scrollTo(index);
        if (!erase && !fromClipboard) table->edit(index);
    }
}

void Window::caseEditor() {
    const auto selected=table->selectionModel()->selectedRows();
    if (selected.size()!=1) return;
    const int i=proxy->mapToSource(selected.first()).row()-offset();
    auto data=document.value("gui")["cases"].toArray();
    if (i<0 || i>=data.size()) return;
    auto item=data.at(i).toObject();
    if (editCase(this,item,document)) {
        data[i]=item;
        change(Cases,"cases",data,i);
    }
}
} // namespace svut::desktop
