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

private:
    void chooseDirectory();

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
