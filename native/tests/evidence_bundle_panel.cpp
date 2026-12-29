// Actual native regression process/manifest/E01 sidecars with controlled
// backend transcript. UI operates on that real selected historical task;
// neither the controlled backend nor portable CLI recipe is commercial EDA.
#include "gui/evidence_bundle_panel.hpp"
#include "gui/trust_hud.hpp"
#include "gui/run_history.hpp"
#include "sim/evidence_bundle.hpp"
#include "sim/trust_identity.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include <QtWidgets>
#include <QtTest>
#include <QProcess>
using J=nlohmann::json;
#define CHECK(x) do{if(!(x))qFatal("E05 panel line %d: %s",__LINE__,#x);}while(false)
namespace {
void write(const QString& name,const QByteArray& data){CHECK(QDir().mkpath(QFileInfo(name).absolutePath()));QFile f(name);CHECK(f.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&f.write(data)==data.size());}
QByteArray read(const QString& name){QFile f(name);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
J json(const QString& name){return J::parse(read(name).toStdString());}
std::string text(const QString& t){return t.toUtf8().toStdString();}
QString q(std::string_view s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
std::string hash(const QString& p){return svut::sha256(read(p).toStdString());}
void click(QWidget* w){
    CHECK(w&&w->isVisible()&&w->isEnabled());
    QTest::qWait(25);
    const auto hit=w->rect().center(),global=w->mapToGlobal(hit);auto actual=QApplication::widgetAt(global);
    if(actual!=w){
        qCritical()<<"E05 actual click"<<w->objectName()<<"widget"<<w->rect()<<"global"<<global
            <<"screen"<<w->screen()->availableGeometry()<<"hit"<<(actual?actual->metaObject()->className():"null");
        if(auto shot=qEnvironmentVariable("SVUT_E05_PANEL_SHOT");!shot.isEmpty())w->window()->grab().save(shot+".click-red.png");
    }
    CHECK(actual==w);QTest::mouseClick(w,Qt::LeftButton,{},hit);
}
}
int main(int argc,char** argv){
 QApplication app(argc,argv);CHECK(argc==3);
 const auto cli=QFileInfo(app.arguments()[1]).absoluteFilePath(),python=app.arguments()[2];QTemporaryDir tmp;CHECK(tmp.isValid());
 const auto dut=tmp.filePath("increment.sv"),project=tmp.filePath("project"),sim=project+"/sim",bin=tmp.filePath("bin");
 write(dut,"module increment(input logic clk,rst_n,in_valid,input logic [7:0] din,output logic [7:0] dout);assign dout=in_valid?din+1:0;endmodule\n");
 CHECK(QProcess::execute(cli,{"project-ir","create",dut,project,"--clk","clk","--rst","rst_n"})==0);
 const auto uvs=bin+"/uvs",make=bin+"/make";
 write(uvs,"#!/bin/sh\nexit 0\n");
 write(make,R"sh(#!/bin/sh
set -eu
for a do
 case "$a" in
  LOG_DIR=*) log=${a#*=};;
  TC=*) tc=${a#*=};;
  SEED=*) seed=${a#*=};;
  WAVE=*) wave=${a#*=};;
  WAVE_DIR=*) wave_dir=${a#*=};;
 esac
done
mkdir -p "$log"
printf '%s\n' 'TOKEN=sk-e05native-synthetic-abcdefghijklmn /home/secret/internal' '[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=1' '[SVUT_FIELDS_END_V1] COUNT=1' '[TB_TOP] SIMULATION FAIL' > "$log/sim_${tc}_${seed}.log"
if [ "${wave:-0}" = 1 ];then
 mkdir -p "$wave_dir"
 cat > "$wave_dir/wave_${tc}_${seed}.vcd" <<'VCD'
$timescale 1ns $end
$scope module controlled_backend $end
$var wire 1 ! clk $end
$upscope $end
$enddefinitions $end
#0
0!
#5
1!
VCD
fi
)sh");
 for(const auto& x:{uvs,make})CHECK(QFile::setPermissions(x,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
 qputenv("PATH",QFile::encodeName(bin)+":"+qgetenv("PATH"));
 qputenv("SVUT_QUALIFICATION","FULL");qputenv("SVUT_SMOKE","0");qputenv("SVUT_STALE_REASON","");qputenv("MODE","debug");
 const QString run="19384756-1234-4234-8234-1234567890ab",tc="tc_sanity",seed="0007",dir="run-"+run,tag=tc+"_"+seed;
 auto env=svut::desktop::studioRunEnvironment();
 svut::trust::Request trust;trust.project=svut::sv::path_from_utf8(text(project));trust.profile="debug/1/0";trust.cases={text(tc)};
 trust.cli=text(env.value("SVUT","svut"));for(auto key:env.keys())trust.environment[text(key)]=text(env.value(key));
 trust.observeBuild=false;
 const auto before=svut::trust::capture(trust).identity;
 env.insert("SVUT_EVENT_RUN",run);env.insert("SVUT_RUN_EVENTS",run);env.insert("SVUT_WAVE_DIR","wave/"+dir);
 QProcess worker;worker.setWorkingDirectory(sim);worker.setProcessEnvironment(env);
 worker.start(cli,{"uvs","regress",make,"log/"+dir,"increment","1",tc,seed,"1","0","17","NEVER_MATCH"});
 CHECK(worker.waitForStarted(10000)&&worker.waitForFinished(30000)&&worker.exitCode()==1);
 const auto log=sim+"/log/"+dir+"/sim_"+tag+".log";
 const auto wave=sim+"/wave/"+dir+"/wave_"+tag+".vcd";
 const auto waveBytes=read(wave),waveHash=svut::desktop::captureFullVcdDigest(project,dir,{tc,seed},1024);
 CHECK(waveHash.size()==32&&waveHash.toHex().toStdString()==hash(wave));
 const auto proof=json(sim+"/log/"+dir+"/judgment_"+tag+".json");
 const auto bound=json(sim+"/log/"+dir+"/triage_run.json");const auto context=bound.at("context");
 CHECK(proof.at("original_result").at("audit")=="FAIL"&&proof.at("raw_sha256")==hash(log));
 auto after=svut::trust::capture(trust).identity;
 const auto trustProof=svut::trust::run_proof(text(run),before,after);
 CHECK(svut::trust::valid_run(trustProof,text(run))&&before.at("categories")==after.at("categories"));
 J history={{"version",2},{"kind","regression"},{"target","regress"},{"runId",text(run)},{"projectKey",context.at("project")},
    {"logSubdirectory",text(dir)},{"transactions",context.at("transactions")},{"sourceRevision",context.at("revision")},
    {"sourceFingerprint",context.at("build_inputs")},{"sourceMake",context.at("rules_and_make")},{"sourceOptions",context.at("model_and_options")},
    {"sourceProfile",context.at("profile")},{"sourceProblem",""},{"collected",true},{"total",1},{"trustIdentity",trustProof},
    {"pairs",J::array({{{"testcase",text(tc)},{"seed",text(seed)},{"status",proof.at("original_result").at("status")},{"judgment",proof.at("original_result")}}})},
    {"logFingerprints",{{text(dir+"/sim_"+tag+".log"),hash(log)}}},
    {"fullVcdFingerprints",{{text(dir+"/wave_"+tag+".vcd"),waveHash.toHex().toStdString()}}}};
 auto histbytes=history.dump();svut::desktop::EvidenceBundlePanel panel;
 const auto available=QGuiApplication::primaryScreen()->availableGeometry();
 panel.resize(qMin(1100,available.width()-20),qMin(650,available.height()-20));
 panel.move(available.topLeft()+QPoint(8,8));panel.setHistory(project,history,tc,seed);panel.show();
 QTest::qWait(80);auto grade=panel.findChild<QComboBox*>("evidenceGrade");auto preview=panel.findChild<QPushButton*>("evidencePreview");
 auto table=panel.findChild<QTableWidget*>("evidenceFiles");auto destination=panel.findChild<QLineEdit*>("evidenceDestination");
 auto approval=panel.findChild<QCheckBox*>("evidenceApproval");auto exporter=panel.findChild<QPushButton*>("evidenceExport");auto status=panel.findChild<QLabel*>("evidenceStatus");
 auto entries=panel.findChild<QLabel*>("evidenceEntries");CHECK(grade&&preview&&table&&destination&&approval&&exporter&&status&&entries);
 auto export_click=[&](const QString& name){
    destination->setText(tmp.filePath(name+".zip"));CHECK(exporter->isEnabled());click(exporter);
    CHECK(QTest::qWaitFor([&]{return QFileInfo::exists(destination->text())&&status->text().contains("已生成本地 ZIP");},15000));
    auto output=tmp.filePath(name+"-extract");CHECK(QDir().mkpath(output));
    QProcess unzip;unzip.start(python,{"-c","import sys,zipfile;zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])",destination->text(),output});
    CHECK(unzip.waitForStarted(5000)&&unzip.waitForFinished(15000)&&unzip.exitCode()==0);
    QProcess verify;verify.start(cli,{"evidence","verify",output});CHECK(verify.waitForStarted(5000)&&verify.waitForFinished(15000)&&verify.exitCode()==0);
    auto check=J::parse(verify.readAllStandardOutput().toStdString());
    CHECK(check.at("historical").at("seed")=="0007"&&check.at("historical").at("judgment").at("audit")=="FAIL");
    CHECK(check.at("historical").at("judgment").at("reason")=="simulation or check failure");
    CHECK(check.at("historical").at("raw_evidence_verified")==true&&check.at("historical").at("judgment_corroborated")==true);
    CHECK(!read(output+"/diagnostic/redacted-log.ndjson").contains("sk-e05native")&&!read(output+"/diagnostic/redacted-log.ndjson").contains("/home/secret"));
    if(name=="full")CHECK(read(output+"/wave/task.vcd")==waveBytes);
    else CHECK(!QFileInfo::exists(output+"/wave/task.vcd"));
    return check;
 };
 click(preview);CHECK(QTest::qWaitFor([&]{return preview->isEnabled()&&status->text().contains("预览摘要");},15000));
 CHECK(entries->text().contains("diagnostic/history.json")&&entries->text().contains("DIAGNOSTIC_ONLY"));
 auto d=export_click("diag");CHECK(d.at("self_containment")=="DIAGNOSTIC_ONLY");
 grade->setFocus();QTest::keyClick(grade,Qt::Key_Down);CHECK(grade->currentData()=="reproduction");
 click(preview);CHECK(QTest::qWaitFor([&]{return preview->isEnabled()&&status->text().contains("预览摘要");},15000));
 CHECK(entries->text().contains("reproduction/original-run-manifest.json"));
 auto re=export_click("repro");CHECK(re.at("self_containment")=="NEEDS_EXTERNAL");
 grade->setFocus();QTest::keyClick(grade,Qt::Key_End);CHECK(grade->currentData()=="full");
 click(preview);CHECK(QTest::qWaitFor([&]{return preview->isEnabled()&&table->rowCount()>10;},15000));
 int chosen=0;bool waveSelected=false;for(int row=0;row<table->rowCount();++row){
    auto item=table->item(row,0);if(!(item->flags()&Qt::ItemIsUserCheckable))continue;
    CHECK(item->checkState()==Qt::Unchecked);table->scrollToItem(item,QAbstractItemView::PositionAtCenter);QTest::qWait(8);
    auto rect=table->visualItemRect(item);QPoint hit(rect.left()+10,rect.center().y());
    CHECK(table->viewport()->rect().contains(hit)&&table->itemAt(hit)==item);
    QTest::mouseClick(table->viewport(),Qt::LeftButton,{},hit);CHECK(item->checkState()==Qt::Checked);++chosen;
    if(item->data(Qt::UserRole)=="task-vcd")waveSelected=true;
 }
 CHECK(chosen>10&&waveSelected&&!exporter->isEnabled());click(preview);
 CHECK(QTest::qWaitFor([&]{return preview->isEnabled()&&approval->isEnabled();},15000));
 CHECK(!approval->isChecked()&&!exporter->isEnabled());CHECK(QApplication::widgetAt(approval->mapToGlobal(QPoint(8,approval->height()/2)))==approval);
 QTest::mouseClick(approval,Qt::LeftButton,{},QPoint(8,approval->height()/2));CHECK(approval->isChecked());
 destination->setText(tmp.filePath("full.zip"));CHECK(exporter->isEnabled());
 if(auto shot=qEnvironmentVariable("SVUT_E05_PANEL_SHOT");!shot.isEmpty())CHECK(panel.grab().save(shot));
 auto full=export_click("full");
 CHECK(full.at("self_containment")=="SELF_CONTAINED_INPUTS"&&full.at("replay").at("kind")=="native_stock_make");
 CHECK(history.dump()==histbytes&&hash(log)==proof.at("raw_sha256").get<std::string>());
 // The controlled producer's VCD was a full original SHA capture. Replacing
 // it cannot mint a new historical hash. A fresh explicit plan may approve
 // a partial handoff but must not include the changed wave.
 {QFile f(wave);CHECK(f.open(QIODevice::WriteOnly|QIODevice::Truncate));auto changed=waveBytes;changed.replace("1!","0!");CHECK(changed!=waveBytes&&changed.size()==waveBytes.size()&&f.write(changed)==changed.size());}
 svut::evidence_bundle::Request req;req.project=svut::sv::path_from_utf8(text(project));req.history=history;req.testcase=text(tc);req.seed=text(seed);
 req.grade="full";req.include={"task-vcd"};req.environment=trust.environment;req.local_cli=trust.cli;
 const auto plan=svut::evidence_bundle::plan(req);
 bool unavailable=false;for(const auto& c:plan.at("candidates"))if(c.at("id")=="task-vcd")unavailable=!c.at("available").get<bool>();
 CHECK(unavailable);
 auto omitted=svut::evidence_bundle::export_bundle(req,svut::sv::path_from_utf8(text(tmp.filePath("changed-wave.zip"))),plan.at("plan_sha256").get<std::string>());
 CHECK(omitted.at("self_containment")=="NEEDS_EXTERNAL"&&omitted.at("replay_qualification")=="BLOCKED"&&omitted.at("historical").at("judgment").at("audit")=="FAIL");
 for(const auto& f:omitted.at("files"))CHECK(f.at("path")!="wave/task.vcd");
 panel.clearSelection();CHECK(!preview->isEnabled()&&!exporter->isEnabled());
 qInfo()<<"E05 actual native regression archive (controlled backend), true GUI review/check/approval/export, native portable stock replay conditions, immutable history PASS";
}
