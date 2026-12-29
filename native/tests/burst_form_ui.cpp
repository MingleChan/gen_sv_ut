#include "gui/auxiliary_form.hpp"
#include <QtTest>
#include <QtWidgets>
#define CHECK(c) do{if(!(c)){qCritical()<<__LINE__<<#c;return 1;}}while(false)
using svut::desktop::AuxiliaryForm;
int main(int argc,char**argv){QApplication app(argc,argv);QTemporaryDir temp;CHECK(temp.isValid());
 AuxiliaryForm form;form.resize(680,480);form.show();QTest::qWait(40);
 auto* toggle=form.findChild<QToolButton*>("auxiliaryToggle");auto* path=form.findChild<QLineEdit*>("auxiliaryBurstPath");
 auto* preview=form.findChild<QPlainTextEdit*>("auxiliaryPreview");CHECK(toggle&&path&&preview&&!path->isVisible());
 QTest::mouseClick(toggle,Qt::LeftButton);QTest::qWait(40);CHECK(path->isVisible()&&path->isEnabled());
 const auto p=temp.filePath("burst.json");QByteArray bytes=R"({"schema":"svut.axi_write_burst.v1","kind":"axi4_write_incr","roles":{},"max_beats":256,"wait_w_ready":16,"wait_w_offer":24,"plan_seed":"00042","bursts":[{"id_bits":"01","address_hex":"00000ffc","beats":1,"data_bits":["00000000000000000000000000000000"],"strobe_bits":["1111"],"aw_gap":0,"w_gap":0,"b_stall":5}]})";
 auto save=[&](QByteArray data){QFile f(p);return f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(data)==data.size();};CHECK(save(bytes));
 auto global=path->mapToGlobal(path->rect().center());CHECK(path->visibleRegion().contains(path->rect().center())&&QApplication::widgetAt(global)==path);
 QTest::mouseClick(path,Qt::LeftButton);QTest::keyClicks(path,p);QTest::qWait(40);
 CHECK(path->text()==p&&preview->toPlainText().contains("00042")&&preview->toPlainText().contains("4 KiB"));
 CHECK(form.problem(true,true,false).isEmpty()&&form.burstBytes()==bytes);
 CHECK(!form.problem(true,false,false).isEmpty()&&!form.problem(true,true,true).isEmpty());
 if(auto shot=qEnvironmentVariable("SVUT_S12_GUI_SHOT");!shot.isEmpty())CHECK(form.grab().save(shot));
 CHECK(save(bytes+"\n"));CHECK(form.problem(true,true,false).contains("已变化"));
 form.canonical(false);CHECK(path->text().isEmpty()&&!path->isVisible());
 qInfo()<<"S12 actual inline burst selection, preview and stale bytes refusal PASS";return 0;}
