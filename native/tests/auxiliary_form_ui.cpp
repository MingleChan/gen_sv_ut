#include "gui/auxiliary_form.hpp"
#include <QtWidgets>
#include <QTest>
#include <QTemporaryDir>
#define CHECK(c) do{if(!(c)){qCritical()<<__LINE__<<#c;return 1;}}while(false)
int main(int argc,char** argv){
 QApplication app(argc,argv);QTemporaryDir tmp;CHECK(tmp.isValid());
 const auto path=tmp.filePath("csr.json");
 auto write=[&](const QByteArray& b){QFile f(path);return f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(b)==b.size();};
 const QByteArray config=R"({"schema":"svut.csr.v1","protocol":"apb4","registers":[{"name":"CTRL"}],"phases":[{}],"models":[{}]})";
 CHECK(write(config));
 svut::desktop::AuxiliaryForm form;form.resize(850,360);form.show();QTest::qWait(50);
 auto* toggle=form.findChild<QToolButton*>("auxiliaryToggle");
 auto* csr=form.findChild<QLineEdit*>("auxiliaryCsrPath");
 auto* preview=form.findChild<QPlainTextEdit*>("auxiliaryPreview");
 auto* reload=form.findChild<QPushButton*>("auxiliaryReview");
 CHECK(toggle&&csr&&preview&&reload&&!csr->isVisible());
 QTest::mouseClick(toggle,Qt::LeftButton);QTest::qWait(30);CHECK(csr->isVisible());
 QTest::mouseClick(csr,Qt::LeftButton);QTest::keyClicks(csr,path);
 CHECK(preview->toPlainText().contains("apb4")&&preview->toPlainText().contains("CTRL"));
 CHECK(!form.problem(false).isEmpty());CHECK(form.problem(true).isEmpty());
 CHECK(form.csrBytes()==config);
 CHECK(write(config+"\n"));CHECK(!form.problem(true).isEmpty());CHECK(form.csrBytes()==config);
 QTest::mouseClick(reload,Qt::LeftButton);CHECK(form.problem(true).isEmpty());CHECK(form.csrBytes()==config+"\n");
 const QByteArray behavior=R"({"schema":"svut.csr.v1","protocol":"apb4","registers":[{"name":"CTRL"}],"phases":[{}],"models":[{}],"behavior_template":{"schema":"svut.csr.behavior.v1","registers":["CTRL"],"illegal":[{"op":"read","address":"0x20","response":"0x1"},{"op":"write","address":"0x24","response":"0x1","data":"0x0","strobe":"0xf"}],"data":[{"req_data":"0x7"}]}})";
 // Actual selected path is unchanged; updates cannot enter canonical
 // generation until the user explicitly reloads and reviews fresh bytes.
 CHECK(write(behavior)&&!form.problem(true).isEmpty()&&form.csrBytes()==config+"\n");
 CHECK(reload->isVisible()&&reload->visibleRegion().contains(reload->rect().center())&&
       QApplication::widgetAt(reload->mapToGlobal(reload->rect().center()))==reload);
 QTest::mouseClick(reload,Qt::LeftButton);
 CHECK(form.problem(true).isEmpty()&&form.csrBytes()==behavior);
 const auto shown=preview->toPlainText();
 CHECK(shown.contains("S11 寄存器行为模板（待统一 IR 校验）")&&shown.contains("CTRL")&&shown.contains("读清零")&&
       shown.contains("追加复位阶段")&&shown.contains("read 0x20 → 0x1")&&shown.contains("write 0x24 → 0x1")&&shown.contains("不执行"));
 if(const auto shot=qEnvironmentVariable("SVUT_S11_FORM_SHOT");!shot.isEmpty())CHECK(form.grab().save(shot));
 auto invalid=behavior;invalid.replace("svut.csr.behavior.v1","svut.csr.behavior.v999");
 CHECK(write(invalid)&&!form.problem(true).isEmpty());
 QTest::mouseClick(reload,Qt::LeftButton);CHECK(!form.problem(true).isEmpty()&&form.csrBytes().isEmpty());
 form.canonical(false);CHECK(!toggle->isEnabled());
 return 0;
}
