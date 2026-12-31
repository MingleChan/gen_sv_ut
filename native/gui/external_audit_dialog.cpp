#include "gui/external_audit_dialog.hpp"
#include "sim/external_audit.hpp"

#include <QApplication>
#include <QComboBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QTabWidget>
#include <QTemporaryFile>
#include <QTimer>
#include <QUrl>
#include <QtConcurrentRun>
#include <stdexcept>

namespace svut::desktop {
namespace {
// A native file picker or menu can leave the dialog inactive after
// returning. Only restore the still-frontmost modal, never a sibling.
void resume(QDialog* owner, QWidget* field) {
    if (QApplication::activeModalWidget() != owner || QApplication::activePopupWidget()) return;
    if (!owner->isActiveWindow()) owner->activateWindow();
    field->setFocus(Qt::OtherFocusReason);
}

struct Display {
    std::shared_ptr<const audit::ExternalAudit> report;
    QString status, details, preview, error;
};

Display inspect(const QString& log, const QString& sidecar, std::stop_token token) {
    Display view;
    try {
        auto report = std::make_shared<audit::ExternalAudit>(
            audit::external_audit(log.toStdString(), sidecar.toStdString(), token));
        const auto root = QJsonDocument::fromJson(QByteArray::fromStdString(report->json)).object();
        const auto result = root["judgment"].toObject();
        if (result.isEmpty()) throw std::runtime_error("Invalid audit report");
        const auto flag = [&](const char* key) { return result[key].toBool() ? "true" : "false"; };
        view.status = QStringLiteral("%1  ·  执行 %2  ·  审计 %3  ·  资格 %4\nformal_pass=%5     smoke_pass=%6")
            .arg(result["status"].toString(), result["execution"].toString(), result["audit"].toString(),
                 result["qualification"].toString(), flag("formal_pass"), flag("smoke_pass"));
        QStringList rows{"原因  " + result["reason"].toString()};
        for (const auto& entry : result["failure_sources"].toArray()) {
            if (rows.size() > 40) {
                rows << "其余异常见导出的 JSON。";
                break;
            }
            const auto cause = entry.toObject();
            rows << QStringLiteral("来源  %1 / %2  行 %3  次数 %4")
                .arg(cause["source"].toString(), cause["kind"].toString())
                .arg(cause["line"].toInteger()).arg(cause["count"].toInteger());
        }
        if (const auto first = root["first_issue"].toObject(); !first.isEmpty()) {
            rows << QStringLiteral("首错  %1  %2.%3  事务 %4  拍 %5  期望 %6  实际 %7")
                .arg(first["kind"].toString(), first["channel"].toString(), first["field"].toString(),
                     first["txn"].toString(), first["cycle"].toString(), first["expected"].toString(),
                     first["actual"].toString());
        }
        if (result["audit"] == "INVALID")
            rows << "请核对原始日志与同次运行的旁证，缺失标记时重新采集完整日志。";
        else if (result["audit"] == "UNVERIFIED" || result["audit"] == "INCOMPLETE")
            rows << "请检查是否漏检或缺少终态，并重新采集单个用例的完整记录。";
        else if (result["execution"] == "TIMEOUT")
            rows << "请检查超时前的最后一次事务及工具退出状态。";
        if (root.contains("backend_scope")) rows << "后端  " + root["backend_scope"].toString();
        if (result.contains("qualification_basis"))
            rows << "资格依据  " + result["qualification_basis"].toString();
        rows << "独立日志没有可信的现场签核上下文。执行状态沿用独立审计默认值或日志中的异常。";
        rows << (report->provenance.empty() ? "旁证  未发现相邻的 .provenance.json"
                 : (sidecar.isEmpty() ? "自动旁证  " : "手选旁证  ") + QString::fromStdString(report->provenance));
        rows << "日志 SHA-256  " + QString::fromStdString(report->digest);
        int remaining = 200;
        for (const auto* section : {"fields", "obligations"}) {
            for (const auto& entry : root[section].toArray()) {
                if (--remaining < 0) break;
                const auto field = entry.toObject();
                const auto number = [&](const char* key) {
                    // Qt JSON cannot represent an unsigned count above INT64_MAX exactly.
                    const auto value = field[key].toInteger(-1);
                    return value < 0 ? QStringLiteral("超出预览精度，见 JSON") : QString::number(value);
                };
                const auto beat = field.contains("beat") ? "  拍 " + number("beat") + "  掩码 " + field["mask"].toString() : QString{};
                rows << QStringLiteral("%1.%2%3  应检 %4  已检 %5  漏检 %6  未知 %7  差异 %8")
                    .arg(field["channel"].toString(), field["field"].toString(), beat, number("required"),
                         number("checked"), number("missed"), number("unknown"), number("diff"));
                if (field.contains("beat"))
                    rows.last() += "  未触达 " + number("unreached") + "  豁免 " + number("waived");
            }
        }
        if (remaining < 0) rows << "预览已省略后续记录，请导出 JSON 查看全部字段。";
        view.details = rows.join('\n');
        view.preview = QString::fromStdString(report->preview);
        view.report = std::move(report);
    } catch (const std::exception& e) {
        view.error = "读取失败，请检查本地日志和权限后重试。";
        view.details = QString::fromUtf8(e.what());
    }
    return view;
}
} // namespace

ExternalAuditDialog::ExternalAuditDialog(QWidget* parent) : QDialog(parent) {
    setObjectName("gp02AuditDialog");
    setWindowTitle("审计外部日志");
    setAcceptDrops(true);
    auto* layout = new QVBoxLayout(this);
    auto label = [this](const QString& text, const QString& id) {
        auto* item = new QLabel(text, this);
        item->setObjectName(id);
        item->setTextFormat(Qt::PlainText);
        item->setWordWrap(true);
        item->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        return item;
    };
    layout->addWidget(label("只读审计  ·  支持拖入 .log/.json  ·  不写入工程或历史  ·  外部记录不可签核", "gp02Scope"));
    auto* grid = new QGridLayout;
    layout->addLayout(grid);
    auto path = [&](const QString& title, const QString& id, const QString& hint, const QString& filter) {
        auto* input = new QLineEdit(this);
        input->setObjectName(id);
        input->setAccessibleName(title + "路径");
        input->setPlaceholderText(hint);
        input->setClearButtonEnabled(true);
        auto* browse = new QPushButton("选择" + title + "…", this);
        browse->setAutoDefault(false);
        browse->setObjectName(id + "Browse");
        const auto row = grid->rowCount();
        grid->addWidget(input, row, 0);
        grid->addWidget(browse, row, 1);
        connect(browse, &QPushButton::clicked, this, [this, input, title, filter] {
            const auto file = QFileDialog::getOpenFileName(this, "选择" + title, input->text(), filter, nullptr,
                                                          QFileDialog::DontResolveSymlinks);
            if (!file.isEmpty()) input->setText(file);
            resume(this, input);
        });
        connect(input, &QLineEdit::textChanged, this, &ExternalAuditDialog::reset);
        return input;
    };
    logPath = path("日志", "gp02Log", "本地仿真日志（支持直接拖入）", "仿真日志 (*.log *.txt);;所有文件 (*)");
    provenancePath = path("旁证", "gp02Sidecar", "留空自动查找 日志名.provenance.json", "旁证 (*.json);;所有文件 (*)");
    connect(logPath, &QLineEdit::textChanged, provenancePath, &QLineEdit::clear);
    status = label({}, "gp02Status");
    auto font = status->font();
    font.setBold(true);
    status->setFont(font);
    layout->addWidget(status);
    tabs = new QTabWidget(this);
    tabs->setObjectName("gp02Tabs");
    layout->addWidget(tabs, 1);
    auto page = [&](const QString& title, const QString& id) {
        auto* text = new QPlainTextEdit(tabs);
        text->setObjectName(id);
        text->setAccessibleName(title);
        text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        text->setReadOnly(true);
        text->setTabChangesFocus(true);
        tabs->addTab(text, title);
        return text;
    };
    details = page("判定详情", "gp02Details");
    preview = page("日志原文", "gp02Preview");
    message = label({}, "gp02Message");
    layout->addWidget(message);
    auto* actions = new QHBoxLayout;
    layout->addLayout(actions);
    auditButton = new QPushButton("开始审计", this);
    auditButton->setObjectName("gp02Run");
    auditButton->setDefault(true);
    actions->addWidget(auditButton);
    actions->addStretch();
    format = new QComboBox(this);
    format->setObjectName("gp02Format");
    format->setAccessibleName("导出格式");
    format->addItems({"JSON", "JUnit XML"});
    actions->addWidget(format);
    exportButton = new QPushButton("导出报告…", this);
    exportButton->setObjectName("gp02Export");
    actions->addWidget(exportButton);
    auto* close = new QPushButton("关闭", this);
    close->setObjectName("gp02Close");
    actions->addWidget(close);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(this, &QDialog::finished, this, [this] { stop.request_stop(); });
    connect(auditButton, &QPushButton::clicked, this, &ExternalAuditDialog::start);
    connect(exportButton, &QPushButton::clicked, this, &ExternalAuditDialog::save);
    reset();
    resize(QSize(740, 490).boundedTo(screen()->availableGeometry().size() - QSize(24, 48)));
    logPath->setFocus();
    QTimer::singleShot(0, this, [this] { resume(this, logPath); });
}

ExternalAuditDialog::~ExternalAuditDialog() { stop.request_stop(); }

void ExternalAuditDialog::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        for (const auto& url : event->mimeData()->urls()) {
            if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile()) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    QDialog::dragEnterEvent(event);
}

void ExternalAuditDialog::dropEvent(QDropEvent* event) {
    if (event->mimeData()->hasUrls()) {
        for (const auto& url : event->mimeData()->urls()) {
            const auto file = url.toLocalFile();
            if (url.isLocalFile() && QFileInfo(file).isFile()) {
                event->acceptProposedAction();
                if (file.endsWith(".json", Qt::CaseInsensitive)) {
                    provenancePath->setText(file);
                } else {
                    logPath->setText(file);
                    start();
                }
                return;
            }
        }
    }
    QDialog::dropEvent(event);
}

void ExternalAuditDialog::reset() {
    stop.request_stop();
    report.reset();
    exportButton->setEnabled(false);
    tabs->setCurrentIndex(0);
    tabs->setTabText(1, "日志原文");
    details->clear();
    preview->clear();
    message->clear();
    message->setToolTip({});
    const bool ready = !logPath->text().trimmed().isEmpty();
    auditButton->setEnabled(ready);
    status->setText(ready ? "点击“开始审计”读取所选文件。" : "请选择日志或输入本地路径。");
}

void ExternalAuditDialog::start() {
    reset();
    stop = std::stop_source{};
    auditButton->setEnabled(false);
    status->setText("正在核对日志和旁证… 修改路径或关闭窗口可取消。");
    auto* watcher = new QFutureWatcher<Display>(this);
    // Each run owns its cancellation token. A previous read completing after
    // a path edit must never publish its verdict or re-enable export.
    connect(watcher, &QFutureWatcher<Display>::finished, this, [this, watcher, token = stop.get_token()] {
        watcher->deleteLater();
        if (token.stop_requested()) return;
        const auto view = watcher->result();
        auditButton->setEnabled(true);
        if (!view.report) {
            status->setText(view.error);
            details->setPlainText(view.details);
            return;
        }
        report = view.report;
        status->setText(view.status);
        details->setPlainText(view.details);
        preview->setPlainText(view.preview);
        if (report->preview_truncated) tabs->setTabText(1, "日志原文（前 64 KiB）");
        message->setText("导出使用本次审计快照。原件如有更新，请重新审计。");
        exportButton->setEnabled(true);
    });
    watcher->setFuture(QtConcurrent::run(inspect, logPath->text(), provenancePath->text(), stop.get_token()));
}

void ExternalAuditDialog::save() {
    message->setToolTip({});
    const auto snapshot = report;
    if (!snapshot) return;
    const bool xml = format->currentIndex() == 1;
    const auto& bytes = xml ? snapshot->junit : snapshot->json;
    const auto file = QFileDialog::getSaveFileName(this, "导出到新文件", xml ? "audit.xml" : "audit.json",
        xml ? "JUnit XML (*.xml)" : "JSON (*.json)", nullptr, QFileDialog::DontConfirmOverwrite);
    resume(this, exportButton);
    if (file.isEmpty() || report != snapshot) return;
    // A fresh destination is mandatory, including for symlinks and aliases
    // of the source, sidecar or a live project file. Never truncate a target.
    const auto info = QFileInfo(file);
    if (info.exists() || info.isSymLink()) {
        QMessageBox::warning(this, "取消覆盖", "目标已存在，不能覆盖。请重新导出到新文件。", QMessageBox::Cancel);
        resume(this, exportButton);
        message->setText("已取消覆盖，目标文件保持不变。");
        return;
    }
    // A removed input and an absent adjacent sidecar are reserved too.
    // Saving JSON there would alter a subsequent audit of this same log.
    const auto reserved = [&](const QString& path) {
        const QFileInfo source(path);
        return source.fileName() == info.fileName() && source.absoluteDir() == info.absoluteDir();
    };
    if (reserved(logPath->text()) || reserved(logPath->text() + ".provenance.json") ||
        (!provenancePath->text().isEmpty() && reserved(provenancePath->text()))) {
        message->setText("日志与旁证路径不能用作报告，请另选文件名。");
        return;
    }
    QTemporaryFile output(info.absoluteDir().filePath(".svut-audit-XXXXXX"));
    const auto size = static_cast<qint64>(bytes.size());
    if (!output.open() || output.write(bytes.data(), size) != size || !output.flush() || !output.rename(file)) {
        message->setText("导出失败，请选择可写目录和新文件名。");
        return;
    }
    output.setAutoRemove(false);
    message->setText("已导出报告。");
    message->setToolTip(Qt::convertFromPlainText(file));
}
} // namespace svut::desktop
