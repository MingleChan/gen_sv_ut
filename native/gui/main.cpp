#include "gui/window.hpp"
#include "gui/studio.hpp"
#include <QApplication>
#include <QTimer>
#include <QWindow>
#include <QPixmap>
#include <QCommandLineParser>

int main(int argc, char** argv) {
    svut::desktop::installQtMessageFilter();
    QApplication app(argc,argv);
    app.setApplicationName("gen_sv_ut_gui");
    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addOption({"self-test", "Show, render, verify the optional project and exit."});
    cli.addPositionalArgument("project", "Generated UT directory", "[project]");
    cli.process(app);
    const auto args=cli.positionalArguments();
    if (args.size()>1) cli.showHelp(2);
    svut::desktop::Window window;
    window.show();
    if (!args.empty()) window.openProject(args.first());
    QTimer check;
    if (cli.isSet("self-test")) {
        QTimer::singleShot(30000, &app, []{ QCoreApplication::exit(3); });
        QObject::connect(&check, &QTimer::timeout, &app, [&] {
            if (window.loading() || !window.windowHandle()->isExposed()) return;
            const bool loaded = args.empty() || !window.project().isEmpty();
            app.exit(loaded && !window.grab().isNull() ? 0 : 1);
        });
        check.start(50);
    }
    return app.exec();
}
