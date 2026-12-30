#pragma once

#include "gui/event_evidence.hpp"
#include <QApplication>
#include <QTreeWidget>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

namespace svut::desktop {
// Loading a log or restoring a splitter can push the selected failure out of
// either enclosing viewport. Follow only an explicit "next failure" request
// and release it on manual scrolling or a change of selection or focus.
class HistoryTaskReveal final : public QObject {
public:
    HistoryTaskReveal(QTreeWidget* tree, QPushButton* source, QScrollArea* detail, QScrollArea* page)
        : QObject(tree), tasks(tree), inner(detail), outer(page) {
        tasks->viewport()->installEventFilter(this);
        connect(tasks,&QTreeWidget::currentItemChanged,this,[this]{release();});
        connect(qApp,&QApplication::focusChanged,this,[this,source](QWidget*,QWidget* now){
            if(now!=tasks && now!=source)release();
        });
        QAbstractScrollArea* areas[]={tree,detail,page};
        for(auto* area:areas){
            for(auto* bar:{area->horizontalScrollBar(),area->verticalScrollBar()}){
                connect(bar,&QScrollBar::rangeChanged,this,[this]{schedule();});
                connect(bar,&QScrollBar::actionTriggered,this,[this]{release();});
                connect(bar,&QScrollBar::sliderPressed,this,[this]{release();});
            }
        }
    }
    void reveal(){
        target=tasks->currentIndex();
        schedule();
    }
protected:
    bool eventFilter(QObject*,QEvent* event) override {
        switch(event->type()){
        case QEvent::Resize: schedule();break;
        case QEvent::Hide:
        case QEvent::MouseButtonPress:
        case QEvent::Wheel: release();break;
        default: break;
        }
        return false;
    }
private:
    QTreeWidget* tasks;
    QScrollArea *inner,*outer;
    QPersistentModelIndex target;
    bool queued=false;
    void release(){target=QPersistentModelIndex();}
    void schedule(){
        if(queued || !target.isValid())return;
        queued=true;
        QTimer::singleShot(0,this,[this]{
            queued=false;
            if(!target.isValid() || target!=tasks->currentIndex() || !tasks->isVisible())return;
            auto* row=tasks->currentItem();
            if(!row)return;
            tasks->scrollToItem(row,QAbstractItemView::PositionAtCenter);
            const auto rect=tasks->visualItemRect(row).intersected(tasks->viewport()->rect());
            if(rect.isEmpty())return;
            for(auto* scroll:{inner,outer}){
                const auto pt=tasks->viewport()->mapTo(scroll->widget(),rect.center());
                scroll->ensureVisible(pt.x(),pt.y(),0,rect.height()/2+2);
            }
        });
    }
};

// A read-only QPlainTextEdit may scroll the last character into view
// while its one-pixel caret is still at viewport.width(). Also, on short
// screens the proof pane can itself be clipped by two outer scroll areas.
// Reveal the actual insertion point, inside out, without changing selection.
class HistoryLog final : public QPlainTextEdit {
public:
    HistoryLog(){
        connect(this,&QPlainTextEdit::cursorPositionChanged,this,[this]{scheduleReveal();});
    }
    void revealCaret(){
        if(!tracking||!hasFocus()||!isVisible())return;
        ensureCursorVisible();
        const auto cursor=cursorRect();
        const int width=viewport()->width();
        auto* bar=horizontalScrollBar();
        if(cursor.right()>=width-1)bar->setValue(bar->value()+cursor.right()-width+4);
        else if(cursor.left()<1)bar->setValue(bar->value()+cursor.left()-2);
        const auto caret=cursorRect();
        for(auto* p=parentWidget();p;p=p->parentWidget()){
            auto* area=qobject_cast<QScrollArea*>(p);
            if(!area||!area->widget()||!area->widget()->isAncestorOf(viewport()))continue;
            const auto point=viewport()->mapTo(area->widget(),caret.center());
            area->ensureVisible(point.x(),point.y(),5,caret.height()/2+6);
        }
    }
protected:
    void focusInEvent(QFocusEvent* event) override{
        QPlainTextEdit::focusInEvent(event);
        // The summary, evidence and splitter sizes settle independently.
        // Track geometry only while the reader owns keyboard focus. A user
        // scrolling any enclosing pane deliberately suspends this behavior.
        stopWatching();
        tracking=true;
        for(auto* p=this->parentWidget();p;p=p->parentWidget()){
            p->installEventFilter(this);
            watched.push_back(p);
            if(auto* area=qobject_cast<QScrollArea*>(p)){
                for(auto* bar:{area->horizontalScrollBar(),area->verticalScrollBar()}){
                    connections.append(connect(bar,&QScrollBar::actionTriggered,this,[this]{tracking=false;}));
                    connections.append(connect(bar,&QScrollBar::sliderPressed,this,[this]{tracking=false;}));
                }
            }
            if(p->isWindow())break;
        }
        scheduleReveal();
    }
    void focusOutEvent(QFocusEvent* event) override{
        stopWatching();
        QPlainTextEdit::focusOutEvent(event);
    }
    void keyPressEvent(QKeyEvent* event) override{
        switch(event->key()){
        case Qt::Key_Home: case Qt::Key_End: case Qt::Key_Left:
        case Qt::Key_Right: case Qt::Key_Up: case Qt::Key_Down:
        case Qt::Key_PageUp: case Qt::Key_PageDown:
            tracking=true;
            scheduleReveal();
            break;
        }
        QPlainTextEdit::keyPressEvent(event);
    }
    void wheelEvent(QWheelEvent* event) override{
        tracking=false;
        QPlainTextEdit::wheelEvent(event);
    }
    bool eventFilter(QObject* target,QEvent* event) override{
        if(event->type()==QEvent::Move||event->type()==QEvent::Resize)scheduleReveal();
        return QPlainTextEdit::eventFilter(target,event);
    }
    void moveEvent(QMoveEvent* event) override{
        QPlainTextEdit::moveEvent(event);
        scheduleReveal();
    }
private:
    bool queued=false,tracking=false;
    QList<QPointer<QWidget>> watched;
    QList<QMetaObject::Connection> connections;
    void stopWatching(){
        tracking=false;
        for(auto& widget:watched)if(widget)widget->removeEventFilter(this);
        watched.clear();
        for(const auto& connection:connections)disconnect(connection);
        connections.clear();
    }
    void scheduleReveal(){
        if(!tracking||!hasFocus()||queued)return;
        queued=true;
        QTimer::singleShot(0,this,[this]{queued=false;revealCaret();});
    }
};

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
