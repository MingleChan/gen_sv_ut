// ON04: observe the real Editor -> CLI invocation and inspect the exact bytes
// again after the dialog and its temporary input directory have gone away.
#include "gui/table_check.hpp"
#include <QtTest>
#include <QtWidgets>

#define CHECK(test) do { if(!(test)) qFatal("ON04 receipt line %d: %s",__LINE__,#test); } while(false)

namespace {
QByteArray readFile(const QString& path) {
    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly));
    const auto bytes=f.readAll();
    CHECK(f.error()==QFile::NoError);
    return bytes;
}
void writeFile(const QString& path,const QByteArray& bytes) {
    QSaveFile f(path);
    CHECK(f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size()&&f.commit());
}
QByteArray digest(const QByteArray& bytes) {
    return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex();
}
void click(QWidget *widget) {
    CHECK(widget&&widget->isVisible()&&widget->isEnabled());
    const auto point=widget->rect().center();
    CHECK(widget->visibleRegion().contains(point)&&QApplication::widgetAt(widget->mapToGlobal(point))==widget);
    QTest::mouseClick(widget,Qt::LeftButton,Qt::NoModifier,point);
}
QString createProject(const QString& base,const QStringList& args) {
    CHECK(QDir().mkpath(base+"/rtl"));
    const auto root=base+"/project";
    for(const auto& name:{"/top.f","/rtl/inputs.f"})
        writeFile(base+name,readFile(args[4]+name));
    writeFile(base+"/rtl/limits.svh","// reviewed F2 header\n");
    writeFile(base+"/rtl/sat_add13.sv","`include \"limits.svh\"\n"+readFile(args[4]+"/rtl/sat_add13.sv"));
    QProcess p;
    p.start(args[1],{"project-ir","create",base+"/top.f",root,"-m","sat_add13",
                     "--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low"});
    CHECK(p.waitForFinished(30000));
    if(p.exitCode()!=0)qCritical()<<p.readAllStandardError();
    CHECK(p.exitStatus()==QProcess::NormalExit&&p.exitCode()==0);
    return root;
}
QByteArray run(const QString& root) {
    QWidget owner;
    svut::desktop::showTableCheck(&owner,root);
    QPointer<QDialog> dialog=owner.findChild<QDialog*>("tableCheckDialog");
    CHECK(dialog&&QTest::qWaitForWindowExposed(dialog));
    auto* grid=dialog->findChild<QTableWidget*>("tableVectors");
    auto* process=dialog->findChild<QProcess*>(QString{},Qt::FindDirectChildrenOnly);
    auto* status=dialog->findChild<QLabel*>("tableStatus");
    auto* start=dialog->findChild<QPushButton*>("tableRun");
    CHECK(grid&&process&&status&&start);
    QTest::mouseClick(grid->viewport(),Qt::LeftButton,{},grid->visualItemRect(grid->item(1,0)).center());
    QApplication::clipboard()->setText("1\t1\t2\t3\n1\t4095\t1\t4095\n1\t-4096\t-1\t-4096\n1\t-3\t2\t-1");
    QTest::keyClick(grid,Qt::Key_V,Qt::ControlModifier);
    click(dialog->findChild<QPushButton*>("tableSave"));
    QByteArray raw;
    QObject::connect(process,&QProcess::readyReadStandardOutput,dialog,[&]{
        raw=process->peek(process->bytesAvailable());
    });
    click(start);
    CHECK(QTest::qWaitFor([&]{return process->state()==QProcess::NotRunning;},60000));
    qInfo().noquote()<<status->text();
    CHECK(status->text().contains("表格冒烟通过")&&status->text().contains("应检 4，已检 4"));
    CHECK(!raw.isEmpty()&&process->exitCode()==0);
    QTest::keyClick(dialog,Qt::Key_Escape);
    CHECK(QTest::qWaitFor([&]{return dialog.isNull();}));
    return raw;
}
}

int main(int argc,char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid()&&argc==5);
    for(const auto* variable:{"HOME","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME"})
        qputenv(variable,QFile::encodeName(tmp.filePath(variable)));
    QApplication app(argc,argv);
    QStandardPaths::setTestModeEnabled(true);
    const auto args=app.arguments();
    auto path=QFileInfo(args[2]).absolutePath()+QDir::listSeparator()+
        QFileInfo(args[3]).absolutePath()+QDir::listSeparator()+qEnvironmentVariable("PATH");
    qputenv("PATH",QFile::encodeName(path));
    const auto base=tmp.filePath("F2 evidence");
    const auto root=createProject(base,args);
    const auto raw=run(root);
    const auto key=digest(QFileInfo(root).canonicalFilePath().toUtf8());
    const QDir store(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/table-runs/"+key);
    const auto entries=store.entryList({"table-*"},QDir::Dirs|QDir::NoDotAndDotDot);
    qInfo()<<"persistent table records after dialog close"<<entries.size();
    CHECK(entries.size()==1);
    const auto dir=store.filePath(entries[0]);
    CHECK(readFile(dir+"/result.json")==raw);
    CHECK(readFile(dir+"/inputs.json")==readFile(root+"/svut.table.json"));
    CHECK(readFile(dir+"/simulation.log")==QJsonDocument::fromJson(raw).object()["log"].toString().toUtf8());
}
