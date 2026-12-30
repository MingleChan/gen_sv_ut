#include "on04_f2_ui_driver.hpp"

namespace {
using namespace on04_f2;
#define CHECK(x) do { if (!(x)) qFatal("GP02 line %d: %s", __LINE__, #x); } while(false)

QDialog* openAudit(Window& window, Evidence& evidence, bool project) {
    auto* menu = field<QMenu>(window, project ? "zoneTaskMenu" : "fileMenu");
    bool selected = false;
    QTimer observe;
    observe.setInterval(35);
    QObject::connect(&observe, &QTimer::timeout, &window, [&] {
        if (!menu->isVisible()) return;
        observe.stop();
        auto* action = window.findChild<QAction*>("auditExternalLogAction");
        evidence.event("open-menu", {{"menu", menu->objectName()},
                                     {"visible-audit", ux02_routes::menuHit(menu, action)}});
        evidence.capture(*menu, project ? "result-menu" : "file-menu");
        CHECK(ux02_routes::menuHit(menu, action) && action->isEnabled());
        CHECK(action->text().contains("审计外部日志"));
        const auto point = menu->actionGeometry(action).center();
        QTest::mouseMove(menu, point);
        QTest::mouseClick(menu, Qt::LeftButton, {}, point);
        selected = true;
    });
    observe.start();
    if (project) {
        click(field<QToolButton>(window, "zoneTaskActions"));
    } else {
        auto* bar = field<QMenuBar>(window, "studioMenu");
        const auto point = bar->actionGeometry(menu->menuAction()).center();
        CHECK(bar->actionAt(point) == menu->menuAction() && ux02_routes::hit(bar, point));
        QTest::mouseClick(bar, Qt::LeftButton, {}, point);
    }
    CHECK(QTest::qWaitFor([&] { return selected && QApplication::activeModalWidget(); }));
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    CHECK(dialog && dialog->objectName() == "gp02AuditDialog" && QTest::qWaitForWindowExposed(dialog));
    return dialog;
}
}

int main(int argc, char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid() && argc == 4);
    for (const auto* variable : {"HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"})
        qputenv(variable, QFile::encodeName(tmp.filePath(variable)));
    QApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    Evidence evidence(app.arguments()[3]);
    Window window;
    window.resize(790, 545);
    window.move(3, 3);
    window.show();
    CHECK(QTest::qWaitForWindowExposed(&window) && window.project().isEmpty());
    auto* dialog = openAudit(window, evidence, false);
    QTest::keyClick(dialog, Qt::Key_Escape);
    CHECK(!QApplication::activeModalWidget());
}
