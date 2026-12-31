#include "gui/evidence_verify_dialog.hpp"

#include "core/sv_text.hpp"
#include "sim/evidence_bundle.hpp"
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace svut::desktop {
namespace {
using Json = evidence_bundle::Json;

QString text(const Json& value) {
    return value.is_string() ? QString::fromStdString(value.get_ref<const std::string&>()) : QString{};
}

QString field(const Json& object, const char* key) {
    const auto item = object.find(key);
    return item == object.end() ? QString{} : text(*item);
}

QStringList list(const Json& object, const char* key) {
    const auto item = object.find(key);
    QStringList values;
    if (item != object.end() && item->is_array())
        for (const auto& value : *item)
            if (value.is_string())
                values.append(text(value));
    return values;
}

QString historicalText(const Json& report) {
    const auto& history = report.at("historical");
    if (!history.is_object() || !history.contains("judgment"))
        return QStringLiteral("未知 · 未取得可信历史清单");
    const auto& judge = history.at("judgment");
    QStringList lines;
    const auto identity = QStringList{field(history, "run_id"), field(history, "case"), field(history, "seed")};
    for (const auto& value : identity)
        if (!value.isEmpty())
            lines.append(value);
    QStringList status;
    for (const auto& [key, label] : std::initializer_list<std::pair<const char*, QString>>{
             {"status", "判定"}, {"execution", "执行"}, {"audit", "审计"}, {"qualification", "资格"}}) {
        const auto value = field(judge, key);
        if (!value.isEmpty())
            status.append(label + " " + value);
    }
    if (judge.contains("formal_pass") && judge.at("formal_pass").is_boolean())
        status.append(judge.at("formal_pass") == true ? "原记录正式通过" : "原记录无正式通过");
    const auto verdict = status.join(" · ");
    return lines.isEmpty() ? verdict : lines.join(" · ") + "\n" + verdict;
}

QString statusText(const QString& value, const QString& name) {
    return name + " · " + value;
}

struct Verification {
    Json report;
    bool manifestMissing;
};

} // namespace

EvidenceVerifyDialog::EvidenceVerifyDialog(QWidget* parent) : QDialog(parent) {
    setObjectName("gp01VerifyDialog");
    setWindowTitle("核验证据包");
    setAcceptDrops(true);
    const auto space = (parent ? parent->screen() : screen())->availableGeometry().size();
    resize(QSize(810, 620).boundedTo(space - QSize(24, 56)));
    auto* layout = new QVBoxLayout(this);
    auto* instructions = new QLabel("选择或拖入已解压的证据包目录，自动只读核对其中的文件摘要与历史原判（绝不写入源目录或执行包内命令）。");
    instructions->setWordWrap(true);
    layout->addWidget(instructions);

    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    const auto label = [](const char* name, const QString& initial) {
        auto* item = new QLabel(initial);
        item->setObjectName(name);
        item->setTextFormat(Qt::PlainText);
        item->setTextInteractionFlags(Qt::TextSelectableByMouse);
        item->setWordWrap(true);
        return item;
    };

    auto* selection = new QHBoxLayout;
    // Keep long package paths selectable without expanding the form
    // beyond the screen or pushing the verification controls off it.
    directory = new QLineEdit;
    directory->setObjectName("gp01Directory");
    directory->setAccessibleName("已选择的证据目录，只读");
    directory->setReadOnly(true);
    directory->setPlaceholderText("尚未选择（可拖入已解压目录）");
    choose = new QPushButton("选择目录…");
    choose->setObjectName("gp01ChooseDirectory");
    selection->addWidget(directory, 1);
    selection->addWidget(choose);
    form->addRow("证据目录", selection);
    historical = label("gp01Historical", "未核验");
    integrity = label("gp01Integrity", "未核验");
    replay = label("gp01ReplayQualification", "未核验");
    form->addRow("历史原判", historical);
    form->addRow("文件完整性", integrity);
    form->addRow("复现资格", replay);
    layout->addLayout(form);

    auto* missingLabel = new QLabel("缺失依赖与核验详情");
    dependencies = new QPlainTextEdit;
    dependencies->setObjectName("gp01Dependencies");
    dependencies->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    dependencies->setReadOnly(true);
    dependencies->setPlaceholderText("核验后列出缺失、修改或额外的文件，以及复现条件。");
    dependencies->setMinimumHeight(4 * dependencies->fontMetrics().lineSpacing() + 8);
    missingLabel->setBuddy(dependencies);
    layout->addWidget(missingLabel);
    layout->addWidget(dependencies, 1);

    rawToggle = new QToolButton;
    rawToggle->setObjectName("gp01RawToggle");
    rawToggle->setText("原始核验 JSON");
    rawToggle->setCheckable(true);
    rawToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    rawToggle->setArrowType(Qt::RightArrow);
    rawToggle->setEnabled(false);
    layout->addWidget(rawToggle, 0, Qt::AlignLeft);
    original = new QPlainTextEdit;
    original->setObjectName("gp01OriginalJson");
    original->setAccessibleName("原始核验 JSON，只读");
    original->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    original->setReadOnly(true);
    original->setLineWrapMode(QPlainTextEdit::NoWrap);
    original->setMinimumHeight(4 * original->fontMetrics().lineSpacing() + 8);
    original->hide();
    layout->addWidget(original, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto* close = buttons->button(QDialogButtonBox::Close);
    close->setObjectName("gp01Close");
    close->setText("关闭");
    close->setAutoDefault(false);
    layout->addWidget(buttons);

    connect(choose, &QPushButton::clicked, this, &EvidenceVerifyDialog::chooseDirectory);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(rawToggle, &QToolButton::toggled, this, [this](bool shown) {
        rawToggle->setArrowType(shown ? Qt::DownArrow : Qt::RightArrow);
        original->setVisible(shown);
    });
    choose->setFocus();
}

void EvidenceVerifyDialog::dragEnterEvent(QDragEnterEvent* event) {
    if (choose->isEnabled() && event->mimeData()->hasUrls()) {
        for (const auto& url : event->mimeData()->urls()) {
            if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isDir()) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    QDialog::dragEnterEvent(event);
}

void EvidenceVerifyDialog::dropEvent(QDropEvent* event) {
    if (choose->isEnabled() && event->mimeData()->hasUrls()) {
        for (const auto& url : event->mimeData()->urls()) {
            const auto path = url.toLocalFile();
            if (url.isLocalFile() && QFileInfo(path).isDir()) {
                event->acceptProposedAction();
                verifyDirectory(path);
                return;
            }
        }
    }
    QDialog::dropEvent(event);
}

void EvidenceVerifyDialog::chooseDirectory() {
    const auto path = QFileDialog::getExistingDirectory(this, "选择已解压的证据包目录", selectedDirectory,
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (path.isEmpty())
        return;
    verifyDirectory(path);
}

void EvidenceVerifyDialog::verifyDirectory(const QString& path) {
    selectedDirectory = path;
    directory->setText(path);
    choose->setEnabled(false);
    rawToggle->setChecked(false);
    rawToggle->setEnabled(false);
    original->clear();
    dependencies->clear();
    historical->setText("待核验");
    integrity->setText("正在核对清单和文件摘要…");
    replay->setText("待核验");

    auto* watch = new QFutureWatcher<Verification>(this);
    connect(watch, &QFutureWatcher<Verification>::finished, this, [this, watch] {
        const auto result = watch->result();
        watch->deleteLater();
        const auto& report = result.report;
        const auto validity = field(report, "integrity");
        const auto capability = field(report, "replay_qualification");
        const auto scope = field(report, "self_containment");

        historical->setText(historicalText(report));
        integrity->setText(statusText(validity, validity == "VERIFIED" ? "已核对" :
            validity == "INCOMPLETE" ? "缺少清单所列文件" : "无效"));
        auto qualification = statusText(capability, capability == "INPUTS_VERIFIED_TOOL_REQUIRED" ?
            "输入已核对，仍需兼容工具与执行条件" : "复现条件未满足");
        if (scope == "DIAGNOSTIC_ONLY")
            qualification += "\n诊断包仅供检查历史问题";
        else if (scope == "NEEDS_EXTERNAL")
            qualification += "\n工程或执行条件需外部补齐";
        else if (scope == "SELF_CONTAINED_INPUTS" && validity == "VERIFIED")
            qualification += "\n已验证自包含输入清单";
        replay->setText(qualification);

        QStringList problems;
        if (result.manifestMissing)
            problems.append("缺少必要清单 manifest.json");
        const auto appendList = [&problems, &report](const char* key, const QString& prefix) {
            for (const auto& value : list(report, key))
                problems.append(prefix + value);
        };
        appendList("missing", "缺失文件 · ");
        appendList("invalid", "校验失败 · ");
        appendList("extra", "额外或不安全文件 · ");
        appendList("blockers", "缺失或待复核的条件 · ");
        if (report.contains("replay")) {
            const auto conditions = field(report.at("replay"), "conditions");
            if (!conditions.isEmpty())
                problems.append("复现条件 · " + conditions);
        }
        const auto error = field(report, "error");
        if (!error.isEmpty())
            problems.append("核验报告 · " + error);
        if (problems.isEmpty())
            problems.append("清单未报告缺失文件或依赖。");
        dependencies->setPlainText(problems.join('\n'));
        original->setPlainText(QString::fromStdString(report.dump(2)));
        rawToggle->setEnabled(true);
        choose->setEnabled(true);
        choose->setFocus();
    });
    watch->setFuture(QtConcurrent::run([path] {
        const auto manifestMissing = !QFileInfo::exists(path + "/manifest.json");
        return Verification{evidence_bundle::verify(sv::path_from_utf8(path.toUtf8().toStdString())), manifestMissing};
    }));
}

} // namespace svut::desktop
