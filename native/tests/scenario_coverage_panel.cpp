// The fixture is produced by the real C01/C02 generated simulation test. A
// production CLI analysis and these widgets must consume exactly the same
// original file/proof; never substitute a prefilled or fabricated JSON model.
#include "gui/scenario_coverage_panel.hpp"
#include <QtWidgets>
#include <QtTest>
#include <QProcess>
using J=nlohmann::json;
#define CHECK(x) do{if(!(x))qFatal("C01/C02 GUI line %d: %s",__LINE__,#x);}while(false)
namespace{
QString q(const std::string&s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
QString field(const J& j,const char* key){return q(j.at(key).get<std::string>());}
QStringList arguments(const J& f){QStringList out;for(auto& a:f.value("proof_args",J::array()))out<<q(a.get<std::string>());return out;}
QByteArray bytes(const QString& file){QFile fd(file);CHECK(fd.open(QIODevice::ReadOnly));return fd.readAll();}
J read(const QString& file){return J::parse(bytes(file).toStdString());}
void put(const QString& file,const QByteArray& content){QFile fd(file);CHECK(fd.open(QIODevice::WriteOnly|QIODevice::Truncate)&&fd.write(content)==content.size());}
void click(QWidget* w){CHECK(w&&w->isVisible()&&w->isEnabled());QTest::qWait(35);auto p=w->rect().center();CHECK(QApplication::widgetAt(w->mapToGlobal(p))==w);QTest::mouseClick(w,Qt::LeftButton,{},p);}
void tab(QTabWidget& tabs,int i){auto bar=tabs.tabBar();QTest::qWait(35);auto p=bar->tabRect(i).center();CHECK(QApplication::widgetAt(bar->mapToGlobal(p))==bar);QTest::mouseClick(bar,Qt::LeftButton,{},p);CHECK(tabs.currentIndex()==i);}
J analyze(const QString& cli,const J& f){
    auto args=QStringList{"coverage","analyze",field(f,"project"),field(f,"log"),"--run",field(f,"run"),"--task",field(f,"task"),"--log-sha256",field(f,"log_sha256")};args<<arguments(f);
    QProcess p;p.start(cli,args);CHECK(p.waitForStarted(10000)&&p.waitForFinished(60000)&&p.exitStatus()==QProcess::NormalExit);
    auto bytes=p.readAllStandardOutput();if(bytes.isEmpty())qWarning()<<p.readAllStandardError();
    return J::parse(bytes.toStdString());
}
int findRow(QTableWidget* t,const QString& id){for(int row=0;row<t->rowCount();++row)if(t->item(row,0)&&t->item(row,0)->data(Qt::UserRole)==id)return row;return -1;}
void rowClick(QTableWidget* t,int row){auto item=t->item(row,0);CHECK(item);t->scrollToItem(item,QAbstractItemView::PositionAtCenter);QTest::qWait(40);auto point=t->visualItemRect(item).center();CHECK(t->viewport()->rect().contains(point)&&t->itemAt(point)==item&&QApplication::widgetAt(t->viewport()->mapToGlobal(point))==t->viewport());QTest::mouseClick(t->viewport(),Qt::LeftButton,{},point);CHECK(t->currentRow()==row);}
void shot(QTabWidget& tabs,const char* suffix){auto prefix=qEnvironmentVariable("SVUT_COVERAGE_PANEL_SHOT");if(!prefix.isEmpty())CHECK(tabs.grab().save(prefix+suffix));}
}
int main(int argc,char** argv){
 QApplication app(argc,argv);CHECK(argc==3);
 const auto cli=QFileInfo(app.arguments()[1]).absoluteFilePath();auto fixture=read(app.arguments()[2]);
 const auto f=fixture.contains("primary")?fixture.at("primary"):fixture;
 auto expected=analyze(cli,f);CHECK(expected.at("schema")=="svut.coverage.result.v1");
 CHECK(expected.at("evidence").at("state")=="complete");
 const auto& counts=expected.at("funnel").at("counts");
 CHECK(counts.at("driven").at("count")==100&&counts.at("accepted").at("count")==70&&counts.at("compared_transactions").at("count")==60);
 QTabWidget tabs;auto panel=new svut::desktop::ScenarioCoveragePanel(&tabs);
 tabs.addTab(panel->funnelPage(),"激励漏斗");tabs.addTab(panel->pointsPage(),"场景覆盖");
 const auto available=QGuiApplication::primaryScreen()->availableGeometry();tabs.resize(qMin(780,available.width()-20),qMin(540,available.height()-20));tabs.move(available.topLeft()+QPoint(5,5));tabs.show();QTest::qWait(120);
 auto button=tabs.findChild<QPushButton*>("coverageAnalyze");auto funnel=tabs.findChild<QTableWidget*>("coverageFunnel");auto bins=tabs.findChild<QTableWidget*>("coveragePoints");
 auto stim=tabs.findChild<QPushButton*>("coverageJumpStimulated");auto verified=tabs.findChild<QPushButton*>("coverageJumpVerified");
 auto status=tabs.findChild<QLabel*>("coverageStatus");CHECK(button&&funnel&&bins&&stim&&verified&&status);
 J location;panel->setLocatorHandler([&](const J& ref){location=ref;});
 auto set=[&](const J& x){panel->setContext(field(x,"project"),cli,field(x,"log"),field(x,"run"),field(x,"task"),field(x,"log_sha256"),arguments(x),q(x.value("seed",std::string{})));};
 CHECK(!button->isEnabled());set(f);QTest::qWait(80);CHECK(button->isEnabled()&&panel->lastResult().is_null()&&!stim->isEnabled()&&!verified->isEnabled());
 click(button);CHECK(QTest::qWaitFor([&]{return button->isEnabled()&&panel->lastResult()==expected;},60000));
 for(const auto& [key,value]:counts.items()){
    const auto row=findRow(funnel,q(key));CHECK(row>=0&&funnel->item(row,1)&&funnel->item(row,2));
    if(value.at("count").is_number_unsigned())CHECK(funnel->item(row,1)->text()==QString::number(value.at("count").get<qulonglong>()));
    else CHECK(funnel->item(row,1)->text().contains("未采集"));
    CHECK(funnel->item(row,2)->data(Qt::UserRole)==field(value,"unit"));
 }
 CHECK(status->text().contains("仅诊断（非正式签核）")&&status->text().contains("原始判定：FAIL（保持）"));
 CHECK(funnel->item(findRow(funnel,"driven"),1)->text()=="100"&&funnel->item(findRow(funnel,"accepted"),1)->text()=="70"&&funnel->item(findRow(funnel,"compared_transactions"),1)->text()=="60");
 shot(tabs,"-funnel.png");tab(tabs,1);CHECK(bins->rowCount()==int(expected.at("points").size()));
 bool actualJump=false,verifiedJump=false,unreached=false;
 for(const auto& b:expected.at("points")){
    int row=findRow(bins,field(b,"id"));CHECK(row>=0);rowClick(bins,row);
    const auto check=[&](const char* category,QPushButton* jump,int col,bool& clicked){
        const auto& v=b.at(category);auto hits=v.at("hits");
        CHECK(bins->item(row,col));if(hits.is_null())CHECK(bins->item(row,col)->text().contains("未采集"));else CHECK(bins->item(row,col)->text().startsWith(QString::number(hits.get<qulonglong>())));
        const auto& l=v.at("first");auto can=l.is_object()&&l.contains("event_seq")&&l.at("event_seq").is_number_unsigned()&&l.value("raw_sha256",std::string{})==field(f,"log_sha256").toStdString();
        CHECK(jump->isEnabled()==can);
        if(can&&!clicked){location=nullptr;click(jump);CHECK(location==l);clicked=true;}
        if(hits==0){CHECK(!can);unreached=true;}
    };
    check("stimulated",stim,4,actualJump);check("verified",verified,5,verifiedJump);
 }
 CHECK(actualJump&&verifiedJump&&unreached);
 const auto illegal=findRow(bins,"illegal_abort"),ignore=findRow(bins,"ignored_abort"),waiver=findRow(bins,"waived_target");
 CHECK(illegal>=0&&ignore>=0&&waiver>=0&&bins->item(illegal,4)->text().contains("非法命中")&&!bins->item(illegal,4)->text().contains("达标"));
 CHECK(bins->item(illegal,5)->text().contains("非法未命中")&&bins->item(ignore,4)->text().contains("已忽略")&&bins->item(waiver,4)->text().contains("已豁免"));
 shot(tabs,"-points.png");
 if(fixture.contains("zero")){
    const auto zero=fixture.at("zero");auto z=analyze(cli,zero);tab(tabs,0);set(zero);click(button);
    CHECK(QTest::qWaitFor([&]{return button->isEnabled()&&panel->lastResult()==z;},60000));
    auto i=funnel->item(findRow(funnel,"accepted"),3);CHECK(i&&i->text().contains("未触达"));
    CHECK(funnel->item(findRow(funnel,"driven"),1)->text()=="0");shot(tabs,"-zero.png");
 }
 // A same-name task with a different raw digest must not retain a successful
 // result, prior locator or green coverage. The CLI rejects that proof.
 if(tabs.currentIndex()!=0)tab(tabs,0);auto wrong=f;wrong["log_sha256"]=std::string(64,'a');set(wrong);
 CHECK(panel->lastResult().is_null()&&!stim->isEnabled()&&!verified->isEnabled());click(button);
 CHECK(QTest::qWaitFor([&]{return button->isEnabled()&&(panel->lastResult().is_null()||panel->lastResult().at("evidence").at("state")!="complete");},60000));
 CHECK(!stim->isEnabled()&&!verified->isEnabled());
 // Clear/rebind while a worker may still be active; no old generation may
 // repopulate different project/task or enable an old first-hit link.
 set(f);click(button);panel->clearContext();QTest::qWait(150);CHECK(!button->isEnabled()&&panel->lastResult().is_null()&&!stim->isEnabled()&&!verified->isEnabled());
 // Genuine independent canonical project for config review/explicit write,
 // never mutate the retained physical run. The checked editor supplies a
 // real authored template, not a fake review response.
 QTemporaryDir tmp;CHECK(tmp.isValid());auto dut=tmp.filePath("mini.sv"),proj=tmp.filePath("review-project");
 put(dut,"module mini(input logic clk,rst_n,in_valid,input logic [7:0] din,output logic [7:0] dout);assign dout=din;endmodule\n");
 CHECK(QProcess::execute(cli,{"project-ir","create",dut,proj,"--clk","clk","--rst","rst_n"})==0);
 auto ir=proj+"/svut.project.json",monitor=proj+"/tb/env/dut_monitor.sv";const auto before=bytes(ir),beforeMonitor=bytes(monitor);
 panel->setProject(proj,cli);if(tabs.currentIndex()!=1)tab(tabs,1);
 auto toggle=tabs.findChild<QToolButton*>("coveragePlanToggle");auto current=tabs.findChild<QPushButton*>("coveragePlanCurrent");auto add=tabs.findChild<QPushButton*>("coveragePlanAdd");
 auto port=tabs.findChild<QComboBox*>("coveragePlanPort");auto editor=tabs.findChild<QPlainTextEdit*>("coveragePlanEditor");auto review=tabs.findChild<QPlainTextEdit*>("coveragePlanDiff");
 auto preview=tabs.findChild<QPushButton*>("coveragePlanPreview");auto apply=tabs.findChild<QPushButton*>("coveragePlanApply");auto planStatus=tabs.findChild<QLabel*>("coveragePlanStatus");
 CHECK(toggle&&current&&add&&port&&editor&&review&&preview&&apply&&planStatus);click(toggle);CHECK(!bins->isVisible()&&editor->isVisible());click(current);
 CHECK(J::parse(editor->toPlainText().toStdString()).at("points").empty()&&bytes(ir)==before&&bytes(monitor)==beforeMonitor);
 int target=port->findData("din");CHECK(target>0&&!add->isEnabled());port->setFocus();QTest::keyClick(port,Qt::Key_Home);for(int n=0;n<target;++n)QTest::keyClick(port,Qt::Key_Down);CHECK(port->currentData()=="din"&&add->isEnabled());click(add);
 auto authored=J::parse(editor->toPlainText().toStdString());CHECK(authored.at("points").size()==1&&authored.at("points")[0].at("predicate").at("bits")=="00000000"&&authored.at("points")[0].at("predicate").at("port")=="din");
 int reloads=0;std::vector<bool> busy;panel->setReloadHandler([&]{++reloads;});panel->setBusyHandler([&](bool b){busy.push_back(b);});
 CHECK(preview->isEnabled()&&!apply->isEnabled());click(preview);CHECK(QTest::qWaitFor([&]{return apply->isEnabled();},60000));
 CHECK(planStatus->text().contains("只读预览")&&review->toPlainText().contains("dut_monitor.sv")&&review->toPlainText().contains("原：")&&review->toPlainText().contains("新：")&&review->toPlainText().contains("实际 Diff：")&&bytes(ir)==before&&bytes(monitor)==beforeMonitor&&reloads==0&&busy.empty());shot(tabs,"-review.png");
 // Even whitespace editing invalidates the exact reviewed bytes. A new
 // preview is required and only a fresh explicit click may write sources.
 editor->setFocus();editor->moveCursor(QTextCursor::End);QTest::keyClick(editor,Qt::Key_Space);CHECK(!apply->isEnabled()&&bytes(ir)==before);
 click(preview);CHECK(QTest::qWaitFor([&]{return apply->isEnabled();},60000));
 // Deliberately change only our test-owned project IR after approval. The
 // production transaction must reject this stale digest without touching SV.
 put(ir,before+"\n");click(apply);
 CHECK(QTest::qWaitFor([&]{return preview->isEnabled()&&!apply->isEnabled();},60000));CHECK(reloads==0&&bytes(ir)==before+"\n"&&bytes(monitor)==beforeMonitor);
 put(ir,before);click(preview);CHECK(QTest::qWaitFor([&]{return apply->isEnabled();},60000));click(apply);
 CHECK(QTest::qWaitFor([&]{return reloads==1&&planStatus->text().contains("已应用经审阅");},60000));
 CHECK(bytes(ir)!=before&&bytes(monitor)!=beforeMonitor&&busy==std::vector<bool>({true,false,true,false}));
 CHECK(read(ir).at("extensions").at("scenario_coverage").at("points")[0].at("predicate").at("port")=="din");shot(tabs,"-applied.png");
 qInfo()<<"C01/C02 actual Qt narrow viewport, same CLI typed proof, 100/70/60, bins independent counts and original locator, stale binding fails";
}
