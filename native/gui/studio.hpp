#pragma once
#include <QWidget>
#include <QScreen>
#include <QMap>
#include <QIcon>
#include <functional>
#include <optional>

class QPlainTextEdit;
class QListWidget;
namespace svut::desktop {
// Use logical pixels from the owner's screen, including fractional DPI.
// Leave space for window decorations without restricting later resizing.
inline void sizeForScreen(QWidget& window,int width,int height) {
    const auto owner=window.parentWidget();
    auto screen=owner?owner->screen():window.screen();
    QSize target(width,height);
    if (screen) {
        const auto avail=screen->availableGeometry().size()-QSize(16,44);
        if (avail.width()>0 && avail.height()>0) target=target.boundedTo(avail);
    }
    window.resize(target);
}

void styleStudio(QWidget* window, QListWidget* nav, bool dark, int size);
void refreshStudioGlyphs(QWidget* window,QListWidget* nav,bool dark);
QIcon studioGlyph(int id,QColor color,qreal scale);
void highlightSv(QPlainTextEdit* editor);
bool shouldSuppressQtMessage(QtMsgType type, const QString& message);
void installQtMessageFilter();
// Same observed generated clocking declaration used by Conditions and TimingView.
QString projectSamplingEdge(const QString& project);

class TimingView final : public QWidget {
public:
    // One packet, relative to is_kind_head. Indices refer to out_lat, not time order.
    struct Sample {
        QString acceptance, input;
        QList<int> outputs, nbaExample;
        bool early=false;
    };
    TimingView();
    void configure(QString name, QString count, QString latency, QString headCondition={},QString edge="posedge");
    Sample sampleAt(int cycle) const;
    // Installed only for a resolved canonical editable instruction. The
    // owner must verify the captured project/row/revision before accepting.
    using DragHandler=std::function<bool(int ordinal,int from,int to)>;
    void setDragHandler(DragHandler handler,std::function<bool()> begin={});
    bool dragging() const {return drag.has_value();}
    void cancelDrag();

private:
    struct Grid {
        QFont font;
        int top, bottom, left, columns, first;
    };
    Grid grid() const;
    struct Marker {QRect rect; QList<int> ordinals;};
    struct Drag {int ordinal,origin; QPoint start; std::optional<int> target; bool moved=false;};
    QList<Marker> markers(const Grid&,int column) const;
    std::optional<int> targetAt(const Grid&,const QPoint&) const;
    std::optional<Marker> markerAt(const Grid&,const QPoint&) const;
    void cancelPreview();
    DragHandler dragHandler;
    std::function<bool()> dragBegin;
    std::optional<Drag> drag;
    std::optional<Marker> pendingPicker;
    int armedOrdinal=-1;
    QString dragNote;

    int beats=0, cursor=0, first=0, last=0;
    bool customHead=false;
    QMap<int,QList<int>> outputs;
    QString title, message, summary, description, samplingEdge;
    void select(qint64 cycle);
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
    void hideEvent(QHideEvent*) override;
};
}
