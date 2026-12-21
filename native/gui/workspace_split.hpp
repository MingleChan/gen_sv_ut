#pragma once

#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QSplitter>
#include <QTimer>

namespace svut::desktop {

// Owns only layout, not the workspace's data. Explicit divider interaction
// changes preferences; sizing by the layout engine never persists anything.
class WorkspaceSplit final : public QSplitter {
public:
    explicit WorkspaceSplit(const QString& id, QWidget* parent=nullptr)
        : QSplitter(parent), saveTimer(this) {
        setObjectName(id);
        setAccessibleName(tr("可调整分栏"));
        setHandleWidth(12);
        setChildrenCollapsible(false);
        saveTimer.setSingleShot(true);
        connect(&saveTimer,&QTimer::timeout,this,&WorkspaceSplit::flush);
        connect(this,&QSplitter::splitterMoved,this,[this]{
            const auto parts=sizes();
            const auto visible=participating();
            if (visible.size()!=2 || key.isEmpty()) return;
            const auto first=parts.value(visible.first()), second=parts.value(visible.last());
            const auto total=first+second;
            if (first<1 || second<1) return;
            // 10000 units make restoration deterministic within one pixel;
            // the navigation is the exception, remembered in logical pixels.
            desired=absolute?first:qRound(10000.0*first/total);
            pendingKey=key;
            pendingValue=desired;
            removePending=false;
            saveTimer.start(250);
        });
    }
    ~WorkspaceSplit() override {flush();}

    void configure(const QString& scope, Qt::Orientation axis, bool narrow,
                   int initial, bool usePixels=false) {
        const auto next=QString("layout/v3/%1/%2/%3")
            .arg(scope,axis==Qt::Horizontal?"horizontal":"vertical",narrow?"narrow":"wide");
        const auto shown=participating();
        const bool changed=next!=key || orientation()!=axis || shown!=lastVisible;
        if (next!=key) {
            flush();
            key=next;
            bool valid=false;
            const auto stored=QSettings("SVUT","Studio").value(key).toInt(&valid);
            const auto validRange=usePixels?(stored>=160 && stored<=360):(stored>=1 && stored<=9999);
            desired=valid && validRange?stored:-1;
        }
        absolute=usePixels;
        fallback=initial;
        const bool axisChanged=orientation()!=axis;
        if (axisChanged) setOrientation(axis);
        lastVisible=shown;
        if (changed) queueRestore();
    }

    void reset() {
        if (key.isEmpty()) return;
        desired=-1;
        pendingKey=key;
        removePending=true;
        saveTimer.start(250);
        queueRestore();
    }

    void flush() {
        if (pendingKey.isEmpty()) return;
        saveTimer.stop();
        QSettings settings("SVUT","Studio");
        if (removePending) settings.remove(pendingKey);
        else settings.setValue(pendingKey,pendingValue);
        pendingKey.clear();
        settings.sync();
    }

protected:
    class Grip final : public QSplitterHandle {
    public:
        explicit Grip(WorkspaceSplit* split)
            : QSplitterHandle(split->orientation(),split) {
            setToolTip(tr("拖动调整分栏，双击恢复默认"));
            setAccessibleName(toolTip());
        }
    protected:
        void paintEvent(QPaintEvent* event) override {
            QSplitterHandle::paintEvent(event);
            QPainter painter(this);
            auto color=palette().color(QPalette::WindowText);
            color.setAlpha(102);
            painter.setPen(QPen(color,2,Qt::SolidLine,Qt::RoundCap));
            const auto c=rect().center();
            if (orientation()==Qt::Horizontal)
                painter.drawLine(c-QPoint(0,10),c+QPoint(0,10));
            else painter.drawLine(c-QPoint(10,0),c+QPoint(10,0));
        }
        void mouseDoubleClickEvent(QMouseEvent* event) override {
            if (event->button()!=Qt::LeftButton) return QSplitterHandle::mouseDoubleClickEvent(event);
            static_cast<WorkspaceSplit*>(splitter())->reset();
            event->accept();
        }
    };

    QSplitterHandle* createHandle() override {return new Grip(this);}
    void showEvent(QShowEvent* e) override {QSplitter::showEvent(e);queueRestore();}
    void hideEvent(QHideEvent* e) override {flush();QSplitter::hideEvent(e);}
    void resizeEvent(QResizeEvent* e) override {
        QSplitter::resizeEvent(e);
        queueRestore();
    }

private:
    QList<int> participating() const {
        QList<int> shown;
        for (int i=0;i<count();++i) if (!widget(i)->isHidden()) shown<<i;
        return shown;
    }
    void queueRestore() {
        if (restoreQueued) return;
        restoreQueued=true;
        QTimer::singleShot(0,this,[this]{
            restoreQueued=false;
            if (!isVisible() || key.isEmpty()) return;
            const auto visible=participating();
            if (visible.size()!=2) return;
            const int extent=(orientation()==Qt::Horizontal?width():height())-handleWidth();
            if (extent<=1) return;
            const int value=desired>=0?desired:fallback;
            const int first=absolute?qBound(160,value,360):qRound(extent*value/10000.0);
            QList<int> next(count(),0);
            next[visible.first()]=qBound(1,first,extent-1);
            next[visible.last()]=extent-next[visible.first()];
            setSizes(next);
        });
    }

    QTimer saveTimer;
    QString key,pendingKey;
    QList<int> lastVisible;
    int desired=-1,fallback=5000,pendingValue=0;
    bool absolute=false,removePending=false,restoreQueued=false;
};
}
