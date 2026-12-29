// D09/D10 root integration: real Window History and real Run Diagnostics
// with canonical E06 source receipt and immutable controlled E03/VCD logs.
// Actual simulator-generated VCD is independently exercised in D10 core.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/run_history.hpp"
#include "gui/diagnostics.hpp"
#include "gui/event_values.hpp"
#include "core/project.hpp"
#include "sim/trust_identity.hpp"
#include "mini_wave_fixture.hpp"
#include <QtWidgets>
#include <QtTest>
#include <QCryptographicHash>
using namespace svut::desktop;
#define CHECK(x) do{if(!(x))qFatal("W2.2 real path line %d: %s",__LINE__,#x);}while(false)
namespace {
void write(const QString& path,const QByteArray& data){
    CHECK(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile f(path);CHECK(f.open(QIODevice::WriteOnly)&&f.write(data)==data.size());
}
QByteArray digest(const QByteArray& data){return QCryptographicHash::hash(data,QCryptographicHash::Sha256);}
QString runId(int n){return QString("9fd32221-9b71-4a18-8172-%1").arg(n,12,10,QLatin1Char('0'));}
QString logRel(const QString& run,const QString& seed){return "run-"+run+"/sim_tc_sanity_"+seed+".log";}
QByteArray makeLog(const QString& run,const QString& seed){
    std::vector<timeline_fixture::J> rows;std::uint64_t seq=0;
    for(std::uint64_t tick=0;tick<=75;++tick){
        rows.push_back(mini_wave_fixture::observed(++seq,tick,"SAMPLE",tick%2?"0":"1"));
        if(tick==40){
            auto e=timeline_fixture::row(++seq,"COMPARE","DIFF",1u,"clk",tick,"ADD",7u,0u,"bus","x101","z100","0111");
            e["sim_time_fs"]=std::to_string(tick*10000000ull+5000000ull);rows.push_back(e);
        }
    }
    for(auto& e:rows){e["run_id"]=run.toStdString();e["task_id"]=("tc_sanity_"+seed).toStdString();}
    return QByteArray::fromStdString(timeline_fixture::stream(rows));
}
RunHistoryEntry archive(const QString& root,int id,const QString& seed,const nlohmann::json& origin,bool full){
    auto run=runId(id);auto log=makeLog(run,seed);
    RunHistoryEntry e;e.at=QString("2026-12-28T01:00:0%1Z").arg(id);e.exitCode=1;e.state="W22 controlled fixture";
    auto& req=e.summary.request;req.runId=run;req.kind=RunKind::Single;req.target="sim";req.testcase="tc_sanity";req.seed=seed;req.transactions="1";req.requestedJobs=req.effectiveJobs=1;req.pairs={{req.testcase,seed}};
    e.summary.tasks={{{req.testcase,seed},TaskState::Failed,true,4}};
    e.summary.counts.tasks=e.summary.counts.completed=e.summary.counts.unpassed=e.summary.counts.failed=1;
    e.summary.counts.collected=e.summary.counts.applicable=true;e.summary.process=ProcessDisposition::Nonzero;
    e.trustIdentity=svut::trust::run_proof(run.toStdString(),origin,origin); // pinned inputs, not formal sign-off
    e.proof.directory="run-"+run;
    const auto lr=logRel(run,seed);write(root+"/sim/log/"+lr,log);e.proof.logs.insert(lr,digest(log));
    const auto vr=scopedVcdRelative(e.proof.directory,req.pairs.first());
    const auto vcd=QByteArray::fromStdString(mini_wave_fixture::vcd());
    write(root+"/sim/wave/"+vr,vcd);
    if(full)e.proof.fullVcds.insert(vr,digest(vcd));
    else e.proof.waves.insert(e.proof.directory+"/tc_sanity/"+seed,digest(vcd)); // legacy/sample hash is forbidden
    CHECK(persistRunHistory(root,e));return e;
}
void reveal(QWidget* w){
    CHECK(w);for(auto p=w->parentWidget();p;p=p->parentWidget())
        if(auto scroll=qobject_cast<QScrollArea*>(p))scroll->ensureWidgetVisible(w,12,12);
    QTest::qWait(30);CHECK(w->isVisible()&&w->isEnabled()&&w->width()>0&&w->height()>0);
}
void click(QWidget* w){reveal(w);QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,w->rect().center());}
void pick(QTreeWidget* tree,int row){
    CHECK(tree&&tree->topLevelItem(row));auto* item=tree->topLevelItem(row);
    reveal(tree);tree->scrollToItem(item);QTest::qWait(20);
    auto rect=tree->visualItemRect(item).intersected(tree->viewport()->rect());CHECK(!rect.isEmpty());
    QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::NoModifier,rect.center());CHECK(tree->currentItem()==item);
}
void verify(QWidget* owner,const QString& run,const QString& seed,bool wave,const QString& shot){
    auto* panel=owner->findChild<QWidget*>("eventEvidencePanel");CHECK(panel);
    CHECK(QTest::qWaitFor([&]{return panel->property("eventState").toString()=="ready"&&panel->property("eventRunId").toString()==run&&panel->property("eventTaskId").toString()=="tc_sanity_"+seed;},6000));
    CHECK(panel->property("eventOriginalVerified").toBool());
    click(panel->findChild<QPushButton*>("eventTimelineFirst"));
    auto* valueToggle=panel->findChild<QPushButton*>("eventValueToggle");click(valueToggle);
    auto* values=dynamic_cast<EventValuePanel*>(panel->findChild<QWidget*>("eventValuePanel"));CHECK(values);
    CHECK(values->analysis().source.run==run.toStdString()&&values->analysis().width==4&&values->analysis().actual=="z100");
    auto* fieldToggle=values->findChild<QPushButton*>("bitfieldToggle");click(fieldToggle);
    auto* mode=values->findChild<QComboBox*>("bitfieldMode");reveal(mode);QTest::mouseClick(mode,Qt::LeftButton);QTest::keyClick(mode,Qt::Key_End);QTest::keyClick(mode,Qt::Key_Return);
    CHECK(mode->currentIndex()==1);
    auto* source=values->findChild<QPlainTextEdit*>("bitfieldSource");reveal(source);source->setPlainText("hi,3,2,signed\nlo,1,0,unsigned");
    click(values->findChild<QPushButton*>("bitfieldApply"));
    auto* fields=values->findChild<QTableWidget*>("bitfieldFields");auto* scope=values->findChild<QLabel*>("bitfieldScope");
    CHECK(fields&&fields->rowCount()==2&&scope&&scope->text().contains("原运行 E06 参数/IR 已核对"));
    reveal(fields);auto hit=fields->visualItemRect(fields->item(0,0)).intersected(fields->viewport()->rect());CHECK(!hit.isEmpty());
    QTest::mouseClick(fields->viewport(),Qt::LeftButton,Qt::NoModifier,hit.center());
    auto* bus=values->findChild<QTableView*>("eventValueBitTable");CHECK(bus&&bus->property("bitfieldSelectedName").toString()=="hi"&&bus->property("bitfieldMsb").toInt()==3);
    click(fieldToggle);click(valueToggle);
    auto* waveToggle=panel->findChild<QPushButton*>("eventMiniWaveToggle");click(waveToggle);
    auto* mini=panel->findChild<QWidget*>("miniWavePanel");CHECK(mini);
    CHECK(QTest::qWaitFor([&]{return mini->property("miniWaveState").toString()=="ready"&&mini->property("miniWaveLevel").toString()==(wave?"waveform":"samples");},6000));
    CHECK(mini->property("miniWaveFirstTick").toULongLong()==8&&mini->property("miniWaveLastTick").toULongLong()==72);
    auto* reason=mini->findChild<QLabel*>("miniWaveSource");CHECK(reason);
    CHECK(reason->text().contains(wave?"VCD":"SAMPLE"));
    if(!shot.isEmpty()){reveal(mini);QTest::qWait(40);CHECK(owner->grab().save(shot));CHECK(mini->grab().save(shot+".detail.png"));}
    click(waveToggle);
    // D05 production binding: actual History and Run use the exact original
    // log and old D10 full VCD receipt; legacy sampled proof stays manual.
    click(panel->findChild<QPushButton*>("eventWaveJumpToggle"));
    auto* jump=panel->findChild<QWidget*>("waveJumpPanel");CHECK(jump);
    CHECK(QTest::qWaitFor([&]{return jump->property("waveJumpState").toString()==(wave?"ready":"manual") &&
        jump->property("waveJumpVerified").toBool()==wave;},6000));
    auto* manual=jump->findChild<QPlainTextEdit*>("waveJumpManual");
    CHECK(manual&&manual->toPlainText().contains("405000000 fs"));
    click(jump->findChild<QPushButton*>("waveJumpCopy"));
    CHECK(QTest::qWaitFor([&]{return QApplication::clipboard()->text()==manual->toPlainText()&&!manual->toPlainText().isEmpty();},6000));
    if(!shot.isEmpty()){reveal(jump);CHECK(jump->grab().save(shot+".jump.png"));}
    click(panel->findChild<QPushButton*>("eventWaveJumpToggle"));
}
}
int main(int argc,char** argv){
    QTemporaryDir temp;CHECK(temp.isValid());
    qputenv("XDG_DATA_HOME",QFile::encodeName(temp.filePath("data")));qputenv("XDG_CONFIG_HOME",QFile::encodeName(temp.filePath("cfg")));
    QApplication app(argc,argv);CHECK(argc==3);
    const auto cli=QFileInfo(QString::fromUtf8(argv[1])).absoluteFilePath();
    auto root=temp.filePath("project");
    CHECK(QProcess::execute(cli,{"project-ir","create",QString::fromUtf8(argv[2]),root})==0);
    root=QFileInfo(root).canonicalFilePath();
    svut::trust::Request request;request.project=svut::sv::path_from_utf8(root.toUtf8().toStdString());
    request.cli=cli.toStdString();request.make=cli.toStdString();request.observeBuild=false;
    request.compileArgs={cli.toStdString(),"-sv","-top","tb_top","-timescale","1ns/1ps","-filelist","../rtl/rtl.f","-filelist","../tb/tb.f","-logfile","log/comp.log"};
    auto origin=svut::trust::capture(request).identity;CHECK(svut::trust::verified(origin));
    auto old=archive(root,1,"00042",origin,false),latest=archive(root,2,"00043",origin,true);
    const auto shots=qEnvironmentVariable("SVUT_W22_PATH_SHOTS");
    auto shot=[&](const char* name){return shots.isEmpty()?QString():QDir(shots).filePath(name);};
    Window window;window.resize(1440,900);window.show();window.openProject(root);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==root;},10000));
    window.selectPage(History);QTest::qWait(50);
    auto* board=window.findChild<QWidget*>("runHistory");CHECK(board);
    auto* records=board->findChild<QTreeWidget*>("runHistoryList");auto* tasks=board->findChild<QTreeWidget*>("runHistoryTasks");
    CHECK(records&&tasks&&records->topLevelItemCount()==2);
    pick(records,0);pick(tasks,0);verify(board,runId(2),"00043",true,shot("W22-History-wave.png"));
    pick(records,1);pick(tasks,0);verify(board,runId(1),"00042",false,shot("W22-History-samples.png"));
    // Same exact persisted source supplied via production live Diagnostics,
    // not the component API. Original context needs to survive async load.
    RunRecord rec;rec.runId=runId(2);rec.testcase="tc_sanity";rec.seed="00043";rec.evidenceDir=latest.proof.directory;
    rec.trustIdentity=latest.trustIdentity;rec.logDigests=latest.proof.logs;rec.fullVcdDigests=latest.proof.fullVcds;
    Diagnostics diagnostics(root,rec,true);diagnostics.resize(1440,900);diagnostics.show();diagnostics.begin();
    diagnostics.feed(QString::fromUtf8(makeLog(rec.runId,rec.seed)));diagnostics.finish();diagnostics.indexCompletedRun();
    verify(&diagnostics,rec.runId,rec.seed,true,shot("W22-Run-wave.png"));
    qInfo()<<"W22 actual History/mouse and live Diagnostics D03/D09 original IR context, same-task VCD full SHA vs legacy downgrade PASS";
}
