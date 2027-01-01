#include "gui/ev05_source_panel.hpp"
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace svut::desktop {

using namespace svut::ev05;

struct Ev05SourcePanel::Impl {
    SourceLinkRequest lastReq;
    SourceLinkResult lastRes;
    std::function<void(const SourceLinkRequest&)> onReturn;

    QLabel* versionLbl = nullptr;
    QLabel* basisLbl = nullptr;
    QLabel* degradeLbl = nullptr;
    QTableWidget* table = nullptr;
    QPlainTextEdit* snippetBox = nullptr;
    QPushButton* returnBtn = nullptr;

    void render() {
        table->setRowCount(0);
        snippetBox->clear();

        if (!lastRes.ok) {
            versionLbl->setText(QStringLiteral("源码版本：") +
                (lastRes.source_version_label.empty() ? QStringLiteral("未核对") : QString::fromStdString(lastRes.source_version_label)));
            basisLbl->setText(QStringLiteral("映射依据：降级（不伪造行号或成功状态）"));
            degradeLbl->setText(QStringLiteral("已降级：") + QString::fromStdString(lastRes.degrade_reason));
            degradeLbl->setVisible(true);
            return;
        }

        versionLbl->setText(QStringLiteral("源码版本：") + QString::fromStdString(lastRes.source_version_label));
        basisLbl->setText(QStringLiteral("映射依据：") + QString::fromStdString(lastRes.mapping_basis));
        degradeLbl->setVisible(false);

        table->setRowCount(static_cast<int>(lastRes.candidates.size()));
        QString allSnippets;
        for (int i = 0; i < static_cast<int>(lastRes.candidates.size()); ++i) {
            const auto& c = lastRes.candidates[i];
            table->setItem(i, 0, new QTableWidgetItem(QString::number(c.line)));
            table->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(c.confidence_label)));
            table->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(c.mapping_basis)));
            table->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(c.snippet)));
            allSnippets += QStringLiteral("L%1 [%2] %3\n")
                               .arg(c.line)
                               .arg(QString::fromStdString(c.confidence_label),
                                    QString::fromStdString(c.snippet));
        }
        snippetBox->setPlainText(allSnippets.trimmed());
        if (!lastRes.candidates.empty()) {
            table->selectRow(0);
        }
    }
};

Ev05SourcePanel::Ev05SourcePanel(QWidget* parent)
    : QWidget(parent), d(std::make_unique<Impl>()) {
    setObjectName(QStringLiteral("ev05SourcePanel"));
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 4, 6, 4);
    lay->setSpacing(6);

    auto* headRow = new QHBoxLayout;
    d->versionLbl = new QLabel(QStringLiteral("源码版本：未载入"), this);
    d->versionLbl->setObjectName(QStringLiteral("ev05SourceVersion"));
    d->versionLbl->setProperty("svutBadge", "muted");
    d->versionLbl->setWordWrap(true);
    d->returnBtn = new QPushButton(QStringLiteral("返回事件与波形"), this);
    d->returnBtn->setObjectName(QStringLiteral("ev05ReturnBtn"));
    d->returnBtn->setProperty("svutRole", "secondary");
    d->returnBtn->setAutoDefault(false);
    headRow->addWidget(d->versionLbl, 1);
    headRow->addWidget(d->returnBtn);
    lay->addLayout(headRow);

    d->basisLbl = new QLabel(QStringLiteral("映射依据：选择事件字段后只读检索已核对快照"), this);
    d->basisLbl->setObjectName(QStringLiteral("ev05MappingBasis"));
    d->basisLbl->setProperty("svutTone", "muted");
    d->basisLbl->setWordWrap(true);
    lay->addWidget(d->basisLbl);

    d->degradeLbl = new QLabel(this);
    d->degradeLbl->setObjectName(QStringLiteral("ev05DegradeLabel"));
    d->degradeLbl->setProperty("svutTone", "warn");
    d->degradeLbl->setWordWrap(true);
    d->degradeLbl->setVisible(false);
    lay->addWidget(d->degradeLbl);

    d->table = new QTableWidget(0, 4, this);
    d->table->setObjectName(QStringLiteral("ev05CandidateTable"));
    d->table->setHorizontalHeaderLabels(
        {QStringLiteral("行号"), QStringLiteral("置信标注"), QStringLiteral("映射依据"), QStringLiteral("只读源码片段")});
    d->table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    d->table->setSelectionBehavior(QAbstractItemView::SelectRows);
    d->table->verticalHeader()->hide();
    d->table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    d->table->horizontalHeader()->setStretchLastSection(true);
    d->table->setMaximumHeight(130);
    lay->addWidget(d->table);

    d->snippetBox = new QPlainTextEdit(this);
    d->snippetBox->setObjectName(QStringLiteral("ev05SourceSnippet"));
    d->snippetBox->setReadOnly(true);
    d->snippetBox->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    d->snippetBox->setMaximumHeight(96);
    lay->addWidget(d->snippetBox);

    connect(d->returnBtn, &QPushButton::clicked, this, [this] {
        if (d->onReturn) d->onReturn(d->lastReq);
    });
}

Ev05SourcePanel::~Ev05SourcePanel() = default;

void Ev05SourcePanel::inspectSource(const SourceLinkRequest& req) {
    d->lastReq = req;
    d->lastRes = resolve_source_link(req);
    setProperty("ev05SourceState", QString::fromStdString(d->lastRes.state));
    d->render();
}

void Ev05SourcePanel::reset() {
    d->lastReq = {};
    d->lastRes = {};
    setProperty("ev05SourceState", QStringLiteral("IDLE"));
    d->versionLbl->setText(QStringLiteral("源码版本：未载入"));
    d->basisLbl->setText(QStringLiteral("映射依据：选择事件字段后只读检索已核对快照"));
    d->degradeLbl->setVisible(false);
    d->table->setRowCount(0);
    d->snippetBox->clear();
}

SourceLinkResult Ev05SourcePanel::lastResult() const { return d->lastRes; }
SourceLinkRequest Ev05SourcePanel::lastRequest() const { return d->lastReq; }

void Ev05SourcePanel::setReturnHandler(std::function<void(const SourceLinkRequest&)> fn) {
    d->onReturn = std::move(fn);
}

} // namespace svut::desktop
