#pragma once

#include "core/rule_templates.hpp"
#include <QWidget>
#include <functional>
#include <memory>

namespace svut::desktop {

class Ev02RulesPanel final : public QWidget {
public:
    explicit Ev02RulesPanel(QWidget* parent = nullptr,
                            std::function<void()> onOpenPythonTab = {});
    ~Ev02RulesPanel() override;

    // Inspectable state for tests & diagnostics
    QString lastErrorCode() const;
    QString lastPreviewSummary() const;
    svut::rules::ExprEvalResult lastExprResult() const;
    svut::rules::FifoEvalResult lastFifoResult() const;

    // Programmatic fixture loaders (also editable directly via GUI widgets)
    void setPortsAndRows(const std::vector<svut::rules::PortSpec>& inputs,
                         const svut::rules::PortSpec& targetOutput,
                         const std::vector<std::map<std::string, int64_t>>& rows);
    void applyPortRenames(const std::map<std::string, std::string>& renames);
    void setFifoSteps(const std::vector<svut::rules::FifoStep>& steps);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace svut::desktop
