#pragma once

#include "sim/regression_preserve.hpp"
#include <QDialog>
#include <QString>
#include <memory>

namespace svut::desktop {

class Ev03RegressionDialog final : public QDialog {
public:
    explicit Ev03RegressionDialog(const QString& projectRoot, QWidget* parent = nullptr);
    ~Ev03RegressionDialog() override;

    void setShrinkCandidate(const svut::ev03::SaveRegressionRequest& req);
    void setSelectiveInputs(const svut::ev03::SelectivePlanRequest& req,
                            const QString& qualification = QStringLiteral("LIMITED"));

    QString lastSaveCode() const;
    svut::ev03::SelectivePlanResult lastSelectivePlan() const;
    svut::ev03::VerdictPresentation lastVerdict() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

void showEv03RegressionDialog(QWidget* parent, const QString& projectRoot);

} // namespace svut::desktop
