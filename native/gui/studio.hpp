#pragma once
#include <QWidget>
#include <QSet>

class QPlainTextEdit;
class QListWidget;
namespace svut::desktop {
void styleStudio(QWidget* window, QListWidget* nav, bool dark, int size);
void highlightSv(QPlainTextEdit* editor);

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
