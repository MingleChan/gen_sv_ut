#include "on01_review_path.hpp"
#include "gui/window.hpp"
#include <QtTest>
#include <QtWidgets>
#include <QScopedValueRollback>
#include <QJsonDocument>
#define CHECK(c) do{if(!(c)){qCritical()<<__LINE__<<#c;return 1;}}while(false)
namespace {
bool write(QString p,QByteArray bytes){QFile f(p);return f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size();}
QByteArray read(QString p){QFile f(p);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};}
bool reveal(QWidget* modal,QWidget* w){
 QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);QTest::qWait(30);
 // Reveal inner elastic-fields viewport first, then the wizard viewport.
 for(auto* parent=w->parentWidget();parent;parent=parent->parentWidget())if(auto* scroll=qobject_cast<QScrollArea*>(parent)){
  scroll->ensureWidgetVisible(w);QTest::qWait(35);auto* vp=scroll->viewport();
  auto pt=vp->mapFromGlobal(w->mapToGlobal(w->rect().center()));
  if(!vp->rect().contains(pt)){auto* v=scroll->verticalScrollBar();auto* h=scroll->horizontalScrollBar();
   if(pt.y()<0||pt.y()>=vp->height())v->setValue(v->value()+pt.y()-vp->height()/2);
   if(pt.x()<0||pt.x()>=vp->width())h->setValue(h->value()+pt.x()-vp->width()/2);
   QTest::qWait(35);}
 }
 auto pt=w->rect().center();auto* hit=QApplication::widgetAt(w->mapToGlobal(pt));
 const bool ok=w->isVisible()&&w->isEnabled()&&w->visibleRegion().contains(pt)&&hit&&(hit==w||w->isAncestorOf(hit));
 if(!ok){qWarning()<<"actual S12 wizard hit"<<w->objectName()<<w->mapToGlobal(pt)<<w->visibleRegion()<<hit;
  for(auto* p=w->parentWidget();p;p=p->parentWidget())if(auto* scroll=qobject_cast<QScrollArea*>(p))qWarning()<<"viewport"<<scroll->viewport()->mapToGlobal(QPoint{})<<scroll->viewport()->size()<<scroll->verticalScrollBar()->value()<<scroll->verticalScrollBar()->maximum();
  if(auto shot=qEnvironmentVariable("SVUT_S12_STUDIO_SHOT");!shot.isEmpty())modal->grab().save(shot+".failure.png");}
 return ok;
}
}
int main(int argc,char**argv){QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QTemporaryDir temp;CHECK(temp.isValid());
 qputenv("XDG_CONFIG_HOME",temp.filePath("config").toUtf8());QApplication app(argc,argv);
 const auto src=temp.filePath("axi.sv"),plan=temp.filePath("burst.json"),root=temp.filePath("created");
 CHECK(write(src,R"(module axi(input logic clk,rst_n,awvalid,output logic awready,input logic[1:0] awid,input logic[31:0] awaddr,input logic[7:0] awlen,input logic[2:0] awsize,input logic[1:0] awburst,input logic wvalid,output logic wready,input logic[31:0] wdata,input logic[3:0] wstrb,input logic wlast,output logic bvalid,input logic bready,output logic[1:0] bid,bresp); assign awready=1'b1;assign wready=1'b1;assign bvalid=1'b0;assign bid=0;assign bresp=0; endmodule)"));
 CHECK(write(plan,R"({"schema":"svut.axi_write_burst.v1","kind":"axi4_write_incr","roles":{"aw_address":"awaddr","aw_length":"awlen","aw_size":"awsize","aw_burst":"awburst","w_valid":"wvalid","w_ready":"wready","w_data":"wdata","w_strb":"wstrb","w_last":"wlast","b_resp":"bresp"},"max_beats":256,"wait_w_ready":16,"wait_w_offer":24,"plan_seed":"00042","bursts":[{"id_bits":"01","address_hex":"00000ffc","beats":1,"data_bits":["00000001001000110100010101100111"],"strobe_bits":["0101"],"aw_gap":0,"w_gap":0,"b_stall":5}]})"));
 svut::desktop::Window window;window.resize(800,670);window.show();auto* action=window.findChild<QAction*>("newProjectAction");CHECK(action&&action->isEnabled());
 int step=0;bool driving=false;QString failure;QTimer timer;
 QObject::connect(&timer,&QTimer::timeout,&window,[&]{if(driving)return;QScopedValueRollback<bool> guard(driving,true);auto* modal=app.activeModalWidget();if(!modal)return;
  auto abort=[&](QString why){failure=why;modal->close();};
  if(step==0){auto* picker=qobject_cast<QFileDialog*>(modal);if(!picker)return;auto* edit=picker->findChild<QLineEdit*>("fileNameEdit");if(!edit){abort("file picker absent");return;}step=1;if(!ux03_routes::chooseImportFile(picker,src)){abort("actual file picker path");return;}return;}
  if(step==1&&modal->objectName()=="newProjectSetup"){
   if(!ux03_routes::openAdvanced(modal)){abort("advanced burst settings inaccessible");return;}
   auto input=[&](const char* id,const QString& value){auto* w=modal->findChild<QLineEdit*>(id);if(!w||!reveal(modal,w)){failure=QString("not reachable ")+id;return false;}QTest::mouseClick(w,Qt::LeftButton);QTest::keyClick(w,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(w,value);return w->text()==value;};
   auto* mode=modal->findChild<QComboBox*>("newProjectProtocolMode");auto* toggle=modal->findChild<QToolButton*>("auxiliaryToggle");auto* preview=modal->findChild<QPlainTextEdit*>("auxiliaryPreview");auto* buttons=modal->findChild<QDialogButtonBox*>();
   if(!mode||!toggle||!preview||!buttons||!reveal(modal,mode)){abort("missing actual configuration controls");return;}
   mode->setFocus(Qt::TabFocusReason);QTest::keyClick(mode,Qt::Key_Home);for(int i=0;i<3;i++)QTest::keyClick(mode,Qt::Key_Down);if(mode->currentData().toString()!=QString("id_ordered")){abort("actual ID mode selection");return;}
   if(!input("newProjectClock","clk")||!input("newProjectReset","rst_n")||!input("p08_request_valid","awvalid")||!input("p08_request_ready","awready")||!input("p08_response_valid","bvalid")||!input("p08_response_ready","bready")||!input("p08_request_payload","awaddr,awlen,awsize,awburst")||!input("p08_response_payload","bresp")||!input("p06_request_id","awid")||!input("p06_response_id","bid")||!input("newProjectPath",root)){abort(failure.isEmpty()?"actual typed pins":failure);return;}
   if(!reveal(modal,toggle)){abort("burst expansion unavailable");return;}QTest::mouseClick(toggle,Qt::LeftButton);QTest::qWait(35);
   if(!input("auxiliaryBurstPath",plan)||!preview->toPlainText().contains("00042")){abort(failure.isEmpty()?"burst plan not reviewed":failure);return;}
   if(auto shot=qEnvironmentVariable("SVUT_S12_STUDIO_SHOT");!shot.isEmpty()){reveal(modal,preview);modal->grab().save(shot);}
   auto* ok=buttons->button(QDialogButtonBox::Ok);if(!ok||!on01_routes::inspect(modal,true)||!reveal(modal,ok)){abort("create unavailable");return;}step=2;QTest::mouseClick(ok,Qt::LeftButton);
  }else if(auto* warning=qobject_cast<QMessageBox*>(modal)){failure=warning->text();warning->reject();}
 });
 QTimer::singleShot(60000,&timer,[&]{if(timer.isActive()){failure="creation watchdog";if(auto* modal=app.activeModalWidget())modal->close();}});timer.start(50);CHECK(ux03_routes::openImport(window));timer.stop();if(!failure.isEmpty())qWarning()<<failure;
 CHECK(failure.isEmpty()&&step==2);CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==root;},15000));
 const auto doc=QJsonDocument::fromJson(read(root+"/svut.project.json")).object();const auto ext=doc["extensions"].toObject()["axi_write_burst"].toObject();
 CHECK(ext["schema"]=="svut.axi_write_burst.v1"&&ext["plan_seed"]=="00042"&&ext["bursts"].toArray().size()==1&&doc["obligations"].toArray().size()==1);
 CHECK(read(root+"/tb/env/dut_driver.sv").contains("run_burst_plan"));qInfo()<<"S12 actual mounted project creation, reviewed plan, canonical sole BRESP obligation PASS";return 0;}
