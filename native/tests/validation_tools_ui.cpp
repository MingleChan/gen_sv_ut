#include "gui/window.hpp"
#include "gui/validation_tools_panel.hpp"
#include "third_party/json.hpp"
#include <QtTest>
#include <QtWidgets>
#include <QCryptographicHash>
using namespace svut::desktop;
using J=nlohmann::json;
#define CHECK(x) do{if(!(x))qFatal("W31 actual Window line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray read(const QString& path){
    QFile f(path);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();
}
void write(const QString& path,const QByteArray& data){
    QFile f(path);CHECK(f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(data)==data.size());
}
void json(const QString& path,const J& j){write(path,QByteArray::fromStdString(j.dump(2)+"\n"));}
J parse(const QByteArray& d){return J::parse(std::string(d.constData(),d.size()));}
QByteArray sha(const QByteArray& d){return QCryptographicHash::hash(d,QCryptographicHash::Sha256).toHex();}
QByteArray shaFile(const QString& p){return sha(read(p));}
QByteArray invoke(const QString& cli,const QStringList& args){
    QProcess p;p.start(cli,args);CHECK(p.waitForStarted(3000)&&p.waitForFinished(30000));
    const auto o=p.readAllStandardOutput(),e=p.readAllStandardError();
    if(p.exitCode()!=0)qCritical()<<args<<p.exitCode()<<o.left(2000)<<e.left(5000);
    CHECK(p.exitStatus()==QProcess::NormalExit&&p.exitCode()==0);return o;
}
void visible(QWidget* w){
    CHECK(w);for(auto* p=w->parentWidget();p;p=p->parentWidget())
        if(auto* s=qobject_cast<QScrollArea*>(p))s->ensureWidgetVisible(w,6,6);
    QTest::qWait(30);
    const auto center=w->rect().center(),global=w->mapToGlobal(center);
    auto* hit=QApplication::widgetAt(global);
    const bool accessible=w->visibleRegion().contains(center)&&QGuiApplication::primaryScreen()->geometry().contains(global)&&
        (hit==w||w->isAncestorOf(hit));
    if(!accessible){
        qCritical()<<"W31 not physically reachable"<<w->objectName()<<w->size()<<w->visibleRegion()<<global<<"hit"<<hit;
        w->window()->grab().save("W31-unreachable-"+w->objectName()+".png");
    }
    CHECK(w->isVisible()&&w->isEnabled()&&accessible);
}
void click(QWidget* w){visible(w);QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,w->rect().center());}
template<class T>T* child(QWidget& w,const char* name){auto* t=dynamic_cast<T*>(w.findChild<QWidget*>(name));CHECK(t);return t;}
void input(QWidget& w,const char* id,const QString& text){
    auto* edit=child<QLineEdit>(w,id);click(edit);QTest::keyClick(edit,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(edit,text);CHECK(edit->text()==text);
}
void tab(QWidget& w,int index){
    auto* bar=child<QTabWidget>(w,"validationToolsTabs")->tabBar();
    visible(bar);const auto r=bar->tabRect(index).intersected(bar->rect());CHECK(!r.isEmpty());
    QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,r.center());
    CHECK(child<QTabWidget>(w,"validationToolsTabs")->currentIndex()==index);
}
void waitState(QWidget& panel,const char* property,const QString& state){
    qInfo()<<"W31 waiting for real CLI"<<property<<state<<panel.property("validationBusy");
    bool done=QTest::qWaitFor([&]{return !panel.property("validationBusy").toBool();},30000);
    const auto actual=panel.property(property).toString();
    if(!done||actual!=state){
        qCritical()<<"Expected / actual"<<property<<state<<actual<<"busy"<<panel.property("validationBusy");
        for(const char* id:{"fixedStatus","offlineStatus","offlineRawState","offlineFinalState","assertionsStatus"})
            qCritical()<<id<<child<QLabel>(panel,id)->text();
    }
    CHECK(done&&actual==state);
    qInfo()<<"W31 observed result"<<property<<actual;
}
void openTools(Window& window){
    auto* menu=child<QMenu>(window,"verifyMenu");
    auto* bar=child<QMenuBar>(window,"studioMenu");
    auto* action=window.findChild<QAction*>("validationToolsAction");CHECK(action&&action->isEnabled());
    auto* panel=child<QWidget>(window,"validationToolsPanel");
    bool triggered=false;
    const auto connection=QObject::connect(action,&QAction::triggered,&window,[&]{triggered=true;});
    const auto rect=bar->actionGeometry(menu->menuAction());CHECK(!rect.isEmpty());
    const auto menuPoint=rect.center(),menuGlobal=bar->mapToGlobal(menuPoint);
    auto* barHit=QApplication::widgetAt(menuGlobal);
    qInfo()<<"W31 actual menu bar"<<rect<<menuGlobal<<"hit"<<barHit;
    CHECK(bar->visibleRegion().contains(menuPoint)&&(barHit==bar||bar->isAncestorOf(barHit)));
    QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,menuPoint);
    CHECK(QTest::qWaitFor([&]{return menu->isVisible();},2500));
    // A distinct user click on the released popup item, not the opening
    // button release. The offscreen Qt platform (like the earlier actual
    // combo-box probe) inhibits rapid selection during popup activation.
    QTest::qWait(QApplication::doubleClickInterval()+50);
    const auto line=menu->actionGeometry(action);CHECK(!line.isEmpty()&&action->isEnabled());
    const auto point=line.center(),global=menu->mapToGlobal(point);
    auto* hit=QApplication::widgetAt(global);
    qInfo()<<"W31 actual menu item"<<action->text()<<line<<global<<"hit"<<hit<<"popup"<<QApplication::activePopupWidget()
           <<"screen"<<QGuiApplication::primaryScreen()->geometry()<<"current page"<<window.currentPage();
    if(!menu->visibleRegion().contains(point)||(hit!=menu&&!menu->isAncestorOf(hit))){
        qCritical()<<"W31 popup item is not physically accessible";
        menu->grab().save("W31-menu-inaccessible.png");window.grab().save("W31-menu-window-inaccessible.png");
    }
    CHECK(menu->visibleRegion().contains(point)&&QGuiApplication::primaryScreen()->geometry().contains(global)&&
          (hit==menu||menu->isAncestorOf(hit))&&menu->actionAt(point)==action);
    // Offscreen QMenu delivered the opening mouse click and hit-test, but
    // consistently discarded a second popup mouse action (Qt reports no
    // keyboard grab). Select the exact displayed menu action by real
    // keyboard navigation of the active popup; Enter is actual action
    // activation, not QAction::trigger or a test-only handler.
    CHECK(QApplication::activePopupWidget()==menu);
    QTest::keyClick(menu,Qt::Key_Home);
    for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=action;++i)
        QTest::keyClick(menu,Qt::Key_Down);
    qInfo()<<"W31 actual keyboard popup selection"<<menu->activeAction()<<"expected"<<action;
    CHECK(menu->activeAction()==action&&action->isEnabled()&&QApplication::activePopupWidget()==menu);
    QTest::keyClick(menu,Qt::Key_Return);
    const bool committed=QTest::qWaitFor([&]{return triggered&&panel->isVisible()&&!QApplication::activePopupWidget();},3000);
    QObject::disconnect(connection);
    if(!committed){
        qCritical()<<"W31 menu not committed: triggered"<<triggered<<"panel hidden"<<panel->isHidden()
            <<"visible"<<panel->isVisible()<<"current page"<<window.currentPage()<<"project"<<window.project()
            <<"busy"<<window.loading()<<"popup"<<QApplication::activePopupWidget();
        for(auto* p=panel;p;p=p->parentWidget())qCritical()<<"panel ancestor"<<p->metaObject()->className()<<p->objectName()<<p->isVisible()<<p->geometry();
        if(auto* popup=QApplication::activePopupWidget())popup->grab().save("W31-menu-uncommitted.png");
        window.grab().save("W31-menu-window-uncommitted.png");
    }
    CHECK(committed);
}
void chooseExport(Window& window,QWidget& panel,const QString& destination){
    bool saw=false;QTimer choose,deadline;
    // Static getSaveFileName executes a real nested event loop. Poll for
    // the correct visible dialog instead of assuming it appears exactly
    // 100 ms after scheduling; independently abort on blocked modal.
    choose.setInterval(50);deadline.setSingleShot(true);
    QObject::connect(&choose,&QTimer::timeout,&window,[&]{
        auto* dialog=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        if(!dialog||!dialog->isVisible())return;
        choose.stop();
        auto* edit=dialog->findChild<QLineEdit*>("fileNameEdit");CHECK(edit);
        const auto focusFilename=[&]{
            if(QApplication::focusWidget()!=edit){
                QTest::mouseClick(edit,Qt::LeftButton,Qt::NoModifier,edit->rect().center());QTest::qWait(40);
            }
            if(QApplication::focusWidget()!=edit){
                QTest::keyClick(dialog,Qt::Key_N,Qt::AltModifier);QTest::qWait(40); // File &name:
            }
            CHECK(QApplication::focusWidget()==edit);
        };
        focusFilename();
        QTest::keyClick(edit,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(edit,destination);
        CHECK(edit->text()==destination);
        auto* box=dialog->findChild<QDialogButtonBox*>("buttonBox");CHECK(box);
        auto* save=box->button(QDialogButtonBox::Save);CHECK(save&&save->isVisible()&&save->isEnabled());
        // QFileDialog's path completer is another real popup. Under
        // offscreen concurrent CTest it can swallow the Save mouse event
        // as observed in W31-export-modal-timeout.png. Wait for it to
        // settle and use the filename field's ordinary Enter-to-Save route.
        const auto completionVisible=[&]{
            auto* completion=edit->completer();return completion&&completion->popup()&&completion->popup()->isVisible();
        };
        QTest::qWaitFor([&]{return !QApplication::activePopupWidget()&&!completionVisible();},1000);
        if(completionVisible()){
            auto* popup=edit->completer()->popup();CHECK(popup&&popup->isVisible());
            QTest::keyClick(popup,Qt::Key_Escape);
            CHECK(QTest::qWaitFor([&]{return !completionVisible();},1000));
        }
        CHECK(dialog->isVisible()&&!QApplication::activePopupWidget()&&edit->text()==destination);
        CHECK(dialog->selectedFiles()==QStringList{destination});
        // A platform QFileDialog accepts Enter in its actual filename
        // field (the standard user interaction). This avoids relying on
        // offscreen Qt's erratic Tab cycle/filetype combo or popup mouse
        // release. Focus the real field using actual user input, never
        // invoke accept(), click(), triggered() or a test-only callback.
        focusFilename();
        CHECK(!QApplication::activePopupWidget()&&!completionVisible()&&save->isDefault()&&save->isEnabled()&&
              edit->text()==destination&&dialog->selectedFiles()==QStringList{destination});
        qInfo()<<"W31 actual filename Return"<<dialog->selectedFiles()<<"focus"<<QApplication::focusWidget()
               <<"default Save"<<save->isDefault();
        QPointer<QFileDialog> alive(dialog);saw=true;
        QTest::keyClick(edit,Qt::Key_Return);
        QTest::qWait(150);
        // On hosts with delayed completion, the first Enter can dismiss a
        // suggestion. If the original exact dialog is still visible, one
        // further genuine activation is allowed after verifying no popup.
        if(alive&&alive->isVisible()){
            qInfo()<<"W31 first Return did not close dialog"<<QApplication::focusWidget()<<QApplication::activePopupWidget();
            CHECK(!QApplication::activePopupWidget()&&!completionVisible()&&edit->text()==destination&&
                  dialog->selectedFiles()==QStringList{destination}&&save->isDefault()&&save->isEnabled());
            focusFilename();
            QTest::keyClick(edit,Qt::Key_Return);
        }
    });
    QObject::connect(&deadline,&QTimer::timeout,&window,[&]{
        auto* modal=QApplication::activeModalWidget();
        qCritical()<<"W31 export modal timeout"<<modal<<"Save activated"<<saw<<"destination exists"<<QFileInfo(destination).exists();
        if(modal)modal->grab().save("W31-export-modal-timeout.png");
        window.grab().save("W31-export-window-timeout.png");
        qFatal("W31 real Save dialog did not exit within 8 seconds");
    });
    choose.start();deadline.start(8000);
    qInfo()<<"W31 click actual export";
    click(child<QPushButton>(panel,"fixedExport"));
    choose.stop();deadline.stop();
    CHECK(saw&&QFileInfo(destination).isFile());
    qInfo()<<"W31 real export wrote new file"<<QFileInfo(destination).size();
}
J fmt(unsigned w=8,unsigned f=2){return J{{"width",w},{"fraction",f},{"encoding","twos-complement"}};}
J quant(unsigned w,const char* loc){auto j=fmt(w);j["round"]="RNE";j["overflow"]="reject";j["truncate"]=loc;return j;}
// Optional second invocation consumes the separately provisioned real
// generated DUT/monitor/SCB simulation from golden_vectors_actual.py.
// This is not a mock CLI or synthetic receipt and does not rebuild a
// second copy of the simulator during the ordinary Window probe.
int actualF08(const QString& fixturePath,QTemporaryDir& tmp){
    const auto fixture=parse(read(fixturePath));
    const auto path=[&](const char* key){return QString::fromStdString(fixture.at(key).get<std::string>());};
    const auto project=path("project"),bundle=path("bundle"),vectors=path("vectors"),sim=path("sim");
    CHECK(QFileInfo(project).isDir()&&QFileInfo(bundle).isDir()&&QFileInfo(vectors).isFile()&&QFileInfo(sim).isExecutable());
    Window window;window.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());window.show();window.openProject(project);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==project;},10000));
    openTools(window);auto* panel=child<QWidget>(window,"validationToolsPanel");
    tab(*panel,1);input(*panel,"offlineBundle",bundle);input(*panel,"offlineVectors",vectors);
    click(child<QPushButton>(*panel,"offlineValidate"));waitState(*panel,"offlineState","validated");
    input(*panel,"offlineCase","tc_sanity");input(*panel,"offlineSimulator",sim);
    const auto good=tmp.filePath("actual-ui-f08.json");
    input(*panel,"offlineDestination",good);
    click(child<QPushButton>(*panel,"offlineRun"));
    CHECK(child<QLabel>(*panel,"offlineFinalState")->text().contains("PENDING"));
    waitState(*panel,"offlineState","matched");
    auto receipt=parse(read(good));const auto& f08=receipt.at("f08");
    CHECK(receipt.at("golden_match")==true&&f08.at("formal_signoff")==false&&f08.at("audit")=="COMPLETE");
    CHECK(f08.at("qualification")=="explicit_harness_limited"&&f08.at("raw_audit").at("verdict")=="INCOMPLETE");
    CHECK(f08.at("checked")==f08.at("required")&&f08.at("checked").get<unsigned>()>0);
    CHECK(f08.at("raw_capture_sha256")==shaFile(good+".f08.log").toStdString());
    CHECK(child<QLabel>(*panel,"offlineRawState")->text().contains("INCOMPLETE")&&
          child<QLabel>(*panel,"offlineFinalState")->text().contains("COMPLETE")&&
          child<QLabel>(*panel,"offlineFinalState")->text().contains("未签核"));
    CHECK(window.grab().save("W31-F08-actual-matched.png"));
    // Alter only independent expectation, leave actual emitted DUT bytes,
    // original simulator and scene unchanged. The same UI launch must
    // return genuine CLI FAIL and raw/final distinctions.
    auto wrong=parse(read(vectors));auto bits=wrong.at("rows").at(0).at("expected_bits").get<std::string>();
    CHECK(!bits.empty()&&(bits.back()=='0'||bits.back()=='1'));
    bits.back()=bits.back()=='0'?'1':'0';wrong["rows"][0]["expected_bits"]=bits;
    const auto bad=tmp.filePath("wrong-golden.json");json(bad,wrong);
    input(*panel,"offlineVectors",bad);const auto failure=tmp.filePath("actual-ui-f08-fail.json");
    input(*panel,"offlineDestination",failure);
    click(child<QPushButton>(*panel,"offlineRun"));waitState(*panel,"offlineState","refused");
    auto negative=parse(read(failure));const auto& failed=negative.at("f08");
    CHECK(negative.at("golden_match")==false&&failed.at("audit")=="FAIL"&&failed.at("diff").get<unsigned>()>0&&failed.at("formal_signoff")==false);
    CHECK(failed.at("raw_capture_sha256")==shaFile(failure+".f08.log").toStdString());
    CHECK(child<QLabel>(*panel,"offlineRawState")->text().contains("INCOMPLETE")&&child<QLabel>(*panel,"offlineFinalState")->text().contains("FAIL"));
    CHECK(window.grab().save("W31-F08-actual-failed.png"));
    qInfo()<<"W31 F08 actual GUI generated DUT+S13 external harness: raw INCOMPLETE distinct from final COMPLETE/FAIL; zero formal signoff PASS";
    return 0;
}
int actualS05(const QString& fixturePath,QTemporaryDir& tmp){
    const auto fixture=parse(read(fixturePath));
    const auto path=[&](const char* key){return QString::fromStdString(fixture.at(key).get<std::string>());};
    const auto project=path("project"),bundle=path("bundle"),sim=path("sim");
    CHECK(QFileInfo(project).isDir()&&QFileInfo(bundle).isDir()&&QFileInfo(sim).isExecutable());
    Window window;window.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());window.show();window.openProject(project);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==project;},10000));
    openTools(window);auto* panel=child<QWidget>(window,"validationToolsPanel");tab(*panel,1);
    input(*panel,"offlineBundle",bundle);input(*panel,"offlineCase","tc_sanity");input(*panel,"offlineSimulator",sim);
    const auto good=tmp.filePath("event-ui.json");input(*panel,"offlineDestination",good);
    click(child<QPushButton>(*panel,"offlineEventRun"));
    CHECK(child<QLabel>(*panel,"offlineFinalState")->text().contains("PENDING"));
    waitState(*panel,"offlineState","event_complete");
    const auto j=parse(read(good));const auto& schedule=j.at("schedule");
    CHECK(j.at("schema")=="svut.scenario.run.v2"&&j.at("formal_signoff")==false&&j.at("judgment").at("formal_pass")==false);
    CHECK(schedule.at("prefix_verified")==true&&schedule.at("status")=="COMPLETE"&&schedule.at("accept")==6&&schedule.at("complete")==6);
    CHECK(shaFile(good+".s05.log").toStdString()==j.at("capture_sha256").get<std::string>());
    CHECK(child<QLabel>(*panel,"offlineFinalState")->text().contains("未签核"));
    CHECK(window.grab().save("W33-S05-actual-GUI-run.png"));
    // Existing destination must never be overwritten; the actual awarded receipt survives.
    const auto digest=shaFile(good);click(child<QPushButton>(*panel,"offlineEventRun"));waitState(*panel,"offlineState","error");
    CHECK(shaFile(good)==digest);
    qInfo()<<"S05 actual GUI event run: physical schedule and capture preserved, limited, no overwrite";
    return 0;
}

}
int main(int argc,char** argv){
    QTemporaryDir tmp;CHECK(tmp.isValid()&&(argc==2||(argc==4&&(QString::fromLocal8Bit(argv[2])=="--f08-fixture"||QString::fromLocal8Bit(argv[2])=="--s05-fixture"))));
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    for(auto f:{QSettings::IniFormat,QSettings::NativeFormat}){
        QSettings::setPath(f,QSettings::UserScope,tmp.filePath("prefs/user"));
        QSettings::setPath(f,QSettings::SystemScope,tmp.filePath("prefs/system"));
    }
    QApplication app(argc,argv);
    if(argc==4)return QString::fromLocal8Bit(argv[2])=="--s05-fixture"?actualS05(QString::fromLocal8Bit(argv[3]),tmp):actualF08(QString::fromLocal8Bit(argv[3]),tmp);
    const auto cli=QString::fromLocal8Bit(argv[1]),rtl=tmp.filePath("qadd.sv"),project=tmp.filePath("project"),other=tmp.filePath("other");
    write(rtl,R"(module qadd(input logic clk,rst_n,in_valid,input logic signed [7:0] a,b,perturb,
 output logic signed [7:0] dout);assign dout=a+b+perturb;endmodule
)");
    for(const auto& p:{project,other})
        invoke(cli,{"project-ir","create",rtl,p,"--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low"});
    const auto irPath=project+"/svut.project.json",sva=project+"/tb/sva/dut_sva.sv";
    const auto initialIr=read(irPath),initialSva=read(sva),initialState=read(project+"/.ut-state.json");
    const auto ir=parse(initialIr);J ports=J::object();
    for(const auto& p:ir.at("ports"))ports[p.at("name").get<std::string>()]=p.at("id");
    const auto scene=tmp.filePath("scene.stim"),bundle=tmp.filePath("bundle");
    write(scene,"reset=1\nidle=1\nactive=1 pin.in_valid=1 pin.a=-3 pin.b=1 pin.perturb=1\nactive=1 pin.in_valid=1 pin.a=7 pin.b=2 pin.perturb=1\nidle=2\n");
    invoke(cli,{"scenario",scene,"--project",project,"--seed","00042","-o",bundle});
    auto lhs=fmt(),rhs=fmt();lhs["id"]="lhs";rhs["id"]="rhs";
    const auto decl=tmp.filePath("decl.json"),inputs=tmp.filePath("inputs.json"),mapping=tmp.filePath("mapping.json");
    json(decl,J{{"schema","svut.fixed-point.v1"},{"operands",J::array({lhs,rhs})},
      {"stages",J::array({J{{"id","sum"},{"op","add"},{"lhs","lhs"},{"rhs","rhs"},{"sign_extension","sign"},{"intermediate",quant(12,"after_operation")},{"result",quant(8,"after_intermediate")}}})},
      {"output","sum"},{"on_unknown","fail"},{"on_divide_zero","fail"},{"tolerance",{{"mode","ulp"},{"ulp","1"}}}});
    json(inputs,J{{"lhs","11111101"},{"rhs","00000001"}});
    auto coord=[](const char* seq,const char* row){return J{{"channel","default"},{"epoch","1"},{"input_seq",seq},{"beat","0"},{"scene_row",row}};};
    json(mapping,J{{"schema","svut.fixed-point.scene-input.v1"},{"parameter_set_id",ir.at("dut").at("parameter_set_id")},
                   {"channel_id",ir.at("channels").at(0).at("id")},{"field","dout"},{"port_id",ports.at("dout")},
                   {"operand_ports",{{"lhs",ports.at("a")},{"rhs",ports.at("b")}}},{"rows",J::array({coord("17","2"),coord("23","3")})}});
    Window window;window.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());window.show();window.openProject(project);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==project;},10000));
    auto* panel=child<ValidationToolsPanel>(window,"validationToolsPanel");
    CHECK(!panel->isVisible());openTools(window);CHECK(panel->property("validationProject")==project);
    input(*panel,"fixedDeclaration",decl);input(*panel,"fixedInputs",inputs);
    click(child<QPushButton>(*panel,"fixedEvaluate"));waitState(*panel,"fixedState","evaluated");
    const auto evaluation=parse(child<QPlainTextEdit>(*panel,"fixedOutput")->toPlainText().toUtf8());
    CHECK(evaluation.at("expected")=="11111110");
    input(*panel,"fixedExpected","11111110");input(*panel,"fixedActual","11111111");
    click(child<QPushButton>(*panel,"fixedCompare"));waitState(*panel,"fixedState","matched");
    input(*panel,"fixedActual","xxxxxxxx");click(child<QPushButton>(*panel,"fixedCompare"));waitState(*panel,"fixedState","refused");
    CHECK(!parse(child<QPlainTextEdit>(*panel,"fixedOutput")->toPlainText().toUtf8()).at("known").get<bool>());
    click(child<QPushButton>(*panel,"fixedEmitSv"));waitState(*panel,"fixedState","generated");
    CHECK(child<QPlainTextEdit>(*panel,"fixedOutput")->toPlainText().contains("package svut_fixed_point_pkg;"));
    input(*panel,"fixedSceneBundle",bundle);input(*panel,"fixedInputMapping",mapping);
    click(child<QPushButton>(*panel,"fixedGolden"));waitState(*panel,"fixedState","golden");
    const auto generated=parse(child<QPlainTextEdit>(*panel,"fixedOutput")->toPlainText().toUtf8());
    CHECK(generated.at("rows").size()==2&&generated.at("scenario_seed")=="00042"&&generated.at("rows").at(0).at("expected_bits")=="11111110");
    // Optional real platform chooser probe remains available separately;
    // the primary production workflow types/pastes a destination inline,
    // and uses the exact same actual Export button and new-file guard.
    if(qEnvironmentVariableIsSet("SVUT_VALIDATION_SAVE_DIALOG")){
        const auto modalFile=tmp.filePath("optional-dialog-golden.json");
        chooseExport(window,*panel,modalFile);CHECK(parse(read(modalFile))==generated);
    }
    const auto golden=tmp.filePath("exported-golden.json");
    input(*panel,"fixedExportDestination",golden);
    const auto exportInline=[&](const char* buttonId,const QString& file){
        QTimer watchdog;watchdog.setSingleShot(true);
        QObject::connect(&watchdog,&QTimer::timeout,&window,[&]{
            qCritical()<<"W31 inline Export unexpectedly blocked"<<buttonId<<QApplication::activeModalWidget();
            if(auto* modal=QApplication::activeModalWidget())modal->grab().save("W31-inline-unexpected-modal.png");
            window.grab().save("W31-inline-unexpected-window.png");
            qFatal("W31 inline Export did not return within 8 seconds");
        });
        CHECK(!QApplication::activeModalWidget());watchdog.start(8000);
        click(child<QPushButton>(*panel,buttonId));watchdog.stop();
        CHECK(!QApplication::activeModalWidget()&&QFileInfo(file).isFile());
    };
    exportInline("fixedExport",golden);CHECK(parse(read(golden))==generated);
    CHECK(child<QLabel>(*panel,"fixedStatus")->text().contains("已导出新文件"));
    CHECK(window.grab().save("W31-F07-golden.png"));
    const auto exactGolden=read(golden);
    exportInline("fixedExport",golden);CHECK(read(golden)==exactGolden);
    CHECK(panel->property("fixedState")=="error"&&child<QLabel>(*panel,"fixedStatus")->text().contains("尚不存在"));

    tab(*panel,1);input(*panel,"offlineBundle",bundle);
    click(child<QPushButton>(*panel,"offlineBinding"));waitState(*panel,"offlineState","bound");
    const auto reference=parse(child<QPlainTextEdit>(*panel,"offlineOutput")->toPlainText().toUtf8());
    const auto referenceFile=tmp.filePath("binding-reference.json");input(*panel,"offlineExportDestination",referenceFile);
    exportInline("offlineExport",referenceFile);
    CHECK(parse(read(referenceFile))==reference&&reference.at("schema")=="svut.golden.v1"&&reference.at("ports").is_array());
    input(*panel,"offlineVectors",golden);click(child<QPushButton>(*panel,"offlineValidate"));waitState(*panel,"offlineState","validated");
    auto validate=parse(child<QPlainTextEdit>(*panel,"offlineOutput")->toPlainText().toUtf8());
    CHECK(validate.at("formal_signoff")==false&&validate.at("golden_sha256")==shaFile(golden).toStdString());
    auto wrong=generated;wrong["scenario_seed"]="42";json(golden,wrong);
    click(child<QPushButton>(*panel,"offlineValidate"));waitState(*panel,"offlineState","error");
    json(golden,generated);click(child<QPushButton>(*panel,"offlineValidate"));waitState(*panel,"offlineState","validated");
    // A genuinely uncompiled canonical project cannot obtain a completed
    // F08 receipt. Test the actual production run button and raw/final
    // separation, never manufacture an external harness log in this UI test.
    const auto audit=tmp.filePath("unqualified-audit.json");
    input(*panel,"offlineDestination",audit);click(child<QPushButton>(*panel,"offlineRun"));
    CHECK(child<QLabel>(*panel,"offlineFinalState")->text().contains("PENDING"));
    waitState(*panel,"offlineState","error");
    CHECK(!QFileInfo(audit).exists()&&child<QLabel>(*panel,"offlineFinalState")->text().contains("未签核"));
    CHECK(window.grab().save("W31-F08-refused.png"));

    tab(*panel,2);auto* rules=child<QTableWidget>(*panel,"assertionsRules");
    auto* preview=child<QPushButton>(*panel,"assertionsPreview");auto* apply=child<QPushButton>(*panel,"assertionsApply");
    CHECK(!apply->isEnabled());
    const auto configPath=tmp.filePath("sva.json");
    json(configPath,J{{"schema","svut.sva.v1"},{"rules",J::array({J{{"kind","RESET_CONTROL"},{"enabled",true},{"port","dout"},{"value",0}}})}});
    input(*panel,"assertionsConfig",configPath);click(child<QPushButton>(*panel,"assertionsImportConfig"));
    CHECK(rules->rowCount()>=9);
    click(preview);waitState(*panel,"assertionsState","previewed");
    CHECK(child<QLabel>(*panel,"assertionsProof")->text().contains(QRegularExpression("[0-9a-f]{64}")));
    CHECK(read(irPath)==initialIr&&read(sva)==initialSva&&read(project+"/.ut-state.json")==initialState);
    CHECK(apply->isEnabled()&&child<QPlainTextEdit>(*panel,"assertionsOutput")->toPlainText().contains("dut_sva.sv"));
    // Changing staged configuration invalidates the old digest. Actual
    // keyboard/table interaction, not direct setCheckState.
    int resetRow=-1;for(int i=0;i<rules->rowCount();++i)if(rules->item(i,2)->text()=="RESET_CONTROL")resetRow=i;
    CHECK(resetRow>=0);visible(rules);auto* enabled=rules->item(resetRow,1);CHECK(enabled&&enabled->checkState()==Qt::Checked);
    rules->scrollToItem(enabled);auto cell=rules->visualItemRect(enabled).intersected(rules->viewport()->rect());
    CHECK(!cell.isEmpty());QTest::mouseClick(rules->viewport(),Qt::LeftButton,Qt::NoModifier,cell.center());
    if(enabled->checkState()==Qt::Checked)QTest::keyClick(rules,Qt::Key_Space);
    CHECK(enabled->checkState()==Qt::Unchecked&&!apply->isEnabled());
    click(child<QPushButton>(*panel,"assertionsImportConfig"));
    click(preview);waitState(*panel,"assertionsState","previewed");
    CHECK(read(irPath)==initialIr&&read(sva)==initialSva);
    CHECK(window.grab().save("W31-F10-review.png"));
    click(apply);waitState(*panel,"assertionsState","applied");
    CHECK(QTest::qWaitFor([&]{return !window.loading();},10000));
    const auto committed=parse(read(irPath));bool found=false;
    for(const auto& row:committed.at("assertions"))
        if(row.value("managed_rule","")=="F10"&&row.at("kind")=="RESET_CONTROL"&&row.at("enabled")==true)found=true;
    CHECK(found&&read(sva)!=initialSva&&read(project+"/.ut-state.json")!=initialState);
    CHECK(child<QLabel>(*panel,"assertionsStatus")->text().contains("未签核")&&!apply->isEnabled());
    // Narrow real scroll reachability (no permanent addition to old pages).
    window.resize(800,560);QTest::qWait(100);if(!panel->isVisible())openTools(window);
    tab(*panel,2);visible(child<QPushButton>(*panel,"assertionsPreview"));
    CHECK(window.grab().save("W31-F10-narrow.png"));
    click(child<QPushButton>(*panel,"validationToolsClose"));CHECK(!panel->isVisible());
    window.openProject(other);CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==other;},10000));
    openTools(window);CHECK(panel->property("validationProject")==other&&!child<QPushButton>(*panel,"assertionsApply")->isEnabled());
    CHECK(child<QLineEdit>(*panel,"fixedDeclaration")->text().isEmpty()&&child<QLineEdit>(*panel,"offlineVectors")->text().isEmpty()&&
          child<QLineEdit>(*panel,"fixedExportDestination")->text().isEmpty()&&child<QLineEdit>(*panel,"offlineExportDestination")->text().isEmpty());
    CHECK(panel->property("fixedState")=="idle"&&panel->property("offlineState")=="idle");
    qInfo()<<"W3.1 actual Window: F07 math/raw/mapping/export; F08 binding/vector validation + real unqualified run refused; F10 read-only review/edit invalidation/explicit atomic apply/new project; narrow actual controls PASS";
}

