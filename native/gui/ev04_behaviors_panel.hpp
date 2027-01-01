#pragma once

#include "sim/unverified_behaviors.hpp"
#include <QString>
#include <QWidget>
#include <functional>
#include <memory>
#include <vector>

namespace svut::desktop {

class Ev04BehaviorsPanel final : public QWidget {
public:
    explicit Ev04BehaviorsPanel(QWidget* parent = nullptr);
    ~Ev04BehaviorsPanel() override;

    void setProject(const QString& projectRoot);
    void setBehaviors(const std::vector<svut::ev04::BehaviorItem>& items,
                      bool functionalFilePresent = true,
                      bool codeCovFilePresent = false,
                      std::uint64_t codeHits = 0,
                      std::uint64_t codeTotal = 0);

    svut::ev04::MergeOutcome applyObservations(const std::vector<svut::ev04::BehaviorObservation>& obs,
                                               bool functionalFilePresent = true,
                                               bool codeCovFilePresent = false,
                                               std::uint64_t codeHits = 0,
                                               std::uint64_t codeTotal = 0);

    bool selectBehaviorById(const QString& behaviorId);
    QString selectedBehaviorId() const;
    svut::ev04::DraftPreview lastPreview() const;
    svut::ev04::DraftCommitResult lastCommit() const;
    svut::ev04::SeparatedCoverageSummary currentSummary() const;
    std::vector<svut::ev04::BehaviorItem> behaviors() const;

    void setJumpResultsHandler(std::function<void()> fn);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace svut::desktop
