#pragma once
#include "sim/event_timeline.hpp"
#include <QWidget>
#include <functional>
#include <memory>

class QLabel;
class QPushButton;
class QPlainTextEdit;
class QTableView;
namespace svut::desktop {
class TimelineTableModel;
class EventTimelinePanel final:public QWidget {
public:
    using Selection=std::function<void(const events::Event*)>;
    explicit EventTimelinePanel(QWidget* parent=nullptr);
    void setIndex(std::shared_ptr<const events::Index> source,timeline::Scope scope);
    void clear();
    void setSelectionHandler(Selection handler);
    bool hasFirst()const;
    void selectFirst();
    bool selectEventSeq(std::uint64_t seq);
private:
    TimelineTableModel* model=nullptr;
    QLabel *coverage=nullptr,*detail=nullptr;
    QPushButton* filter=nullptr;
    QTableView* table=nullptr;
    QPlainTextEdit* record=nullptr;
    Selection handler;
    const events::Event* selected=nullptr;
    void showSelection(const events::Event* event);
    void selectSeq(std::uint64_t seq);
    void updateFilter();
    void updateCoverage();
};
}
