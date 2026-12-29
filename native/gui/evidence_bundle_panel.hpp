#pragma once
#include "third_party/json.hpp"
#include <QWidget>
namespace svut::desktop {
class EvidenceBundlePanel final : public QWidget {
public:
    explicit EvidenceBundlePanel(QWidget* parent=nullptr);
    ~EvidenceBundlePanel() override;
    void setHistory(const QString& project,const nlohmann::json& history,const QString& testcase,const QString& seed);
    void clearSelection();
private:
    class Impl;
    Impl* d;
};
}
