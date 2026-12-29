#include "gui/scenario_editor.hpp"
#include <QtWidgets>
#include <QTest>
#include <QDir>
#define CHECK(x) do {if(!(x))qFatal("S14 GUI line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray read(const QString& p){QFile f(p);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
void write(const QString& p,const QByteArray& data){QFile f(p);CHECK(f.open(QIODevice::WriteOnly|QIODevice::NewOnly));CHECK(f.write(data)==data.size());}
}
int main(int argc,char** argv){
 QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);
 const auto cli=app.arguments()[1];
 // The actual replay fixture below uses the same live waveform UI on a
 // genuine generated project, rather than inventing a post-edit stimulus.
 if(argc==6&&app.arguments()[2]=="--replay"){
   const auto root=app.arguments()[3],input=app.arguments()[4],output=app.arguments()[5];
   QWidget owner;bool done=false;QTimer::singleShot(60000,&app,[]{qFatal("S14 replay GUI timeout");});
   QTimer::singleShot(0,&owner,[&]{
     auto d=qobject_cast<QDialog*>(app.activeModalWidget());CHECK(d);
     auto source=d->findChild<QPlainTextEdit*>("scenarioSource");auto seed=d->findChild<QLineEdit*>("scenarioSeed");
     auto tabs=d->findChild<QTabWidget*>("scenarioEditorTabs");auto validate=d->findChild<QPushButton*>("scenarioValidate");
     auto exporter=d->findChild<QPushButton*>("scenarioExport");auto wave=d->findChild<QAbstractScrollArea*>("scenarioWaveCanvas");
     CHECK(source&&seed&&tabs&&validate&&exporter&&wave);
     source->setPlainText(QString::fromUtf8(read(input)));seed->setText("00042");
     QTest::mouseClick(validate,Qt::LeftButton);CHECK(exporter->isEnabled());
     QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,{},tabs->tabBar()->tabRect(2).center());
     auto segment=d->findChild<QComboBox*>("scenarioWaveSegment");auto track=d->findChild<QComboBox*>("scenarioWaveTrack");
     CHECK(segment&&track);
     int selected=-1;for(int i=0;i<segment->count();++i)if(segment->itemText(i).contains("delay · 5")){CHECK(selected<0);selected=i;}
     CHECK(selected>=0);segment->setFocus();QTest::keyClick(segment,Qt::Key_Home);
     for(int i=0;i<selected;++i)QTest::keyClick(segment,Qt::Key_Down);
     const auto ready=track->findText("rsp_ready",Qt::MatchExactly);CHECK(ready>=0);
     track->setFocus();QTest::keyClick(track,Qt::Key_Home);for(int i=0;i<ready;++i)QTest::keyClick(track,Qt::Key_Down);
     QTest::qWait(80);CHECK(wave->property("wavePaintedSlots").toInt()==5);
     if(auto shot=qEnvironmentVariable("SVUT_S14_REPLAY_BEFORE");!shot.isEmpty())CHECK(d->grab().save(shot));
     auto area=wave->viewport();const int x=wave->property("waveHeaderWidth").toInt(),w=wave->property("waveSlotWidth").toInt();
     const int y=wave->property("waveHeaderHeight").toInt()+wave->property("waveRowHeight").toInt()*3/4;
     QPoint a(x+w/2,y),b(x+2*w+w/2,y);CHECK(area->rect().contains(a)&&area->rect().contains(b));
     CHECK(QApplication::widgetAt(area->mapToGlobal(a))==area);
     QTest::mousePress(area,Qt::LeftButton,{},a);QTest::mouseMove(area,b,15);QTest::mouseRelease(area,Qt::LeftButton,{},b);
     QTest::qWait(80);
     CHECK(source->toPlainText().contains("set pin.rsp_ready=0\ndelay ticks=3\nset pin.rsp_ready=1")&&exporter->isEnabled());
     // Show the newly authored low-ready delay as a genuine three-slot wave.
     int low=-1;for(int i=0;i<segment->count();++i)if(segment->itemText(i).contains("delay · 3")){CHECK(low<0);low=i;}
     CHECK(low>=0);segment->setFocus();QTest::keyClick(segment,Qt::Key_Home);for(int i=0;i<low;++i)QTest::keyClick(segment,Qt::Key_Down);
     QTest::qWait(80);CHECK(wave->property("wavePaintedSlots").toInt()==3);
     if(auto shot=qEnvironmentVariable("SVUT_S14_REPLAY_AFTER");!shot.isEmpty())CHECK(d->grab().save(shot));
     QTimer::singleShot(40,exporter,[&]{auto p=qobject_cast<QFileDialog*>(app.activeModalWidget());CHECK(p);p->setDirectory(QFileInfo(output).absolutePath());auto n=p->findChild<QLineEdit*>("fileNameEdit");CHECK(n);n->setText(QFileInfo(output).fileName());QMetaObject::invokeMethod(p,"accept",Qt::QueuedConnection);});
     QTest::mouseClick(exporter,Qt::LeftButton);
     CHECK(read(output+"/scenario.stim")==source->toPlainText().toUtf8());
     source->document()->setModified(false);d->reject();done=true;
   });
   svut::desktop::showScenarioEditor(&owner,root);CHECK(done);return 0;
 }
 CHECK(argc==2);QTemporaryDir tmp;CHECK(tmp.isValid());
 const auto dut=tmp.filePath("dut.sv"),root=tmp.filePath("project"),ep=tmp.filePath("elastic.json");
 write(dut,"module wave_dut(input logic clk,rst_n,req_valid,rsp_ready,input logic [128:0] req_data,input logic flag,output logic req_ready,rsp_valid,output logic [128:0] rsp_data);assign req_ready=rsp_ready;assign rsp_valid=req_valid;assign rsp_data=req_data;endmodule\n");
 write(ep,R"({"mode":"ordered_untagged","request_valid":"req_valid","request_ready":"req_ready","response_valid":"rsp_valid","response_ready":"rsp_ready","request_payload":["req_data"],"response_payload":["rsp_data"],"capacity":4,"wait_ready":8,"wait_available":8,"wait_consume":8})");
 CHECK(QProcess::execute(cli,{"project-ir","create",dut,root,"--clk","clk","--rst","rst_n","--elastic",ep})==0);
 QByteArray initial="# preserved author comment\n";
 for(int i=0;i<25;++i) initial+="active=1 pin.req_data=0x100000000000000000000000000000001 pin.rsp_ready=1 pin.flag=0\n";
 QWidget owner;bool done=false;
 QTimer::singleShot(60000,&app,[]{qFatal("S14 GUI timeout");});
 QTimer::singleShot(0,&owner,[&]{
   auto d=qobject_cast<QDialog*>(app.activeModalWidget());CHECK(d&&d->objectName()=="scenarioEditorDialog");
   auto source=d->findChild<QPlainTextEdit*>("scenarioSource");auto seed=d->findChild<QLineEdit*>("scenarioSeed");
   auto tabs=d->findChild<QTabWidget*>("scenarioEditorTabs");auto status=d->findChild<QLabel*>("scenarioStatus");
   auto validate=d->findChild<QPushButton*>("scenarioValidate");auto exporter=d->findChild<QPushButton*>("scenarioExport");
   auto undo=d->findChild<QPushButton*>("scenarioUndo");auto redo=d->findChild<QPushButton*>("scenarioRedo");
   CHECK(source&&seed&&tabs&&status&&validate&&exporter&&undo&&redo);
   source->setPlainText(QString::fromUtf8(initial));seed->setText("00042");QTest::mouseClick(validate,Qt::LeftButton);
   CHECK(exporter->isEnabled());
   // Tests-first baseline intentionally fails at genuine missing third view.
   auto wave=d->findChild<QAbstractScrollArea*>("scenarioWaveCanvas");
   CHECK(wave&&tabs->count()==3);
   QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,Qt::NoModifier,tabs->tabBar()->tabRect(2).center());
   QTest::qWait(80);CHECK(wave->isVisible());
   auto area=wave->viewport();
   auto selectTrack=[&](const QString& name){
      auto track=d->findChild<QComboBox*>("scenarioWaveTrack");CHECK(track);
      auto idx=track->findText(name,Qt::MatchExactly);CHECK(idx>=0);
      track->setFocus();QTest::keyClick(track,Qt::Key_Home);
      for(int i=0;i<idx;++i)QTest::keyClick(track,Qt::Key_Down);
      CHECK(track->currentIndex()==idx);QTest::qWait(30);
   };
   auto drag=[&](int first,int last,bool high){
      const int origin=wave->property("waveFirstSlot").toInt(), width=wave->property("waveSlotWidth").toInt();
      const int header=wave->property("waveHeaderWidth").toInt(), top=wave->property("waveHeaderHeight").toInt();
      const int row=wave->property("waveRowHeight").toInt();
      CHECK(width>0&&row>0);
      QPoint a(header+(first-origin)*width+width/2,top+(high?row/4:row*3/4)), b(header+(last-origin)*width+width/2,a.y());
      CHECK(area->rect().contains(a)&&area->rect().contains(b));
      CHECK(QApplication::widgetAt(area->mapToGlobal(a))==area);
      QTest::mousePress(area,Qt::LeftButton,Qt::NoModifier,a);
      QTest::mouseMove(area,b,15);
      QTest::mouseRelease(area,Qt::LeftButton,Qt::NoModifier,b);
      QTest::qWait(40);
   };
   auto shot=[&](const QString& name){
      auto folder=qEnvironmentVariable("SVUT_S14_SHOTS");if(!folder.isEmpty()){CHECK(QDir().mkpath(folder));QTest::qWait(30);CHECK(d->grab().save(QDir(folder).filePath(name+".png")));}
   };
   auto title=d->findChild<QLabel*>("scenarioPackedTitle");CHECK(title&&title->text().contains("向量槽 HEX"));
   selectTrack("flag");shot("static-before");drag(1,20,true);shot("static-after");
   const auto edited=source->toPlainText().toUtf8();
   CHECK(edited!=initial&&edited.count("pin.flag=1")==20&&edited.contains("# preserved author comment")&&exporter->isEnabled());
   QTest::mouseClick(undo,Qt::LeftButton);QTest::mouseClick(validate,Qt::LeftButton);
   CHECK(source->toPlainText().toUtf8()==initial&&!undo->isEnabled());
   QTest::mouseClick(redo,Qt::LeftButton);QTest::mouseClick(validate,Qt::LeftButton);
   CHECK(source->toPlainText().toUtf8()==edited);
   auto assertParity=[&](const QString& stem,bool dynamic){
      const auto input=tmp.filePath(stem+".stim"),ref=tmp.filePath(stem+"-cli"),out=tmp.filePath(stem+"-gui");
      write(input,source->toPlainText().toUtf8());
      CHECK(QProcess::execute(cli,{"scenario",input,"--project",root,"--seed","00042","-o",ref})==0);
      QTimer::singleShot(40,exporter,[&]{auto p=qobject_cast<QFileDialog*>(app.activeModalWidget());CHECK(p);p->setDirectory(tmp.path());auto n=p->findChild<QLineEdit*>("fileNameEdit");CHECK(n);n->setText(QFileInfo(out).fileName());QMetaObject::invokeMethod(p,"accept",Qt::QueuedConnection);});
      QTest::mouseClick(exporter,Qt::LeftButton);
      for(const auto n:{"scenario.stim","scenario.memh","scenario.layout.json"}) CHECK(read(out+"/"+n)==read(ref+"/"+n));
      if(dynamic)CHECK(read(out+"/scenario.program.memh")==read(ref+"/scenario.program.memh"));
   };
   // Actual text/table/wave projection transition; exact 129-bit bus remains
   // unchanged and table reads the same 20 new flag values.
   QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,{},tabs->tabBar()->tabRect(1).center());QTest::qWait(40);
   auto grid=d->findChild<QTableView*>("scenarioBulkGrid");CHECK(grid&&grid->isVisible());
   int flag=-1,bus=-1;for(int c=0;c<grid->model()->columnCount();++c){
      auto h=grid->model()->headerData(c,Qt::Horizontal).toString();if(h=="pin.flag")flag=c;if(h=="pin.req_data")bus=c;
   }
   CHECK(flag>=0&&bus>=0);
   int ones=0,wide=0;for(int r=0;r<grid->model()->rowCount();++r){
      auto bit=grid->model()->data(grid->model()->index(r,flag),Qt::DisplayRole).toString();
      if(bit=="1")++ones;
      if(grid->model()->data(grid->model()->index(r,bus),Qt::DisplayRole).toString()=="0x100000000000000000000000000000001")++wide;
   }
   CHECK(ones==20&&wide==25);
   QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,{},tabs->tabBar()->tabRect(0).center());CHECK(source->isVisible()&&source->toPlainText().toUtf8()==edited);
   QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,{},tabs->tabBar()->tabRect(2).center());QTest::qWait(40);
   assertParity("drag",false);
   // DUT output and managed clock never become authored levels.
   selectTrack("req_ready");drag(1,3,true);CHECK(source->toPlainText().toUtf8()==edited);
   selectTrack("clk");drag(1,3,true);CHECK(source->toPlainText().toUtf8()==edited);
   // An actual wait row owns stable request payload/valid. Do not edit it.
   source->setPlainText("wait=3 pin.req_valid=1 pin.req_data=0x12 pin.rsp_ready=1\n");
   QTest::mouseClick(validate,Qt::LeftButton);CHECK(exporter->isEnabled());
   const auto wait=source->toPlainText();
   selectTrack("req_valid");drag(0,0,false);CHECK(source->toPlainText()==wait);
   // Repeat/random materialization is explicit and must be accepted.
   source->setPlainText("repeat=25 pin.req_data=rand pin.flag=0\n");QTest::mouseClick(validate,Qt::LeftButton);
   selectTrack("flag");drag(1,5,true);
   auto materialize=d->findChild<QPushButton*>("scenarioWaveMaterialize");
   auto cancel=d->findChild<QPushButton*>("scenarioWaveCancel");
   CHECK(materialize&&cancel&&materialize->isVisible()&&cancel->isVisible());
   CHECK(source->toPlainText()=="repeat=25 pin.req_data=rand pin.flag=0\n"&&!exporter->isEnabled());
   shot("random-confirmation");
   QTest::mouseClick(cancel,Qt::LeftButton);CHECK(exporter->isEnabled()&&source->toPlainText().contains("rand"));
   drag(1,5,true);QTest::mouseClick(materialize,Qt::LeftButton);
   CHECK(!source->toPlainText().contains("=rand")&&exporter->isEnabled());
   assertParity("materialized",false);
   // 65,536 slots are real scrollable pixels/tiles, not a capped preview.
   source->setPlainText("repeat=65536 pin.flag=0\n");QTest::mouseClick(validate,Qt::LeftButton);
   selectTrack("flag");auto bar=wave->horizontalScrollBar();CHECK(bar->maximum()>65000);
   bar->setFocus();QTest::keyClick(bar,Qt::Key_End);QTest::qWait(80);
   CHECK(wave->property("waveFirstSlot").toInt()>65000&&wave->property("wavePaintedSlots").toInt()<=256);
   CHECK(wave->property("waveLastPaintedSlot").toInt()==65535);shot("65536-end");
   // Invalid draft invalidates both current canvas and the export button.
   source->appendPlainText("pin.rsp_data=1");QTest::qWait(350);CHECK(!exporter->isEnabled()&&wave->property("wavePaintedSlots").toInt()==0);
   source->setPlainText("events=1 budget=80\nset pin.rsp_ready=1\ndelay ticks=5\nsend timeout=8 pin.req_data=0x100000000000000000000000000000001\nawait complete=1 timeout=8\n");
   QTest::mouseClick(validate,Qt::LeftButton);CHECK(exporter->isEnabled());
   CHECK(title->text().contains("负载/掩码")&&title->text().contains("非物理时序"));
   auto segment=d->findChild<QComboBox*>("scenarioWaveSegment");CHECK(segment&&segment->isVisible());
   CHECK(segment->count()>=4);
   int delay=-1;for(int i=0;i<segment->count();++i)if(segment->itemText(i).contains("delay")){delay=i;break;}
   CHECK(delay>=0);segment->setFocus();QTest::keyClick(segment,Qt::Key_Home);for(int i=0;i<delay;++i)QTest::keyClick(segment,Qt::Key_Down);
   QTest::qWait(40);selectTrack("rsp_ready");drag(1,3,false);
   CHECK(source->toPlainText().contains("set pin.rsp_ready=0")&&source->toPlainText().contains("delay ticks=3")&&exporter->isEnabled());
   assertParity("dynamic",true);
   if(auto path=qEnvironmentVariable("SVUT_S14_SHOT");!path.isEmpty()) CHECK(d->grab().save(path));
   source->document()->setModified(false);d->reject();done=true;
 });
 svut::desktop::showScenarioEditor(&owner,root);CHECK(done);
}
