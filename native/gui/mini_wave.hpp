#pragma once
#include "sim/mini_wave.hpp"
#include <QWidget>
#include <QString>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QLabel;
class QPushButton;
class QComboBox;
class QScrollArea;
namespace svut::desktop {
class MiniWaveCanvas;
class MiniWavePanel final: public QWidget {
public:
    explicit MiniWavePanel(QWidget* parent=nullptr);
    ~MiniWavePanel()override;
    void bind(std::shared_ptr<const events::Index> source,std::uint64_t seq,
              mini_wave::Context context,const QString& originalLog);
    void reset();
    void setActive(bool active);
    void setEventSelector(std::function<void(std::uint64_t)> handler);
    void setWindowHandler(std::function<void(std::optional<std::uint64_t>,std::optional<std::uint64_t>)> handler);
    std::optional<std::uint64_t> windowFromFs() const;
    std::optional<std::uint64_t> windowToFs() const;
private:
    QLabel *status=nullptr,*sourceLabel=nullptr,*deltaLabel=nullptr;
    QPushButton *cancel=nullptr,*zoomIn=nullptr,*zoomOut=nullptr,*panLeft=nullptr,*panRight=nullptr,
        *cursorAButton=nullptr,*cursorBButton=nullptr;
    QComboBox* signalPicker=nullptr;
    QScrollArea* scroll=nullptr;
    MiniWaveCanvas* canvas=nullptr;
    std::shared_ptr<const events::Index> index;
    std::shared_ptr<const mini_wave::Model> view;
    mini_wave::Context context;
    QString logPath;
    std::uint64_t centerSeq=0,lo=0,hi=0;
    std::optional<std::uint64_t> a,b,curFromFs,curToFs;
    std::shared_ptr<std::atomic_bool> token;
    quint64 generation=0;
    bool active=false;
    std::function<void(std::uint64_t)> selector;
    std::function<void(std::optional<std::uint64_t>,std::optional<std::uint64_t>)> windowHandler;
    void stop();
    void start();
    void state(const QString& value,const QString& message);
    void clearView();
    bool verifyHot();
    void refresh();
    void range(int action);
    void cursor(std::uint64_t tick);
};
}
