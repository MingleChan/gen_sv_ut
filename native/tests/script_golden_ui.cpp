#include "gui/window.hpp"
#include "third_party/json.hpp"
#include <QtTest>
#include <QtWidgets>
#include <QCryptographicHash>
using namespace svut::desktop;
using J=nlohmann::json;
#define CHECK(x) do{if(!(x))qFatal("F11 actual Window line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray read(const QString& file){QFile f(file);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
void write(const QString& file,const QByteArray& bytes){QFile f(file);CHECK(f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(bytes)==bytes.size());}
QByteArray sha(const QByteArray& bytes){return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex();}
J parse(const QByteArray& bytes){return J::parse(std::string(bytes.constData(),bytes.size()));}
QByteArray run(const QString& cli,const QStringList& args){
    QProcess p;p.start(cli,args);CHECK(p.waitForStarted(3000)&&p.waitForFinished(30000));
    if(p.exitCode())qCritical()<<args<<p.readAllStandardError();
    CHECK(p.exitStatus()==QProcess::NormalExit&&p.exitCode()==0);return p.readAllStandardOutput();
}
template<class T>T* child(QWidget& w,const char* name){auto* p=dynamic_cast<T*>(w.findChild<QWidget*>(name));CHECK(p);return p;}
void visible(QWidget* w){
    CHECK(w);
    // Let queued layout/reveal-plan events settle before the next independent
    // user scroll. Otherwise the product's plan auto-scroll can arrive after
    // this scroll and move the real target out of the viewport again.
    QTest::qWait(35);
    for(int pass=0;pass<3;++pass){
        for(auto* p=w->parentWidget();p;p=p->parentWidget())if(auto* area=qobject_cast<QScrollArea*>(p)){
            area->ensureWidgetVisible(w,8,8);
            if(area->viewport()&&area->verticalScrollBar()){
                const auto center=w->mapTo(area->viewport(),w->rect().center());
                const auto vp=area->viewport()->rect();
                if(!vp.contains(center))area->verticalScrollBar()->setValue(area->verticalScrollBar()->value()+center.y()-vp.center().y());
            }
        }
        QTest::qWait(25);
        if(w->visibleRegion().contains(w->rect().center()))break;
    }
    const auto point=w->rect().center(),global=w->mapToGlobal(point);
    auto* hit=QApplication::widgetAt(global);
    if(!(w->visibleRegion().contains(point)&&QGuiApplication::primaryScreen()->geometry().contains(global)&&(hit==w||w->isAncestorOf(hit)))){
        qCritical()<<"F11 inaccessible"<<w->objectName()<<w->geometry()<<w->visibleRegion()<<global<<hit;
        w->window()->grab().save("F11-inaccessible-"+w->objectName()+".png");
    }
    CHECK(w->isVisible()&&w->isEnabled()&&w->visibleRegion().contains(point)&&QGuiApplication::primaryScreen()->geometry().contains(global)&&
          (hit==w||w->isAncestorOf(hit)));
}
void click(QWidget* w){visible(w);QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,w->rect().center());}
void check(QCheckBox* w){
    visible(w);CHECK(!w->isChecked());
    QStyleOptionButton option;option.initFrom(w);
    const auto point=w->style()->subElementRect(QStyle::SE_CheckBoxIndicator,&option,w).center();
    CHECK(w->visibleRegion().contains(point)&&QApplication::widgetAt(w->mapToGlobal(point))==w);
    QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,point);CHECK(w->isChecked());
}
void enter(QWidget& w,const char* id,const QString& value){
    auto* edit=child<QLineEdit>(w,id);click(edit);QTest::keyClick(edit,Qt::Key_A,Qt::ControlModifier);
    QApplication::clipboard()->setText(value);QTest::keyClick(edit,Qt::Key_V,Qt::ControlModifier);CHECK(edit->text()==value);
}
void openTools(Window& w){
    auto* menu=child<QMenu>(w,"verifyMenu");auto* bar=child<QMenuBar>(w,"studioMenu");
    auto* action=w.findChild<QAction*>("validationToolsAction");CHECK(action&&action->isEnabled());
    auto* panel=child<QWidget>(w,"validationToolsPanel");bool triggered=false;
    const auto connection=QObject::connect(action,&QAction::triggered,&w,[&]{triggered=true;});
    const auto rect=bar->actionGeometry(menu->menuAction());CHECK(!rect.isEmpty());
    CHECK(QApplication::widgetAt(bar->mapToGlobal(rect.center()))==bar);
    QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,rect.center());
    CHECK(QTest::qWaitFor([&]{return menu->isVisible()&&QApplication::activePopupWidget()==menu;},3000));
    QTest::qWait(QApplication::doubleClickInterval()+50);
    // W3.1 actual offscreen popup mouse releases were dropped: genuine
    // active menu key navigation avoids a fake QAction::trigger and still
    // requires actual menu click + exact visible action.
    auto point=menu->actionGeometry(action).center();
    CHECK(menu->actionAt(point)==action&&QApplication::widgetAt(menu->mapToGlobal(point))==menu);
    QTest::keyClick(menu,Qt::Key_Home);
    for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=action;++i)QTest::keyClick(menu,Qt::Key_Down);
    CHECK(menu->activeAction()==action);QTest::keyClick(menu,Qt::Key_Return);
    CHECK(QTest::qWaitFor([&]{return triggered&&panel->isVisible()&&!QApplication::activePopupWidget();},3000));
    QObject::disconnect(connection);
    auto* tabs=child<QTabWidget>(*panel,"validationToolsTabs");CHECK(tabs->count()==4);
    auto* tab=tabs->tabBar();visible(tab);
    auto r=tab->tabRect(3).intersected(tab->rect());CHECK(!r.isEmpty());
    CHECK(tab->visibleRegion().contains(r.center())&&QApplication::widgetAt(tab->mapToGlobal(r.center()))==tab);
    QTest::mouseClick(tab,Qt::LeftButton,Qt::NoModifier,r.center());CHECK(tabs->currentIndex()==3);
}
void wait(QWidget& panel,const QString& state){
    bool done=QTest::qWaitFor([&]{return !panel.property("validationBusy").toBool();},35000);
    if(!done||panel.property("scriptState").toString()!=state)
        qCritical()<<"F11 wanted"<<state<<"actual"<<panel.property("scriptState")<<child<QLabel>(panel,"scriptStatus")->text()
                   <<child<QPlainTextEdit>(panel,"scriptOutput")->toPlainText().left(1000);
    CHECK(done&&panel.property("scriptState").toString()==state);
}
J plan(QWidget& panel,const QString& state,const QString& script,const QString& python){
    wait(panel,state);const auto proof=panel.property("scriptPlanSha").toString();
    CHECK(QRegularExpression("^[0-9a-f]{64}$").match(proof).hasMatch());
    const auto report=parse(child<QPlainTextEdit>(panel,"scriptPlanOutput")->toPlainText().toUtf8());
    const auto& p=report.at("plan");
    CHECK(report.at("status")=="WAIT_APPROVAL"&&report.at("plan_sha256")==proof.toStdString());
    CHECK(p.at("argv").is_array()&&!p.at("argv").empty()&&p.at("nonce").is_string()&&!p.at("nonce").get<std::string>().empty());
    CHECK(p.at("script").at("sha256")==sha(read(script)).toStdString()&&p.at("interpreter").at("sha256")==sha(read(python)).toStdString());
    CHECK(child<QLabel>(panel,"scriptPlanProof")->text().contains(proof));
    CHECK(child<QLabel>(panel,"scriptStatus")->text().contains("审批"));
    return report;
}
int actualFixture(const QString& file,QTemporaryDir& tmp){
    const auto d=parse(read(file));
    const auto path=[&](const char* key){return QString::fromStdString(d.at(key).get<std::string>());};
    const auto project=path("project"),sim=path("sim"),python=path("python"),input=path("input_script"),compare=path("compare_script");
    CHECK(QFileInfo(project).isDir()&&QFileInfo(sim).isExecutable()&&QFileInfo(python).isExecutable()&&QFileInfo(input).isFile()&&QFileInfo(compare).isFile());
    const auto in=d.at("input_args"),cmp=d.at("compare_args");
    CHECK(in.is_array()&&cmp.is_array()&&in.size()==3&&cmp.size()==3&&in.at(0)==cmp.at(0));
    const auto marker=QString::fromStdString(in.at(0).get<std::string>());
    const auto before=QFileInfo(marker).isFile()?read(marker):QByteArray{};
    const auto literal=QByteArray::fromStdString(in.at(1).get<std::string>());
    const auto compareLiteral=QByteArray::fromStdString(cmp.at(1).get<std::string>());
    const auto calls=[&]{return QFileInfo(marker).isFile()?read(marker):QByteArray{};};
    const auto seed=path("seed"),session=tmp.filePath("actual-f11-session");
    Window window;window.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());window.show();window.openProject(project);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==project;},10000));
    openTools(window);auto* panel=child<QWidget>(window,"validationToolsPanel");
    auto* generate=child<QPushButton>(*panel,"scriptGenerate");
    auto* cap=child<QPushButton>(*panel,"scriptCapture");
    auto* planCmp=child<QPushButton>(*panel,"scriptPlanCompare");
    auto* cmpRun=child<QPushButton>(*panel,"scriptCompare");
    auto* inApprove=child<QCheckBox>(*panel,"scriptInputApprove");
    auto* cmpApprove=child<QCheckBox>(*panel,"scriptCompareApprove");
    enter(*panel,"scriptGoldenSession",session);enter(*panel,"scriptInputPython",python);enter(*panel,"scriptInputFile",input);
    enter(*panel,"scriptInputArgs",QString::fromStdString(in.dump()));enter(*panel,"scriptInputSeed",seed);
    const auto timeout=QString::number(d.at("timeout").get<unsigned>()),limit=QString::number(qulonglong(d.at("max_output").get<std::uint64_t>()));
    enter(*panel,"scriptInputTimeout",timeout);enter(*panel,"scriptInputMaxOutput",limit);
    click(child<QPushButton>(*panel,"scriptPlanInput"));
    const auto inPlan=plan(*panel,"wait_input_approval",input,python);
    CHECK(calls()==before&&!QFileInfo(session+"/input-approval.json").exists()&&!QFileInfo(session+"/bundle").exists()&&!generate->isEnabled()&&!cap->isEnabled());
    CHECK(inPlan.at("plan").at("user_args")==in);
    CHECK(window.grab().save("F11-ui-actual-input-plan.png"));
    check(inApprove);CHECK(calls()==before&&generate->isEnabled());
    click(generate);wait(*panel,"input_ready");
    const auto inputApproval=parse(read(session+"/input-approval.json"));
    CHECK(inputApproval.at("consumed")==true&&inputApproval.at("plan_sha256")==inPlan.at("plan_sha256"));
    CHECK(parse(read(session+"/bundle/scenario.layout.json")).at("seed")==seed.toStdString());
    CHECK(calls()==before+"input "+literal+"\n"&&!generate->isEnabled()&&!planCmp->isEnabled()&&!cmpRun->isEnabled());
    enter(*panel,"scriptCaptureCase",path("case"));enter(*panel,"scriptCaptureSimulator",sim);
    click(cap);wait(*panel,"captured_pending");
    const auto capture=parse(read(session+"/capture.json"));
    CHECK(capture.at("status")=="CAPTURED_PENDING"&&capture.at("golden_match")==false&&capture.at("formal_signoff")==false);
    CHECK(capture.at("raw_audit").at("verdict")=="INCOMPLETE"&&capture.at("capture_sha256")==sha(read(session+"/capture.json.f08.log")).toStdString());
    CHECK(child<QLabel>(*panel,"scriptRawState")->text().contains("INCOMPLETE")&&child<QLabel>(*panel,"scriptFinalState")->text().contains("PENDING"));
    CHECK(calls()==before+"input "+literal+"\n"&&!cmpRun->isEnabled());
    CHECK(window.grab().save("F11-ui-actual-pending.png"));
    enter(*panel,"scriptComparePython",python);enter(*panel,"scriptCompareFile",compare);enter(*panel,"scriptCompareArgs",QString::fromStdString(cmp.dump()));
    enter(*panel,"scriptCompareTimeout",timeout);enter(*panel,"scriptCompareMaxOutput",limit);
    click(planCmp);const auto comparePlan=plan(*panel,"wait_compare_approval",compare,python);
    CHECK(comparePlan.at("plan").at("user_args")==cmp&&comparePlan.at("plan_sha256")!=inPlan.at("plan_sha256"));
    CHECK(!cmpRun->isEnabled()&&!cmpApprove->isChecked()&&!inApprove->isChecked()&&
          !QFileInfo(session+"/compare-approval.json").exists()&&!QFileInfo(session+"/compare-result.json").exists()&&calls()==before+"input "+literal+"\n");
    const auto requestBytes=read(session+"/compare-request.json");
    const auto req=parse(requestBytes);
    CHECK(req.contains("samples")&&req.contains("accepts")&&req.contains("obligations")&&!requestBytes.contains("actual_bits")&&!requestBytes.contains("raw_capture"));
    CHECK(window.grab().save("F11-ui-actual-compare-plan.png"));
    check(cmpApprove);CHECK(cmpRun->isEnabled()&&calls()==before+"input "+literal+"\n");
    click(cmpRun);wait(*panel,"complete");
    const auto finalRaw=read(session+"/compare-result.json");const auto final=parse(finalRaw);
    CHECK(final.at("status")=="COMPLETE"&&final.at("golden_match")==true&&final.at("formal_signoff")==false&&final.at("qualification")=="script_golden_limited");
    CHECK(final.at("f08").at("required")==3&&final.at("f08").at("checked")==3&&final.at("f08").at("judgment").at("formal_pass")==false);
    CHECK(final.at("f08").at("raw_audit").at("verdict")=="INCOMPLETE");
    const auto compareApproval=parse(read(session+"/compare-approval.json"));
    CHECK(compareApproval.at("consumed")==true&&compareApproval.at("plan_sha256")==comparePlan.at("plan_sha256"));
    const auto gold=parse(read(session+"/golden.json"));
    CHECK(gold.at("rows").size()==3);
    for(const auto& row:gold.at("rows"))CHECK(row.at("width")==129&&row.at("expected_bits").get<std::string>().size()==129);
    CHECK(calls()==before+"input "+literal+"\ncompare "+compareLiteral+"\n"&&!cmpRun->isEnabled()&&!generate->isEnabled());
    CHECK(child<QLabel>(*panel,"scriptRawState")->text().contains("INCOMPLETE")&&
          child<QLabel>(*panel,"scriptFinalState")->text().contains("COMPLETE")&&
          child<QLabel>(*panel,"scriptFinalState")->text().contains("LIMITED")&&child<QLabel>(*panel,"scriptFinalState")->text().contains("未签核"));
    CHECK(!child<QPlainTextEdit>(*panel,"scriptPlanOutput")->isVisible());
    CHECK(window.grab().save("F11-ui-actual-complete.png"));
    click(child<QPushButton>(*panel,"scriptVerify"));wait(*panel,"verified");
    CHECK(read(session+"/compare-result.json")==finalRaw&&calls()==before+"input "+literal+"\ncompare "+compareLiteral+"\n");
    // Persist the actual native receipt/approval/log as test evidence, not
    // generated substitutes. The actual session itself is disposable.
    for(const auto& name:QStringList{"input-plan.json","input-approval.json","input-result.json","capture.json","capture.json.f08.log",
        "compare-plan.json","compare-approval.json","compare-result.json","manifest.json"})
        write("F11-ui-actual-"+name,read(session+"/"+name));
    qInfo()<<"F11 actual GUI full 129-bit physical fixture: exact plan, explicit input approval, raw PENDING, independent compare approval, LIMITED match and read-only verification";
    return 0;
}
}
int main(int argc,char** argv){
    CHECK(argc==3||(argc==5&&QString::fromLocal8Bit(argv[3])=="--f11-fixture"));QTemporaryDir tmp;CHECK(tmp.isValid());
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    for(auto f:{QSettings::IniFormat,QSettings::NativeFormat}){
        QSettings::setPath(f,QSettings::UserScope,tmp.filePath("prefs/user"));
        QSettings::setPath(f,QSettings::SystemScope,tmp.filePath("prefs/system"));
    }
    QApplication app(argc,argv);
    if(argc==5)return actualFixture(QString::fromLocal8Bit(argv[4]),tmp);
    const auto cli=QString::fromLocal8Bit(argv[1]),python=QFileInfo(QString::fromLocal8Bit(argv[2])).canonicalFilePath();
    CHECK(QFileInfo(cli).isExecutable()&&QFileInfo(python).isExecutable());
    const auto rtl=tmp.filePath("alu.sv"),project=tmp.filePath("project"),other=tmp.filePath("other");
    write(rtl,"module alu(input logic clk,rst_n,in_valid,input logic [7:0] a,output logic [7:0] dout); assign dout=a; endmodule\n");
    for(const auto& p:{project,other})run(cli,{"project-ir","create",rtl,p,"--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low"});
    const auto script=tmp.filePath("controlled-failure.py"),marker=tmp.filePath("execution-marker");
    // Actual user-selected Python test fixture: only one local marker in
    // the test temp directory, then deliberate nonzero exit. It can prove
    // planning/edited/stale approval do not run a script, and one explicit
    // approval really starts the selected program exactly once.
    const auto markerLiteral=QByteArray::fromStdString(J(marker.toStdString()).dump());
    const auto original=QByteArray("from pathlib import Path\nwith Path(")+markerLiteral+").open('a') as f: f.write('executed\\n')\nraise SystemExit(7)\n";
    write(script,original);
    Window window;window.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());window.show();window.openProject(project);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==project;},10000));
    openTools(window);auto* panel=child<QWidget>(window,"validationToolsPanel");
    CHECK(panel->property("scriptState")=="idle");
    auto* approve=child<QCheckBox>(*panel,"scriptInputApprove");auto* generate=child<QPushButton>(*panel,"scriptGenerate");
    auto* capture=child<QPushButton>(*panel,"scriptCapture");auto* compare=child<QPushButton>(*panel,"scriptCompare");
    CHECK(!generate->isEnabled()&&!capture->isEnabled()&&!compare->isEnabled());
    enter(*panel,"scriptGoldenSession",tmp.filePath("session-edit"));
    enter(*panel,"scriptInputPython",python);enter(*panel,"scriptInputFile",script);
    enter(*panel,"scriptInputArgs","[\"literal ; $argv\",\"00042\"]");
    enter(*panel,"scriptInputSeed","00042");enter(*panel,"scriptInputTimeout","3");enter(*panel,"scriptInputMaxOutput","65536");
    click(child<QPushButton>(*panel,"scriptPlanInput"));
    const auto first=plan(*panel,"wait_input_approval",script,python);
    CHECK(!QFileInfo::exists(marker)&&!approve->isChecked()&&!generate->isEnabled());
    CHECK(first.at("plan").at("argv").dump().find("literal ; $argv")!=std::string::npos);
    check(approve);CHECK(approve->isChecked()&&generate->isEnabled()&&!QFileInfo::exists(marker));
    enter(*panel,"scriptInputArgs","[\"changed before approval\"]");
    CHECK(!approve->isChecked()&&!generate->isEnabled()&&!QFileInfo::exists(marker)&&panel->property("scriptPlanSha").toString().isEmpty());
    // Disk mutation after planning must invalidate approval independently
    // of editable controls. The actual native action must not start the
    // stale script, even if the checkbox had been checked.
    enter(*panel,"scriptGoldenSession",tmp.filePath("session-stale"));
    click(child<QPushButton>(*panel,"scriptPlanInput"));const auto old=plan(*panel,"wait_input_approval",script,python);
    check(approve);write(script,original+"# changed after review\n");
    click(generate);wait(*panel,"error");
    CHECK(!QFileInfo::exists(marker)&&!generate->isEnabled()&&!capture->isEnabled()&&panel->property("scriptPlanSha").toString().isEmpty());
    // New real plan and one explicitly approved external process, with a
    // deliberate exit 7. It must run once and never turn into INPUT_READY.
    write(script,original);enter(*panel,"scriptGoldenSession",tmp.filePath("session-run"));
    click(child<QPushButton>(*panel,"scriptPlanInput"));const auto next=plan(*panel,"wait_input_approval",script,python);
    CHECK(old.at("plan_sha256")!=next.at("plan_sha256")&&!QFileInfo::exists(marker));
    CHECK(window.grab().save("F11-ui-input-review.png"));
    check(approve);click(generate);wait(*panel,"error");
    CHECK(read(marker)=="executed\n"&&!approve->isChecked()&&!generate->isEnabled()&&!capture->isEnabled()&&!compare->isEnabled());
    CHECK(child<QLabel>(*panel,"scriptFinalState")->text().contains("未签核"));
    window.resize(800,560);QTest::qWait(80);if(!panel->isVisible())openTools(window);
    visible(child<QPushButton>(*panel,"scriptVerify"));CHECK(window.grab().save("F11-ui-narrow.png"));
    window.openProject(other);CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==other;},10000));openTools(window);
    CHECK(panel->property("scriptState")=="idle"&&panel->property("scriptPlanSha").toString().isEmpty());
    CHECK(child<QLineEdit>(*panel,"scriptGoldenSession")->text().isEmpty()&&!generate->isEnabled()&&!capture->isEnabled()&&!compare->isEnabled());
    qInfo()<<"F11 real Window: exact reviewed native plan/no implicit process, edit and disk SHA rejection, explicit one-shot physical Python exit failure, project clean PASS";
}

