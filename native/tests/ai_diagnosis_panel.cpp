#include "gui/ai_diagnosis_panel.hpp"
#include "gui/event_evidence.hpp"
#include "sim/events.hpp"
#include <QtWidgets>
#include <QtTest>
#include <QFile>
#include <fstream>

using J=nlohmann::json;
using svut::desktop::AiDiagnosisPanel;
using svut::desktop::DiagnosisSelection;
#define CHECK(x) do{if(!(x)){qCritical()<<__LINE__<<#x;return 1;}}while(false)
namespace {
QString q(const J& x){return QString::fromStdString(x.get<std::string>());}
J decimal(const J& j){return j.is_null()?J(nullptr):J(j.is_string()?j.get<std::string>():std::to_string(j.get<std::uint64_t>()));}
bool click(QWidget* w){
    if(!w||!w->isVisible()||!w->isEnabled())return false;
    QTest::qWait(50);const auto p=w->rect().center();
    if(!w->visibleRegion().contains(p)||QApplication::widgetAt(w->mapToGlobal(p))!=w){
        qCritical()<<"actual hit not target"<<w->objectName()<<w->geometry()<<w->visibleRegion();return false;
    }
    QTest::mouseClick(w,Qt::LeftButton,{},p);return true;
}
bool input(QLineEdit* e,const QString& v){
    if(!click(e))return false;
    QTest::keyClick(e,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(e,v);
    return e->text()==v;
}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);CHECK(argc==3);
    QFile descriptor(QString::fromLocal8Bit(argv[2]));CHECK(descriptor.open(QIODevice::ReadOnly));
    const auto bytes=descriptor.readAll();const auto outer=J::parse(bytes.constBegin(),bytes.constEnd());
    const auto f=outer.at("scenario");
    std::ifstream raw(f.at("log").get<std::string>());CHECK(bool(raw));
    J selected;
    for(std::string line;std::getline(raw,line);){
        if(!line.empty()&&line.back()=='\r')line.pop_back();
        if(auto event=svut::events::parse(line);event&&event->kind=="COMPARE"&&event->result=="MATCH"){
            const auto j=J::parse(event->wire);
            selected={{"run_id",j.at("run_id")},{"task_id",j.at("task_id")},{"domain",j.at("domain")},
                {"epoch",decimal(j.at("epoch"))},{"channel",j.at("channel")},{"input_seq",decimal(j.at("input_seq"))},
                {"beat",decimal(j.at("beat"))},{"field",j.at("field")},{"event_seq",decimal(j.at("event_seq"))}};
            break;
        }
    }
    CHECK(selected.is_object());const auto seq=q(selected.at("event_seq"));
    DiagnosisSelection context;
    context.project=q(f.at("project"));context.log=q(f.at("log"));context.run=q(f.at("run"));context.task=q(f.at("task"));
    context.receipt=q(f.at("proof_args").at(1));context.expectedDigest=q(f.at("log_sha256"));context.seed=q(f.at("seed"));
    context.selector=selected;
    AiDiagnosisPanel panel;panel.resize(780,730);panel.setProject(context.project);
    panel.setCli(QFileInfo(QString::fromLocal8Bit(argv[1])).absoluteFilePath());
    bool ready=false;QList<bool> busy;J located,projection;
    panel.setReadyHandler([&]{return ready;});panel.setBusyHandler([&](bool value){busy.push_back(value);panel.setBusy(value);});
    panel.setNavigateHandler([&](const J& citation){located=citation;return true;});
    panel.setProjectionHandler([&](const J& candidate){projection=candidate;});
    panel.setEvidence(context);panel.show();panel.activateWindow();
    CHECK(QTest::qWaitForWindowActive(&panel));QTest::qWait(60);
    auto* analyze=panel.findChild<QPushButton*>("aiDiagAnalyze");auto* status=panel.findChild<QLabel*>("aiDiagState");
    auto* facts=panel.findChild<QTableWidget*>("aiDiagFacts");auto* detail=panel.findChild<QPlainTextEdit*>("aiDiagFactDetail");
    auto* locate=panel.findChild<QPushButton*>("aiDiagLocate");auto* stage=panel.findChild<QPushButton*>("aiDiagStageProjection");
    auto* tabs=panel.findChild<QTabWidget*>("aiDiagResultTabs");
    CHECK(analyze&&status&&facts&&detail&&locate&&stage&&tabs&&!analyze->isEnabled()&&facts->rowCount()==0&&busy.isEmpty());
    ready=true;panel.setBusy(false);
    CHECK(click(analyze));
    CHECK(QTest::qWaitFor([&]{return analyze->isEnabled()&&facts->rowCount()>0&&status->text().contains("原始判定：COMPLETE");},20000));
    CHECK(busy==QList<bool>({true,false})&&facts->currentRow()>=0&&facts->item(facts->currentRow(),0)->text().startsWith(seq+" · "));
    CHECK(detail->toPlainText().contains(context.expectedDigest)&&detail->toPlainText().contains("原始 Seed 00042"));
    CHECK(click(locate)&&located.at("event_seq")==selected.at("event_seq")&&located.at("raw_sha256")==f.at("log_sha256"));
    CHECK(click(stage)&&projection.at("kind")=="diagnostic"&&!projection.at("facts").empty());
    CHECK(projection.dump().find(context.project.toStdString())==std::string::npos);
    if(const auto shot=qEnvironmentVariable("SVUT_M02_SCREENSHOT");!shot.isEmpty())CHECK(panel.grab().save(shot+".facts.png"));
    // Manual evidence has no mounted History navigation callback. Actual
    // same-level D04 fallback loads precisely the original raw digest and
    // selects this specific event (including deep bounded positive log).
    panel.setNavigateHandler({});
    CHECK(click(locate));
    auto* local=dynamic_cast<svut::desktop::EventEvidencePanel*>(panel.findChild<QWidget*>("aiDiagLocalEvidence"));
    CHECK(local&&tabs->currentIndex()==3);
    CHECK(QTest::qWaitFor([&]{
        auto* table=local->findChild<QTableView*>("eventTimelineTable");
        return local->property("eventOriginalVerified").toBool()&&table&&table->isVisible()&&table->currentIndex().isValid()&&
            table->currentIndex().siblingAtColumn(0).data().toString()==seq&&status->text().contains("定位精确");
    },20000));
    if(const auto shot=qEnvironmentVariable("SVUT_M02_SCREENSHOT");!shot.isEmpty())CHECK(panel.grab().save(shot+".event.png"));
    panel.clearEvidence("原任务切换");CHECK(tabs->currentIndex()==0&&facts->rowCount()==0&&!locate->isEnabled());
    CHECK(local->property("eventState").toString()=="idle");
    // Actual manual input can select a local receipt with exact identity,
    // without relying on an existing mounted history row.
    auto* log=panel.findChild<QLineEdit*>("aiDiagLog");auto* run=panel.findChild<QLineEdit*>("aiDiagRun");
    auto* task=panel.findChild<QLineEdit*>("aiDiagTask");auto* digest=panel.findChild<QLineEdit*>("aiDiagDigest");
    auto* proof=panel.findChild<QLineEdit*>("aiDiagProof");auto* event=panel.findChild<QLineEdit*>("aiDiagEventSeq");
    CHECK(input(log,context.log)&&input(run,context.run)&&input(task,context.task)&&input(digest,context.expectedDigest)&&
          input(proof,context.receipt)&&input(event,"999999999999999"));
    CHECK(click(analyze));
    CHECK(QTest::qWaitFor([&]{return analyze->isEnabled()&&status->text().contains("原始证据不可确认");},20000));
    CHECK(facts->rowCount()==0&&!locate->isEnabled()&&!stage->isEnabled());
    panel.setProject(context.project+"/other");CHECK(facts->rowCount()==0&&!analyze->isEnabled());
    CHECK(busy==QList<bool>({true,false,true,false}));
    return 0;
}
