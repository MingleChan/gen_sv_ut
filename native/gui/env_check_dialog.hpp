#pragma once

#include <QDialog>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <memory>

namespace svut::desktop {

struct EnvCheckItem {
    QString id;
    QString name;
    QString status; // "OK", "WARN", "MISSING"
    QString detail;
    QString remediation;
};

struct EnvCheckReport {
    QString qtRuntimeVersion;
    QString qtCompileVersion;
    QString qpaPlatform;
    QString qtLibrariesPath;
    QString qtRiskState; // "SUPPORTED", "RISK_HARDENED", "LEGACY_RISK"
    QString qtRemediation;
    QVector<EnvCheckItem> items;

    QJsonObject toJson() const;
};

EnvCheckReport collectEnvCheckReport(const QString& svutPath = {},
                                     const QString& outputDir = {},
                                     const QString& overrideQtVersion = {});

class EnvCheckDialog final : public QDialog {
public:
    explicit EnvCheckDialog(const QString& svutPath = {},
                            const QString& outputDir = {},
                            QWidget* parent = nullptr);
    ~EnvCheckDialog() override;

    void refresh(const QString& overrideQtVersion = {});
    EnvCheckReport currentReport() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

void showEnvCheckDialog(QWidget* parent, const QString& svutPath = {}, const QString& outputDir = {});
QString runImportDialogForRtl(QWidget* parent, const QString& rtlPath);

} // namespace svut::desktop
