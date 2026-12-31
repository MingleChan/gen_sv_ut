#pragma once

#include <QDialog>
#include <memory>
#include <stop_token>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
namespace svut::audit { struct ExternalAudit; }

namespace svut::desktop {
class ExternalAuditDialog final : public QDialog {
public:
    explicit ExternalAuditDialog(QWidget* parent = nullptr);
    ~ExternalAuditDialog() override;
protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
private:
    void reset();
    void start();
    void save();
    QLineEdit *logPath, *provenancePath;
    QPushButton *auditButton, *exportButton;
    QLabel *status, *message;
    QTabWidget* tabs;
    QPlainTextEdit *details, *preview;
    QComboBox* format;
    std::stop_source stop;
    std::shared_ptr<const audit::ExternalAudit> report;
};
} // namespace svut::desktop
