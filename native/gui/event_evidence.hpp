#pragma once
#include "sim/events.hpp"
#include "sim/mini_wave.hpp"
#include "sim/wave_jump.hpp"
#include "third_party/json.hpp"
#include <QWidget>
#include <QByteArray>
#include <QString>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QLabel;
class QPushButton;
class QScrollArea;
namespace svut::desktop {
class EventTimelinePanel;
class EventValuePanel;
class MiniWavePanel;
class WaveJumpPanel;
class Ev05SourcePanel;
// The data layer is shared with CLI audit. A separate cancellable worker for
// the selected task prevents GUI display limits from determining event counts.
class EventEvidencePanel final : public QWidget {
public:
    using Selection=std::function<void(const events::Event*)>;
    explicit EventEvidencePanel(QWidget* parent=nullptr);
    ~EventEvidencePanel() override;
    void reset();
    void load(QString canonicalPath,QString expectedRun,QString expectedTask,QByteArray originalDigest={});
    const events::Index* index() const { return data.get(); }
    // Only exact captured E03 identity may drive a historical selection.
    bool selectExactCoverageEvent(const nlohmann::json& locator);
    // Synchronous exact original Event, valid while this selection's shared
    // Index lives. Consumers copy selected data if they retain it. nullptr
    // is published before clearing/replacing an index, never a synthetic row.
    void setSelectionHandler(Selection handler);
    // Producing run context follows load(); no adjacent/latest file is
    // discovered by this widget. Full original source SHA is required.
    void setWaveSource(mini_wave::Context context);
    void setWaveJumpSource(wave_jump::Context context);
    void setSourceProof(const QString& rtlPath,const QString& expectedSha256);
    void setDecodeContext(const QString& root,const nlohmann::json& proof,const QString& run);
    void setStateHandler(std::function<void()> handler){stateHandler=std::move(handler);}
private:
    QLabel* status=nullptr;
    QPushButton *cancel=nullptr,*toggle=nullptr,*first=nullptr,*deep=nullptr,*valueToggle=nullptr,*waveToggle=nullptr,*jumpToggle=nullptr,*sourceToggle=nullptr;
    EventTimelinePanel* timelinePanel=nullptr;
    EventValuePanel* valuePanel=nullptr;
    MiniWavePanel* wavePanel=nullptr;
    WaveJumpPanel* jumpPanel=nullptr;
    Ev05SourcePanel* sourcePanel=nullptr;
    wave_jump::Context jumpContext;
    bool jumpOpen=false;
    mini_wave::Context waveContext;
    std::optional<std::uint64_t> waveCenter;
    std::optional<std::uint64_t> activeWindowFromFs,activeWindowToFs;
    bool waveOpen=false,sourceOpen=false;
    QString sourceRtlPath,sourceExpectedSha,selectedField;
    QScrollArea* valueScroll=nullptr;
    quint64 generation=0;
    std::shared_ptr<std::atomic_bool> cancelled;
    std::shared_ptr<events::Index> data;
    QString selectedPath,selectedRun,selectedTask;
    QByteArray selectedDigest;
    bool expanded=false,deepScope=false,valueOpen=false,selectedValue=false;
    Selection selectionHandler;
    std::function<void()> stateHandler;
    void stop();
    void setState(const QString& state,const QString& message);
    void clearData();
    void updateActions();
    void startLoad(QString path,QString expectedRun,QString expectedTask,QByteArray originalDigest,
                   bool wantDeep,std::optional<events::SourceStamp> expected);
    void selectEvent(const events::Event* event);
};
}
