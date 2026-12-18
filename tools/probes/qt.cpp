#include <QApplication>
#include <QLabel>
#include <QTimer>
#include <iostream>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QLabel window(QStringLiteral("工程预览 · gen_sv_ut"));
    window.show();
    QTimer::singleShot(200, [&] {
        std::cout << qVersion() << ' ' << app.platformName().toStdString() << '\n';
        app.exit(window.isVisible() && !window.grab().isNull() ? 0 : 1);
    });
    return app.exec();
}
