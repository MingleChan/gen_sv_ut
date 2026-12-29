#include "on01_review_path.hpp"
#include "gui/window.hpp"
#include "gui/run_history.hpp"
#include <QtWidgets>
#include <QTest>
#include <QScopedValueRollback>
#include <QJsonDocument>
#define CHECK(c) do{if(!(c)){qCritical()<<__LINE__<<#c;return 1;}}while(false)
int main(int argc,char** argv){
 QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
 QTemporaryDir settings;CHECK(settings.isValid());
#ifdef Q_OS_UNIX
 qputenv("XDG_DATA_HOME",QFile::encodeName(settings.filePath("data")));
 qputenv("XDG_CONFIG_HOME",QFile::encodeName(settings.filePath("config")));
#endif
 QApplication app(argc,argv);CHECK(argc==6);
 const QString src=QString::fromLocal8Bit(argv[1]),csr=QString::fromLocal8Bit(argv[2]),
   rsp=QString::fromLocal8Bit(argv[3]),root=QString::fromLocal8Bit(argv[4]),screens=QString::fromLocal8Bit(argv[5]);
 svut::desktop::Window window;window.resize(1360,850);window.show();QTest::qWait(100);
 auto* action=window.findChild<QAction*>("newProjectAction");CHECK(action&&action->isEnabled());
 QDir().mkpath(screens);int step=0;bool driving=false;QString failure;
 QTimer timer;
 QObject::connect(&timer,&QTimer::timeout,&window,[&]{
  if(driving)return;
  QScopedValueRollback<bool> guard(driving,true);auto* modal=app.activeModalWidget();if(!modal)return;
  auto abort=[&](QString reason){failure=std::move(reason);modal->close();};
  if(step==0){
   auto* picker=qobject_cast<QFileDialog*>(modal);if(!picker)return;
   auto* file=picker->findChild<QLineEdit*>("fileNameEdit");if(!file){abort("missing RTL picker");return;}
   ++step;if(!ux03_routes::chooseImportFile(picker,src)){abort("actual DUT file path");return;}return;
  }
  if(step==1&&modal->objectName()=="newProjectSetup"){
   if(!ux03_routes::openAdvanced(modal)){abort("advanced adapter settings inaccessible");return;}
   auto* mode=modal->findChild<QComboBox*>("newProjectProtocolMode");
   auto* toggle=modal->findChild<QToolButton*>("auxiliaryToggle");
   auto* p=modal->findChild<QLineEdit*>("newProjectPath");
   auto* c=modal->findChild<QLineEdit*>("auxiliaryCsrPath");
   auto* r=modal->findChild<QLineEdit*>("auxiliaryRespondersPath");
   auto* preview=modal->findChild<QPlainTextEdit*>("auxiliaryPreview");
   auto* status=modal->findChild<QLabel*>("newProjectStatus");
   auto* buttons=modal->findChild<QDialogButtonBox*>();
   if(!mode||!toggle||!p||!c||!r||!preview||!status||!buttons||c->isVisible()){abort("missing or expanded default adapter form");return;}
   if(!ux03_routes::enterText(p,root)){abort("project destination not physically reachable");return;}
   mode->setFocus(Qt::TabFocusReason);QTest::keyClick(mode,Qt::Key_Home);QTest::keyClick(mode,Qt::Key_Down);
   if(mode->currentData().toString()!="ordered_untagged"){abort("cannot select data handshake");return;}
   const QMap<QString,QString> pins={{"request_valid","req_valid"},{"request_ready","req_ready"},{"response_valid","rsp_valid"},{"response_ready","rsp_ready"},{"request_payload","req_data"},{"response_payload","rsp_data"}};
   for(auto it=pins.begin();it!=pins.end();++it){
       auto* edit=modal->findChild<QLineEdit*>("p08_"+it.key());if(!edit){abort("missing physical binding");return;}
       if(auto* scroll=modal->findChild<QScrollArea*>())scroll->ensureWidgetVisible(edit);
       edit->setText(it.value());
   }
   modal->adjustSize();QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
   if(auto* scroll=modal->findChild<QScrollArea*>("newProjectSetupScroll"))scroll->ensureWidgetVisible(toggle);
   QTest::mouseClick(toggle,Qt::LeftButton);QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
   modal->adjustSize();
   if(!c->isVisible()||!r->isVisible()){abort("adapter paths not visible");return;}
   if(auto* scroll=modal->findChild<QScrollArea*>("newProjectSetupScroll"))scroll->ensureWidgetVisible(c);
   QTest::mouseClick(c,Qt::LeftButton);QTest::keyClicks(c,csr);
   if(auto* scroll=modal->findChild<QScrollArea*>("newProjectSetupScroll"))scroll->ensureWidgetVisible(r);
   QTest::mouseClick(r,Qt::LeftButton);QTest::keyClicks(r,rsp);
   if(!preview->toPlainText().contains("apb4")||!preview->toPlainText().contains("sink")){abort("missing reviewed declarations");return;}
   if(auto* scroll=modal->findChild<QScrollArea*>("newProjectSetupScroll"))scroll->ensureWidgetVisible(preview);
   if(modal->height()>window.screen()->availableGeometry().height()){abort("creation form overflows screen");return;}
   if(!modal->grab().save(screens+"/W32-auxiliary-creation.png")){abort("cannot capture creation screenshot");return;}
   auto* ok=buttons->button(QDialogButtonBox::Ok);if(!ok||!ok->isVisible()){abort("create button not visible");return;}
   ++step;if(!on01_routes::inspect(modal,true)||!ux02_routes::mouse(ok)){abort("actual create button not reachable");return;}
  }else if(auto* warning=qobject_cast<QMessageBox*>(modal)){failure=warning->text();warning->reject();}
 });
 QTimer::singleShot(22000,&timer,[&]{if(timer.isActive()){failure="creation watchdog";if(auto* modal=app.activeModalWidget())modal->close();}});
 timer.start(50);CHECK(ux03_routes::openImport(window));timer.stop();QTest::qWait(300);
 if(!failure.isEmpty())qWarning()<<failure;
 CHECK(failure.isEmpty()&&step==2);
 QFile ir(root+"/svut.project.json");CHECK(ir.open(QIODevice::ReadOnly));
 auto doc=QJsonDocument::fromJson(ir.readAll()).object();
 CHECK(doc["extensions"].toObject().contains("control_plane")&&doc["extensions"].toObject().contains("p10_responders"));
 CHECK(QFileInfo(root+"/tb/env/dut_csr_agent.sv").isFile()&&QFileInfo(root+"/tb/peripheral/svut_responders.sv").isFile());
 // Preserve the original visible configuration confirmation under the
 // new state-guided single-primary task. Counts come from the freshly
 // generated canonical IR, not a hard-coded UI declaration or simulation.
 const auto extensions=doc["extensions"].toObject();
 const auto phases=extensions["control_plane"].toObject()["phases"].toArray().size();
 const auto responders=extensions["p10_responders"].toObject()["responders"].toArray().size();
 CHECK(phases>0&&responders>0);
 auto* overview=window.findChild<QWidget*>("overviewPane");
 auto* risk=window.findChild<QLabel*>("overviewRisk");
 auto* primary=window.findChild<QPushButton*>("overviewPrimary");
 auto* execution=window.findChild<QLabel*>("trustExecution");
 CHECK(overview&&risk&&primary&&execution);
 const bool ready=QTest::qWaitFor([&]{
   return overview->isVisible()&&risk->isVisible()&&!risk->visibleRegion().isEmpty()&&
      risk->text().contains("声明式验证已配置")&&
      risk->text().contains(QString("%1 个 CSR 阶段").arg(phases))&&
      risk->text().contains(QString("%1 个外设响应器").arg(responders))&&
      risk->text().contains("尚未运行")&&risk->text().contains("执行范围与独立证据待核验")&&
      primary->isVisible()&&primary->isEnabled()&&!primary->visibleRegion().isEmpty();
 },10000);
 if(!ready){
  qWarning().noquote()<<"actual adapter overview risk:"<<risk->text();
  window.grab().save(screens+"/W32-auxiliary-overview-red.png");
 }
 CHECK(ready);
 CHECK(execution->isVisible()&&execution->text().contains("未采集")&&
       svut::desktop::readRunHistory(root).entries.isEmpty());
 int taskActions=0;
 for(auto* b:overview->findChildren<QAbstractButton*>())if(b->isVisible())++taskActions;
 CHECK(taskActions==1&&primary->text().contains("运行所选用例"));
 qInfo().noquote()<<"W32 actual declaration counts (not execution):"<<phases<<responders<<risk->text();
 CHECK(window.grab().save(screens+"/W32-auxiliary-overview.png"));
 return 0;
}
