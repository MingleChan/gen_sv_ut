#pragma once
#include "core/scenario_wave.hpp"
#include <QWidget>
#include <functional>

namespace svut::desktop {
class ScenarioWavePanel final : public QWidget {
public:
    using Commit=std::function<bool(const std::shared_ptr<const scenarios::Bundle>&,const scenarios::wave::Edit&)>;
    using Pending=std::function<void(bool)>;
    using Notice=std::function<void(const QString&)>;
    explicit ScenarioWavePanel(const std::filesystem::path&,Commit,Pending,Notice,QWidget* parent=nullptr);
    ~ScenarioWavePanel() override;
    void setProduct(std::shared_ptr<const scenarios::Bundle>);
    void clear();
private:
    class Impl;
    Impl* d;
};
}
