#include "ux03_visible_paths.hpp"
// E08 real Window, actual native make/cache, controlled UVS adapter uses
// Icarus to compile the external DUT and checks a real arithmetic result.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/run_history.hpp"
#include "gui/hot_reverify.hpp"
#include "gui/simulation.hpp"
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
    qputenv("SVUT_QUALIFICATION","LIMITED");qputenv("SVUT_SMOKE","0");qputenv("SVUT_STALE_REASON","");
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
    const auto first=readRunHistory(project).entries.first();CHECK(first.summary.judgment&&first.summary.judgment->audit=="FAIL");
    CHECK(first.summary.request.seed=="00041"&&first.summary.request.transactions=="17");
    CHECK(first.summary.judgment->context.qualification=="LIMITED"&&!first.summary.judgment->formal_pass());
    qInfo()<<"actual original LIMITED physical FAIL";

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
        return wait([&]{return toggle->isVisible()&&toggle->isChecked()&&hot->isVisible();},3000);
    };
    CHECK(showHotResult());
    auto* go=hot->findChild<QPushButton*>("hotReverifyRun");
    auto* before=hot->findChild<QLabel*>("hotBefore");
    auto* after=hot->findChild<QLabel*>("hotAfter");
    auto* status=hot->findChild<QLabel*>("hotStatus");
    auto* impact=hot->findChild<QPushButton*>("hotImpact");
    CHECK(go&&before&&after&&status&&impact);
    CHECK(wait([&]{return hot->property("hotState").toString()=="UNCHANGED"&&before->text().contains("FAIL");},10000));
    qputenv("SVUT_QUALIFICATION","FULL"); // must never upgrade the LIMITED parent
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
    HistoryIntent diagnosticIntent;
    diagnosticIntent.parent=first.summary.request.runId;
    diagnosticIntent.transactions=first.summary.request.transactions;
    diagnosticIntent.pair=first.summary.tasks.first().pair;
    diagnosticIntent.original=first.source;
    diagnosticIntent.hotExpected=observation.source;
    diagnosticIntent.hotKey=observation.key;
    const auto launchCount=read(tmp.filePath("trace"));
    auto blocked=[&]{
        const auto child=launchHotHistoryRun(run,diagnosticIntent);
        return child.isEmpty()&&!window.loading()&&
            read(tmp.filePath("trace"))==launchCount&&readRunHistory(project).entries.size()==1;
    };
    qputenv("SVUT_SMOKE","1");CHECK(blocked());qputenv("SVUT_SMOKE","0");
    qInfo()<<"explicit inherited smoke hot request: blocked before process";
    qputenv("SVUT_STALE_REASON","forced stale");CHECK(blocked());qputenv("SVUT_STALE_REASON","");
    qInfo()<<"stale hot request: blocked before process";
    qputenv("SVUT_QUALIFICATION","UNSUPPORTED");CHECK(blocked());qputenv("SVUT_QUALIFICATION","FULL");
    qInfo()<<"unsupported hot request: blocked before process";
    CHECK(write(oldPath,oldBytes+"\nchanged original\n"));CHECK(blocked());CHECK(write(oldPath,oldBytes));
    qInfo()<<"changed archived raw-log hot request: blocked before process";
    timer.restart();CHECK(click(go));
    CHECK(window.currentPage()==Regression&&!toggle->isVisible());
    CHECK(wait([&]{return !window.loading()&&readRunHistory(project).entries.size()==2;},10000));
    CHECK(showHotResult());
    CHECK(wait([&]{return after->isVisible()&&after->text().contains("COMPLETE");},10000));
    qInfo()<<"E08 warm real Icarus DUT hot rerun and Result return ms"<<timer.elapsed();CHECK(timer.elapsed()<=10000);
    if(!shots.isEmpty())CHECK(window.grab().save(shots+"/hot-comparison.png"));
    const auto child=readRunHistory(project).entries.first();CHECK(child.summary.request.parentRun==first.summary.request.runId);
    CHECK(child.summary.request.seed=="00041"&&child.summary.request.transactions=="17");
    CHECK(child.summary.judgment&&child.summary.judgment->audit=="COMPLETE");
    CHECK(child.summary.judgment->context.qualification=="LIMITED"&&!child.summary.judgment->formal_pass()&&!child.summary.judgment->smoke_pass());
    qInfo()<<"actual repaired child LIMITED/COMPLETE/nonformal despite ambient FULL; same seed/txn/parent";

    CHECK(read(oldPath)==oldBytes&&proofPath(project,child)!=oldPath);
    CHECK(read(tmp.filePath("trace"))=="compile\nsim tc_sanity 00041 17\ncompile\nsim tc_sanity 00041 17\n");
    CHECK(!child.trustIdentity.value("verified",false)); // stale IR not silently promoted
    return 0;
}
