#include "sim/edition.hpp"
#include "gui/env_check_dialog.hpp"
#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLibraryInfo>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStyle>
#include <QTableWidget>
#include <QTemporaryFile>
#include <QVBoxLayout>
#include <QVersionNumber>

namespace svut::desktop {

QJsonObject EnvCheckReport::toJson() const {
    QJsonObject obj;
    obj["schema"] = QStringLiteral("svut.env-check.v1");
    obj["edition"] = edition::uvs() ? "UVS" : "OPEN";
    obj["qt_runtime_version"] = qtRuntimeVersion;
    obj["qt_compile_version"] = qtCompileVersion;
    obj["qpa_platform"] = qpaPlatform;
    obj["qt_libraries_path"] = qtLibrariesPath;
    obj["qt_risk_state"] = qtRiskState;
    obj["qt_remediation"] = qtRemediation;
    QJsonArray arr;
    for (const auto& it : items) {
        QJsonObject row;
        row["id"] = it.id;
        row["name"] = it.name;
        row["status"] = it.status;
        row["detail"] = it.detail;
        row["remediation"] = it.remediation;
        arr.append(row);
    }
    obj["items"] = arr;
    return obj;
}

EnvCheckReport collectEnvCheckReport(const QString& svutPath,
                                     const QString& outputDir,
                                     const QString& overrideQtVersion) {
    EnvCheckReport rep;
    rep.qtRuntimeVersion = overrideQtVersion.isEmpty() ? QString::fromLatin1(qVersion()) : overrideQtVersion;
    rep.qtCompileVersion = QStringLiteral(QT_VERSION_STR);
    rep.qpaPlatform = QGuiApplication::platformName();
    rep.qtLibrariesPath = QLibraryInfo::path(QLibraryInfo::LibrariesPath);

    const QVersionNumber v = QVersionNumber::fromString(rep.qtRuntimeVersion);
    if (v >= QVersionNumber(6, 5, 0)) {
        rep.qtRiskState = QStringLiteral("SUPPORTED");
        rep.qtRemediation = QStringLiteral("当前 Qt 运行库版本在推荐支持范围（>= 6.5.0），无需额外规避。");
    } else if (rep.qtRuntimeVersion.startsWith(QStringLiteral("6.4.2"))) {
        rep.qtRiskState = QStringLiteral("RISK_HARDENED");
        rep.qtRemediation = QStringLiteral(
            "检测到 Ubuntu 24.04 已知风险 Qt 6.4.2：SVUT Studio v3 已内置表单布局加固（禁用嵌套 QFormLayout 与异步销毁保护）；"
            "生产部署建议升级至 Qt >= 6.5 或使用随包自带已验证 Qt 运行库目录。");
    } else {
        rep.qtRiskState = QStringLiteral("LEGACY_RISK");
        rep.qtRemediation = QStringLiteral("当前 Qt 版本低于 6.5.0，建议升级至 Qt >= 6.5 或使用官方打包运行库。");
    }

    rep.items.push_back({
        QStringLiteral("qt_runtime"),
        QStringLiteral("Qt 运行库"),
        rep.qtRiskState == QStringLiteral("SUPPORTED") ? QStringLiteral("OK") : QStringLiteral("WARN"),
        QStringLiteral("运行 %1 / 编译 %2 / QPA %3").arg(rep.qtRuntimeVersion, rep.qtCompileVersion, rep.qpaPlatform),
        rep.qtRemediation
    });

    rep.items.push_back({
        "edition", "协议仿真版本", "OK",
        edition::uvs() ? "UVS · UVS / UVD" : "OPEN · Verilator / Icarus",
        "如需切换版本，请使用对应交付包中的 Studio 和 svut。"
    });

    // svut CLI binary
    QString resolvedSvut = svutPath;
    if (resolvedSvut.isEmpty()) {
        const QString sibling = QCoreApplication::applicationDirPath() + QStringLiteral("/svut");
        if (QFileInfo::exists(sibling)) resolvedSvut = sibling;
        else resolvedSvut = QStandardPaths::findExecutable(QStringLiteral("svut"));
    }
    const bool svutOk = !resolvedSvut.isEmpty() && QFileInfo(resolvedSvut).isExecutable();
    rep.items.push_back({
        QStringLiteral("svut_cli"),
        QStringLiteral("svut 核心命令行"),
        svutOk ? QStringLiteral("OK") : QStringLiteral("MISSING"),
        svutOk ? resolvedSvut : QStringLiteral("未找到可执行 svut"),
        svutOk ? QStringLiteral("就绪")
               : QStringLiteral("请保持 svut 与 svut-studio 位于同一 bin 目录，或将其加入 PATH 后重新检查。")
    });

    auto checkTool = [&](const QString& id, const QString& label, const QString& exe, const QString& fix) {
        const QString found = QStandardPaths::findExecutable(exe);
        const bool ok = !found.isEmpty();
        rep.items.push_back({
            id, label,
            ok ? QStringLiteral("OK") : QStringLiteral("MISSING"),
            ok ? found : QStringLiteral("未在 PATH 中找到 ") + exe,
            ok ? QStringLiteral("就绪") : fix
        });
    };

    if(edition::uvs()){
        checkTool("uvs","协议仿真器 (UVS)","uvs","请加载现场 UVS 环境并确认许可证可用。");
        checkTool("uvd","波形与覆盖查看器 (UVD)","uvd","请加载现场 UVD 环境。");
    }else{
        checkTool("verilator","协议仿真器 (Verilator 5.054)","verilator","请安装 Verilator 5.054 并加入 PATH。");
        checkTool("verilator_coverage","协议覆盖统计","verilator_coverage","请安装与 Verilator 同版本的覆盖统计工具。");
        checkTool("cxx","协议仿真 C++ 编译器","c++","请安装支持 C++20 的编译器。");
        checkTool(QStringLiteral("iverilog"), QStringLiteral("Icarus 编译器 (iverilog)"), QStringLiteral("iverilog"),
                  QStringLiteral("缺失开源仿真器：请安装 iverilog（如 apt install iverilog）或在运行配置中手动指定路径后点击重新检查。"));
        checkTool(QStringLiteral("vvp"), QStringLiteral("Icarus 仿真运行器 (vvp)"), QStringLiteral("vvp"),
                  QStringLiteral("缺失 vvp：请安装与 iverilog 配套的 vvp，或在运行配置中指定路径后重新检查。"));
        checkTool(QStringLiteral("gtkwave"), QStringLiteral("外部波形查看器 (gtkwave)"), QStringLiteral("gtkwave"),
                  QStringLiteral("可选：未安装 gtkwave 时大波形（>16 MiB）自动降级为可复制手工定位信息，安装后支持外部跳窗。"));
        checkTool(QStringLiteral("make"), QStringLiteral("构建工具 (make)"), QStringLiteral("make"),
                  QStringLiteral("缺失 make：请安装 GNU Make（apt install make）以支持工程仿真目录执行。"));

    }

    // Fonts check
    const QStringList families = QFontDatabase::families();
    rep.items.push_back({
        QStringLiteral("fonts"),
        QStringLiteral("系统字体"),
        families.isEmpty() ? QStringLiteral("WARN") : QStringLiteral("OK"),
        families.isEmpty() ? QStringLiteral("未枚举到系统字体") : QStringLiteral("已检测到 %1 个字体族").arg(families.size()),
        families.isEmpty() ? QStringLiteral("建议安装 fonts-noto-cjk 或系统基本字体包以避免界面乱码。") : QStringLiteral("就绪")
    });

    // Output directory writability check (never touches read-only RTL source)
    const QString checkDir = outputDir.isEmpty() ? QDir::tempPath() : outputDir;
    bool writable = false;
    QFileInfo dirInfo(checkDir);
    if (dirInfo.exists() && dirInfo.isDir()) {
        QTemporaryFile probe(QDir(checkDir).filePath(QStringLiteral(".svut_env_probe_XXXXXX")));
        writable = probe.open();
    }
    rep.items.push_back({
        QStringLiteral("output_dir"),
        QStringLiteral("输出目录可写性"),
        writable ? QStringLiteral("OK") : QStringLiteral("MISSING"),
        checkDir + (writable ? QStringLiteral("（可写）") : QStringLiteral("（只读或不可访问）")),
        writable ? QStringLiteral("只读源码目录不会被修改，工程输出将写入独立可写目录。")
                 : QStringLiteral("当前输出目录不可写：请另选可写工程输出目录，只读 RTL 源目录保持只读不变。")
    });

    return rep;
}

struct EnvCheckDialog::Impl {
    QString svutPath;
    QString outputDir;
    EnvCheckReport report;

    QLabel* qtBadge = nullptr;
    QLabel* riskBanner = nullptr;
    QTableWidget* table = nullptr;
    QLabel* statusLbl = nullptr;
    QPushButton* refreshBtn = nullptr;
    QPushButton* copyBtn = nullptr;
    QPushButton* closeBtn = nullptr;

    void render() {
        auto setProp = [](QWidget* w, const char* key, const char* val) {
            if (!w) return;
            w->setProperty(key, val);
            if (auto* s = w->style()) {
                s->unpolish(w);
                s->polish(w);
            }
        };
        qtBadge->setText(QStringLiteral("Qt 运行库：%1 · 状态：%2 · 平台：%3")
                             .arg(report.qtRuntimeVersion, report.qtRiskState, report.qpaPlatform));
        setProp(qtBadge, "svutBadge",
                report.qtRiskState == QStringLiteral("SUPPORTED") ? "ok"
                : (report.qtRiskState == QStringLiteral("LEGACY_RISK") ? "fail" : "warn"));
        riskBanner->setText(report.qtRemediation);

        table->setRowCount(report.items.size());
        int missingCount = 0;
        for (int i = 0; i < report.items.size(); ++i) {
            const auto& it = report.items[i];
            if (it.status == QStringLiteral("MISSING")) ++missingCount;
            table->setItem(i, 0, new QTableWidgetItem(it.name));
            table->setItem(i, 1, new QTableWidgetItem(it.status));
            table->setItem(i, 2, new QTableWidgetItem(it.detail));
            table->setItem(i, 3, new QTableWidgetItem(it.remediation));
        }
        statusLbl->setText(missingCount == 0
                               ? QStringLiteral("环境检查完成：关键路径就绪（只读源码不改动，离线可运行）")
                               : QStringLiteral("检测到 %1 项缺失或不可写项，请按修复引导补齐后点击“重新检查”").arg(missingCount));
        setProp(statusLbl, "svutTone", missingCount == 0 ? "ok" : "warn");
    }
};

EnvCheckDialog::EnvCheckDialog(const QString& svutPath, const QString& outputDir, QWidget* parent)
    : QDialog(parent), d(std::make_unique<Impl>()) {
    d->svutPath = svutPath;
    d->outputDir = outputDir;
    setObjectName(QStringLiteral("envCheckDialog"));
    setWindowTitle(QStringLiteral("环境检查与运行库诊断"));
    resize(820, 500);

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(10);

    d->qtBadge = new QLabel(this);
    d->qtBadge->setObjectName(QStringLiteral("envCheckQtBadge"));
    d->qtBadge->setProperty("svutBadge", "accent");
    lay->addWidget(d->qtBadge);

    d->riskBanner = new QLabel(this);
    d->riskBanner->setObjectName(QStringLiteral("envCheckRiskBanner"));
    d->riskBanner->setProperty("svutTone", "muted");
    d->riskBanner->setWordWrap(true);
    lay->addWidget(d->riskBanner);

    d->table = new QTableWidget(0, 4, this);
    d->table->setObjectName(QStringLiteral("envCheckTable"));
    d->table->setHorizontalHeaderLabels(
        {QStringLiteral("检查项"), QStringLiteral("状态"), QStringLiteral("实测路径/详情"), QStringLiteral("修复引导")});
    d->table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    d->table->setSelectionBehavior(QAbstractItemView::SelectRows);
    d->table->verticalHeader()->hide();
    d->table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    d->table->horizontalHeader()->setStretchLastSection(true);
    lay->addWidget(d->table, 1);

    d->statusLbl = new QLabel(this);
    d->statusLbl->setObjectName(QStringLiteral("envCheckStatus"));
    d->statusLbl->setWordWrap(true);
    lay->addWidget(d->statusLbl);

    auto* row = new QHBoxLayout;
    d->refreshBtn = new QPushButton(QStringLiteral("重新检查"), this);
    d->refreshBtn->setObjectName(QStringLiteral("envCheckRefreshBtn"));
    d->refreshBtn->setProperty("svutRole", "primary");
    d->copyBtn = new QPushButton(QStringLiteral("复制诊断 JSON"), this);
    d->copyBtn->setObjectName(QStringLiteral("envCheckCopyBtn"));
    d->copyBtn->setProperty("svutRole", "secondary");
    d->closeBtn = new QPushButton(QStringLiteral("关闭"), this);
    d->closeBtn->setObjectName(QStringLiteral("envCheckCloseBtn"));
    row->addWidget(d->refreshBtn);
    row->addWidget(d->copyBtn);
    row->addStretch(1);
    row->addWidget(d->closeBtn);
    lay->addLayout(row);

    connect(d->refreshBtn, &QPushButton::clicked, this, [this] { refresh(); });
    connect(d->copyBtn, &QPushButton::clicked, this, [this] {
        const auto bytes = QJsonDocument(d->report.toJson()).toJson(QJsonDocument::Indented);
        QApplication::clipboard()->setText(QString::fromUtf8(bytes));
        d->statusLbl->setText(QStringLiteral("已复制环境诊断 JSON 到剪贴板"));
    });
    connect(d->closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    refresh();
}

EnvCheckDialog::~EnvCheckDialog() = default;

void EnvCheckDialog::refresh(const QString& overrideQtVersion) {
    d->report = collectEnvCheckReport(d->svutPath, d->outputDir, overrideQtVersion);
    setProperty("envCheckQtRiskState", d->report.qtRiskState);
    d->render();
}

EnvCheckReport EnvCheckDialog::currentReport() const { return d->report; }

void showEnvCheckDialog(QWidget* parent, const QString& svutPath, const QString& outputDir) {
    EnvCheckDialog dlg(svutPath, outputDir, parent);
    dlg.exec();
}

} // namespace svut::desktop
