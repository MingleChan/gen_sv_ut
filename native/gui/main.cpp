#include "sim/edition.hpp"
#include "gui/window.hpp"
#include "gui/protocol_dialog.hpp"
#include "core/project_ir.hpp"
#include "sim/backend.hpp"
#include "core/sv_text.hpp"
#include <iostream>
#include "gui/studio.hpp"
#include <QApplication>
#include <QTimer>
#include <QWindow>
#include <QPixmap>
#include <QCommandLineParser>

int main(int argc, char** argv) {
    svut::desktop::installQtMessageFilter();
    QApplication app(argc,argv);
    app.setApplicationName("svut-studio");
    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addOption({"workbench","Open the full project workbench."});
    cli.addOption({"protocol","Open the protocol stimulus wizard."});
    cli.addOption({"project-ir", "Validate and display the canonical project IR."});
    cli.addOption({"backend-quick","Run the same explicit E04 lightweight backend pipeline.","profile"});
    cli.addOption({"backend-iverilog","Icarus compiler executable.","path"});
    cli.addOption({"backend-vvp","Icarus runtime executable.","path"});
    cli.addOption({"backend-require","Required verification level.","level"});
    cli.addOption({"self-test", "Show, render, verify the optional project and exit."});
    cli.addPositionalArgument("project", "Generated UT directory", "[project]");
    cli.process(app);
    if (cli.isSet("protocol") || (svut::edition::uvs()&&argc==1)) {
        const auto files=cli.positionalArguments();
        if(files.size()>1)cli.showHelp(2);
        svut::desktop::ProtocolDialog wizard(nullptr,{},files.value(0));
        wizard.show();
        return app.exec();
    }
    const auto args=cli.positionalArguments();
    if (args.size()>1) cli.showHelp(2);
    if (cli.isSet("backend-quick")) {
        if (args.size()!=1 || cli.isSet("project-ir") || cli.isSet("self-test")) cli.showHelp(2);
        try {
            svut::sim::Args command={"backend","quick",args.front().toStdString(),"--profile",cli.value("backend-quick").toStdString()};
            for(const auto& [option,key]: {std::pair{"backend-iverilog","--iverilog"},std::pair{"backend-vvp","--vvp"},std::pair{"backend-require","--require"}})
                if(cli.isSet(option)){command.push_back(key);command.push_back(cli.value(option).toStdString());}
            return svut::backend::cli(command);
        }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 2;}
    }
    if (cli.isSet("project-ir")) {
        if (args.size()!=1) cli.showHelp(2);
        try {
            std::cout<<svut::ir::load(svut::sv::path_from_utf8(args.first().toStdString())).dump(2)<<"\n";
            return 0;
        } catch (const std::exception& e) { std::cerr<<e.what()<<"\n"; return 2; }
    }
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
