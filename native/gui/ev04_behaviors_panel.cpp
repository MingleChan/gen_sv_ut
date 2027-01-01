#include "gui/ev04_behaviors_panel.hpp"
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace svut::desktop {

using namespace svut::ev04;

struct Ev04BehaviorsPanel::Impl {
    QString projectRoot;
    std::vector<BehaviorItem> items;
    bool funcPresent = false;
    bool codePresent = false;
    std::uint64_t codeHits = 0;
    std::uint64_t codeTotal = 0;
    QString selectedId;
    DraftPreview lastPrev;
    DraftCommitResult lastCom;
    std::function<void()> jumpResults;

    QLabel* funcBadge = nullptr;
    QLabel* codeBadge = nullptr;
    QTableWidget* table = nullptr;
    QPushButton* previewBtn = nullptr;
    QPushButton* commitBtn = nullptr;
    QPushButton* resultsBtn = nullptr;
    QPlainTextEdit* previewBox = nullptr;
    QLabel* statusLbl = nullptr;

    void refreshTableAndBadges() {
        const auto summary = summarize_separated_coverage(items, funcPresent, codePresent, codeHits, codeTotal);
        funcBadge->setText(QStringLiteral("功能检查：") + QString::fromStdString(summary.functional_checks.display_text));
        codeBadge->setText(QStringLiteral("代码覆盖（独立）：") + QString::fromStdString(summary.code_coverage.display_text));

        const QString keepId = selectedId;
        table->blockSignals(true);
        table->setRowCount(static_cast<int>(items.size()));
        int restoreRow = -1;
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const auto& it = items[i];
            const auto qId = QString::fromStdString(it.id);
            if (!keepId.isEmpty() && qId == keepId) restoreRow = i;

            auto* idItem = new QTableWidgetItem(qId);
            idItem->setData(Qt::UserRole, qId);
            table->setItem(i, 0, idItem);
            table->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(it.name)));
            table->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(it.params.parameter_set_id)));
            table->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(state_label_zh(it.state))));
            table->setItem(i, 4, new QTableWidgetItem(
                QString::number(it.stimulated_hits) + QStringLiteral(" / ") + QString::number(it.verified_hits)));
            QString note = QString::fromStdString(it.closure_note.empty() ? it.basis : it.closure_note);
            table->setItem(i, 5, new QTableWidgetItem(note));
        }
        table->blockSignals(false);

        if (restoreRow >= 0) {
            table->selectRow(restoreRow);
            table->setCurrentCell(restoreRow, 0);
            selectedId = keepId;
        } else if (!items.empty() && selectedId.isEmpty()) {
            table->selectRow(0);
            table->setCurrentCell(0, 0);
            selectedId = QString::fromStdString(items.front().id);
        }
        updateButtons();
    }

    const BehaviorItem* currentItem() const {
        for (const auto& it : items) {
            if (QString::fromStdString(it.id) == selectedId) return &it;
        }
        return nullptr;
    }

    void updateButtons() {
        const auto* it = currentItem();
        const bool canPreview = it != nullptr && it->state != BehaviorState::Verified && it->state != BehaviorState::Waived;
        previewBtn->setEnabled(canPreview);
        commitBtn->setEnabled(lastPrev.ok && it != nullptr && lastPrev.behavior_id == it->id);
    }

    void doPreview() {
        const auto* it = currentItem();
        if (!it) {
            lastPrev = {};
            statusLbl->setText(QStringLiteral("请先选择一个未验证行为"));
            updateButtons();
            return;
        }
        lastPrev = preview_gap_draft(*it);
        if (!lastPrev.ok) {
            previewBox->setPlainText(QStringLiteral("无法生成草稿：") + QString::fromStdString(lastPrev.code));
            statusLbl->setText(QStringLiteral("当前行为无需生成草稿：") + QString::fromStdString(lastPrev.code));
        } else {
            QString txt;
            txt += QStringLiteral("目标行为：") + QString::fromStdString(lastPrev.behavior_id) + QStringLiteral("\n");
            txt += QStringLiteral("建议用例：") + QString::fromStdString(lastPrev.case_name) + QStringLiteral("\n");
            txt += QStringLiteral("建议依据：") + QString::fromStdString(lastPrev.basis) + QStringLiteral("\n");
            txt += QStringLiteral("对应独立检查：") + QString::fromStdString(lastPrev.independent_check) + QStringLiteral("\n");
            txt += QStringLiteral("激励草稿：") + QString::fromStdString(lastPrev.stimulus_preview) + QStringLiteral("\n");
            txt += QStringLiteral("独立期望：") + QString::fromStdString(lastPrev.expectation_preview);
            previewBox->setPlainText(txt);
            statusLbl->setText(QStringLiteral("草稿已预览（含依据与对应独立检查），确认后点击生成"));
        }
        updateButtons();
    }

    void doCommit() {
        if (!lastPrev.ok || projectRoot.isEmpty()) {
            statusLbl->setText(QStringLiteral("请先预览有效补测草稿并确保工程路径就绪"));
            return;
        }
        lastCom = commit_gap_draft(projectRoot.toStdString(), lastPrev);
        statusLbl->setText(QString::fromStdString(lastCom.message));
    }
};

Ev04BehaviorsPanel::Ev04BehaviorsPanel(QWidget* parent)
    : QWidget(parent), d(std::make_unique<Impl>()) {
    setObjectName(QStringLiteral("ev04BehaviorsPanel"));
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(10, 10, 10, 10);
    lay->setSpacing(8);

    // Strictly separated functional check vs code coverage summary header
    auto* badgeRow = new QHBoxLayout;
    d->funcBadge = new QLabel(QStringLiteral("功能检查：未采集"), this);
    d->funcBadge->setObjectName(QStringLiteral("ev04FuncCoverageBadge"));
    d->funcBadge->setStyleSheet(QStringLiteral("padding: 4px 10px; border: 1px solid #0F766E; border-radius: 4px; font-weight: 600;"));
    d->codeBadge = new QLabel(QStringLiteral("代码覆盖（独立）：未采集"), this);
    d->codeBadge->setObjectName(QStringLiteral("ev04CodeCoverageBadge"));
    d->codeBadge->setStyleSheet(QStringLiteral("padding: 4px 10px; border: 1px solid #64748B; border-radius: 4px;"));
    badgeRow->addWidget(d->funcBadge);
    badgeRow->addWidget(d->codeBadge);
    badgeRow->addStretch(1);
    lay->addLayout(badgeRow);

    d->table = new QTableWidget(0, 6, this);
    d->table->setObjectName(QStringLiteral("ev04BehaviorsTable"));
    d->table->setHorizontalHeaderLabels(
        {QStringLiteral("行为 ID"), QStringLiteral("行为名称"), QStringLiteral("参数组"),
         QStringLiteral("五态结论"), QStringLiteral("命中 / 已检"), QStringLiteral("依据与检查状态")});
    d->table->setSelectionBehavior(QAbstractItemView::SelectRows);
    d->table->setSelectionMode(QAbstractItemView::SingleSelection);
    d->table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    d->table->verticalHeader()->hide();
    d->table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    d->table->horizontalHeader()->setStretchLastSection(true);
    lay->addWidget(d->table, 2);

    auto* btnRow = new QHBoxLayout;
    d->previewBtn = new QPushButton(QStringLiteral("预览补测草稿"), this);
    d->previewBtn->setObjectName(QStringLiteral("ev04PreviewDraftBtn"));
    d->commitBtn = new QPushButton(QStringLiteral("生成定向补测用例"), this);
    d->commitBtn->setObjectName(QStringLiteral("ev04CommitDraftBtn"));
    d->commitBtn->setEnabled(false);
    d->resultsBtn = new QPushButton(QStringLiteral("前往结果核对"), this);
    d->resultsBtn->setObjectName(QStringLiteral("ev04GoResultsBtn"));
    btnRow->addWidget(d->previewBtn);
    btnRow->addWidget(d->commitBtn);
    btnRow->addWidget(d->resultsBtn);
    btnRow->addStretch(1);
    lay->addLayout(btnRow);

    d->previewBox = new QPlainTextEdit(this);
    d->previewBox->setObjectName(QStringLiteral("ev04DraftPreviewBox"));
    d->previewBox->setReadOnly(true);
    d->previewBox->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    d->previewBox->setMaximumHeight(140);
    d->previewBox->setPlaceholderText(QStringLiteral("选择未验证行为后点击“预览补测草稿”，核对依据与独立检查后再生成用例"));
    lay->addWidget(d->previewBox, 1);

    d->statusLbl = new QLabel(QStringLiteral("仅真实触达并完成独立检查的行为可转“已验证”；代码覆盖与功能检查独立展示"), this);
    d->statusLbl->setObjectName(QStringLiteral("ev04StatusLabel"));
    d->statusLbl->setWordWrap(true);
    lay->addWidget(d->statusLbl);

    connect(d->table, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row >= 0 && row < static_cast<int>(d->items.size())) {
            d->selectedId = QString::fromStdString(d->items[row].id);
        }
        d->updateButtons();
    });
    connect(d->previewBtn, &QPushButton::clicked, this, [this] { d->doPreview(); });
    connect(d->commitBtn, &QPushButton::clicked, this, [this] { d->doCommit(); });
    connect(d->resultsBtn, &QPushButton::clicked, this, [this] {
        if (d->jumpResults) d->jumpResults();
    });
}

Ev04BehaviorsPanel::~Ev04BehaviorsPanel() = default;

void Ev04BehaviorsPanel::setProject(const QString& projectRoot) {
    d->projectRoot = projectRoot;
}

void Ev04BehaviorsPanel::setBehaviors(const std::vector<BehaviorItem>& items,
                                      bool functionalFilePresent,
                                      bool codeCovFilePresent,
                                      std::uint64_t codeHits,
                                      std::uint64_t codeTotal) {
    d->items = items;
    d->funcPresent = functionalFilePresent;
    d->codePresent = codeCovFilePresent;
    d->codeHits = codeHits;
    d->codeTotal = codeTotal;
    for (auto& it : d->items) {
        if (functionalFilePresent) {
            it.state = classify_behavior(it);
        } else if (it.waiver_reason.empty()) {
            it.configured = false;
            it.state = BehaviorState::Unconfigured;
        }
    }
    d->refreshTableAndBadges();
}

MergeOutcome Ev04BehaviorsPanel::applyObservations(const std::vector<BehaviorObservation>& obs,
                                                   bool functionalFilePresent,
                                                   bool codeCovFilePresent,
                                                   std::uint64_t codeHits,
                                                   std::uint64_t codeTotal) {
    d->funcPresent = functionalFilePresent;
    d->codePresent = codeCovFilePresent;
    d->codeHits = codeHits;
    d->codeTotal = codeTotal;
    const auto outcome = merge_behavior_observations(d->items, obs, functionalFilePresent);
    d->statusLbl->setText(QString::fromStdString(outcome.message));
    d->refreshTableAndBadges();
    return outcome;
}

bool Ev04BehaviorsPanel::selectBehaviorById(const QString& behaviorId) {
    for (int i = 0; i < static_cast<int>(d->items.size()); ++i) {
        if (QString::fromStdString(d->items[i].id) == behaviorId) {
            d->selectedId = behaviorId;
            d->table->selectRow(i);
            d->table->setCurrentCell(i, 0);
            d->updateButtons();
            return true;
        }
    }
    return false;
}

QString Ev04BehaviorsPanel::selectedBehaviorId() const { return d->selectedId; }
DraftPreview Ev04BehaviorsPanel::lastPreview() const { return d->lastPrev; }
DraftCommitResult Ev04BehaviorsPanel::lastCommit() const { return d->lastCom; }

SeparatedCoverageSummary Ev04BehaviorsPanel::currentSummary() const {
    return summarize_separated_coverage(d->items, d->funcPresent, d->codePresent, d->codeHits, d->codeTotal);
}

std::vector<BehaviorItem> Ev04BehaviorsPanel::behaviors() const { return d->items; }

void Ev04BehaviorsPanel::setJumpResultsHandler(std::function<void()> fn) {
    d->jumpResults = std::move(fn);
}

} // namespace svut::desktop
