#pragma once

#include <QDialog>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QToolButton;

namespace svut::desktop {

class EvidenceVerifyDialog final : public QDialog {
public:
    explicit EvidenceVerifyDialog(QWidget* parent = nullptr);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void chooseDirectory();
    void verifyDirectory(const QString& path);

    QString selectedDirectory;
    QPushButton* choose;
    QLineEdit* directory;
    QLabel* historical;
    QLabel* integrity;
    QLabel* replay;
    QPlainTextEdit* dependencies;
    QToolButton* rawToggle;
    QPlainTextEdit* original;
};

} // namespace svut::desktop
