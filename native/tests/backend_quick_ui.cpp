// Actual Window, production Run-page toggle, mouse click and CLI QProcess.
// Compare the real inline result against the same CLI invocation, not a widget
// existence check or a mocked process.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtWidgets>
#include <QtTest>
#include <QJsonDocument>
#include <QJsonArray>
#include <QProcess>
#include <QScreen>
#define CHECK(x) do{if(!(x)){qCritical()<<__LINE__<<#x;return 1;}}while(false)
namespace {
QByteArray read(const QString& path){QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};}
bool write(const QString& path,const QByteArray& data){QFile f(path);return f.open(QIODevice::WriteOnly)&&f.write(data)==data.size();}
QJsonObject call(const QString& exe,const QStringList& args,bool ok=true){
    QProcess p;p.start(exe,args);
    if(!p.waitForFinished(65000)||(p.exitCode()==0)!=ok){qCritical()<<"backend command failed"<<args<<p.readAllStandardOutput()<<p.readAllStandardError();return {};}
    const auto doc=QJsonDocument::fromJson(p.readAllStandardOutput());
    return doc.object();
}
bool click(QWidget* widget){
    if(!widget){qCritical()<<"E04 click missing control";return false;}
    const auto point=widget->rect().center(),global=widget->mapToGlobal(point);
    auto* under=QApplication::widgetAt(global);
    const auto screen=QGuiApplication::primaryScreen()->geometry();
    if(!widget->isVisible()||!widget->isEnabled()||!widget->visibleRegion().contains(point)||
       !screen.contains(global)||(under!=widget&&!widget->isAncestorOf(under))){
        qCritical()<<"E04 click refused"<<widget->objectName()<<widget->geometry()
          <<"visible"<<widget->isVisible()<<"enabled"<<widget->isEnabled()<<"visibleRegion"<<widget->visibleRegion()
          <<"center"<<point<<"global"<<global<<"under"<<(under?under->objectName():QString("<none>"))
          <<"parent"<<(widget->parentWidget()?widget->parentWidget()->objectName():QString("<none>"))
          <<"window"<<widget->window()->geometry()<<"screen"<<screen;
        for(auto* p=widget;p;p=p->parentWidget())qCritical()<<"  ancestor"<<p->objectName()<<p->geometry()<<p->visibleRegion();
        auto screenshot=qEnvironmentVariable("SVUT_BACKEND_UI_DIAGNOSTIC");
        if(screenshot.isEmpty())screenshot=QDir::temp().filePath("svut-backend-ui-click-failure.png");
        qCritical()<<"failure screenshot"<<screenshot<<widget->window()->grab().save(screenshot);
        return false;
    }
    QTest::mouseClick(widget,Qt::LeftButton,Qt::NoModifier,point);return true;
}
}
int main(int argc,char**argv){
    QTemporaryDir temp;CHECK(temp.isValid()&&argc>=5);
#ifdef Q_OS_UNIX
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(temp.filePath("config")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(temp.filePath("data")));
#endif
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    const auto args=app.arguments();
    const auto cli=QFileInfo(args[1]).absoluteFilePath(),compiler=QFileInfo(args[2]).absoluteFilePath(),runner=QFileInfo(args[3]).absoluteFilePath();
    auto env=QProcessEnvironment::systemEnvironment();
    const auto path=QFileInfo(compiler).absolutePath()+QDir::listSeparator()+QFileInfo(runner).absolutePath()+QDir::listSeparator()+env.value("PATH");
    qputenv("PATH",QFile::encodeName(path));
    const auto alu=temp.filePath("alu design.sv"),rv=temp.filePath("rv design.sv");
    CHECK(write(alu,read(args[4])));
    CHECK(write(rv,R"(module elastic_pipe(input logic clk,rst_n,req_valid,
 output logic req_ready,input logic [7:0] req_data,
 output logic rsp_valid,input logic rsp_ready,output logic [7:0] rsp_data);
logic occupied;logic [7:0] saved;
assign req_ready=!occupied||rsp_ready;
assign rsp_valid=occupied;assign rsp_data=saved;
always @(posedge clk or negedge rst_n)begin
 if(!rst_n)begin occupied<=0;saved<=0;end
 else begin if(rsp_ready)occupied<=0;
 if(req_valid&&req_ready)begin saved<=req_data;occupied<=1;end end
end
endmodule)"));
    const auto protocol=temp.filePath("rv.json");
    CHECK(write(protocol,R"({"mode":"ordered_untagged","request_valid":"req_valid","request_ready":"req_ready","request_payload":["req_data"],"response_valid":"rsp_valid","response_ready":"rsp_ready","response_payload":["rsp_data"],"capacity":4,"wait_ready":12,"wait_available":20,"wait_consume":12})"));
    const auto aluProject=temp.filePath("alu project"),rvProject=temp.filePath("rv project");
    CHECK(!call(cli,{"project-ir","create",alu,aluProject,"--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low","-P","W=13"}).isEmpty());
    CHECK(!call(cli,{"project-ir","create",rv,rvProject,"--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low","--elastic",protocol}).isEmpty());
    svut::desktop::Window window;
    // Keep all click coordinates on the actual virtual desktop. A nominal
    // 1320-wide widget on Qt's default 800-wide offscreen screen is drawn
    // past the virtual display and widgetAt correctly refuses its buttons.
    const auto screen=QGuiApplication::primaryScreen()->availableGeometry();
    qInfo()<<"E04 physical virtual screen"<<screen;
    CHECK(screen.width()>=792&&screen.height()>=472);
    window.resize(qMin(1320,screen.width()-12),qMin(850,screen.height()-12));
    window.move(screen.topLeft()+QPoint(4,4));window.show();
    CHECK(QTest::qWaitForWindowExposed(&window));
    for(int i=0;i<2;i++){
        auto dest=i?rvProject:aluProject;const QString profile=i?"rv-echo":"alu";
        window.openProject(dest);
        CHECK(QTest::qWaitFor([&]{return !window.loading()&&QDir::cleanPath(window.project())==QDir::cleanPath(dest);},10000));
        window.selectPageKey("run");
        // Actual page/layout changes are queued; wait for display/layout event
        // processing just as an ordinary user's mouse click occurs afterward.
        QApplication::processEvents();
        QTest::qWait(100);
        auto toggle=window.findChild<QAbstractButton*>("backendQuickToggle");
        CHECK(QTest::qWaitFor([&]{return toggle&&toggle->isVisible()&&toggle->isEnabled();},5000));
        CHECK(click(toggle));
        auto* panel=window.findChild<QWidget*>("backendQuickPanel");
        CHECK(QTest::qWaitFor([&]{return panel&&panel->isVisible();},5000));
        auto* profiles=panel->findChild<QComboBox*>("backendQuickProfile");
        auto* run=panel->findChild<QPushButton*>("backendQuickRun");
        auto* detail=panel->findChild<QPlainTextEdit*>("backendQuickResult");
        auto* status=panel->findChild<QLabel*>("backendQuickStatus");
        auto* show=panel->findChild<QToolButton*>("backendQuickDetailsToggle");
        CHECK(profiles&&run&&detail&&status&&show);
        auto* page=window.findChild<QWidget*>("runPage");
        auto* formal=page?page->findChild<QPushButton*>("start"):nullptr;
        CHECK(formal&&!formal->isVisible()&&!formal->isEnabled());
        // The formal start normally moves to the shared header in compact mode.
        const auto original=window.size();
        window.resize(original.width(),qMin(720,original.height()));
        CHECK(QTest::qWaitFor([&]{return page->property("runResponsiveCompact").toBool();},2000));
        CHECK(!formal->isVisible()&&!formal->isEnabled()&&panel->isVisible());
        window.resize(original);QTest::qWait(100);
        CHECK(!formal->isVisible()&&!formal->isEnabled()&&panel->isVisible());
        profiles->setFocus();QTest::keyClick(profiles,Qt::Key_Home);
        if(i)QTest::keyClick(profiles,Qt::Key_Down);
        CHECK(profiles->currentData().toString()==profile);
        CHECK(QTest::qWaitFor([&]{return run->isEnabled()&&run->isVisible();},3000));
        CHECK(click(run));
        CHECK(QTest::qWaitFor([&]{return status->text().contains("功能冒烟通过")&&run->isEnabled();},65000));
        CHECK(status->text().contains("SUCCESS")&&status->text().contains("COMPLETE")&&status->text().contains("LIMITED")&&status->text().contains("不作正式签核"));
        CHECK(click(show));
        CHECK(QTest::qWaitFor([&]{return detail->isVisible();},3000));
        auto* evidenceTop=panel->findChild<QComboBox*>("backendQuickEvidenceMode");
        CHECK(evidenceTop&&evidenceTop->isVisible());
        QTest::qWait(60); // real layout settles before pixel geometry check
        const auto rowBottom=std::max(run->mapTo(panel,QPoint()).y()+run->height(),
                                      status->mapTo(panel,QPoint()).y()+status->height());
        const auto selectorTop=evidenceTop->mapTo(panel,QPoint()).y();
        const auto selectorBottom=selectorTop+evidenceTop->height();
        const auto textTop=detail->mapTo(panel,QPoint()).y();
        qInfo()<<"E04 evidence region actual geometry"<<"row bottom"<<rowBottom<<"selector top/bottom"<<selectorTop<<selectorBottom<<"text top"<<textTop<<"height"<<detail->height();
        CHECK(selectorTop>=rowBottom-2&&selectorTop-rowBottom<=20&&textTop-selectorBottom<=12);
        const auto actual=QJsonDocument::fromJson(detail->toPlainText().toUtf8()).object();
        const auto expected=call(cli,{"backend","quick",dest,"--profile",profile,"--iverilog",compiler,"--vvp",runner});
        if(actual!=expected){qCritical()<<"actual"<<QJsonDocument(actual).toJson()<<"expected"<<QJsonDocument(expected).toJson();return 1;}
        CHECK(actual.value("judgment").toObject().value("smoke_pass").toBool()&&!actual.value("judgment").toObject().value("formal_pass").toBool());
        if(args.size()>5)CHECK(window.grab().save(QDir(args[5]).filePath(profile+".png")));
        auto* evidence=panel->findChild<QComboBox*>("backendQuickEvidenceMode");
        CHECK(evidence&&evidence->isVisible());evidence->setFocus();QTest::keyClick(evidence,Qt::Key_End);
        CHECK(evidence->currentData().toString()=="matrix");
        const auto matrix=QJsonDocument::fromJson(detail->toPlainText().toUtf8()).object();
        CHECK(matrix==call(cli,{"backend","matrix"}));
        CHECK(matrix.value("profiles").toArray().size()==7);
        QTest::keyClick(evidence,Qt::Key_Home);
        CHECK(QJsonDocument::fromJson(detail->toPlainText().toUtf8()).object()==actual);
        CHECK(click(show));CHECK(click(toggle));
        CHECK(formal->isVisible()&&formal->isEnabled()&&!run->isVisible());
    }
    qInfo()<<"E04 actual Qt mouse: both canonical projects, one-click Icarus and exact CLI parity";
    return 0;
}
