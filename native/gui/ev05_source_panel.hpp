#pragma once

#include "sim/source_linkage.hpp"
#include <QString>
#include <QWidget>
#include <functional>
#include <memory>

namespace svut::desktop {

class Ev05SourcePanel final : public QWidget {
public:
    explicit Ev05SourcePanel(QWidget* parent = nullptr);
    ~Ev05SourcePanel() override;

    void inspectSource(const svut::ev05::SourceLinkRequest& req);
    void reset();

    svut::ev05::SourceLinkResult lastResult() const;
    svut::ev05::SourceLinkRequest lastRequest() const;
    void setReturnHandler(std::function<void(const svut::ev05::SourceLinkRequest&)> fn);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace svut::desktop
