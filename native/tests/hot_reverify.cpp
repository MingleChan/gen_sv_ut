#include "ux03_visible_paths.hpp"
// E08 real Window, actual native make/cache, controlled UVS adapter uses
// Icarus to compile the external DUT and checks a real arithmetic result.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/run_history.hpp"
#include "gui/hot_reverify.hpp"
#include "core/workbench.hpp"
#include "sim/cache_explain.hpp"
#include "core/sv_text.hpp"
#include <QtWidgets>
#include <QtTest>
#include <filesystem>
using namespace svut::desktop;
#define CHECK(x) do{if(!(x)){qCritical()<<__LINE__<<#x;return 1;}}while(false)
namespace {
QByteArray read(const QString& p){QFile f(p);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};}
bool write(const QString& p,const QByteArray& b){
    if(!QDir().mkpath(QFileInfo(p).absolutePath()))return false;
    QFile f(p);return f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(b)==b.size();
}
bool atomic(const QString& p,const QByteArray& b){
    const auto time=std::filesystem::last_write_time(p.toStdString());
    QSaveFile f(p);
    if(!f.open(QIODevice::WriteOnly)||f.write(b)!=b.size()||!f.commit())return false;
    std::filesystem::last_write_time(p.toStdString(),time);
    return true;
}
bool executable(const QString& p,const QByteArray& b){
    return write(p,b)&&QFile::setPermissions(p,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner);
}
bool wait(const std::function<bool()>& f,int ms=10000){return QTest::qWaitFor(f,ms);}
bool click(QWidget* w){
    if(!w||!w->isVisible()||!w->isEnabled())return false;
    const auto pos=w->rect().center();
    if(!w->visibleRegion().contains(pos))return false;
    auto hit=QApplication::widgetAt(w->mapToGlobal(pos));
    if(hit!=w&&!w->isAncestorOf(hit))return false;
    QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,pos);return true;
}
QString proofPath(const QString& project,const RunHistoryEntry& e){
    return historyEventLogPath(project,e,e.summary.tasks.first().pair);
}
}
int main(int argc,char** argv){
    QTemporaryDir tmp;CHECK(tmp.isValid()&&argc>=4);
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    qputenv("SVUT_QUALIFICATION","FULL");qputenv("SVUT_SMOKE","0");qputenv("SVUT_STALE_REASON","");
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    const QString cli=app.arguments().at(1),iverilog=app.arguments().at(2),vvp=app.arguments().at(3);
    const QString rtl=tmp.filePath("rtl/increment.sv"),head=tmp.filePath("rtl/deep/step.svh");
    const QByteArray rtlText=R"sv(`include "defs.svh"
module increment #(parameter W=16) (
    input logic clk, rst_n, in_valid,
    input logic [W-1:0] din,
    output logic [W-1:0] dout);
    assign dout = in_valid ? din + `STEP : '0;
endmodule
)sv";
    CHECK(write(rtl,rtlText)&&write(tmp.filePath("rtl/defs.svh"),"`include \"deep/step.svh\"\n")
          &&write(head,"`define STEP 16'd2\n"));
    const auto project=tmp.filePath("project"),sim=project+"/sim";
    CHECK(QProcess::execute(cli,{"project-ir","create",rtl,project})==0);
    const QString bench=tmp.filePath("check.sv");
    CHECK(write(bench,R"sv(module check;
logic clk=0,rst_n=1,in_valid=1;
logic [15:0] din=40,dout;
increment dut(.*);
initial begin #1;
  if(dout!==16'd41) begin
    $display("[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=1 CYCLE=1 FIELD=dout EXP=0x0029 ACT=0x%04h",dout);
    $display("[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=1");
    $display("[SVUT_FIELDS_END_V1] COUNT=1");
    $display("[TB_TOP] SIMULATION FAIL");
  end else begin
    $display("[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0");
    $display("[SVUT_FIELDS_END_V1] COUNT=1");
    $display("[TB_TOP] SIMULATION PASS");
  end
  $finish;
end
endmodule
)sv"));
    for(const auto& [key,val]:std::vector<std::pair<QByteArray,QString>>{{"HOT_RTL",rtl},{"HOT_BENCH",bench},{"HOT_IVERILOG",iverilog},{"HOT_VVP",vvp},{"HOT_TRACE",tmp.filePath("trace")},{"HOT_DELAY",tmp.filePath("delay")}})
        qputenv(key,QFile::encodeName(val));
    // Native E02 sees exactly the actual stock UVS request, while this
    // controlled adapter physically compiles original RTL with Icarus.
    // It reports that tool scope explicitly; not a commercial UVS test.
    CHECK(executable(tmp.filePath("bin/uvs"),R"sh(#!/bin/sh
set -eu
printf 'compile\n' >> "$HOT_TRACE"
"$HOT_IVERILOG" -g2012 -grelative-include -s check -o hot.vvp "$HOT_RTL" "$HOT_BENCH"
if [ -f "$HOT_DELAY" ];then sleep 2;fi
cat > uvsim <<'SIM'
#!/bin/sh
set -eu
log=; take=0; seed=; case_name=; txn=
for a do
 if [ "$take" = log ];then log=$a;take=0;continue;fi
 if [ "$take" = seed ];then seed=$a;take=0;continue;fi
 case "$a" in -logfile) take=log;; -fixed_seed) take=seed;; +TC=*) case_name=${a#*=};; +TXN_NUM=*) txn=${a#*=};; esac
done
printf 'sim %s %s %s\n' "$case_name" "$seed" "$txn" >> "$HOT_TRACE"
mkdir -p "$(dirname "$log")"
tmp=$(mktemp ./hot-vvp.XXXXXX)
trap 'rm -f "$tmp"' EXIT HUP INT TERM
cat > "$tmp" <<'HOT_PAYLOAD'
SIM
cat hot.vvp >> uvsim
cat >> uvsim <<'SIM'
HOT_PAYLOAD
"$HOT_VVP" "$tmp" > "$log"
cat "$log"
SIM
rm hot.vvp
chmod +x uvsim
)sh"));
    qputenv("PATH",QFile::encodeName(tmp.filePath("bin"))+":"+qgetenv("PATH"));
    Window window;const auto bounds=QGuiApplication::primaryScreen()->availableGeometry();
    window.move(bounds.topLeft());window.resize(qMin(1200,bounds.width()-10),qMin(780,bounds.height()-10));
    window.show();window.openProject(project);CHECK(wait([&]{return !window.loading()&&window.project()==project;}));
    CHECK(ux02_routes::nav(window,Regression,3));
    auto* run=window.findChild<QWidget*>("runPage");
    CHECK(run);
    auto* start=run->findChild<QPushButton*>("start");
    CHECK(ux03_routes::runMode(run,"all"));run->findChild<QComboBox*>("testcase")->setCurrentText("tc_sanity");
    run->findChild<QLineEdit*>("seed")->setText("00041");run->findChild<QLineEdit*>("count")->setText("17");
    CHECK(wait([&]{return start->isVisible()&&start->isEnabled();})&&click(start));
    CHECK(wait([&]{return !window.loading()&&!readRunHistory(project).entries.isEmpty();},15000));
    const auto first=readRunHistory(project).entries.first();
    CHECK(first.summary.judgment&&first.summary.judgment->audit=="FAIL"&&
          first.summary.judgment->context.qualification=="LIMITED"&&!first.summary.judgment->formal_pass()&&
          !first.summary.judgment->smoke_pass());
    CHECK(first.summary.request.seed=="00041"&&first.summary.request.transactions=="17");
    const auto oldPath=proofPath(project,first);const auto oldBytes=read(oldPath);
    CHECK(!oldBytes.isEmpty()&&oldBytes.contains("KIND=DIFF"));
    auto* hot=window.findChild<QWidget*>("hotReverify");CHECK(hot);
    auto* toggle=window.findChild<QPushButton*>("hotReverifyToggle");CHECK(toggle);
    // UX03 retains one discoverable hot-reverify owner in Result. Do not
    // click the old hidden Run-area accessory or directly switch pages.
    CHECK(!toggle->isVisible());
    auto showHotResult=[&]{
        if(!ux02_routes::nav(window,History,4)||!toggle->isVisible()||!toggle->isEnabled())return false;
        if(!toggle->isChecked()&&!click(toggle))return false;
         auto* nav=window.findChild<QListWidget*>("navigation");
        auto* board=window.findChild<QWidget*>("runHistory");
        const bool landed=wait([&]{return nav&&board&&board->isVisible()&&
            (window.width()>=1050||!nav->isVisible())&&
            toggle->isVisible()&&toggle->isChecked()&&hot->isVisible();},3000);
        if(!landed){
            qWarning()<<"actual hot result route not settled: history visible"<<(board&&board->isVisible())
                <<"compact navigation visible"<<(nav&&nav->isVisible())<<"page"<<window.currentPage();
            if(auto dir=qEnvironmentVariable("SVUT_E08_SHOTS");!dir.isEmpty())window.grab().save(dir+"/hot-result-route-red.png");
        }
        return landed;
    };
    CHECK(showHotResult());
    auto* go=hot->findChild<QPushButton*>("hotReverifyRun");
    auto* before=hot->findChild<QLabel*>("hotBefore");
    auto* after=hot->findChild<QLabel*>("hotAfter");
    auto* status=hot->findChild<QLabel*>("hotStatus");
    auto* impact=hot->findChild<QPushButton*>("hotImpact");
    CHECK(go&&before&&after&&status&&impact);
    CHECK(wait([&]{return hot->property("hotState").toString()=="UNCHANGED"&&before->text().contains("FAIL");},10000));
    QElapsedTimer timer;timer.start();
    CHECK(atomic(head,"`define STEP 16'd1\n"));
    CHECK(wait([&]{return hot->property("hotState").toString()=="READY"&&go->isEnabled();},1000));
    qInfo()<<"E08 stable atomic equal-stat header save detected ms"<<timer.elapsed();
    CHECK(timer.elapsed()<=1000);
    CHECK(before->text().contains("dout")&&before->text().contains("FAIL"));
    const auto shots=qEnvironmentVariable("SVUT_E08_SHOTS");
    if(!shots.isEmpty())CHECK(window.grab().save(shots+"/hot-ready.png"));
    // Ordinary editor and writeback must *still* refuse stale external
    // ownership. E08 only supplies an exact read-only observed source map
    // to the existing disk-registration scan, never accepts/rebases IR.
    const auto frozenIR=read(project+"/svut.project.json");
    const auto frozenState=read(project+"/.ut-state.json");
    const auto observation=captureHotInputs(project,first.source.profile);
    CHECK(observation.ready()&&!observation.observedDrift.empty());
    auto rejects=[&](svut::EditRequest req){
        try {svut::edit_project(svut::sv::path_from_utf8(project.toStdString()),req);return false;}
        catch(const std::exception&){return true;}
    };
    CHECK(rejects({}));
    svut::EditRequest req;req.include_case_identities=true;req.hot_source_observations=observation.observedDrift;
    CHECK(!svut::edit_project(svut::sv::path_from_utf8(project.toStdString()),req).document.empty());
    auto wrong=req;wrong.hot_source_observations.begin()->second=std::string(64,'0');CHECK(rejects(wrong));
    auto writeReq=req;writeReq.write=true;CHECK(rejects(writeReq));
    CHECK(read(project+"/svut.project.json")==frozenIR&&read(project+"/.ut-state.json")==frozenState);
    timer.restart();CHECK(click(go));
    CHECK(window.currentPage()==Regression&&!toggle->isVisible());
    CHECK(wait([&]{return !window.loading()&&readRunHistory(project).entries.size()==2;},10000));
    CHECK(showHotResult());
    CHECK(wait([&]{return after->isVisible()&&after->text().contains("COMPLETE");},10000));
    qInfo()<<"E08 warm real Icarus DUT hot rerun and Result return ms"<<timer.elapsed();CHECK(timer.elapsed()<=10000);
    if(!shots.isEmpty())CHECK(window.grab().save(shots+"/hot-comparison.png"));
    const auto child=readRunHistory(project).entries.first();CHECK(child.summary.request.parentRun==first.summary.request.runId);
    CHECK(child.summary.request.seed=="00041"&&child.summary.request.transactions=="17");
    CHECK(child.summary.judgment&&child.summary.judgment->audit=="COMPLETE"&&
          child.summary.judgment->context.qualification=="LIMITED"&&!child.summary.judgment->formal_pass()&&
          !child.summary.judgment->smoke_pass()&&child.summary.counts.passed==0&&child.summary.counts.unchecked==1);
    CHECK(read(oldPath)==oldBytes&&proofPath(project,child)!=oldPath);
    CHECK(read(tmp.filePath("trace"))=="compile\nsim tc_sanity 00041 17\ncompile\nsim tc_sanity 00041 17\n");
    CHECK(!child.trustIdentity.value("verified",false)); // stale IR not silently promoted
    // RTL list and RM are also monitored even after the first child.
    const auto list=project+"/rtl/rtl.f",model=project+"/tb/env/dut_rm.sv";
    const auto originalList=read(list),originalModel=read(model);
    auto saveAndObserve=[&](const QString& p,const QByteArray& text){
        const auto key=hot->property("hotStableKey").toString();
        QElapsedTimer detection;detection.start();
        return write(p,text)&&wait([&]{return hot->property("hotState").toString()=="READY"&&go->isEnabled()&&
            !hot->property("hotStableKey").toString().isEmpty()&&hot->property("hotStableKey").toString()!=key;},1000)
               &&detection.elapsed()<=1000;
    };
    CHECK(saveAndObserve(list,originalList+"\n// E08 list save\n"));
    CHECK(saveAndObserve(model,originalModel+"\n// E08 model save\n"));
    CHECK(read(tmp.filePath("trace")).count("sim ")==2);
    // Actual in-place change in implementation is detected; no run until click.
    CHECK(saveAndObserve(rtl,rtlText+"// save\n"));
    // Continuously saving the header while a real compilation is underway
    // never launches a second process or changes the immutable first result.
    CHECK(write(tmp.filePath("delay"),"slow"));
    CHECK(click(go));CHECK(window.currentPage()==Regression&&!toggle->isVisible());
    CHECK(wait([&]{return window.loading()&&read(tmp.filePath("trace")).count("compile")>=3;},5000));
    CHECK(write(head,"`define STEP 16'd3\n"));
    QTest::qWait(75);CHECK(atomic(head,"`define STEP 16'd4\n"));
    CHECK(wait([&]{return !window.loading();},10000));
    CHECK(showHotResult());
    CHECK(read(tmp.filePath("trace")).count("sim ")<=3&&read(oldPath)==oldBytes);
    const auto raced=readRunHistory(project);
    CHECK(raced.entries.size()<=3);
    if(raced.entries.size()==3){
        CHECK(raced.entries.first().summary.request.parentRun==first.summary.request.runId);
        CHECK(!raced.entries.first().summary.judgment||!raced.entries.first().summary.judgment->formal_pass());
    }
    CHECK(!after->text().contains("本次已核验"));
    // Interface change goes via the existing I04 read-only reference index;
    // the button must not run a stale generated port contract.
    const auto frozen=read(project+"/.ut-state.json");
    auto changed=rtlText;changed.replace("output logic [W-1:0] dout","output logic [W-2:0] dout");
    CHECK(write(rtl,changed));
    CHECK(wait([&]{return hot->property("hotState").toString()=="INTERFACE";},1000));
    CHECK(!go->isEnabled()&&impact->isEnabled()&&status->text().contains("I04"));
    auto* copy=hot->findChild<QPushButton*>("hotImpactCopy");CHECK(copy&&click(copy));
    const auto changes=nlohmann::json::parse(QApplication::clipboard()->text().toStdString());
    CHECK(changes.at("schema")=="svut.impact.v1"&&changes.at("interface_changed")==true);
    bool widthChanged=false;
    for(const auto& c:changes.at("changes"))if(c.at("name")=="dout")
        widthChanged=c.at("old").at("width")==16&&c.at("new").at("width")==15;
    CHECK(widthChanged);
    const int prior=read(tmp.filePath("trace")).count("sim ");
    QTest::qWait(400);CHECK(read(tmp.filePath("trace")).count("sim ")==prior);
    CHECK(read(project+"/.ut-state.json")==frozen&&read(oldPath)==oldBytes);
    if(!shots.isEmpty())CHECK(window.grab().save(shots+"/hot-interface.png"));
    return 0;
}
