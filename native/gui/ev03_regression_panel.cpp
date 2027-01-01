#include "gui/ev03_regression_panel.hpp"
#include "core/sv_text.hpp"
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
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
QString sigSummary(const svut::ev03::FailureSignature& s) {
    return QStringLiteral("%1 · %2 · field=%3 · exp=%4 · act=%5 · beat=%6")
        .arg(toQ(s.kind), toQ(s.result), toQ(s.field), toQ(s.expected), toQ(s.actual))
        .arg(s.beat);
}
} // namespace

struct Ev03RegressionDialog::Impl {
    QString projectRoot;
    svut::ev03::SaveRegressionRequest candidate;
    svut::ev03::SelectivePlanRequest selReq;
    QString qualification = QStringLiteral("LIMITED");

    QTabWidget* tabs = nullptr;

    // Tab 0: Save shrunk failure as regression case
    QLabel* beforeSigLbl = nullptr;
    QLabel* afterSigLbl = nullptr;
    QLabel* sigMatchLbl = nullptr;
    QLabel* shrinkMetaLbl = nullptr;
    QLineEdit* caseNameEdit = nullptr;
    QLineEdit* fixRecordEdit = nullptr;
    QPushButton* saveBtn = nullptr;
    QLabel* saveStatusLbl = nullptr;
    QTableWidget* savedTable = nullptr;

    // Tab 1: Impact-based selective testing
    QLabel* depWarningLbl = nullptr;
    QLabel* scopeBadgeLbl = nullptr;
    QListWidget* affectedList = nullptr;
    QPushButton* planBtn = nullptr;
    QLabel* selectiveVerdictLbl = nullptr;

    QString lastCode;
    svut::ev03::SelectivePlanResult lastPlan;
    svut::ev03::VerdictPresentation lastVerdict;

    void refreshSavedTable() {
        const auto reg = svut::ev03::list_saved_regressions(svut::sv::path_from_utf8(fromQ(projectRoot)));
        const auto& cases = reg.at("cases");
        savedTable->setRowCount(static_cast<int>(cases.size()));
        for (int i = 0; i < static_cast<int>(cases.size()); ++i) {
            const auto& c = cases[static_cast<size_t>(i)];
            savedTable->setItem(i, 0, new QTableWidgetItem(toQ(c.value("case_name", std::string()))));
            savedTable->setItem(i, 1, new QTableWidgetItem(toQ(c.value("scenario_id", std::string()))));
            savedTable->setItem(i, 2, new QTableWidgetItem(toQ(c.value("seed", std::string()))));
            savedTable->setItem(i, 3, new QTableWidgetItem(
                QStringLiteral("%1 → %2 拍").arg(c.value("original_rows", 0)).arg(c.value("shrunk_rows", 0))));
            savedTable->setItem(i, 4, new QTableWidgetItem(toQ(c.value("fix_record_id", std::string()))));
        }
    }

    void updateCandidateUi() {
        beforeSigLbl->setText(sigSummary(candidate.before_signature));
        afterSigLbl->setText(sigSummary(candidate.after_signature));
        const bool same = (candidate.before_signature == candidate.after_signature);
        const bool done = (candidate.shrink_state == "DONE");
        const bool eligible = done && same && candidate.shrunk_rows > 0 &&
                              !candidate.independent_expectation_content.empty();

        if (!done) {
            sigMatchLbl->setText(QStringLiteral("状态异常：%1（超时或未完成，不可保存为成功回归）")
                                     .arg(toQ(candidate.shrink_state)));
            setStyleProp(sigMatchLbl, "svutTone", "fail");
        } else if (!same) {
            sigMatchLbl->setText(QStringLiteral("签名漂移：缩减前后失败签名不一致，禁止保存"));
            setStyleProp(sigMatchLbl, "svutTone", "fail");
        } else {
            sigMatchLbl->setText(QStringLiteral("签名一致：已核对同一失败签名，原失败保持只读"));
            setStyleProp(sigMatchLbl, "svutTone", "accent");
        }
        shrinkMetaLbl->setText(
            QStringLiteral("场景身份：%1 · 种子：%2 · 缩减：%3 → %4 拍 · 父失败：%5（只读）")
                .arg(toQ(candidate.scenario_id), toQ(candidate.seed))
                .arg(candidate.original_rows)
                .arg(candidate.shrunk_rows)
                .arg(toQ(candidate.parent_failure_run_id)));
        caseNameEdit->setText(toQ(candidate.case_name));
        fixRecordEdit->setText(toQ(candidate.fix_record_id));
        saveBtn->setEnabled(eligible);
    }

    void doSave() {
        candidate.project_root = svut::sv::path_from_utf8(fromQ(projectRoot));
        candidate.case_name = fromQ(caseNameEdit->text().trimmed());
        candidate.fix_record_id = fromQ(fixRecordEdit->text().trimmed());
        const auto res = svut::ev03::save_shrunk_regression(candidate);
        lastCode = toQ(res.code);
        saveStatusLbl->setText(QStringLiteral("[%1] %2").arg(lastCode, toQ(res.message)));
        setStyleProp(saveStatusLbl, "svutTone", res.ok ? "accent" : "fail");
        if (res.ok) refreshSavedTable();
    }

    void doPlanSelective() {
        lastPlan = svut::ev03::plan_selective_tests(selReq);
        // A plan (including a fallback to all cases) is never an execution receipt.
        lastVerdict = {"NOT_RUN", "未执行 · 仅计算了选测集合", false};
        if (lastPlan.fallback_to_full) {
            depWarningLbl->setText(toQ(lastPlan.warning));
            setStyleProp(depWarningLbl, "svutTone", "warn");
            scopeBadgeLbl->setText(QStringLiteral("执行范围：全量回退（%1 项）").arg(lastPlan.selected_cases.size()));
            setStyleProp(scopeBadgeLbl, "svutBadge", "warn");
        } else {
            depWarningLbl->setText(QStringLiteral("依赖映射完整，已选出全部已知受影响用例。"));
            setStyleProp(depWarningLbl, "svutTone", "accent");
            scopeBadgeLbl->setText(QStringLiteral("执行范围：局部选测（%1 / %2 项 · 非全量）")
                                       .arg(lastPlan.selected_cases.size())
                                       .arg(selReq.all_cases.size()));
            setStyleProp(scopeBadgeLbl, "svutBadge", "accent");
        }
        affectedList->clear();
        for (const auto& c : lastPlan.selected_cases) affectedList->addItem(toQ(c));
        selectiveVerdictLbl->setText(toQ(lastVerdict.label));
    }
};

Ev03RegressionDialog::Ev03RegressionDialog(const QString& projectRoot, QWidget* parent)
    : QDialog(parent), d(std::make_unique<Impl>()) {
    d->projectRoot = projectRoot;
    setObjectName(QStringLiteral("ev03RegressionDialog"));
    setWindowTitle(QStringLiteral("保存缩减失败为回归与按影响选测"));
    resize(780, 560);

    auto* rootLay = new QVBoxLayout(this);
    rootLay->setContentsMargins(16, 14, 16, 14);
    rootLay->setSpacing(10);

    d->tabs = new QTabWidget(this);
    d->tabs->setObjectName(QStringLiteral("ev03Tabs"));
    rootLay->addWidget(d->tabs, 1);

    // Tab 0: Save shrunk failure as regression case
    auto* saveTab = new QWidget(d->tabs);
    saveTab->setObjectName(QStringLiteral("ev03SaveTab"));
    auto* saveLay = new QVBoxLayout(saveTab);

    auto* sigGrid = new QGridLayout;
    sigGrid->addWidget(new QLabel(QStringLiteral("缩减前失败签名"), saveTab), 0, 0);
    d->beforeSigLbl = new QLabel(QStringLiteral("—"), saveTab);
    d->beforeSigLbl->setObjectName(QStringLiteral("ev03BeforeSig"));
    d->beforeSigLbl->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    sigGrid->addWidget(d->beforeSigLbl, 0, 1);

    sigGrid->addWidget(new QLabel(QStringLiteral("缩减后失败签名"), saveTab), 1, 0);
    d->afterSigLbl = new QLabel(QStringLiteral("—"), saveTab);
    d->afterSigLbl->setObjectName(QStringLiteral("ev03AfterSig"));
    d->afterSigLbl->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    sigGrid->addWidget(d->afterSigLbl, 1, 1);

    d->sigMatchLbl = new QLabel(QStringLiteral("等待载入缩减结果"), saveTab);
    d->sigMatchLbl->setObjectName(QStringLiteral("ev03SigMatchLabel"));
    d->sigMatchLbl->setProperty("svutTone", "muted");
    sigGrid->addWidget(d->sigMatchLbl, 2, 0, 1, 2);

    d->shrinkMetaLbl = new QLabel(saveTab);
    d->shrinkMetaLbl->setObjectName(QStringLiteral("ev03ShrinkMeta"));
    d->shrinkMetaLbl->setProperty("svutTone", "muted");
    d->shrinkMetaLbl->setWordWrap(true);
    sigGrid->addWidget(d->shrinkMetaLbl, 3, 0, 1, 2);

    sigGrid->addWidget(new QLabel(QStringLiteral("回归用例名称"), saveTab), 4, 0);
    d->caseNameEdit = new QLineEdit(saveTab);
    d->caseNameEdit->setObjectName(QStringLiteral("ev03CaseName"));
    sigGrid->addWidget(d->caseNameEdit, 4, 1);

    sigGrid->addWidget(new QLabel(QStringLiteral("关联修复记录（可选）"), saveTab), 5, 0);
    d->fixRecordEdit = new QLineEdit(saveTab);
    d->fixRecordEdit->setObjectName(QStringLiteral("ev03FixRecord"));
    sigGrid->addWidget(d->fixRecordEdit, 5, 1);
    saveLay->addLayout(sigGrid);

    auto* saveRow = new QHBoxLayout;
    d->saveBtn = new QPushButton(QStringLiteral("保存为回归用例"), saveTab);
    d->saveBtn->setObjectName(QStringLiteral("ev03SaveBtn"));
    d->saveBtn->setProperty("svutRole", "primary");
    d->saveBtn->setEnabled(false);
    saveRow->addWidget(d->saveBtn);
    saveRow->addStretch(1);
    saveLay->addLayout(saveRow);

    d->saveStatusLbl = new QLabel(saveTab);
    d->saveStatusLbl->setObjectName(QStringLiteral("ev03SaveStatus"));
    d->saveStatusLbl->setWordWrap(true);
    saveLay->addWidget(d->saveStatusLbl);

    d->savedTable = new QTableWidget(0, 5, saveTab);
    d->savedTable->setObjectName(QStringLiteral("ev03SavedTable"));
    d->savedTable->setHorizontalHeaderLabels(
        {QStringLiteral("用例名"), QStringLiteral("场景身份"), QStringLiteral("种子"),
         QStringLiteral("拍数缩减"), QStringLiteral("修复关联")});
    d->savedTable->verticalHeader()->hide();
    d->savedTable->horizontalHeader()->setStretchLastSection(true);
    d->savedTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    saveLay->addWidget(d->savedTable, 1);
    d->tabs->addTab(saveTab, QStringLiteral("保存缩减失败为回归"));

    // Tab 1: Impact-based selective testing
    auto* selTab = new QWidget(d->tabs);
    selTab->setObjectName(QStringLiteral("ev03SelectiveTab"));
    auto* selLay = new QVBoxLayout(selTab);

    d->depWarningLbl = new QLabel(QStringLiteral("尚未计算选测集合"), selTab);
    d->depWarningLbl->setObjectName(QStringLiteral("ev03DepWarning"));
    d->depWarningLbl->setProperty("svutTone", "muted");
    d->depWarningLbl->setWordWrap(true);
    selLay->addWidget(d->depWarningLbl);

    d->scopeBadgeLbl = new QLabel(QStringLiteral("执行范围：未计算"), selTab);
    d->scopeBadgeLbl->setObjectName(QStringLiteral("ev03ScopeBadge"));
    d->scopeBadgeLbl->setProperty("svutBadge", "muted");
    selLay->addWidget(d->scopeBadgeLbl);

    d->affectedList = new QListWidget(selTab);
    d->affectedList->setObjectName(QStringLiteral("ev03AffectedList"));
    selLay->addWidget(d->affectedList, 1);

    auto* selRow = new QHBoxLayout;
    d->planBtn = new QPushButton(QStringLiteral("计算受影响选测集合"), selTab);
    d->planBtn->setObjectName(QStringLiteral("ev03PlanBtn"));
    d->planBtn->setProperty("svutRole", "primary");
    selRow->addWidget(d->planBtn);
    selRow->addStretch(1);
    selLay->addLayout(selRow);

    d->selectiveVerdictLbl = new QLabel(selTab);
    d->selectiveVerdictLbl->setObjectName(QStringLiteral("ev03SelectiveVerdict"));
    d->selectiveVerdictLbl->setWordWrap(true);
    selLay->addWidget(d->selectiveVerdictLbl);
    d->tabs->addTab(selTab, QStringLiteral("按影响选测"));

    auto* closeBtn = new QPushButton(QStringLiteral("关闭"), this);
    closeBtn->setObjectName(QStringLiteral("ev03CloseBtn"));
    rootLay->addWidget(closeBtn, 0, Qt::AlignRight);

    connect(d->saveBtn, &QPushButton::clicked, this, [this] { d->doSave(); });
    connect(d->planBtn, &QPushButton::clicked, this, [this] { d->doPlanSelective(); });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    d->refreshSavedTable();
}

Ev03RegressionDialog::~Ev03RegressionDialog() = default;

void Ev03RegressionDialog::setShrinkCandidate(const svut::ev03::SaveRegressionRequest& req) {
    d->candidate = req;
    d->updateCandidateUi();
}

void Ev03RegressionDialog::setSelectiveInputs(const svut::ev03::SelectivePlanRequest& req,
                                              const QString& qualification) {
    d->selReq = req;
    d->qualification = qualification;
}

QString Ev03RegressionDialog::lastSaveCode() const { return d->lastCode; }
svut::ev03::SelectivePlanResult Ev03RegressionDialog::lastSelectivePlan() const { return d->lastPlan; }
svut::ev03::VerdictPresentation Ev03RegressionDialog::lastVerdict() const { return d->lastVerdict; }

void showEv03RegressionDialog(QWidget* parent, const QString& projectRoot) {
    Ev03RegressionDialog dlg(projectRoot, parent);
    dlg.exec();
}

} // namespace svut::desktop
