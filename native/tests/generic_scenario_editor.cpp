#include "gui/scenario_editor.hpp"
#include <QApplication>
#include <QDialog>
#include <QDebug>
#include <QFileDialog>
#include <QFile>
#include <QTextDocument>
#include <QTextBlock>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QSpinBox>
#define CHECK(x) do{if(!(x))qFatal("S13 GUI line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray read(const QString& path){QFile f(path);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
void write(const QString& path,const QByteArray& bytes){QFile f(path);CHECK(f.open(QIODevice::WriteOnly|QIODevice::NewOnly));CHECK(f.write(bytes)==bytes.size());}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);
    CHECK(argc==2);QTemporaryDir tmp;CHECK(tmp.isValid());auto cli=app.arguments()[1];
    const auto dut=tmp.filePath("wide source.sv"),root=tmp.filePath("工程 project");
    write(dut,"module dut(input logic clk,rst_n,input logic [4:0] operation,input logic signed [64:0] x,input logic [128:0] y,output logic [128:0] result); assign result=y; endmodule\n");
    CHECK(QProcess::execute(cli,{"project-ir","create",dut,root,"--clk","clk","--rst","rst_n"})==0);
    const QByteArray data="# GUI CLI byte comparison\nreset=1\nidle=1\nactive=1 pin.operation=31 pin.x=-1 pin.y=0x100000000000000000000000000000001\nrepeat=3 pin.operation=rand pin.x=walk1 pin.y=rand\n";
    const auto input=tmp.filePath("scene.stim"),cliOut=tmp.filePath("CLI bundle"),guiOut=tmp.filePath("GUI bundle");
    write(input,data);
    CHECK(QProcess::execute(cli,{"scenario",input,"--project",root,"--seed","00042","-o",cliOut})==0);
    QWidget owner;
    bool done=false;
    QTimer::singleShot(30000,&app,[]{qFatal("S13 dialog timeout");});
    QTimer::singleShot(0,&owner,[&]{
        auto d=qobject_cast<QDialog*>(app.activeModalWidget());CHECK(d&&d->objectName()=="scenarioEditorDialog");
        qInfo()<<"S13 canonical modal opened";
        auto source=d->findChild<QPlainTextEdit*>("scenarioSource");
        auto preview=d->findChild<QPlainTextEdit*>("scenarioPreview");
        auto seed=d->findChild<QLineEdit*>("scenarioSeed");auto status=d->findChild<QLabel*>("scenarioStatus");
        auto validate=d->findChild<QPushButton*>("scenarioValidate"),exporter=d->findChild<QPushButton*>("scenarioExport");
        CHECK(source&&preview&&seed&&status&&validate&&exporter);
        auto op=d->findChild<QLineEdit*>("scenarioField_pin.operation");
        auto wideX=d->findChild<QLineEdit*>("scenarioField_pin.x");
        auto wideY=d->findChild<QLineEdit*>("scenarioField_pin.y");
        auto width=d->findChild<QSpinBox*>("scenarioWidth");
        auto apply=d->findChild<QPushButton*>("scenarioApply");
        CHECK(op&&wideX&&wideY&&width&&apply);
        CHECK(!width->isVisible()&&width->parentWidget());
        qInfo()<<"S13 actual physical fields present; legacy width hidden and owned";
        source->setPlainText(QString::fromUtf8(data));seed->setText("00042");
        QTest::mouseClick(validate,Qt::LeftButton);
        const auto reference=read(cliOut+"/scenario.memh");
        CHECK(exporter->isEnabled()&&preview->toPlainText().toLatin1()==reference);
        qInfo()<<"S13 exact compiled preview from CLI seed 00042 and 65/129-bit DUT";
        // Exercise the actual canonical dynamic 65-bit field controls, not just
        // programmatically filling the text editor and checking widget names.
        source->setTextCursor(QTextCursor(source->document()->findBlockByNumber(3)));
        CHECK(wideX->text()=="-1"&&wideY->text()=="0x100000000000000000000000000000001");
        auto setX=[&](const char* value){
            CHECK(wideX->isVisible()&&wideX->isEnabled());
            QTest::mouseClick(wideX,Qt::LeftButton);
            QTest::keyClick(wideX,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(wideX,value);
            CHECK(apply->isEnabled()&&!exporter->isEnabled());
            QTest::mouseClick(apply,Qt::LeftButton);
            CHECK(exporter->isEnabled()&&wideX->text()==QString::fromLatin1(value));
        };
        setX("-2");CHECK(source->toPlainText().contains("pin.x=-2")&&preview->toPlainText().toLatin1()!=reference);
        setX("-1");CHECK(source->toPlainText().toUtf8()==data&&preview->toPlainText().toLatin1()==reference);
        qInfo()<<"S13 mouse/keyboard dynamic field edit and restore byte equality passed";
        if(const auto shot=qEnvironmentVariable("SVUT_GENERIC_SCENARIO_SHOT");!shot.isEmpty()){
            QTest::qWait(50);CHECK(d->grab().save(shot));
        }
        source->appendPlainText("pin.result=1");QTest::mouseClick(validate,Qt::LeftButton);
        CHECK(!exporter->isEnabled()&&status->text().contains("non-input"));
        qInfo()<<"S13 output-only signal rejected";
        source->setPlainText(QString::fromUtf8(data));QTest::mouseClick(validate,Qt::LeftButton);CHECK(exporter->isEnabled());
        QTimer::singleShot(30,exporter,[&]{
            auto dialog=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());CHECK(dialog);
            qInfo()<<"S13 actual directory export chooser opened";
            dialog->setDirectory(QFileInfo(guiOut).absolutePath());
            auto name=dialog->findChild<QLineEdit*>("fileNameEdit");CHECK(name);
            name->setText(QFileInfo(guiOut).fileName());
            QMetaObject::invokeMethod(dialog,"accept",Qt::QueuedConnection);
        });
        QTest::mouseClick(exporter,Qt::LeftButton);
        for(auto name:{"scenario.stim","scenario.memh","scenario.layout.json"})CHECK(read(guiOut+"/"+name)==read(cliOut+"/"+name));
        qInfo()<<"S13 all three GUI and CLI exported files byte-identical";
        // Discard only the modified in-memory editor; all real output bytes retained.
        source->document()->setModified(false);d->reject();done=true;
    });
    svut::desktop::showScenarioEditor(&owner,root);CHECK(done);
}
