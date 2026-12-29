#include "gui/coverage_gap_panel.hpp"
#include "third_party/json.hpp"
#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QTemporaryDir>
#include <QTest>
#include <iostream>
#include <stdexcept>
using svut::desktop::CoverageGapPanel;
using J=nlohmann::json;
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
QString text(const J& v,const char* key){return QString::fromStdString(v.at(key).get<std::string>());}
template<class T>T* find(QWidget& w,const char* name){
    auto p=w.findChild<T*>(QString::fromLatin1(name));if(!p)throw std::runtime_error(std::string("missing control: ")+name);return p;
}
void click(QWidget& w,QPushButton* b){
    auto scroll=w.findChild<QScrollArea*>();if(scroll)scroll->ensureWidgetVisible(b,12,12);
    QTest::qWait(30);check(b->isVisible()&&b->isEnabled()&&!b->visibleRegion().isEmpty(),"actual button not visible/enabled");
    auto point=b->mapToGlobal(b->rect().center());
    auto hit=QApplication::widgetAt(point);
    check(hit&&(hit==b||b->isAncestorOf(hit)),"actual button mouse hit obstructed");
    QTest::mouseClick(b,Qt::LeftButton);
}
template<class F>void wait(F f,const char* why,int ms=15000){
    for(int elapsed=0;elapsed<ms;elapsed+=25){if(f())return;QTest::qWait(25);}throw std::runtime_error(why);
}
int main(int argc,char** argv)try{
    QApplication app(argc,argv);if(argc!=3)return 2;
    QFile fixture(QString::fromLocal8Bit(argv[2]));check(fixture.open(QIODevice::ReadOnly),"missing actual coverage fixture");
    auto root=J::parse(fixture.readAll().toStdString()),f=root.at("scenario");
    QStringList proof;for(const auto& s:f.at("proof_args"))proof<<QString::fromStdString(s.get<std::string>());
    QTemporaryDir temp;check(temp.isValid(),"temp folder unavailable");
    CoverageGapPanel panel;auto screen=QApplication::primaryScreen()->availableGeometry();panel.move(screen.topLeft()+QPoint(10,10));
    panel.resize(std::min(700,screen.width()-20),std::min(700,screen.height()-40));
    int starts=0,finishes=0;bool ready=true;
    panel.setReady([&]{return ready;});panel.setBusyHandler([&](bool busy){if(busy)++starts;else ++finishes;});
    auto cli=QString::fromLocal8Bit(argv[1]);auto project=text(f,"project"),raw=text(f,"log"),run=text(f,"run"),task=text(f,"task");
    auto digest=text(f,"log_sha256").toLatin1();
    panel.setContext(project,cli,raw,run,task,digest,proof,text(f,"seed"));
    panel.setSelectedBin("disjoint_cross","verified");
    panel.show();QTest::qWait(50);
    auto* preview=find<QPushButton>(panel,"coverageGapPreview");auto* apply=find<QPushButton>(panel,"coverageGapApply");
    auto* execute=find<QPushButton>(panel,"coverageGapRun");auto* verify=find<QPushButton>(panel,"coverageGapVerify");
    auto* status=find<QLabel>(panel,"coverageGapStatus");auto* review=find<QPlainTextEdit>(panel,"coverageGapReview");
    auto* dest=find<QLineEdit>(panel,"coverageGapDestination");auto* seed=find<QLineEdit>(panel,"coverageGapSeed");
    seed->setText("00043");dest->setText(temp.filePath("applied"));
    check(!apply->isEnabled()&&!execute->isEnabled()&&!verify->isEnabled(),"unreviewed draft acts before preview");
    check(!QFileInfo::exists(dest->text()),"preview output already exists");
    click(panel,preview);
    try{wait([&]{return starts==1&&finishes==1&&apply->isEnabled();},"actual preview never became ready");}
    catch(...){
        auto* selected=find<QComboBox>(panel,"coverageGapBin");
        std::cerr<<"preview diagnostic cli="<<cli.toStdString()<<" cwd="<<project.toStdString()
            <<" starts="<<starts<<" finishes="<<finishes<<" apply_enabled="<<apply->isEnabled()
            <<" bin="<<selected->currentData().toString().toStdString()
            <<" status="<<status->text().toStdString()
            <<" review="<<review->toPlainText().left(2000).toStdString()<<"\n";
        throw;
    }
    check(status->text().contains("READY")&&review->toPlainText().contains("disjoint_cross"),"missing actual preview source evidence");
    check(!QFileInfo::exists(dest->text()),"preview modified filesystem");
    // Actual readiness can block an approved-looking draft. No click
    // through disabled or hidden controls.
    ready=false;panel.setReady([&]{return ready;});check(!apply->isEnabled(),"not-ready apply remained active");
    ready=true;panel.setReady([&]{return ready;});click(panel,apply);
    wait([&]{return starts==2&&finishes==2&&execute->isEnabled();},"actual apply did not publish");
    check(status->text().contains("APPLIED")&&QFileInfo::exists(temp.filePath("applied/gap.draft.json")),"missing actual immutable draft");
    check(!verify->isEnabled(),"unexecuted draft falsely has verify receipt");
    find<QLineEdit>(panel,"coverageGapSimulator")->setText(text(root,"simulator"));
    click(panel,execute);
    wait([&]{return starts==3&&finishes==3&&verify->isEnabled();},"actual scenario run did not finish",60000);
    check(QFileInfo::exists(temp.filePath("applied/actual-gap-run.json")),"no real runtime receipt");
    check(!status->text().contains("CLOSED"),"scenario alone claimed closure before separate proof check");
    click(panel,verify);
    wait([&]{return starts==4&&finishes==4&&status->text().contains("CLOSED");},"actual closure not verified");
    check(review->toPlainText().contains("disjoint_cross")&&review->toPlainText().contains("event_seq"),"missing original exact locator");
    if(qEnvironmentVariableIsSet("SVUT_C03_SHOT"))panel.grab().save(qEnvironmentVariable("SVUT_C03_SHOT"));
    // Current source/context replacement must discard ready/output and
    // clear historical result. The analyzer actually refuses wrong SHA.
    panel.setContext(project,cli,raw,run,task,QByteArray(64,'0'),proof,"00042");
    check(!apply->isEnabled()&&!execute->isEnabled()&&!verify->isEnabled(),"stale scope retained old apply/run");
    click(panel,preview);
    wait([&]{return starts==5&&finishes==5; },"wrong SHA preview did not finish");
    check(status->text().contains("INVALID")&&!apply->isEnabled(),"wrong original proof permitted draft");
    // A C02 selection can be an excluded or missing point. Never keep a
    // prior normal bin and silently generate a draft for the wrong target.
    panel.setContext(project,cli,raw,run,task,digest,proof,text(f,"seed"));
    panel.setSelectedBin("disjoint_cross","verified");check(preview->isEnabled(),"normal exact goal unexpectedly disabled");
    panel.setSelectedBin("ignored_abort","verified");
    check(!preview->isEnabled()&&find<QComboBox>(panel,"coverageGapBin")->currentIndex()==-1,
          "excluded selected point retained unrelated normal target");
    panel.setSelectedBin("disjoint_cross","verified");check(preview->isEnabled(),"normal target not recoverable");
    panel.setSelectedBin("removed-point-id","verified");
    check(!preview->isEnabled(),"missing current point left another target active");
    panel.setSelectedBin("disjoint_cross","verified");check(preview->isEnabled(),"normal exact target not recovered");
    panel.setSelectedBin("disjoint_cross","unavailable-column");
    check(!preview->isEnabled(),"unknown target column retained another column");
    std::cout<<"C03 real Qt mouse preview/no-write, explicit apply, actual S13/F06 run, separate proof closure, stale SHA and excluded/unknown target refused PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
