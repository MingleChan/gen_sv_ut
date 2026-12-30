#pragma once

#include "gui/event_evidence.hpp"
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

namespace svut::desktop {
// Temporarily give the selected evidence the width of the result area. The
// original timeline, event index, decode and wave cursor remain the owners.
// No second index is loaded and no hidden copy of the result is maintained.
class HistoryIssueView final : public QWidget {
public:
    HistoryIssueView(EventEvidencePanel* panel, QVBoxLayout* host, QWidget* log,
                     QWidget* previous, QPushButton* origin, QWidget* parent)
        : QWidget(parent), events(panel), home(host), following(log),
          overview(previous), source(origin) {
        setObjectName("on05HistoryIssue");
        auto* body=new QVBoxLayout(this);
        body->setContentsMargins(0,0,0,0);
        auto* heading=new QHBoxLayout;
        title=new QLabel;
        title->setObjectName("on05HistoryContext");
        title->setTextFormat(Qt::PlainText);
        title->setWordWrap(true);
        title->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
        heading->addWidget(title,1);
        auto* back=new QPushButton("返回摘要  Esc");
        back->setObjectName("on05IssueBack");
        back->setAutoDefault(false);
        heading->addWidget(back);
        body->addLayout(heading);
        body->addWidget(area=new QScrollArea,1);
        area->setObjectName("on05IssueScroll");
        area->setWidgetResizable(true);
        area->setFrameShape(QFrame::NoFrame);
        connect(back,&QPushButton::clicked,this,[this]{restore(true);});
        // These are the same controls used inside the ordinary proof view.
        // Make the selected detail visible even on a short laptop display.
        for(const auto& [id,target]:std::initializer_list<std::pair<const char*,const char*>>{
                {"eventMiniWaveToggle","miniWaveScroll"},{"eventValueToggle","eventValueScroll"},
                {"eventWaveJumpToggle","waveJumpPanel"}}){
            if(auto* b=events->findChild<QPushButton*>(id))
                connect(b,&QPushButton::clicked,this,[this,target]{
                    if(isHidden())return;
                    QTimer::singleShot(0,this,[this,target]{
                        if(isHidden())return;
                        if(auto* view=events->findChild<QWidget*>(target);view&&view->isVisible())
                            area->ensureWidgetVisible(view,4,4);
                    });
                });
        }
        hide();
    }

    void open(const QString& context) {
        title->setText(context);
        if(!isHidden())return;
        home->removeWidget(events);
        overview->hide();
        area->setWidget(events);
        show();
        events->show();
    }

    void restore(bool focus=false) {
        if(isHidden())return;
        hide();
        area->takeWidget();
        home->insertWidget(home->indexOf(following),events);
        events->setVisible(events->property("eventState")!="idle");
        overview->show();
        if(focus&&source->isVisible())source->setFocus(Qt::ShortcutFocusReason);
    }
private:
    EventEvidencePanel* events;
    QVBoxLayout* home;
    QWidget *following,*overview;
    QPushButton* source;
    QScrollArea* area;
    QLabel* title;
};
} // namespace svut::desktop
