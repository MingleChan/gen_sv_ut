#include "gui/window.hpp"
#include "core/workbench.hpp"
#include "core/sv_text.hpp"
#include <QtWidgets>
#include <QtConcurrentRun>

namespace svut::desktop {
namespace {
enum Page { Ports, Instructions, Stimulus, Cases, Regression, Overview, Issues, Parameters };
const QStringList pages{"DUT 端口","指令时序","随机激励","测试用例","回归管理","工程概览","问题定位","模块参数"};
struct Row { QStringList cells; QString detail; };
struct Result { QJsonObject data; QStringList warnings; QString error; };

Result readProject(const QString& folder) {
    Result result;
    try {
        const auto edit=edit_project(sv::path_from_utf8(folder.toStdString()),{});
        const auto doc=QJsonDocument::fromJson(QByteArray::fromStdString(edit.document));
        if (!doc.isObject()) throw std::runtime_error("Invalid workbench document");
        result.data=doc.object();
        for (const auto& warning : edit.warnings) result.warnings << QString::fromStdString(warning);
    } catch (const std::exception& e) {
        result.error=QString::fromUtf8(e.what());
    }
    return result;
}

QLabel* label(const QString& name) {
    auto w=new QLabel;
    w->setObjectName(name);
    w->setTextFormat(Qt::PlainText);
    w->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return w;
}
}

class Rows final : public QAbstractTableModel {
    QStringList headers;
    QList<Row> items;
public:
    using QAbstractTableModel::QAbstractTableModel;
    int rowCount(const QModelIndex& p={}) const override { return p.isValid()?0:items.size(); }
    int columnCount(const QModelIndex& p={}) const override { return p.isValid()?0:headers.size(); }
    QVariant headerData(int i,Qt::Orientation o,int role) const override {
        if (o==Qt::Horizontal && role==Qt::DisplayRole) return headers.value(i);
        return QAbstractTableModel::headerData(i,o,role);
    }
    QVariant data(const QModelIndex& index,int role) const override {
        if (!index.isValid()) return {};
        const auto& item=items.at(index.row());
        if (role==Qt::DisplayRole) return item.cells.value(index.column());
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

Window::Window() {
    setWindowTitle("gen_sv_ut  ·  验证工作台");
    resize(1140,740);
    setMinimumSize(760,510);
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
    auto mode=label("mode");
    mode->setText("   只读预览    /    Qt 6");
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
    proxy=new QSortFilterProxyModel(this);
    proxy->setSourceModel(rows);
    proxy->setFilterKeyColumn(-1);
    proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    table->setModel(proxy);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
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
        QPushButton:hover { background:#e2ecf2; }
        #open { background:#08756f; border-color:#08756f; color:white; }
        #open:hover { background:#09605e; }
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
        proxy->setFilterFixedString(text);
        table->selectRow(0);
        refreshDetails();
    });
    connect(table->selectionModel(),&QItemSelectionModel::currentRowChanged,this,&Window::refreshDetails);
    nav->setCurrentRow(Ports);
}

void Window::openProject(const QString& folder) {
    if (busy || folder.isEmpty()) return;
    const QString dir=QDir(folder).absolutePath();
    busy=true;
    open->setEnabled(false);
    reload->setEnabled(false);
    status->setText("正在读取工程…");
    auto watch=new QFutureWatcher<Result>(this);
    connect(watch,&QFutureWatcher<Result>::finished,this,[this,dir,watch]{
        auto result=watch->result();
        watch->deleteLater();
        busy=false;
        open->setEnabled(true);
        if (result.error.isEmpty()) {
            const bool changed=root!=dir;
            root=dir;
            document=result.data;
            warnings=result.warnings;
            const auto name=document.value("dut")["module"].toString();
            module->setText(name);
            module->setToolTip(name.toHtmlEscaped());
            setWindowTitle(name+"  ·  gen_sv_ut");
            path->setText(QDir::toNativeSeparators(root));
            path->setToolTip(path->text().toHtmlEscaped());
            status->setText(QString("%1   ·   %2 个 SV 源文件   ·   %3 条同步提示")
                .arg(document.value("gui")["draft"].toBool()?"已载入草稿":"已同步")
                .arg(document["file_hashes"].toObject().size()).arg(warnings.size()));
            if (changed && nav->currentRow()!=Ports) nav->setCurrentRow(Ports);
            else showPage(nav->currentRow());
        } else {
            status->setText("读取失败  ·  "+result.error);
        }
        status->setToolTip(status->text().toHtmlEscaped());
        reload->setEnabled(!root.isEmpty());
    });
    watch->setFuture(QtConcurrent::run(readProject,dir));
}

void Window::showPage(int page) {
    if (page<0) return;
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
        hint="输入采样    "+(sampling.isEmpty()?QString("默认采样条件"):sampling);
        for (QJsonValue v : gui["instrs"].toArray())
            add({v["name"].toString(),v["beats"].toString(),v["lat"].toString(),v["cond"].toString()});
        break;
    case Stimulus:
        columns={"信号","约束类型","取值"};
        for (QJsonValue v : gui["stim"].toArray())
            add({v["sig"].toString(),v["typ"].toString(),v["val"].toString()});
        break;
    case Cases:
        columns={"用例","指令","来源","自定义信号"};
        hint="选择用例查看参考模型代码和信号覆盖";
        for (QJsonValue name : meta["builtin_cases"].toArray())
            add({name.toString(),"","内置",""});
        for (QJsonValue v : gui["cases"].toArray()) {
            QStringList custom;
            for (QJsonValue a : v["custom"].toArray())
                custom << a["sig"].toString()+" = "+a["val"].toString();
            const auto m=v["meta"].toObject();
            auto code=v["rm_code"].toString();
            if (code.isEmpty()) code="未配置自定义 RM 代码";
            add({v["name"].toString(),v["kind"].toString(),
                 m["origin"].toString()=="external"?"手写":"托管",custom.join(", ")},
                QStringList{m["source_file"].toString(),m["rm_file"].toString(),
                            custom.join("\n"),code}.join("\n").trimmed());
        }
        break;
    case Regression:
        columns={"用例","种子","事务数"};
        hint="工程保存的运行设置，仿真调度尚未接入";
        if (!gui["run"].toObject().isEmpty()) {
            const auto run=gui["run"].toObject();
            if (!run["case"].toString().isEmpty() || !run["seed"].toString().isEmpty() ||
                !run["txn_num"].toString().isEmpty())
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
}

void Window::refreshDetails() {
    count->setText(QString("%1 / %2").arg(proxy->rowCount()).arg(rows->rowCount()));
    const auto current=table->currentIndex();
    if (current.isValid()) details->setPlainText(current.data(Qt::UserRole).toString());
    else if (root.isEmpty()) details->setPlainText("打开工程后可浏览 DUT 端口、指令、激励和测试用例。");
    else details->setPlainText(rows->rowCount()?"没有匹配的记录":"当前工程没有此类记录");
}
} // namespace svut::desktop
