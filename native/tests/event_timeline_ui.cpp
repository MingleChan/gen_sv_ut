#include "gui/event_evidence.hpp"
#include "event_timeline_fixture.hpp"
#include "core/project.hpp"
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>
#include <QDebug>
#define CHECK(x) do{if(!(x))qFatal("D04 UI line %d: %s",__LINE__,#x);}while(false)
namespace {
void put(const QString& path,const std::string& text){QFile f(path);CHECK(f.open(QIODevice::WriteOnly));CHECK(f.write(text.data(),static_cast<qint64>(text.size()))==static_cast<qint64>(text.size()));}
QByteArray digest(const std::string& s){return QByteArray::fromHex(QByteArray::fromStdString(svut::sha256(s)));}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);QTemporaryDir tmp;CHECK(tmp.isValid());auto path=tmp.filePath("中文 actual events.log");
    const auto rows=timeline_fixture::rows();auto text=timeline_fixture::stream(rows);put(path,text);path=QFileInfo(path).canonicalFilePath();
    std::optional<svut::events::Event> selected;
    svut::desktop::EventEvidencePanel panel;panel.resize(1120,580);panel.show();panel.setSelectionHandler([&](const svut::events::Event* e){if(e)selected=*e;else selected.reset();});
    auto state=[&](const char* v){return panel.property("eventState").toString()==QString::fromLatin1(v);};
    panel.load(path,"run-a","case_00042",digest(text));CHECK(QTest::qWaitFor([&]{return state("ready");},5000));
    auto button=[&](const char* name){auto b=panel.findChild<QPushButton*>(name);CHECK(b);return b;};
    auto first=button("eventTimelineFirst"),toggle=button("eventTimelineToggle"),deep=button("eventTimelineDeep"),group=button("eventTimelineGroup");
    auto table=panel.findChild<QTableView*>("eventTimelineTable");auto coverage=panel.findChild<QLabel*>("eventTimelineCoverage");auto record=panel.findChild<QPlainTextEdit*>("eventTimelineRecord");CHECK(table&&coverage&&record);
    CHECK(!table->isVisible()&&first->isEnabled());QTest::mouseClick(first,Qt::LeftButton);CHECK(table->isVisible()&&table->model()->rowCount()==8);
    CHECK(selected&&selected->seq==4&&selected->wire==rows[3].dump()&&record->toPlainText().toStdString()==rows[3].dump());
    CHECK(coverage->text().contains("65")&&coverage->text().contains("14"));
    CHECK(table->model()->columnCount()==12&&table->model()->headerData(4,Qt::Horizontal).toString()=="通道"&&table->model()->headerData(5,Qt::Horizontal).toString()=="输入序号"&&table->model()->headerData(6,Qt::Horizontal).toString()=="beat");
    auto pick=[&](qulonglong seq){for(int i=0;i<table->model()->rowCount();++i){auto index=table->model()->index(i,0);if(index.data(Qt::UserRole).toULongLong()!=seq)continue;table->scrollTo(index);QTest::qWait(20);QTest::mouseClick(table->viewport(),Qt::LeftButton,Qt::NoModifier,table->visualRect(index).center());CHECK(selected&&selected->seq==seq);return;}qFatal("D04 row missing %llu",seq);};
    pick(6);CHECK(selected->channel=="SUB"&&selected->input_seq==0&&selected->beat==0);
    QTest::mouseClick(group,Qt::LeftButton);CHECK(table->model()->rowCount()==1);QTest::mouseClick(group,Qt::LeftButton);CHECK(table->model()->rowCount()==8);
    QTest::mouseClick(deep,Qt::LeftButton);CHECK(!selected);CHECK(QTest::qWaitFor([&]{return state("ready");},5000));
    CHECK(table->isVisible()&&table->model()->rowCount()==14);pick(11);CHECK(selected->epoch==2&&selected->seq==11);pick(12);CHECK(selected->domain=="clk_b");pick(2);CHECK(!selected->tick&&record->toPlainText().contains("\"event\":\"EXPECT\""));
    QTest::mouseClick(first,Qt::LeftButton);CHECK(selected&&selected->seq==4);
    if(auto shot=qEnvironmentVariable("SVUT_TIMELINE_SHOT");!shot.isEmpty()){QTest::qWait(40);CHECK(panel.grab().save(shot));}
    QTest::mouseClick(toggle,Qt::LeftButton);QTest::mouseClick(toggle,Qt::LeftButton);
    panel.load(path,"run-a","case_00042",digest(text));CHECK(QTest::qWaitFor([&]{return state("ready");},5000));
    QTest::mouseClick(first,Qt::LeftButton);CHECK(selected&&selected->seq==4);
    auto altered=rows;altered[5]["field"]="changed";put(path,timeline_fixture::stream(altered));
    QTest::mouseClick(deep,Qt::LeftButton);CHECK(!selected);CHECK(QTest::qWaitFor([&]{return state("error");},5000));CHECK(record->toPlainText().isEmpty()&&!first->isEnabled());
    auto other=rows;for(auto& row:other){row["run_id"]="other";row["task_id"]="other_1";}auto otherText=timeline_fixture::stream(other);put(path,otherText);panel.load(path,"run-a","case_00042",digest(otherText));CHECK(QTest::qWaitFor([&]{return state("error");},5000));CHECK(!selected);
    put(path,"[DIFF] old V1\n");panel.load(path,"run-a","case_00042");CHECK(QTest::qWaitFor([&]{return state("legacy");},5000));CHECK(!selected&&record->toPlainText().isEmpty());
    put(path,text);panel.load(path,"run-a","case_00042",digest(text));CHECK(state("loading"));
    CHECK(button("cancelEventEvidence")->isVisible());button("cancelEventEvidence")->click();QTest::qWait(30);CHECK(state("cancelled")&&!selected&&record->toPlainText().isEmpty());
    panel.reset();CHECK(!selected);qInfo()<<"D04 actual EventEvidencePanel source load, mouse first/error selection, distinct epoch/channel/beat and byte-record/reset PASS";
}
