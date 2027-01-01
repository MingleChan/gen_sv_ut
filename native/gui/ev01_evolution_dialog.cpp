#include "gui/ev01_evolution_dialog.hpp"
#include "core/project_ir.hpp"
#include "core/sv_text.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryFile>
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

struct Ev01EvolutionDialog::Impl {
    QString projectRoot;
    std::function<void()> onCommitted;

    QTabWidget* tabs = nullptr;
    QPlainTextEdit* diffView = nullptr;
    QLabel* statusLabel = nullptr;

    // Tab 0: Interface Evolution
    QLabel* impactSummary = nullptr;
    QTableWidget* impactTable = nullptr;
    QLabel* unconfiguredLabel = nullptr;
    QWidget* renameBox = nullptr;
    QVBoxLayout* renameLayout = nullptr;
    QList<QPair<QString, QPair<QString, QCheckBox*>>> renameChecks;
    QCheckBox* latencyEnable = nullptr;
    QSpinBox* latencySpin = nullptr;
    QPushButton* evolvePreviewBtn = nullptr;
    QPushButton* evolveApplyBtn = nullptr;
    QPushButton* evolveRollbackBtn = nullptr;

    // Tab 1: CSR Control Plane (P09)
    QLabel* csrStatus = nullptr;
    QLabel* csrProtocol = nullptr;
    QSpinBox* csrEffectDelay = nullptr;
    QSpinBox* csrTimeout = nullptr;
    QTableWidget* csrRegTable = nullptr;
    QPushButton* csrPreviewBtn = nullptr;
    QPushButton* csrApplyBtn = nullptr;
    QPushButton* csrRollbackBtn = nullptr;
    nlohmann::json csrJson;

    // Tab 2: Peripheral Responders (P10)
    QLabel* respStatus = nullptr;
    QComboBox* respSelector = nullptr;
    QLabel* respKind = nullptr;
    QSpinBox* respDepth = nullptr;
    QSpinBox* respLatency = nullptr;
    QComboBox* respCollision = nullptr;
    QComboBox* respMaskMode = nullptr;
    QPushButton* respPreviewBtn = nullptr;
    QPushButton* respApplyBtn = nullptr;
    QPushButton* respRollbackBtn = nullptr;
    nlohmann::json respJson;

    QString pendingDigest;
    QString pendingMode; // "evolve", "csr", "responders"
    QString pendingConfigFile;
    QString lastBackup;
    bool conflictFlag = false;

    void clearPending() {
        pendingDigest.clear();
        pendingMode.clear();
        if (!pendingConfigFile.isEmpty()) {
            QFile::remove(pendingConfigFile);
            pendingConfigFile.clear();
        }
        if (evolveApplyBtn) evolveApplyBtn->setEnabled(false);
        if (csrApplyBtn) csrApplyBtn->setEnabled(false);
        if (respApplyBtn) respApplyBtn->setEnabled(false);
    }

    void updateRollbackButtons() {
        const bool has = !lastBackup.isEmpty();
        if (evolveRollbackBtn) evolveRollbackBtn->setEnabled(has);
        if (csrRollbackBtn) csrRollbackBtn->setEnabled(has);
        if (respRollbackBtn) respRollbackBtn->setEnabled(has);
    }

    void setStatus(const QString& text, bool isError = false) {
        statusLabel->setText(text);
        setStyleProp(statusLabel, "svutTone", isError ? "fail" : "accent");
    }

    void loadProjectState() {
        clearPending();
        try {
            const auto doc = ir::load(sv::path_from_utf8(fromQ(projectRoot)));
            const auto aux = ir::auxiliary_presentation(doc);

            // Populate CSR tab
            if (!aux.at("control_plane").is_null()) {
                csrJson = aux.at("control_plane");
                csrStatus->setText(QStringLiteral("已从当前工程载入 CSR 声明，可修改后预览回写。"));
                csrProtocol->setText(toQ(csrJson.value("protocol", std::string("apb4"))));
                csrEffectDelay->setEnabled(true);
                csrEffectDelay->setValue(csrJson.value("effect_delay", 0));
                csrTimeout->setEnabled(true);
                csrTimeout->setValue(csrJson.value("timeout", 16));
                const auto& regs = csrJson.at("registers");
                csrRegTable->setEnabled(true);
                int totalRows = 0;
                for (const auto& reg : regs) {
                    const auto fcnt = reg.contains("fields") && reg.at("fields").is_array()
                                          ? static_cast<int>(reg.at("fields").size())
                                          : 1;
                    totalRows += std::max(1, fcnt);
                }
                csrRegTable->setRowCount(totalRows);
                int r = 0;
                for (const auto& reg : regs) {
                    const auto rname = toQ(reg.value("name", std::string()));
                    if (reg.contains("fields") && reg.at("fields").is_array() && !reg.at("fields").empty()) {
                        for (const auto& fld : reg.at("fields")) {
                            csrRegTable->setItem(r, 0, new QTableWidgetItem(rname));
                            csrRegTable->setItem(r, 1, new QTableWidgetItem(toQ(fld.value("name", std::string()))));
                            csrRegTable->setItem(r, 2, new QTableWidgetItem(QString::number(fld.value("lsb", 0))));
                            csrRegTable->setItem(r, 3, new QTableWidgetItem(QString::number(fld.value("width", 1))));
                            csrRegTable->setItem(r, 4, new QTableWidgetItem(toQ(fld.value("access", std::string("RW")))));
                            csrRegTable->setItem(r, 5, new QTableWidgetItem(toQ(fld.value("reset", std::string("0x0")))));
                            ++r;
                        }
                    } else {
                        csrRegTable->setItem(r, 0, new QTableWidgetItem(rname));
                        csrRegTable->setItem(r, 1, new QTableWidgetItem(QStringLiteral("value")));
                        csrRegTable->setItem(r, 2, new QTableWidgetItem(QStringLiteral("0")));
                        csrRegTable->setItem(r, 3, new QTableWidgetItem(QStringLiteral("32")));
                        csrRegTable->setItem(r, 4, new QTableWidgetItem(QStringLiteral("RW")));
                        csrRegTable->setItem(r, 5, new QTableWidgetItem(QStringLiteral("0x0")));
                        ++r;
                    }
                }
                csrPreviewBtn->setEnabled(true);
            } else {
                csrJson = nullptr;
                csrStatus->setText(QStringLiteral("当前工程未启用 CSR 控制面。"));
                csrProtocol->setText(QStringLiteral("—"));
                csrEffectDelay->setEnabled(false);
                csrTimeout->setEnabled(false);
                csrRegTable->setRowCount(0);
                csrRegTable->setEnabled(false);
                csrPreviewBtn->setEnabled(false);
            }

            // Populate Responders tab
            if (!aux.at("p10_responders").is_null() &&
                aux.at("p10_responders").contains("responders") &&
                !aux.at("p10_responders").at("responders").empty()) {
                respJson = aux.at("p10_responders");
                respStatus->setText(QStringLiteral("已从当前工程载入外设响应器声明，可修改后预览回写。"));
                respSelector->clear();
                for (const auto& r : respJson.at("responders")) {
                    respSelector->addItem(toQ(r.value("name", std::string("responder"))));
                }
                respSelector->setEnabled(true);
                respPreviewBtn->setEnabled(true);
                loadResponderIndex(0);
            } else {
                respJson = nullptr;
                respStatus->setText(QStringLiteral("当前工程未启用外设响应器。"));
                respSelector->clear();
                respSelector->setEnabled(false);
                respKind->setText(QStringLiteral("—"));
                respDepth->setEnabled(false);
                respLatency->setEnabled(false);
                respCollision->setEnabled(false);
                respMaskMode->setEnabled(false);
                respPreviewBtn->setEnabled(false);
            }
        } catch (const std::exception& e) {
            setStatus(QStringLiteral("读取工程失败：") + toQ(e.what()), true);
        }
        refreshImpactPreview(true);
    }

    void loadResponderIndex(int idx) {
        if (respJson.is_null() || !respJson.contains("responders")) return;
        const auto& arr = respJson.at("responders");
        if (idx < 0 || idx >= static_cast<int>(arr.size())) return;
        const auto& r = arr[static_cast<size_t>(idx)];
        const auto kind = toQ(r.value("kind", std::string()));
        respKind->setText(kind);
        const bool isSram = kind == QStringLiteral("sram_1r1w") || kind == QStringLiteral("sram_1rw") || kind == QStringLiteral("sram");
        respDepth->setEnabled(isSram || r.contains("depth"));
        if (r.contains("depth") && r.at("depth").is_number_integer())
            respDepth->setValue(r.at("depth").get<int>());
        respLatency->setEnabled(r.contains("read_latency") || r.contains("latency"));
        if (r.contains("read_latency") && r.at("read_latency").is_number_integer())
            respLatency->setValue(r.at("read_latency").get<int>());
        else if (r.contains("latency") && r.at("latency").is_number_integer())
            respLatency->setValue(r.at("latency").get<int>());
        respCollision->setEnabled(r.contains("collision"));
        if (r.contains("collision") && r.at("collision").is_string()) {
            const auto c = toQ(r.at("collision").get<std::string>());
            const int ci = respCollision->findText(c);
            if (ci >= 0) respCollision->setCurrentIndex(ci);
        }
        respMaskMode->setEnabled(r.contains("mask_mode"));
        if (r.contains("mask_mode") && r.at("mask_mode").is_string()) {
            const auto m = toQ(r.at("mask_mode").get<std::string>());
            const int mi = respMaskMode->findText(m);
            if (mi >= 0) respMaskMode->setCurrentIndex(mi);
        }
    }

    void syncResponderEditsToJson(int idx) {
        if (respJson.is_null() || !respJson.contains("responders")) return;
        auto& arr = respJson["responders"];
        if (idx < 0 || idx >= static_cast<int>(arr.size())) return;
        auto& r = arr[static_cast<size_t>(idx)];
        if (respDepth->isEnabled() && r.contains("depth")) r["depth"] = respDepth->value();
        if (respLatency->isEnabled()) {
            if (r.contains("read_latency")) r["read_latency"] = respLatency->value();
            else if (r.contains("latency")) r["latency"] = respLatency->value();
        }
        if (respCollision->isEnabled() && r.contains("collision"))
            r["collision"] = fromQ(respCollision->currentText());
        if (respMaskMode->isEnabled() && r.contains("mask_mode"))
            r["mask_mode"] = fromQ(respMaskMode->currentText());
    }

    std::vector<std::string> buildEvolveArgs(bool includeAccept) const {
        std::vector<std::string> args{"project-ir", "evolve", fromQ(projectRoot)};
        QStringList pairs;
        for (const auto& entry : renameChecks) {
            if (entry.second.second->isChecked()) {
                pairs << (entry.first + QStringLiteral("=") + entry.second.first);
            }
        }
        if (!pairs.isEmpty()) {
            args.push_back("--renames");
            args.push_back(fromQ(pairs.join(QStringLiteral(","))));
        }
        if (latencyEnable && latencyEnable->isChecked()) {
            args.push_back("--latency");
            args.push_back(std::to_string(latencySpin->value()));
        }
        if (includeAccept && !pendingDigest.isEmpty()) {
            args.push_back("--accept");
            args.push_back(fromQ(pendingDigest));
        }
        return args;
    }

    void refreshImpactPreview(bool rebuildRenameChecks = true) {
        clearPending();
        conflictFlag = false;
        try {
            const auto res = ir::evolve_project(buildEvolveArgs(false));
            const auto& imp = res.at("impact");
            const auto& changes = imp.value("changes", nlohmann::json::array());
            const auto& unconf = res.value("unconfigured_outputs", nlohmann::json::array());
            const auto& pendingRen = res.value("pending_rename_confirmations", nlohmann::json::array());

            impactTable->setRowCount(static_cast<int>(changes.size()));
            for (int i = 0; i < static_cast<int>(changes.size()); ++i) {
                const auto& ch = changes[static_cast<size_t>(i)];
                QStringList refs;
                for (const auto& ref : ch.value("references", nlohmann::json::array())) {
                    refs << QStringLiteral("%1:%2:%3 (%4)")
                                .arg(toQ(ref.value("file", std::string())))
                                .arg(ref.value("line", 0))
                                .arg(ref.value("column", 0))
                                .arg(toQ(ref.value("role", std::string())));
                }
                auto descDecl = [](const nlohmann::json& j) -> QString {
                    if (j.is_null()) return QStringLiteral("—");
                    if (j.contains("direction")) {
                        const auto w = j.contains("width") && !j.at("width").is_null()
                                           ? QString::number(j.at("width").get<int>())
                                           : QStringLiteral("?");
                        return QStringLiteral("%1 [%2b]").arg(toQ(j.value("direction", std::string())), w);
                    }
                    return toQ(j.dump());
                };
                impactTable->setItem(i, 0, new QTableWidgetItem(toQ(ch.value("name", std::string()))));
                impactTable->setItem(i, 1, new QTableWidgetItem(toQ(ch.value("change", std::string()))));
                impactTable->setItem(i, 2, new QTableWidgetItem(descDecl(ch.value("old", nlohmann::json(nullptr)))));
                impactTable->setItem(i, 3, new QTableWidgetItem(descDecl(ch.value("new", nlohmann::json(nullptr)))));
                impactTable->setItem(i, 4, new QTableWidgetItem(refs.isEmpty() ? QStringLiteral("无直接引用") : refs.join(QStringLiteral("; "))));
            }

            if (rebuildRenameChecks) {
                for (auto& e : renameChecks) {
                    renameLayout->removeWidget(e.second.second);
                    delete e.second.second;
                }
                renameChecks.clear();
                for (const auto& cand : imp.value("rename_candidates", nlohmann::json::array())) {
                    const auto oldN = toQ(cand.at("old_name").get<std::string>());
                    const auto newN = toQ(cand.at("new_name").get<std::string>());
                    auto* cb = new QCheckBox(
                        QStringLiteral("人工确认端口改名：%1 → %2（未勾选绝不自动替换）").arg(oldN, newN),
                        renameBox);
                    cb->setObjectName(QStringLiteral("ev01RenameCheck_") + oldN);
                    cb->setChecked(false);
                    renameLayout->addWidget(cb);
                    renameChecks.append({oldN, {newN, cb}});
                }
                renameBox->setVisible(!renameChecks.isEmpty());
            }

            QStringList unconfNames;
            for (const auto& u : unconf) {
                unconfNames << toQ(u.at("name").get<std::string>());
            }
            unconfiguredLabel->setText(
                unconfNames.isEmpty()
                    ? QStringLiteral("新增输出：无")
                    : QStringLiteral("未配置的新输出：%1（需独立配置期望检查，不自动判通）")
                          .arg(unconfNames.join(QStringLiteral("、"))));

            impactSummary->setText(
                QStringLiteral("检测到 %1 处接口变更，%2 项待确认改名，%3 个未配置新输出。")
                    .arg(changes.size())
                    .arg(pendingRen.size())
                    .arg(unconfNames.size()));

            const auto diffText = toQ(res.value("diff", std::string()));
            diffView->setPlainText(diffText.isEmpty() ? QStringLiteral("（当前无文件差异）") : diffText);
            pendingDigest = toQ(res.at("review_digest").get<std::string>());
            pendingMode = QStringLiteral("evolve");

            const bool canApply = pendingRen.empty() && !diffText.isEmpty();
            evolveApplyBtn->setEnabled(canApply);
            if (!pendingRen.empty()) {
                setStatus(QStringLiteral("存在待人工确认的端口改名，勾选确认并重新预览后方可应用。"), true);
            } else if (diffText.isEmpty()) {
                setStatus(QStringLiteral("当前接口与工程声明一致，无需迁移。"));
            } else {
                setStatus(QStringLiteral("预览就绪（摘要 %1…），核对无误后点击确认应用。").arg(pendingDigest.left(12)));
            }
        } catch (const std::exception& e) {
            setStatus(QStringLiteral("影响分析失败：") + toQ(e.what()), true);
        }
    }

    void previewAuxiliary(bool isCsr) {
        clearPending();
        conflictFlag = false;
        try {
            nlohmann::json payload;
            if (isCsr) {
                if (csrJson.is_null()) throw std::runtime_error("当前工程未启用 CSR");
                payload = csrJson;
                payload["effect_delay"] = csrEffectDelay->value();
                payload["timeout"] = csrTimeout->value();
                auto& regs = payload["registers"];
                int row = 0;
                for (auto& reg : regs) {
                    if (reg.contains("fields") && reg.at("fields").is_array() && !reg.at("fields").empty()) {
                        for (auto& fld : reg["fields"]) {
                            if (row >= csrRegTable->rowCount()) break;
                            auto cell = [&](int col) {
                                auto* it = csrRegTable->item(row, col);
                                return it ? fromQ(it->text().trimmed()) : std::string();
                            };
                            fld["name"] = cell(1);
                            fld["lsb"] = QString::fromStdString(cell(2)).toInt();
                            fld["width"] = QString::fromStdString(cell(3)).toInt();
                            fld["access"] = cell(4);
                            fld["reset"] = cell(5);
                            ++row;
                        }
                    } else {
                        ++row;
                    }
                }
                csrJson = payload;
            } else {
                if (respJson.is_null()) throw std::runtime_error("当前工程未启用外设响应器");
                syncResponderEditsToJson(respSelector->currentIndex());
                payload = respJson;
            }

            QTemporaryFile tf(QDir::tempPath() + QStringLiteral("/svut_ev01_XXXXXX.json"));
            tf.setAutoRemove(false);
            if (!tf.open()) throw std::runtime_error("无法创建临时配置预览文件");
            const auto bytes = payload.dump(2) + "\n";
            tf.write(bytes.data(), static_cast<qint64>(bytes.size()));
            tf.close();
            pendingConfigFile = tf.fileName();

            const auto res = ir::edit_auxiliary(
                {"project-ir", isCsr ? "csr" : "responders", fromQ(projectRoot), fromQ(pendingConfigFile)},
                isCsr);
            const auto diffText = toQ(res.value("diff", std::string()));
            diffView->setPlainText(diffText.isEmpty() ? QStringLiteral("（无配置差异）") : diffText);
            pendingDigest = toQ(res.at("review_digest").get<std::string>());
            pendingMode = isCsr ? QStringLiteral("csr") : QStringLiteral("responders");
            if (isCsr) csrApplyBtn->setEnabled(!diffText.isEmpty());
            else respApplyBtn->setEnabled(!diffText.isEmpty());
            setStatus(diffText.isEmpty()
                          ? QStringLiteral("配置未变化。")
                          : QStringLiteral("预览就绪（摘要 %1…），确认后将原子写入并保留备份。").arg(pendingDigest.left(12)));
        } catch (const std::exception& e) {
            setStatus(QStringLiteral("预览失败：") + toQ(e.what()), true);
        }
    }

    void commitPending() {
        if (pendingDigest.isEmpty() || pendingMode.isEmpty()) return;
        conflictFlag = false;
        try {
            nlohmann::json res;
            if (pendingMode == QStringLiteral("evolve")) {
                res = ir::evolve_project(buildEvolveArgs(true));
            } else {
                const bool isCsr = pendingMode == QStringLiteral("csr");
                res = ir::edit_auxiliary(
                    {"project-ir", isCsr ? "csr" : "responders", fromQ(projectRoot),
                     fromQ(pendingConfigFile), "--accept", fromQ(pendingDigest)},
                    isCsr);
            }
            if (res.contains("backup_dir") && res.at("backup_dir").is_string()) {
                lastBackup = toQ(res.at("backup_dir").get<std::string>());
            }
            clearPending();
            updateRollbackButtons();
            setStatus(QStringLiteral("已原子应用变更，保留独立验证逻辑与运行历史，支持一键恢复。"));
            if (onCommitted) onCommitted();
        } catch (const std::exception& e) {
            const auto msg = toQ(e.what());
            if (msg.contains(QStringLiteral("conflict"), Qt::CaseInsensitive) ||
                msg.contains(QStringLiteral("changed"), Qt::CaseInsensitive)) {
                conflictFlag = true;
            }
            setStatus(QStringLiteral("应用已拦截：") + msg, true);
        }
    }

    void rollbackLast() {
        if (lastBackup.isEmpty()) return;
        conflictFlag = false;
        try {
            const auto prev = ir::rollback_project(
                {"project-ir", "rollback", fromQ(projectRoot), fromQ(lastBackup)});
            const auto digest = prev.at("review_digest").get<std::string>();
            const auto applied = ir::rollback_project(
                {"project-ir", "rollback", fromQ(projectRoot), fromQ(lastBackup), "--accept", digest});
            diffView->setPlainText(toQ(applied.value("diff", std::string())));
            lastBackup.clear();
            updateRollbackButtons();
            setStatus(QStringLiteral("已精确恢复至上次变更前状态。"));
            if (onCommitted) onCommitted();
        } catch (const std::exception& e) {
            conflictFlag = true;
            setStatus(QStringLiteral("恢复已拦截：") + toQ(e.what()), true);
        }
    }
};

Ev01EvolutionDialog::Ev01EvolutionDialog(const QString& projectRoot,
                                         std::function<void()> onCommitted,
                                         QWidget* parent)
    : QDialog(parent), d(std::make_unique<Impl>()) {
    d->projectRoot = projectRoot;
    d->onCommitted = std::move(onCommitted);
    setObjectName(QStringLiteral("ev01EvolutionDialog"));
    setWindowTitle(QStringLiteral("接口演进与 CSR / 外设配置"));
    resize(880, 660);

    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(16, 14, 16, 14);
    rootLayout->setSpacing(10);

    auto* header = new QLabel(
        QStringLiteral("在现有工程中演进 RTL 接口、编辑 CSR 控制面或外设响应器。所有更改先预览差异再确认写入，保留手写模型与运行历史。"),
        this);
    header->setProperty("svutTone", "muted");
    header->setWordWrap(true);
    rootLayout->addWidget(header);

    d->tabs = new QTabWidget(this);
    d->tabs->setObjectName(QStringLiteral("ev01Tabs"));
    rootLayout->addWidget(d->tabs, 1);

    // Tab 0: Interface Evolution
    auto* impactTab = new QWidget(d->tabs);
    impactTab->setObjectName(QStringLiteral("ev01ImpactTab"));
    auto* impactLay = new QVBoxLayout(impactTab);
    d->impactSummary = new QLabel(impactTab);
    d->impactSummary->setObjectName(QStringLiteral("ev01ImpactSummary"));
    d->impactSummary->setProperty("svutTone", "muted");
    impactLay->addWidget(d->impactSummary);

    d->impactTable = new QTableWidget(0, 5, impactTab);
    d->impactTable->setObjectName(QStringLiteral("ev01ImpactTable"));
    d->impactTable->setHorizontalHeaderLabels(
        {QStringLiteral("对象"), QStringLiteral("变更类型"), QStringLiteral("旧定义"),
         QStringLiteral("新定义"), QStringLiteral("引用位置 (file:line:col)")});
    d->impactTable->verticalHeader()->hide();
    d->impactTable->horizontalHeader()->setStretchLastSection(true);
    d->impactTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    impactLay->addWidget(d->impactTable, 1);

    d->unconfiguredLabel = new QLabel(impactTab);
    d->unconfiguredLabel->setObjectName(QStringLiteral("ev01UnconfiguredLabel"));
    d->unconfiguredLabel->setProperty("svutTone", "warn");
    d->unconfiguredLabel->setWordWrap(true);
    impactLay->addWidget(d->unconfiguredLabel);

    d->renameBox = new QWidget(impactTab);
    d->renameBox->setObjectName(QStringLiteral("ev01RenameBox"));
    d->renameLayout = new QVBoxLayout(d->renameBox);
    d->renameLayout->setContentsMargins(0, 0, 0, 0);
    impactLay->addWidget(d->renameBox);

    auto* latRow = new QHBoxLayout;
    d->latencyEnable = new QCheckBox(QStringLiteral("同步迁移固定输出延迟为（拍）："), impactTab);
    d->latencyEnable->setObjectName(QStringLiteral("ev01LatencyEnable"));
    d->latencySpin = new QSpinBox(impactTab);
    d->latencySpin->setObjectName(QStringLiteral("ev01LatencySpin"));
    d->latencySpin->setRange(0, 64);
    d->latencySpin->setValue(1);
    d->latencySpin->setEnabled(false);
    connect(d->latencyEnable, &QCheckBox::toggled, d->latencySpin, &QSpinBox::setEnabled);
    latRow->addWidget(d->latencyEnable);
    latRow->addWidget(d->latencySpin);
    latRow->addStretch(1);
    impactLay->addLayout(latRow);

    auto* impBtns = new QHBoxLayout;
    d->evolvePreviewBtn = new QPushButton(QStringLiteral("预览迁移差异"), impactTab);
    d->evolvePreviewBtn->setObjectName(QStringLiteral("ev01EvolvePreviewBtn"));
    d->evolvePreviewBtn->setProperty("svutRole", "secondary");
    d->evolveApplyBtn = new QPushButton(QStringLiteral("确认应用迁移"), impactTab);
    d->evolveApplyBtn->setObjectName(QStringLiteral("ev01EvolveApplyBtn"));
    d->evolveApplyBtn->setProperty("svutRole", "primary");
    d->evolveApplyBtn->setEnabled(false);
    d->evolveRollbackBtn = new QPushButton(QStringLiteral("恢复上次迁移"), impactTab);
    d->evolveRollbackBtn->setObjectName(QStringLiteral("ev01EvolveRollbackBtn"));
    d->evolveRollbackBtn->setProperty("svutRole", "danger");
    d->evolveRollbackBtn->setEnabled(false);
    impBtns->addWidget(d->evolvePreviewBtn);
    impBtns->addWidget(d->evolveApplyBtn);
    impBtns->addWidget(d->evolveRollbackBtn);
    impBtns->addStretch(1);
    impactLay->addLayout(impBtns);
    d->tabs->addTab(impactTab, QStringLiteral("接口演进与影响"));

    // Tab 1: CSR Control Plane
    auto* csrTab = new QWidget(d->tabs);
    csrTab->setObjectName(QStringLiteral("ev01CsrTab"));
    auto* csrLay = new QVBoxLayout(csrTab);
    d->csrStatus = new QLabel(csrTab);
    d->csrStatus->setObjectName(QStringLiteral("ev01CsrStatus"));
    d->csrStatus->setProperty("svutTone", "muted");
    csrLay->addWidget(d->csrStatus);

    auto* csrGrid = new QGridLayout;
    csrGrid->addWidget(new QLabel(QStringLiteral("控制面协议"), csrTab), 0, 0);
    d->csrProtocol = new QLabel(QStringLiteral("—"), csrTab);
    d->csrProtocol->setObjectName(QStringLiteral("ev01CsrProtocol"));
    csrGrid->addWidget(d->csrProtocol, 0, 1);
    csrGrid->addWidget(new QLabel(QStringLiteral("生效延迟 (effect_delay)"), csrTab), 0, 2);
    d->csrEffectDelay = new QSpinBox(csrTab);
    d->csrEffectDelay->setObjectName(QStringLiteral("ev01CsrEffectDelay"));
    d->csrEffectDelay->setRange(0, 64);
    csrGrid->addWidget(d->csrEffectDelay, 0, 3);
    csrGrid->addWidget(new QLabel(QStringLiteral("访问超时 (timeout)"), csrTab), 1, 2);
    d->csrTimeout = new QSpinBox(csrTab);
    d->csrTimeout->setObjectName(QStringLiteral("ev01CsrTimeout"));
    d->csrTimeout->setRange(1, 4096);
    csrGrid->addWidget(d->csrTimeout, 1, 3);
    csrLay->addLayout(csrGrid);

    d->csrRegTable = new QTableWidget(0, 6, csrTab);
    d->csrRegTable->setObjectName(QStringLiteral("ev01CsrRegTable"));
    d->csrRegTable->setHorizontalHeaderLabels(
        {QStringLiteral("寄存器名"), QStringLiteral("字段名"), QStringLiteral("LSB"),
         QStringLiteral("位宽"), QStringLiteral("访问属性"), QStringLiteral("复位值")});
    d->csrRegTable->verticalHeader()->hide();
    d->csrRegTable->horizontalHeader()->setStretchLastSection(true);
    csrLay->addWidget(d->csrRegTable, 1);

    auto* csrBtns = new QHBoxLayout;
    d->csrPreviewBtn = new QPushButton(QStringLiteral("预览 CSR 差异"), csrTab);
    d->csrPreviewBtn->setObjectName(QStringLiteral("ev01CsrPreviewBtn"));
    d->csrPreviewBtn->setProperty("svutRole", "secondary");
    d->csrApplyBtn = new QPushButton(QStringLiteral("确认保存 CSR"), csrTab);
    d->csrApplyBtn->setObjectName(QStringLiteral("ev01CsrApplyBtn"));
    d->csrApplyBtn->setProperty("svutRole", "primary");
    d->csrApplyBtn->setEnabled(false);
    d->csrRollbackBtn = new QPushButton(QStringLiteral("恢复上次 CSR 更改"), csrTab);
    d->csrRollbackBtn->setObjectName(QStringLiteral("ev01CsrRollbackBtn"));
    d->csrRollbackBtn->setProperty("svutRole", "danger");
    d->csrRollbackBtn->setEnabled(false);
    csrBtns->addWidget(d->csrPreviewBtn);
    csrBtns->addWidget(d->csrApplyBtn);
    csrBtns->addWidget(d->csrRollbackBtn);
    csrBtns->addStretch(1);
    csrLay->addLayout(csrBtns);
    d->tabs->addTab(csrTab, QStringLiteral("CSR 控制面"));

    // Tab 2: Peripheral Responders
    auto* respTab = new QWidget(d->tabs);
    respTab->setObjectName(QStringLiteral("ev01RespondersTab"));
    auto* respLay = new QVBoxLayout(respTab);
    d->respStatus = new QLabel(respTab);
    d->respStatus->setObjectName(QStringLiteral("ev01RespStatus"));
    d->respStatus->setProperty("svutTone", "muted");
    respLay->addWidget(d->respStatus);

    auto* respGrid = new QGridLayout;
    respGrid->addWidget(new QLabel(QStringLiteral("选择外设响应器"), respTab), 0, 0);
    d->respSelector = new QComboBox(respTab);
    d->respSelector->setObjectName(QStringLiteral("ev01RespSelector"));
    respGrid->addWidget(d->respSelector, 0, 1);

    respGrid->addWidget(new QLabel(QStringLiteral("响应器类型"), respTab), 1, 0);
    d->respKind = new QLabel(QStringLiteral("—"), respTab);
    d->respKind->setObjectName(QStringLiteral("ev01RespKind"));
    respGrid->addWidget(d->respKind, 1, 1);

    respGrid->addWidget(new QLabel(QStringLiteral("深度 (depth)"), respTab), 2, 0);
    d->respDepth = new QSpinBox(respTab);
    d->respDepth->setObjectName(QStringLiteral("ev01RespDepth"));
    d->respDepth->setRange(1, 65536);
    respGrid->addWidget(d->respDepth, 2, 1);

    respGrid->addWidget(new QLabel(QStringLiteral("读延迟 (latency)"), respTab), 3, 0);
    d->respLatency = new QSpinBox(respTab);
    d->respLatency->setObjectName(QStringLiteral("ev01RespLatency"));
    d->respLatency->setRange(0, 64);
    respGrid->addWidget(d->respLatency, 3, 1);

    respGrid->addWidget(new QLabel(QStringLiteral("同址冲突策略 (collision)"), respTab), 4, 0);
    d->respCollision = new QComboBox(respTab);
    d->respCollision->setObjectName(QStringLiteral("ev01RespCollision"));
    d->respCollision->addItems({QStringLiteral("read_first"), QStringLiteral("write_first"),
                                QStringLiteral("x_on_conflict"), QStringLiteral("error")});
    respGrid->addWidget(d->respCollision, 4, 1);

    respGrid->addWidget(new QLabel(QStringLiteral("写掩码模式 (mask_mode)"), respTab), 5, 0);
    d->respMaskMode = new QComboBox(respTab);
    d->respMaskMode->setObjectName(QStringLiteral("ev01RespMaskMode"));
    d->respMaskMode->addItems({QStringLiteral("byte"), QStringLiteral("bit"), QStringLiteral("none")});
    respGrid->addWidget(d->respMaskMode, 5, 1);
    respLay->addLayout(respGrid);
    respLay->addStretch(1);

    auto* respBtns = new QHBoxLayout;
    d->respPreviewBtn = new QPushButton(QStringLiteral("预览外设差异"), respTab);
    d->respPreviewBtn->setObjectName(QStringLiteral("ev01RespPreviewBtn"));
    d->respPreviewBtn->setProperty("svutRole", "secondary");
    d->respApplyBtn = new QPushButton(QStringLiteral("确认保存外设"), respTab);
    d->respApplyBtn->setObjectName(QStringLiteral("ev01RespApplyBtn"));
    d->respApplyBtn->setProperty("svutRole", "primary");
    d->respApplyBtn->setEnabled(false);
    d->respRollbackBtn = new QPushButton(QStringLiteral("恢复上次外设更改"), respTab);
    d->respRollbackBtn->setObjectName(QStringLiteral("ev01RespRollbackBtn"));
    d->respRollbackBtn->setProperty("svutRole", "danger");
    d->respRollbackBtn->setEnabled(false);
    respBtns->addWidget(d->respPreviewBtn);
    respBtns->addWidget(d->respApplyBtn);
    respBtns->addWidget(d->respRollbackBtn);
    respBtns->addStretch(1);
    respLay->addLayout(respBtns);
    d->tabs->addTab(respTab, QStringLiteral("外设响应器"));

    // Shared Diff preview + status + close bar
    d->diffView = new QPlainTextEdit(this);
    d->diffView->setObjectName(QStringLiteral("ev01DiffView"));
    d->diffView->setReadOnly(true);
    d->diffView->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    d->diffView->setMinimumHeight(140);
    rootLayout->addWidget(d->diffView);

    auto* footer = new QHBoxLayout;
    d->statusLabel = new QLabel(this);
    d->statusLabel->setObjectName(QStringLiteral("ev01StatusLabel"));
    d->statusLabel->setWordWrap(true);
    footer->addWidget(d->statusLabel, 1);
    auto* cancelBtn = new QPushButton(QStringLiteral("取消 / 关闭"), this);
    cancelBtn->setObjectName(QStringLiteral("ev01CancelBtn"));
    footer->addWidget(cancelBtn);
    rootLayout->addLayout(footer);

    connect(d->evolvePreviewBtn, &QPushButton::clicked, this, [this] { d->refreshImpactPreview(false); });
    connect(d->evolveApplyBtn, &QPushButton::clicked, this, [this] { d->commitPending(); });
    connect(d->evolveRollbackBtn, &QPushButton::clicked, this, [this] { d->rollbackLast(); });
    connect(d->csrPreviewBtn, &QPushButton::clicked, this, [this] { d->previewAuxiliary(true); });
    connect(d->csrApplyBtn, &QPushButton::clicked, this, [this] { d->commitPending(); });
    connect(d->csrRollbackBtn, &QPushButton::clicked, this, [this] { d->rollbackLast(); });
    connect(d->respSelector, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int idx) { d->loadResponderIndex(idx); });
    connect(d->respPreviewBtn, &QPushButton::clicked, this, [this] { d->previewAuxiliary(false); });
    connect(d->respApplyBtn, &QPushButton::clicked, this, [this] { d->commitPending(); });
    connect(d->respRollbackBtn, &QPushButton::clicked, this, [this] { d->rollbackLast(); });
    connect(cancelBtn, &QPushButton::clicked, this, [this] {
        d->clearPending();
        reject();
    });

    d->loadProjectState();
}

Ev01EvolutionDialog::~Ev01EvolutionDialog() = default;

QString Ev01EvolutionDialog::lastBackupDir() const { return d->lastBackup; }
QString Ev01EvolutionDialog::lastReviewDigest() const { return d->pendingDigest; }
bool Ev01EvolutionDialog::hadConflict() const { return d->conflictFlag; }

void showEv01EvolutionDialog(QWidget* parent,
                             const QString& projectRoot,
                             std::function<void()> onCommitted) {
    Ev01EvolutionDialog dlg(projectRoot, std::move(onCommitted), parent);
    dlg.exec();
}

} // namespace svut::desktop
