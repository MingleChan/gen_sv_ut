#include "gui/ev02_rules_panel.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

namespace svut::desktop {

namespace {
QString toQ(const std::string& s) { return QString::fromUtf8(s.data(), static_cast<int>(s.size())); }
std::string fromQ(const QString& s) {
    const auto b = s.toUtf8();
    return std::string(b.constData(), static_cast<size_t>(b.size()));
}
void setStyleProp(QWidget* w, const char* key, const char* value) {
    if (!w) return;
    w->setProperty(key, value);
    if (auto* s = w->style()) {
        s->unpolish(w);
        s->polish(w);
    }
}
} // namespace

struct Ev02RulesPanel::Impl {
    std::function<void()> onOpenPythonTab;

    // Arithmetic restricted rule state
    std::vector<svut::rules::PortSpec> inputs{
        {"a", 13, true},
        {"b", 13, true},
    };
    svut::rules::PortSpec targetOutput{"result", 13, true};
    std::vector<std::map<std::string, int64_t>> rows{
        {{"a", 2000}, {"b", 1000}},
        {{"a", 3000}, {"b", 2000}},
        {{"a", -3000}, {"b", -2000}},
        {{"a", 0}, {"b", -1}},
    };

    // FIFO strategy state
    std::vector<svut::rules::FifoStep> fifoSteps;
    bool customSteps=false;

    // Widgets
    QTabWidget* modeTabs = nullptr;

    QLineEdit* exprEdit = nullptr;
    QLabel* bindingStatus = nullptr;
    QCheckBox* exprBindingConfirmed = nullptr;
    QPushButton* exprPreviewBtn = nullptr;
    QPushButton* exprRunBtn = nullptr;
    QPushButton* openPythonBtn = nullptr;
    QLabel* exprMetaLabel = nullptr;
    QTableWidget* exprTable = nullptr;

    QComboBox* fifoDepth = nullptr;
    QComboBox* fifoFullPolicy = nullptr;
    QComboBox* fifoEmptyPolicy = nullptr;
    QCheckBox* fifoBindingConfirmed = nullptr;
    QPushButton* fifoPreviewBtn = nullptr;
    QPushButton* fifoRunBtn = nullptr;
    QLabel* fifoMetaLabel = nullptr;
    QTableWidget* fifoTable = nullptr;

    QString lastErrCode;
    QString lastSummary;
    svut::rules::ExprEvalResult lastExpr;
    svut::rules::FifoEvalResult lastFifo;

    void updateExprRunGate() {
        const bool ok = exprBindingConfirmed->isChecked() && lastExpr.diag.ok;
        exprRunBtn->setEnabled(ok);
    }

    void updateFifoRunGate() {
        const bool ok = fifoBindingConfirmed->isChecked() && lastFifo.diag.ok;
        fifoRunBtn->setEnabled(ok);
    }

    void runExprPreview(bool requireConfirmed) {
        const bool confirmed = requireConfirmed ? exprBindingConfirmed->isChecked() : true;
        // Preview calculates intermediate widths/bounds even when binding confirmation is pending,
        // while execution strictly blocks unless confirmed!
        lastExpr = svut::rules::evaluate_expression(
            fromQ(exprEdit->text().trimmed()), inputs, targetOutput, rows, confirmed);
        lastErrCode = toQ(lastExpr.diag.code);
        if (!lastExpr.diag.ok) {
            lastSummary = QStringLiteral("[%1] %2").arg(lastErrCode, toQ(lastExpr.diag.message));
            exprMetaLabel->setText(lastSummary);
            setStyleProp(exprMetaLabel, "svutTone", "fail");
            exprTable->setRowCount(0);
            exprRunBtn->setEnabled(false);
            return;
        }
        lastSummary = QStringLiteral("中间位宽：%1-bit %2 [%3..%4] → 目标输出 %5 (%6-bit %7 [%8..%9], %10)")
                          .arg(lastExpr.intermediate_width)
                          .arg(lastExpr.intermediate_signed ? QStringLiteral("signed") : QStringLiteral("unsigned"))
                          .arg(lastExpr.intermediate_min)
                          .arg(lastExpr.intermediate_max)
                          .arg(toQ(targetOutput.name))
                          .arg(lastExpr.output_width)
                          .arg(lastExpr.output_signed ? QStringLiteral("signed") : QStringLiteral("unsigned"))
                          .arg(lastExpr.output_min)
                          .arg(lastExpr.output_max)
                          .arg(toQ(lastExpr.mode));
        if (!exprBindingConfirmed->isChecked()) {
            lastSummary += QStringLiteral(" · 端口绑定未确认（禁止直接执行）");
        }
        exprMetaLabel->setText(lastSummary);
        setStyleProp(exprMetaLabel, "svutTone", "accent");
        exprTable->setRowCount(static_cast<int>(lastExpr.rows.size()));
        for (int i = 0; i < static_cast<int>(lastExpr.rows.size()); ++i) {
            const auto& r = lastExpr.rows[static_cast<size_t>(i)];
            exprTable->setItem(i, 0, new QTableWidgetItem(QString::number(r.at("row").get<int>())));
            exprTable->setItem(i, 1, new QTableWidgetItem(QString::number(r.at("intermediate").get<int64_t>())));
            exprTable->setItem(i, 2, new QTableWidgetItem(QString::number(r.at("expected").get<int64_t>())));
            exprTable->setItem(i, 3, new QTableWidgetItem(toQ(r.at("boundary").get<std::string>())));
        }
        updateExprRunGate();
    }

    void runFifoPreview(bool requireConfirmed) {
        svut::rules::FifoPolicy pol;
        pol.depth = fifoDepth->currentData().toInt();
        pol.full_write = fromQ(fifoFullPolicy->currentData().toString());
        pol.empty_read = fromQ(fifoEmptyPolicy->currentData().toString());
        pol.binding_confirmed = requireConfirmed ? fifoBindingConfirmed->isChecked() : true;
        if (!customSteps) {
            fifoSteps.clear();
            // Default deterministic boundary sequence exercising empty-read, fill, full-write, and wrap
            fifoSteps.push_back({false, true, 0}); // empty read
            for (int i = 0; i < pol.depth + 2; ++i)
                fifoSteps.push_back({true, false, static_cast<uint64_t>(0x10 + i)}); // fill + full write
            fifoSteps.push_back({true, true, 0xAA}); // simultaneous push/pop while full
            for (int i = 0; i < pol.depth + 1; ++i)
                fifoSteps.push_back({false, true, 0}); // drain + wrap + empty read
        }
        lastFifo = svut::rules::evaluate_fifo(pol, fifoSteps);
        lastErrCode = toQ(lastFifo.diag.code);
        if (!lastFifo.diag.ok) {
            lastSummary = QStringLiteral("[%1] %2").arg(lastErrCode, toQ(lastFifo.diag.message));
            fifoMetaLabel->setText(lastSummary);
            setStyleProp(fifoMetaLabel, "svutTone", "fail");
            fifoTable->setRowCount(0);
            fifoRunBtn->setEnabled(false);
            return;
        }
        lastSummary = QStringLiteral("深度 %1 · 满写策略 %2 · 空读策略 %3 · 满写事件 %4 · 空读事件 %5 · 回卷 %6")
                          .arg(pol.depth)
                          .arg(toQ(pol.full_write), toQ(pol.empty_read))
                          .arg(lastFifo.full_write_events)
                          .arg(lastFifo.empty_read_events)
                          .arg(lastFifo.wrap_events);
        if (!fifoBindingConfirmed->isChecked()) {
            lastSummary += QStringLiteral(" · 端口绑定未确认（禁止直接执行）");
        }
        fifoMetaLabel->setText(lastSummary);
        setStyleProp(fifoMetaLabel, "svutTone", "accent");
        fifoTable->setRowCount(static_cast<int>(lastFifo.cycles.size()));
        for (int i = 0; i < static_cast<int>(lastFifo.cycles.size()); ++i) {
            const auto& c = lastFifo.cycles[static_cast<size_t>(i)];
            fifoTable->setItem(i, 0, new QTableWidgetItem(QString::number(c.at("cycle").get<int>())));
            fifoTable->setItem(i, 1, new QTableWidgetItem(
                QStringLiteral("push=%1 pop=%2 din=%3")
                    .arg(c.at("push").get<bool>() ? 1 : 0)
                    .arg(c.at("pop").get<bool>() ? 1 : 0)
                    .arg(c.at("din").get<uint64_t>())));
            fifoTable->setItem(i, 2, new QTableWidgetItem(QString::number(c.at("dout").get<uint64_t>())));
            fifoTable->setItem(i, 3, new QTableWidgetItem(
                QStringLiteral("cnt=%1 wr=%2 rd=%3")
                    .arg(c.at("count").get<int>())
                    .arg(c.at("wr_ptr").get<int>())
                    .arg(c.at("rd_ptr").get<int>())));
            fifoTable->setItem(i, 4, new QTableWidgetItem(toQ(c.at("event").get<std::string>())));
        }
        updateFifoRunGate();
    }
};

Ev02RulesPanel::Ev02RulesPanel(QWidget* parent, std::function<void()> onOpenPythonTab)
    : QWidget(parent), d(std::make_unique<Impl>()) {
    d->onOpenPythonTab = std::move(onOpenPythonTab);
    setObjectName(QStringLiteral("ev02RulesPanel"));
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(4, 4, 4, 4);
    outer->setSpacing(6);

    auto* note = new QLabel(
        QStringLiteral("受限表达式与 FIFO 模板仅依据用户独立输入计算黄金期望，绝不从 DUT 实测自动回填。外部 Python 脚本需在“脚本黄金”中逐次审批。"),
        this);
    note->setProperty("svutTone", "muted");
    note->setWordWrap(true);
    outer->addWidget(note);

    d->modeTabs = new QTabWidget(this);
    d->modeTabs->setObjectName(QStringLiteral("ev02ModeTabs"));
    outer->addWidget(d->modeTabs);

    // Tab 0: Restricted Arithmetic Rules
    auto* exprTab = new QWidget(d->modeTabs);
    exprTab->setObjectName(QStringLiteral("ev02ExprTab"));
    auto* exprLay = new QVBoxLayout(exprTab);
    auto* exprGrid = new QGridLayout;
    exprGrid->addWidget(new QLabel(QStringLiteral("受限规则表达式"), exprTab), 0, 0);
    d->exprEdit = new QLineEdit(QStringLiteral("sat_signed(a + b, 13)"), exprTab);
    d->exprEdit->setObjectName(QStringLiteral("ev02ExprEdit"));
    d->exprEdit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    exprGrid->addWidget(d->exprEdit, 0, 1);

    d->bindingStatus = new QLabel(QStringLiteral("独立演示：a(13b signed), b(13b signed) → result(13b signed)"), exprTab);
    d->bindingStatus->setObjectName(QStringLiteral("ev02BindingStatus"));
    d->bindingStatus->setProperty("svutTone", "muted");
    exprGrid->addWidget(d->bindingStatus, 1, 0, 1, 2);

    d->exprBindingConfirmed = new QCheckBox(QStringLiteral("已人工核对端口与位宽绑定"), exprTab);
    d->exprBindingConfirmed->setObjectName(QStringLiteral("ev02BindingConfirmed"));
    d->exprBindingConfirmed->setChecked(false);
    exprGrid->addWidget(d->exprBindingConfirmed, 2, 0, 1, 2);
    exprLay->addLayout(exprGrid);

    auto* exprBtns = new QHBoxLayout;
    d->exprPreviewBtn = new QPushButton(QStringLiteral("预览中间位宽与边界"), exprTab);
    d->exprPreviewBtn->setObjectName(QStringLiteral("ev02ExprPreviewBtn"));
    d->exprPreviewBtn->setProperty("svutRole", "secondary");
    d->exprRunBtn = new QPushButton(QStringLiteral("按独立样本执行"), exprTab);
    d->exprRunBtn->setObjectName(QStringLiteral("ev02ExprRunBtn"));
    d->exprRunBtn->setProperty("svutRole", "primary");
    d->exprRunBtn->setEnabled(false);
    d->openPythonBtn = new QPushButton(QStringLiteral("外部 Python 脚本（需逐次授权）…"), exprTab);
    d->openPythonBtn->setObjectName(QStringLiteral("ev02OpenPythonBtn"));
    exprBtns->addWidget(d->exprPreviewBtn);
    exprBtns->addWidget(d->exprRunBtn);
    exprBtns->addWidget(d->openPythonBtn);
    exprBtns->addStretch(1);
    exprLay->addLayout(exprBtns);

    d->exprMetaLabel = new QLabel(exprTab);
    d->exprMetaLabel->setObjectName(QStringLiteral("ev02ExprMetaLabel"));
    d->exprMetaLabel->setWordWrap(true);
    exprLay->addWidget(d->exprMetaLabel);

    d->exprTable = new QTableWidget(0, 4, exprTab);
    d->exprTable->setObjectName(QStringLiteral("ev02ExprTable"));
    d->exprTable->setHorizontalHeaderLabels(
        {QStringLiteral("行"), QStringLiteral("中间精确值"), QStringLiteral("独立期望值"), QStringLiteral("边界状态")});
    d->exprTable->verticalHeader()->hide();
    d->exprTable->horizontalHeader()->setStretchLastSection(true);
    d->exprTable->setMaximumHeight(140);
    exprLay->addWidget(d->exprTable);
    d->modeTabs->addTab(exprTab, QStringLiteral("有符号饱和/算术规则"));

    // Tab 1: FIFO Strategy Template
    auto* fifoTab = new QWidget(d->modeTabs);
    fifoTab->setObjectName(QStringLiteral("ev02FifoTab"));
    auto* fifoLay = new QVBoxLayout(fifoTab);
    auto* fifoGrid = new QGridLayout;
    fifoGrid->addWidget(new QLabel(QStringLiteral("FIFO 深度"), fifoTab), 0, 0);
    d->fifoDepth = new QComboBox(fifoTab);
    d->fifoDepth->setObjectName(QStringLiteral("ev02FifoDepth"));
    d->fifoDepth->addItem(QStringLiteral("深度 1"), 1);
    d->fifoDepth->addItem(QStringLiteral("深度 3"), 3);
    d->fifoDepth->addItem(QStringLiteral("深度 16"), 16);
    d->fifoDepth->setCurrentIndex(1);
    fifoGrid->addWidget(d->fifoDepth, 0, 1);

    fifoGrid->addWidget(new QLabel(QStringLiteral("满写策略"), fifoTab), 1, 0);
    d->fifoFullPolicy = new QComboBox(fifoTab);
    d->fifoFullPolicy->setObjectName(QStringLiteral("ev02FifoFullPolicy"));
    d->fifoFullPolicy->addItem(QStringLiteral("满时忽略写入 (ignore_drop)"), QStringLiteral("ignore_drop"));
    d->fifoFullPolicy->addItem(QStringLiteral("满时同拍读写放行 (simultaneous_push_pop)"), QStringLiteral("simultaneous_push_pop"));
    d->fifoFullPolicy->addItem(QStringLiteral("满写报错 (reject_error)"), QStringLiteral("reject_error"));
    fifoGrid->addWidget(d->fifoFullPolicy, 1, 1);

    fifoGrid->addWidget(new QLabel(QStringLiteral("空读策略"), fifoTab), 2, 0);
    d->fifoEmptyPolicy = new QComboBox(fifoTab);
    d->fifoEmptyPolicy->setObjectName(QStringLiteral("ev02FifoEmptyPolicy"));
    d->fifoEmptyPolicy->addItem(QStringLiteral("空时忽略读出 (ignore_noop)"), QStringLiteral("ignore_noop"));
    d->fifoEmptyPolicy->addItem(QStringLiteral("空读输出置零 (hold_zero)"), QStringLiteral("hold_zero"));
    d->fifoEmptyPolicy->addItem(QStringLiteral("空读报错 (reject_error)"), QStringLiteral("reject_error"));
    fifoGrid->addWidget(d->fifoEmptyPolicy, 2, 1);

    d->fifoBindingConfirmed = new QCheckBox(QStringLiteral("已人工核对 FIFO 端口与策略绑定"), fifoTab);
    d->fifoBindingConfirmed->setObjectName(QStringLiteral("ev02FifoBindingConfirmed"));
    d->fifoBindingConfirmed->setChecked(false);
    fifoGrid->addWidget(d->fifoBindingConfirmed, 3, 0, 1, 2);
    fifoLay->addLayout(fifoGrid);

    auto* fifoBtns = new QHBoxLayout;
    d->fifoPreviewBtn = new QPushButton(QStringLiteral("预览 FIFO 状态与回卷"), fifoTab);
    d->fifoPreviewBtn->setObjectName(QStringLiteral("ev02FifoPreviewBtn"));
    d->fifoPreviewBtn->setProperty("svutRole", "secondary");
    d->fifoRunBtn = new QPushButton(QStringLiteral("按独立样本执行 FIFO 检查"), fifoTab);
    d->fifoRunBtn->setObjectName(QStringLiteral("ev02FifoRunBtn"));
    d->fifoRunBtn->setProperty("svutRole", "primary");
    d->fifoRunBtn->setEnabled(false);
    fifoBtns->addWidget(d->fifoPreviewBtn);
    fifoBtns->addWidget(d->fifoRunBtn);
    fifoBtns->addStretch(1);
    fifoLay->addLayout(fifoBtns);

    d->fifoMetaLabel = new QLabel(fifoTab);
    d->fifoMetaLabel->setObjectName(QStringLiteral("ev02FifoMetaLabel"));
    d->fifoMetaLabel->setWordWrap(true);
    fifoLay->addWidget(d->fifoMetaLabel);

    d->fifoTable = new QTableWidget(0, 5, fifoTab);
    d->fifoTable->setObjectName(QStringLiteral("ev02FifoTable"));
    d->fifoTable->setHorizontalHeaderLabels(
        {QStringLiteral("拍"), QStringLiteral("输入操作"), QStringLiteral("期望 dout"),
         QStringLiteral("指针/占用"), QStringLiteral("策略事件")});
    d->fifoTable->verticalHeader()->hide();
    d->fifoTable->horizontalHeader()->setStretchLastSection(true);
    d->fifoTable->setMaximumHeight(140);
    fifoLay->addWidget(d->fifoTable);
    d->modeTabs->addTab(fifoTab, QStringLiteral("FIFO 独立策略演示 (1/3/16)"));

    connect(d->exprEdit,&QLineEdit::textEdited,this,[this]{
        d->lastExpr={};d->updateExprRunGate();d->exprTable->setRowCount(0);d->exprMetaLabel->clear();
    });
    connect(d->exprPreviewBtn, &QPushButton::clicked, this, [this] { d->runExprPreview(false); });
    connect(d->exprRunBtn, &QPushButton::clicked, this, [this] { d->runExprPreview(true); });
    connect(d->exprBindingConfirmed, &QCheckBox::toggled, this, [this] { d->updateExprRunGate(); });
    connect(d->openPythonBtn, &QPushButton::clicked, this, [this] {
        if (d->onOpenPythonTab) d->onOpenPythonTab();
    });
    connect(d->fifoPreviewBtn, &QPushButton::clicked, this, [this] { d->runFifoPreview(false); });
    connect(d->fifoRunBtn, &QPushButton::clicked, this, [this] { d->runFifoPreview(true); });
    connect(d->fifoBindingConfirmed, &QCheckBox::toggled, this, [this] { d->updateFifoRunGate(); });
}

Ev02RulesPanel::~Ev02RulesPanel() = default;

QString Ev02RulesPanel::lastErrorCode() const { return d->lastErrCode; }
QString Ev02RulesPanel::lastPreviewSummary() const { return d->lastSummary; }
svut::rules::ExprEvalResult Ev02RulesPanel::lastExprResult() const { return d->lastExpr; }
svut::rules::FifoEvalResult Ev02RulesPanel::lastFifoResult() const { return d->lastFifo; }

void Ev02RulesPanel::setPortsAndRows(const std::vector<svut::rules::PortSpec>& inputs,
                                     const svut::rules::PortSpec& targetOutput,
                                     const std::vector<std::map<std::string, int64_t>>& rows) {
    d->exprBindingConfirmed->setChecked(false);
    d->fifoBindingConfirmed->setChecked(false);
    d->lastExpr={};
    d->exprTable->setRowCount(0);
    d->exprMetaLabel->clear();
    d->updateExprRunGate();
    d->inputs = inputs;
    d->targetOutput = targetOutput;
    d->rows = rows;
    for(QWidget* control:std::initializer_list<QWidget*>{d->exprBindingConfirmed,d->exprPreviewBtn,d->exprEdit})
        control->setEnabled(!rows.empty());
    if(rows.empty()){
        d->bindingStatus->setText(QStringLiteral("未绑定 · 请先保存单输出的输入与期望表，或使用协议激励快速配置。"));
        d->bindingStatus->setWordWrap(true);
        d->exprEdit->clear();
        return;
    }
    QStringList parts;
    for (const auto& p : inputs)
        parts << QStringLiteral("%1(%2b %3)").arg(toQ(p.name)).arg(p.width).arg(p.is_signed ? QStringLiteral("signed") : QStringLiteral("unsigned"));
    d->bindingStatus->setText(QStringLiteral("当前绑定：%1 → %2(%3b %4)")
                                  .arg(parts.join(QStringLiteral(", ")), toQ(targetOutput.name))
                                  .arg(targetOutput.width)
                                  .arg(targetOutput.is_signed ? QStringLiteral("signed") : QStringLiteral("unsigned")));
}

void Ev02RulesPanel::applyPortRenames(const std::map<std::string, std::string>& renames) {
    for (auto& p : d->inputs) {
        if (auto it = renames.find(p.name); it != renames.end()) p.name = it->second;
    }
    if (auto it = renames.find(d->targetOutput.name); it != renames.end())
        d->targetOutput.name = it->second;
    for (auto& row : d->rows) {
        std::map<std::string, int64_t> updated;
        for (const auto& [k, v] : row) {
            auto it = renames.find(k);
            updated[it != renames.end() ? it->second : k] = v;
        }
        row = std::move(updated);
    }
    d->exprEdit->setText(toQ(svut::rules::migrate_expression_ports(fromQ(d->exprEdit->text()), renames)));
    // Port rename MUST unconfirm binding so user cannot execute without explicit confirmation!
    d->exprBindingConfirmed->setChecked(false);
    d->exprRunBtn->setEnabled(false);
    setPortsAndRows(d->inputs, d->targetOutput, d->rows);
}

void Ev02RulesPanel::setFifoSteps(const std::vector<svut::rules::FifoStep>& steps) {
    d->customSteps=!steps.empty();
    d->fifoSteps = steps;
}

} // namespace svut::desktop
