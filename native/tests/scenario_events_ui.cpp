#include "gui/scenario_editor.hpp"
#include <QtWidgets>
#include <QTest>
#define CHECK(x) do{if(!(x))qFatal("S05 GUI line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray read(const QString& path){QFile f(path);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
void write(const QString& path,const QByteArray& bytes){QFile f(path);CHECK(f.open(QIODevice::WriteOnly|QIODevice::NewOnly));CHECK(f.write(bytes)==bytes.size());}
}
int main(int argc,char** argv){
 QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);
 CHECK(argc==2);QTemporaryDir tmp;CHECK(tmp.isValid());const auto cli=app.arguments()[1];
 const auto dut=tmp.filePath("dut.sv"),ep=tmp.filePath("protocol.json"),root=tmp.filePath("project");
 write(dut,"module elastic(input logic clk,rst_n,req_valid,rsp_ready,input logic [7:0] req_data,output logic req_ready,rsp_valid,output logic [7:0] rsp_data); assign req_ready=rsp_ready;assign rsp_valid=req_valid;assign rsp_data=req_data;endmodule\n");
 write(ep,R"({"mode":"ordered_untagged","request_valid":"req_valid","request_ready":"req_ready","response_valid":"rsp_valid","response_ready":"rsp_ready","request_payload":["req_data"],"response_payload":["rsp_data"],"capacity":4,"wait_ready":8,"wait_available":8,"wait_consume":8})");
 CHECK(QProcess::execute(cli,{"project-ir","create",dut,root,"--clk","clk","--rst","rst_n","--elastic",ep})==0);
 const QByteArray data="# actual dynamic source\n\nevents=1 budget=120\nset pin.rsp_ready=1\ncover drive=1\ncover accept=1\ncover complete=1\nsend timeout=8 pin.req_data=rand\nawait complete=1 timeout=8\ndelay ticks=2\n";
 const auto input=tmp.filePath("dynamic.stim"),cliOut=tmp.filePath("CLI bundle"),guiOut=tmp.filePath("GUI bundle");
 write(input,data);CHECK(QProcess::execute(cli,{"scenario",input,"--project",root,"--seed","00042","-o",cliOut})==0);
 QWidget owner;bool done=false;QTimer::singleShot(30000,&app,[]{qFatal("S05 GUI timeout");});
 QTimer::singleShot(0,&owner,[&]{
  auto* d=qobject_cast<QDialog*>(app.activeModalWidget());CHECK(d&&d->objectName()=="scenarioEditorDialog");
  auto* source=d->findChild<QPlainTextEdit*>("scenarioSource");auto* preview=d->findChild<QPlainTextEdit*>("scenarioPreview");
  auto* field=d->findChild<QLineEdit*>("scenarioField_pin.req_data");auto* seed=d->findChild<QLineEdit*>("scenarioSeed");
  auto* status=d->findChild<QLabel*>("scenarioStatus");auto* validate=d->findChild<QPushButton*>("scenarioValidate");
  auto* exporter=d->findChild<QPushButton*>("scenarioExport");
  CHECK(source&&preview&&field&&seed&&status&&validate&&exporter);
  source->setFocus();QTest::keyClick(source,Qt::Key_A,Qt::ControlModifier);
  app.clipboard()->setText(QString::fromUtf8(data));QTest::keyClick(source,Qt::Key_V,Qt::ControlModifier);
  seed->setFocus();QTest::keyClick(seed,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(seed,"00042");
  QTest::mouseClick(validate,Qt::LeftButton);
  CHECK(exporter->isEnabled()&&status->text().contains("动态握手计划")&&status->text().contains("120")&&status->text().contains("不是绝对时序"));
  CHECK(preview->toPlainText().toLatin1()==read(cliOut+"/scenario.memh"));
  source->setTextCursor(QTextCursor(source->document()->findBlockByNumber(1)));
  CHECK(!field->isEnabled());CHECK(d->grab().save("S05-ui-dynamic.png"));
  source->setFocus();QTest::keyClick(source,Qt::Key_End,Qt::ControlModifier);
  QTest::keyClicks(source,"set pin.rsp_ready=0");QTest::keyClick(source,Qt::Key_Return);
  QTest::mouseClick(validate,Qt::LeftButton);
  CHECK(!exporter->isEnabled()&&status->text().contains("column"));
  QTest::keyClick(source,Qt::Key_A,Qt::ControlModifier);app.clipboard()->setText(QString::fromUtf8(data));QTest::keyClick(source,Qt::Key_V,Qt::ControlModifier);
  QTest::mouseClick(validate,Qt::LeftButton);CHECK(exporter->isEnabled());
  QTimer::singleShot(30,exporter,[&]{
   auto* picker=qobject_cast<QFileDialog*>(app.activeModalWidget());CHECK(picker);
   picker->setDirectory(QFileInfo(guiOut).absolutePath());auto* name=picker->findChild<QLineEdit*>("fileNameEdit");CHECK(name);
   name->setText(QFileInfo(guiOut).fileName());QMetaObject::invokeMethod(picker,"accept",Qt::QueuedConnection);
  });
  QTest::mouseClick(exporter,Qt::LeftButton);
  for(auto name:{"scenario.stim","scenario.memh","scenario.layout.json","scenario.program.memh"})CHECK(read(guiOut+"/"+name)==read(cliOut+"/"+name));
  CHECK(status->text().contains("动态事件源"));
  qInfo()<<"S05 GUI exact four-file CLI parity, actual dynamic text editing, withheld invalid/stale output and static field guard PASS";
  source->document()->setModified(false);d->reject();done=true;
 });
 svut::desktop::showScenarioEditor(&owner,root);CHECK(done);
}
