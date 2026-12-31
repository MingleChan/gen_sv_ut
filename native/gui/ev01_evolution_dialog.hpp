#pragma once

#include <QDialog>
#include <QString>
#include <functional>

namespace svut::desktop {

class Ev01EvolutionDialog final : public QDialog {
public:
    explicit Ev01EvolutionDialog(const QString& projectRoot,
                                 std::function<void()> onCommitted,
                                 QWidget* parent = nullptr);
    ~Ev01EvolutionDialog() override;

    QString lastBackupDir() const;
    QString lastReviewDigest() const;
    bool hadConflict() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

void showEv01EvolutionDialog(QWidget* parent,
                             const QString& projectRoot,
                             std::function<void()> onCommitted);

} // namespace svut::desktop
