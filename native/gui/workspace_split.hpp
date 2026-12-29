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
            const int minPx=axis==Qt::Horizontal?160:86;
            const auto validRange=usePixels?(stored>=minPx && stored<=360):(stored>=1 && stored<=9999);
            desired=valid && validRange?stored:-1;
        }
        absolute=usePixels;
        fallback=initial;
        const bool axisChanged=orientation()!=axis;
        if (axisChanged) setOrientation(axis);
        lastVisible=shown;
        if (changed) queueRestore();
    }

    // Some scrollable layouts switch axis and then establish their true
    // extent in the same resize event. Apply the saved/default divider
    // immediately so the first physical grip is accessible before the
    // queued resize restoration. No preference is saved by this method.
    void restoreNow() {restoreSizes();}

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
        bool hovered=false;
    public:
        explicit Grip(WorkspaceSplit* split)
            : QSplitterHandle(split->orientation(),split) {
            setAttribute(Qt::WA_Hover);
            setToolTip(tr("拖动调整分栏，双击恢复默认"));
            setAccessibleName(toolTip());
        }
    protected:
        void enterEvent(QEnterEvent* event) override { hovered=true; update(); QSplitterHandle::enterEvent(event); }
        void leaveEvent(QEvent* event) override { hovered=false; update(); QSplitterHandle::leaveEvent(event); }
        void paintEvent(QPaintEvent* event) override {
            QSplitterHandle::paintEvent(event);
            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing);
            auto color=hovered?palette().color(QPalette::HighlightedText):palette().color(QPalette::WindowText);
            color.setAlpha(hovered?230:72);
            painter.setPen(QPen(color,2,Qt::SolidLine,Qt::RoundCap));
            const auto c=rect().center();
            const int half=hovered?22:13;
            if (orientation()==Qt::Horizontal)
                painter.drawLine(c-QPoint(0,half),c+QPoint(0,half));
            else painter.drawLine(c-QPoint(half,0),c+QPoint(half,0));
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
            restoreSizes();
        });
    }
    void restoreSizes() {
        if (!isVisible() || key.isEmpty()) return;
        const auto visible=participating();
        if (visible.size()!=2) return;
        const int extent=(orientation()==Qt::Horizontal?width():height())-handleWidth();
        if (extent<=1) return;
        const int value=desired>=0?desired:fallback;
        const int minPx=orientation()==Qt::Horizontal?160:86;
        const int first=absolute?qBound(minPx,value,360):qRound(extent*value/10000.0);
        QList<int> next(count(),0);
        next[visible.first()]=qBound(1,first,extent-1);
        next[visible.last()]=extent-next[visible.first()];
        setSizes(next);
    }

    QTimer saveTimer;
    QString key,pendingKey;
    QList<int> lastVisible;
    int desired=-1,fallback=5000,pendingValue=0;
    bool absolute=false,removePending=false,restoreQueued=false;
};
}
