// ON01-02: actual missing Icarus, user chooses explicit real tool paths,
// local version probe, safe preview, physical DUT run. No Blueprint::setTools,
// direct hidden slot, fake backend, or silently altering the parent PATH.
#include "ux02_visible_routes.hpp"
#include "ux03_acceptance_fixture.hpp"
#include <QtTest>
#include <QtWidgets>
using namespace svut::desktop;
using namespace ux03_fixture;
#define CHECK(x) do{if(!(x))qFatal("ON01 independent tool line %d: %s",__LINE__,#x);}while(false)
namespace {
void click(QWidget* widget){CHECK(ux02_routes::mouse(widget));}
void text(QLineEdit* input,const QString& path){
    CHECK(input&&input->isVisible()&&input->isEnabled());click(input);QTest::keyClick(input,Qt::Key_A,Qt::ControlModifier);
    QApplication::clipboard()->setText(path);QTest::keyClick(input,Qt::Key_V,Qt::ControlModifier);CHECK(input->text()==path);
}
void trace(QString phase,QJsonObject o={}){o["phase"]=phase;qInfo().noquote()<<QJsonDocument(o).toJson(QJsonDocument::Compact);}
void shot(QWidget* w,const QString& id){const auto p=qEnvironmentVariable("SVUT_ON01_TOOLS_SHOTS");if(p.isEmpty())return;CHECK(QDir().mkpath(p)&&w->grab().save(QDir(p).filePath(id+".png")));trace("actual-screenshot",{{"id",id}});}
void writeEvidence(const QString& name,const QByteArray& b){
    const auto p=qEnvironmentVariable("SVUT_ON01_TOOLS_SHOTS");if(p.isEmpty())return;CHECK(!b.isEmpty());write(QDir(p).filePath(name),b);
    trace("actual-raw-evidence",{{"id",name},{"sha256",QString::fromLatin1(QCryptographicHash::hash(b,QCryptographicHash::Sha256).toHex())}});
}
struct Tools{
    QString compiler,runtime,log,raw;
    QByteArray isolatedPath;
    Tools(const QString& root,const QString& actualIv,const QString& actualVvp):compiler(root+"/用户选择 tools/iverilog"),runtime(root+"/用户选择 tools/vvp"),
        log(root+"/trace"),raw(root+"/vvp.raw"){
        CHECK(QFileInfo(actualIv).isExecutable()&&QFileInfo(actualVvp).isExecutable());
        qputenv("ON01_REAL_IV",QFile::encodeName(actualIv));qputenv("ON01_REAL_VVP",QFile::encodeName(actualVvp));
        qputenv("ON01_TOOL_TRACE",QFile::encodeName(log));qputenv("ON01_PHYSICAL_RAW",QFile::encodeName(raw));
        executable(compiler,R"sh(#!/bin/sh
if [ "$#" -eq 1 ] && [ "$1" = "-V" ];then printf 'compiler-probe\n' >> "$ON01_TOOL_TRACE"
else printf 'compiler-physical %s\n' "$*" >> "$ON01_TOOL_TRACE";fi
exec "$ON01_REAL_IV" "$@"
)sh");
        const QByteArray runner=R"sh(#!/bin/sh
if [ "$#" -eq 1 ] && [ "$1" = "-V" ];then printf 'runtime-probe\n' >> "$ON01_TOOL_TRACE"
exec "$ON01_REAL_VVP" "$@";fi
printf 'runtime-physical %s\n' "$*" >> "$ON01_TOOL_TRACE"
tmp=$(/usr/bin/mktemp)
trap '/bin/rm -f "$tmp"' EXIT HUP INT TERM
"$ON01_REAL_VVP" "$@" >"$tmp"
rc=$?
/bin/cat "$tmp" >> "$ON01_PHYSICAL_RAW"
/bin/cat "$tmp"
exit "$rc"
)sh";
        executable(runtime,runner);
        // A runtime is discoverable, but the compiler is genuinely not.
        // Remove every parent PATH directory that can supply either tool;
        // preserve the remaining legitimate tool directories.
        const auto visibleRuntime=root+"/runtime-only/vvp";executable(visibleRuntime,runner);
        QStringList kept;
        for(const auto& path:qEnvironmentVariable("PATH").split(QDir::listSeparator(),Qt::SkipEmptyParts))
            if(!QFileInfo::exists(QDir(path).filePath("iverilog"))&&!QFileInfo::exists(QDir(path).filePath("vvp")))kept<<path;
        kept.prepend(QFileInfo(visibleRuntime).absolutePath());
        isolatedPath=QFile::encodeName(kept.join(QDir::listSeparator()));qputenv("PATH",isolatedPath);
        CHECK(QStandardPaths::findExecutable("iverilog").isEmpty()&&!QStandardPaths::findExecutable("vvp").isEmpty());
        CHECK(!QFileInfo(QCoreApplication::applicationDirPath()+"/iverilog").isExecutable());
    }
    QByteArray observed()const{return QFileInfo::exists(log)?read(log):QByteArray{};}
    bool noPhysical()const{const auto x=observed();return !x.contains("compiler-physical")&&!x.contains("runtime-physical")&&!QFileInfo::exists(raw);}
};
template<class T> T* child(QWidget* w,const char* name){auto* result=w->findChild<T*>(name);CHECK(result);return result;}
QString labels(QWidget* w){QStringList t;for(auto* l:w->findChildren<QLabel*>())if(l->isVisible())t<<l->text();return t.join("\n");}
void browse(QWidget* w,QAbstractButton* button,const QString& expected,QLineEdit* input){
    bool observed=false;QTimer watch;watch.setInterval(20);
    QObject::connect(&watch,&QTimer::timeout,w,[&]{
        auto* d=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());if(!d||!d->isVisible())return;
        watch.stop();auto* field=child<QLineEdit>(d,"fileNameEdit");text(field,expected);observed=true;QTest::keyClick(field,Qt::Key_Return);
    });
    watch.start();click(button);CHECK(QTest::qWaitFor([&]{return observed&&input->text()==expected;},3000));watch.stop();
}
bool physicallyDisabledClick(QPushButton* b){
    if(!b->isVisible())return true; // genuinely hidden, no phantom activation
    const auto p=b->rect().center(),g=b->mapToGlobal(p);auto* hit=QApplication::widgetAt(g);
    if(b->isEnabled()||!b->visibleRegion().contains(p)||!b->screen()->availableGeometry().contains(g)||!hit||
       !(hit==b||b->isAncestorOf(hit)||hit->isAncestorOf(b)))return false;
    QTest::mouseClick(b,Qt::LeftButton,{},p);return true;
}
QString findReport(const QString& root){
    QDirIterator i(root,QStringList{"result.json"},QDir::Files,QDirIterator::Subdirectories);QString found;
    while(i.hasNext()){auto p=i.next();try{
        auto d=Json::parse(read(p).toStdString());if(d.value("schema","")=="svut.blueprint.run.v1"){CHECK(found.isEmpty());found=p;}
    }catch(const Json::exception&){}}
    return found;
}
}
int main(int argc,char** argv){
    QTemporaryDir t;CHECK(t.isValid()&&argc==3);
    for(auto name:{"HOME","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","XDG_RUNTIME_DIR"}){
        const auto dir=t.filePath(name);CHECK(QDir().mkpath(dir)&&QFile::setPermissions(dir,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));qputenv(name,QFile::encodeName(dir));
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,t.filePath("prefs"));
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
        const auto screen=t.filePath("screen.json");write(screen,R"json({"synchronousWindowSystemEvents":true,"windowFrameMargins":false,"screens":[{"name":"ON01-tools","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json");qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(screen));
    }
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);
    Tools tools(t.filePath("tools"),QFileInfo(app.arguments()[1]).absoluteFilePath(),QFileInfo(app.arguments()[2]).absoluteFilePath());
    Window w;w.resize(1500,850);w.show();CHECK(QTest::qWaitForWindowExposed(&w,3000));
    CHECK(w.project().isEmpty());click(child<QPushButton>(&w,"overviewExamples"));
    auto* pane=child<QWidget>(&w,"blueprintPanel");CHECK(pane->isVisible());
    auto* choice=child<QComboBox>(pane,"blueprintChoice");auto* variant=child<QComboBox>(pane,"blueprintVariant");
    CHECK(choice->currentData().toString()=="alu-pipeline"&&variant->currentData().toString()=="normal");
    const auto root=t.filePath("真实修复前后的同一 Blueprint");text(child<QLineEdit>(pane,"blueprintDestination"),root);
    CHECK(!QFileInfo::exists(root));click(child<QPushButton>(pane,"blueprintGenerate"));
    CHECK(QTest::qWaitFor([&]{return pane->property("blueprintState").toString()=="generated";},60000));
    CHECK(QFileInfo(root+"/project/svut.project.json").isFile()&&tools.noPhysical()&&findReport(root).isEmpty());
    const auto generated=fingerprint(root);
    click(child<QPushButton>(pane,"blueprintPreview"));
    const bool missing=QTest::qWaitFor([&]{return pane->property("blueprintState").toString()=="tool_error";},20000);
    auto* run=child<QPushButton>(pane,"blueprintRun");auto* repair=pane->findChild<QWidget*>("blueprintToolsPane");
    auto* missingInput=repair?repair->findChild<QLineEdit*>("blueprintCompiler"):nullptr;
    const auto reason=labels(pane);const auto requestedCompiler=missingInput?missingInput->text():QString{};
    trace("missing-compiler-observed",{{"actual-state",pane->property("blueprintState").toString()},{"reason",reason},{"visible-compiler-field",requestedCompiler},{"run-visible",run->isVisible()},{"run-enabled",run->isEnabled()}});
    shot(&w,"ON01-actual-missing-tool");
    CHECK(missing&&repair&&repair->isVisible()&&missingInput&&missingInput->isVisible()&&requestedCompiler=="iverilog"&&(!run->isVisible()||!run->isEnabled())&&
          (reason.contains("iverilog",Qt::CaseInsensitive)||reason.contains("Icarus compiler",Qt::CaseInsensitive)||reason.contains("Icarus 编译器"))&&
          (reason.contains("未找到")||reason.contains("找不到")||reason.contains("缺少")||reason.contains("不可用")||reason.contains("未安装")||reason.contains("not found",Qt::CaseInsensitive)));
    CHECK(physicallyDisabledClick(run));QTest::qWait(500);
    CHECK(tools.noPhysical()&&fingerprint(root)==generated&&findReport(root).isEmpty()&&w.project().isEmpty()&&
        QStandardPaths::findExecutable("iverilog").isEmpty()&&qgetenv("PATH")==tools.isolatedPath);
    trace("missing-compiler-block",{{"zero-DUT-compile-and-execute",true},{"complete-generated-project-unchanged",true},{"no-run-report",true},{"no-fallback",true}});
    auto* iv=child<QLineEdit>(repair,"blueprintCompiler"),*vvp=child<QLineEdit>(repair,"blueprintRuntime");
    auto* browseIv=child<QAbstractButton>(repair,"blueprintCompilerBrowse");auto* recheck=child<QAbstractButton>(repair,"blueprintRecheckTools");
    browse(repair,browseIv,tools.compiler,iv);text(vvp,tools.runtime);shot(&w,"ON01-user-selected-explicit-paths");
    click(recheck);
    CHECK(QTest::qWaitFor([&]{return pane->property("blueprintState").toString()=="previewed"&&run->isVisible()&&run->isEnabled();},20000));
    const auto probe=tools.observed();
    CHECK(probe.contains("compiler-probe")&&probe.contains("runtime-probe")&&tools.noPhysical()&&fingerprint(root)==generated&&
          QStandardPaths::findExecutable("iverilog").isEmpty()&&qgetenv("PATH")==tools.isolatedPath);
    auto* status=child<QLabel>(pane,"blueprintStatus");
    CHECK(status->isVisible()&&(status->text().contains("Icarus",Qt::CaseInsensitive)||status->text().contains("首跑")||status->text().contains("预览")));
    shot(&w,"ON01-real-tool-recheck-ready");
    trace("actual-explicit-path-recheck",{{"compiler-probe",true},{"runtime-probe",true},{"zero-DUT-execution",true},{"ready-description",status->text()},{"parent-PATH-still-missing-compiler",true}});
    click(run);CHECK(QTest::qWaitFor([&]{return pane->property("blueprintState").toString()=="smoke_pass";},100000));
    const auto report=findReport(root);CHECK(!report.isEmpty());
    const auto result=Json::parse(read(report).toStdString());const auto& backend=result.at("backend_result");const auto& j=backend.at("judgment");
    CHECK(result.at("id")=="alu-pipeline"&&result.at("variant")=="normal"&&result.at("status")=="smoke_pass"&&result.at("formal_signoff")==false&&
        result.at("verification_pass")==true&&j.at("qualification")=="LIMITED"&&j.at("formal_pass")==false&&j.at("smoke_pass")==true);
    CHECK(QString::fromStdString(backend.at("backend").at("compiler").at("path").get<std::string>())==QFileInfo(tools.compiler).canonicalFilePath()&&
          QString::fromStdString(backend.at("backend").at("runtime").at("path").get<std::string>())==QFileInfo(tools.runtime).canonicalFilePath());
    const auto physicalLog=read(QFileInfo(report).absolutePath()+"/simulation.log");
    CHECK(!physicalLog.isEmpty()&&tools.observed().contains("compiler-physical")&&tools.observed().contains("runtime-physical")&&
        QFileInfo::exists(tools.raw)&&!read(tools.raw).isEmpty()&&QStandardPaths::findExecutable("iverilog").isEmpty()&&qgetenv("PATH")==tools.isolatedPath);
    CHECK(status->text().contains("冒烟通过")&&status->text().contains("非正式签核")&&w.project().isEmpty());
    shot(&w,"ON01-real-repaired-smoke");
    writeEvidence("explicit-tool-trace.log",tools.observed());writeEvidence("physical-simulator-output.log",read(tools.raw));
    writeEvidence("actual-simulation.log",physicalLog);writeEvidence("actual-blueprint-result.json",read(report));
    trace("repaired-actual-L1",{{"actual-compiler-path-bound",true},{"actual-runtime-path-bound",true},{"actual-physical-DUT",true},
         {"qualification","LIMITED"},{"formal-signoff",false},{"verification-pass",true},{"parent-PATH-unchanged",true}});
}
