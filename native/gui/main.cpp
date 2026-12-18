#include "gui/window.hpp"
#include <QApplication>
#include <QCommandLineParser>

int main(int argc, char** argv) {
    QApplication app(argc,argv);
    app.setApplicationName("gen_sv_ut_gui");
    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addPositionalArgument("project", "Generated UT directory", "[project]");
    cli.process(app);
    const auto args=cli.positionalArguments();
    if (args.size()>1) cli.showHelp(2);
    svut::desktop::Window window;
    window.show();
    if (!args.empty()) window.openProject(args.first());
    return app.exec();
}
