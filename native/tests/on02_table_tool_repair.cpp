// ON02 tool-path repair: actual shared Icarus probe, then actual four-row
// DUT comparison; no package install, environment fallback, or old result.
#include "ux02_visible_routes.hpp"
#include "ux03_acceptance_fixture.hpp"
#include <QtTest>
#include <QtWidgets>
using namespace svut::desktop;
using namespace ux03_fixture;
#define CHECK(x) do{if(!(x))qFatal("ON02 tools line %d: %s",__LINE__,#x);}while(false)
namespace {
void click(QWidget* w){CHECK(ux02_routes::mouse(w));}
void trace(const QString& phase,QJsonObject o={}){o["phase"]=phase;qInfo().noquote()<<QJsonDocument(o).toJson(QJsonDocument::Compact);}
void shot(QWidget* w,const QString& name){
    const auto dir=qEnvironmentVariable("SVUT_ON02_TOOL_SHOTS");
    if(dir.isEmpty())return;
    CHECK(QDir().mkpath(dir)&&w->grab().save(QDir(dir).filePath(name+".png")));
}
void type(QLineEdit* edit,const QString& text){
    click(edit);QTest::keyClick(edit,Qt::Key_A,Qt::ControlModifier);
    QApplication::clipboard()->setText(text);QTest::keyClick(edit,Qt::Key_V,Qt::ControlModifier);
    CHECK(edit->text()==text);
}
QByteArray optional(const QString& path){return QFileInfo::exists(path)?read(path):QByteArray{};}
}
int main(int argc,char** argv) {
    QTemporaryDir tmp;CHECK(tmp.isValid()&&argc==5);
    for(const auto name:{"HOME","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","XDG_RUNTIME_DIR"}){
        const auto dir=tmp.filePath(name);CHECK(QDir().mkpath(dir)&&QFile::setPermissions(dir,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));
        qputenv(name,QFile::encodeName(dir));
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.filePath("prefs"));
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
        const auto display=tmp.filePath("screen.json");
        write(display,R"json({"synchronousWindowSystemEvents":true,"windowFrameMargins":false,"screens":[{"name":"ON02-tools","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json");
        qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(display));
    }
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);const auto args=app.arguments();
    const auto root=tmp.filePath("F2/project"),source=tmp.filePath("F2/top.f"),saved=root+"/svut.table.json";
    write(source,read(args[4]+"/top.f"));write(tmp.filePath("F2/rtl/inputs.f"),read(args[4]+"/rtl/inputs.f"));
    write(tmp.filePath("F2/rtl/sat_add13.sv"),read(args[4]+"/rtl/sat_add13.sv"));
    command(args[1],{"project-ir","create",source,root,"-m","sat_add13","--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low"});
    const auto raw=tmp.filePath("physical.log"),calls=tmp.filePath("tool.calls");
    qputenv("ON02_REPAIR_IV",QFile::encodeName(args[2]));qputenv("ON02_REPAIR_VVP",QFile::encodeName(args[3]));
    qputenv("ON02_REPAIR_TRACE",QFile::encodeName(calls));qputenv("ON02_REPAIR_RAW",QFile::encodeName(raw));
    const auto compiler=tmp.filePath("chosen/iverilog"),runtime=tmp.filePath("chosen/vvp");
    executable(compiler,R"sh(#!/bin/sh
printf 'iverilog %s\n' "$*" >> "$ON02_REPAIR_TRACE"
exec "$ON02_REPAIR_IV" "$@"
)sh");
    executable(runtime,R"sh(#!/bin/sh
printf 'vvp %s\n' "$*" >> "$ON02_REPAIR_TRACE"
if [ "$#" = 1 ] && [ "$1" = -V ];then exec "$ON02_REPAIR_VVP" "$@";fi
"$ON02_REPAIR_VVP" "$@" > "$ON02_REPAIR_RAW"
rc=$?
/bin/cat "$ON02_REPAIR_RAW"
exit "$rc"
)sh");
    // Directory deliberately contains neither default Icarus executable.
    // Other ordinary non-tool utilities remain accessible to the explicit
    // real compiler/runtime after repair.
    CHECK(QDir().mkpath(tmp.filePath("no-tools")));
    // The actual runtime distribution may provide an executable shell
    // wrapper that uses dirname to locate its own private tool tree.
    // Permit that ordinary utility without exposing a simulator fallback.
    const auto dirname=QStandardPaths::findExecutable("dirname");
    CHECK(!dirname.isEmpty()&&QFile::link(dirname,tmp.filePath("no-tools/dirname")));
    const auto oldPath=qgetenv("PATH");
    qputenv("PATH",QFile::encodeName(tmp.filePath("no-tools")));
    Window w;w.resize(1300,850);w.show();CHECK(QTest::qWaitForWindowExposed(&w,3000));
    w.openProject(root);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==root;},15000));
    CHECK(ux02_routes::nav(w,Cases));click(w.findChild<QPushButton*>("tableCheckOpen"));
    QPointer<QDialog> d=w.findChild<QDialog*>("tableCheckDialog");
    CHECK(d&&QTest::qWaitForWindowExposed(d));
    auto* grid=d->findChild<QTableWidget*>("tableVectors");
    auto* preview=d->findChild<QPushButton*>("tablePreview");auto* run=d->findChild<QPushButton*>("tableRun");
    auto* status=d->findChild<QLabel*>("tableStatus");CHECK(grid&&preview&&run&&status);
    const auto cell=grid->visualItemRect(grid->item(1,0)).center();
    CHECK(ux02_routes::hit(grid->viewport(),cell));QTest::mouseClick(grid->viewport(),Qt::LeftButton,{},cell);
    QApplication::clipboard()->setText("1\t1\t2\t3\n1\t4095\t1\t4095\n1\t-4096\t-1\t-4096\n1\t-3\t2\t-1");
    QTest::keyClick(grid,Qt::Key_V,Qt::ControlModifier);CHECK(grid->item(4,4)->text()=="-1");
    click(preview);CHECK(run->isEnabled());click(run);
    auto* pane=d->findChild<QWidget*>("tableCheckToolsPane");
    CHECK(pane&&QTest::qWaitFor([&]{return pane->isVisible()&&!run->isEnabled()&&status->text().contains("工具未就绪")&&status->text().contains("尚未启动 DUT");},35000));
    CHECK(optional(calls).isEmpty()&&optional(raw).isEmpty()&&!QFileInfo::exists(saved));
    shot(d,"ON02-tools-missing");trace("missing-tool-blocked",{{"actual",status->text()},{"no-comparison",true},{"no-table-write",true}});
    // Repair the current selection explicitly. PATH is still the empty
    // directory, so neither a system Icarus fallback nor a second provider
    // could make this test pass. The chosen wrappers run actual binaries.
    type(d->findChild<QLineEdit*>("tableCheckCompiler"),compiler);type(d->findChild<QLineEdit*>("tableCheckRuntime"),runtime);
    click(d->findChild<QPushButton*>("tableCheckRecheckTools"));
    CHECK(QTest::qWaitFor([&]{return !pane->isVisible()&&!run->isEnabled()&&status->text().contains("已实际核对")&&status->text().contains("尚未运行 DUT");},35000));
    const auto probes=optional(calls);
    CHECK(probes.count("iverilog -V")==1&&probes.count("vvp -V")==1&&!probes.contains("svut_quick_top")&&optional(raw).isEmpty()&&!QFileInfo::exists(saved));
    shot(d,"ON02-tools-rechecked");trace("actual-tool-recheck",{{"only-version-probes",true},{"no-comparison",true}});
    click(preview);CHECK(run->isEnabled());click(run);
    CHECK(QTest::qWaitFor([&]{return run->isEnabled()&&status->text().contains("表格冒烟通过");},60000));
    CHECK(status->text().contains("应检 4，已检 4")&&status->text().contains("差异 0，漏检 0"));
    CHECK(optional(calls).contains("svut_quick_top")&&optional(raw).contains("FIELD=result REQUIRED=4 CHECKED=4 MISSED=0 UNKNOWN=0 DIFF=0"));
    CHECK(!QFileInfo::exists(saved)&&qgetenv("PATH")==QFile::encodeName(tmp.filePath("no-tools")));
    shot(d,"ON02-tools-physical-repaired");trace("actual-physical-after-repair",{{"actual",status->text()},{"qualification","LIMITED"},{"formal",false},{"path-unchanged",true}});
    click(d->findChild<QPushButton*>("tableSave"));CHECK(QFileInfo::exists(saved));
    QTest::keyClick(d,Qt::Key_Escape);CHECK(QTest::qWaitFor([&]{return d.isNull();},3000));
    qputenv("PATH",oldPath);
    const auto shots=qEnvironmentVariable("SVUT_ON02_TOOL_SHOTS");if(!shots.isEmpty()){write(QDir(shots).filePath("actual-tool.calls"),read(calls));write(QDir(shots).filePath("actual-physical.log"),read(raw));}
}
