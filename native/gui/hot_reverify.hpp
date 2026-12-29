#pragma once
#include "gui/run_history.hpp"
#include <QWidget>
#include <QPointer>
#include <QProcessEnvironment>
#include <functional>
#include <memory>

namespace svut::desktop {
// A read-only, fully observed current-input guard. This is intentionally not
// E02's actual cache decision; the real native compile owns that decision.
struct HotInputs {
    SourceSnapshot source;
    QString key,problem,irIdentity;
    std::map<std::string,std::string> observedDrift;
    QStringList watched;
    nlohmann::json impact;
    bool interfaceChanged=false;
    bool ready() const {return problem.isEmpty()&&!interfaceChanged&&source.usable()&&!key.isEmpty();}
};
HotInputs captureHotInputs(const QString& root,const QString& profile);
bool compatibleHotFailure(const RunHistoryEntry&,const HotInputs&);
// Eligibility of an archived diagnostic failure, independent of execution.
// Callers still verify the original raw log before exposing/launching a rerun.
QString hotFailureQualification(const RunHistoryEntry&,const RunPair&);
// Verify exact archived task log and original E01 outcome, not the latest
// loose log with the same case/seed.
struct HotEvidence {
    QString first,summary,error;
    bool valid=false,failed=false,complete=false;
};
HotEvidence inspectHotEvidence(const QString& root,const RunHistoryEntry& entry,const RunPair& pair);

class HotReverify final : public QWidget {
public:
    using Launch=std::function<QString(const HistoryIntent&)>;
    explicit HotReverify(QWidget* owner,Launch launch,std::function<void()> review);
    ~HotReverify() override;
    QWidget* compactControl() const;
    void setTaskRegionVisible(bool);
    void setContext(const QString& root,bool blocked,bool busy,
                    const std::optional<RunHistoryEntry>& selected={},const RunPair& pair={});
private:
    struct Data;
    std::unique_ptr<Data> d;
    void invalidate();
    void scan();
    void render();
    void begin();
};
}
