#pragma once
#include <QWidget>
#include <QScreen>
#include <QSet>
#include <QIcon>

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
QIcon studioGlyph(int id,QColor color,qreal scale);
void highlightSv(QPlainTextEdit* editor);
bool shouldSuppressQtMessage(QtMsgType type, const QString& message);
void installQtMessageFilter();

class TimingView final : public QWidget {
    int beats=0, cursor=0, first=0, columns=6;
    QSet<int> outputs;
    QString title, message;
    void select(int cycle);
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
public:
    TimingView();
    void configure(QString name, QString count, QString latency);
};
}
