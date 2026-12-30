#include "f2_gui.hpp"
// ON02. Exercise the visible Cases route, editor, disk round trip and real CLI.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtWidgets>
#include <QtTest>

#define CHECK(x) do { if(!(x)) { qCritical()<<__LINE__<<#x; return 1; } } while(false)
namespace {
bool click(QWidget* w) {
    QApplication::processEvents();
    if(!w || !w->isVisible() || !w->isEnabled()) return false;
    const auto p=w->rect().center();
    if(!w->visibleRegion().contains(p) || QApplication::widgetAt(w->mapToGlobal(p))!=w) return false;
    QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,p);
    return true;
}
}

int main(int argc,char** argv) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QTemporaryDir tmp;
    CHECK(tmp.isValid() && argc==5);
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.filePath("prefs"));
    QApplication app(argc,argv);
    const auto args=app.arguments();
    const auto paths=QFileInfo(args[2]).absolutePath()+QDir::listSeparator()+
        QFileInfo(args[3]).absolutePath()+QDir::listSeparator()+qEnvironmentVariable("PATH");
    qputenv("PATH",QFile::encodeName(paths));
    const auto base=args[4]+"/rtl/sat_add13.sv";
    for(int fault=0;fault<=1;++fault){
        const auto dir=tmp.filePath(QString("sample %1").arg(fault));
        const auto project=dir+"/project";
        CHECK(QDir().mkpath(dir+"/rtl"));
        CHECK(QFile::copy(args[4]+"/top.f",dir+"/top.f"));
        CHECK(QFile::copy(args[4]+"/rtl/inputs.f",dir+"/rtl/inputs.f"));
        QFile rtl(base), copy(dir+"/rtl/sat_add13.sv");
        CHECK(rtl.open(QIODevice::ReadOnly) && copy.open(QIODevice::WriteOnly));
        auto bytes=rtl.readAll();
        if(fault) bytes.replace("sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum","sum");
        CHECK(copy.write(bytes)==bytes.size());
        copy.close();
        QByteArray saved;
        for(int pass=0;pass<2;++pass){
            svut::desktop::Window w;
            if(pass)f2_gui::openSaved(w,project);
            else f2_gui::create(w,dir+"/top.f",project);
            w.resize(790,560);w.move(3,3);
            CHECK(ux02_routes::nav(w,svut::desktop::Cases));
            auto* open=w.findChild<QPushButton*>("tableCheckOpen");
            CHECK(QTest::qWaitFor([&]{return open && open->isVisible() && w.currentPage()==svut::desktop::Cases;}));
            CHECK(click(open));
            QPointer<QDialog> dialog=w.findChild<QDialog*>("tableCheckDialog");
            CHECK(dialog && QTest::qWaitForWindowExposed(dialog));
            auto* grid=dialog->findChild<QTableWidget*>("tableVectors");
            auto* preview=dialog->findChild<QPushButton*>("tablePreview");
            auto* run=dialog->findChild<QPushButton*>("tableRun");
            auto* status=dialog->findChild<QLabel*>("tableStatus");
            CHECK(grid && status && run && !run->isEnabled());
            if(!pass){
                QTest::mouseClick(grid->viewport(),Qt::LeftButton,Qt::NoModifier,grid->visualItemRect(grid->item(1,0)).center());
                QApplication::clipboard()->setText("1\t1\t2\t3\n1\t4095\t1\t4095\n1\t-4096\t-1\t-4096\n1\t-3\t2\t-1");
                QTest::keyClick(grid,Qt::Key_V,Qt::ControlModifier);
                CHECK(grid->item(4,4)->text()=="-1");
                CHECK(click(preview) && run->isEnabled() && status->text().contains("4 笔有效"));
                CHECK(!QFileInfo::exists(project+"/svut.table.json"));
                CHECK(click(dialog->findChild<QPushButton*>("tableSave")));
                QFile file(project+"/svut.table.json");
                CHECK(file.open(QIODevice::ReadOnly));
                saved=file.readAll();
                CHECK(!saved.isEmpty());
            }else{
                CHECK(grid->rowCount()==5 && grid->columnCount()==5);
                const QStringList expected[]={{"1","1","2","3"},{"1","4095","1","4095"},
                    {"1","-4096","-1","-4096"},{"1","-3","2","-1"}};
                for(int i=0;i<4;++i)for(int k=0;k<4;++k)
                    CHECK(grid->item(i+1,k==3?4:k)->text()==expected[i][k]);
                CHECK(grid->item(0,4)->text()=="0x1fff");
                CHECK(dialog->findChild<QComboBox*>("tableInputValid")->currentText()=="in_valid");
                CHECK(dialog->findChild<QComboBox*>("tableOutputValid")->currentText()=="out_valid");
                CHECK(dialog->findChild<QSpinBox*>("tableDelay")->value()==2);
                QByteArray raw;
                auto* process=dialog->findChild<QProcess*>(QString{},Qt::FindDirectChildrenOnly);
                CHECK(process);
                // Observe the very same invocation, leaving its stdout intact.
                QObject::connect(process,&QProcess::readyReadStandardOutput,dialog,[&]{
                    raw=process->peek(process->bytesAvailable());
                });
                CHECK(click(preview) && run->isEnabled());
                CHECK(click(run));
                CHECK(QTest::qWaitFor([&]{return run->isEnabled();},60000));
                const auto report=QJsonDocument::fromJson(raw).object();
                const auto judge=report["judgment"].toObject(),audit=report["audit"].toObject();
                const auto fields=audit["obligations"].toArray();
                CHECK(report["table"].toObject()["sha256"].toString()==QCryptographicHash::hash(saved,QCryptographicHash::Sha256).toHex());
                CHECK(report["actual_level"]=="L1" && judge["formal_pass"]==false && judge["qualification"]=="LIMITED");
                CHECK(judge["smoke_pass"]==!fault && (process->exitCode()==0)==!fault);
                CHECK(fields.size()==1 && fields[0].toObject()["field"]=="result");
                const auto f=fields[0].toObject();
                CHECK(f["required"]==4 && f["checked"]==4 && f["missed"]==0 && f["unknown"]==0);
                CHECK(f["diff"]==(fault?2:0) && f["mask"]=="1fff");
                const auto log=report["log"].toString().toUtf8();
                CHECK(!log.isEmpty() && QCryptographicHash::hash(log,QCryptographicHash::Sha256).toHex()==report["log_sha256"].toString());
                if(fault){
                    const auto first=audit["first_issue"].toObject();
                    CHECK(first["txn"]=="2" && first["cycle"]=="3" && first["kind"]=="DIFF");
                    CHECK(first["field"]=="result" && first["expected"]=="0fff" && first["actual"]=="1000");
                    CHECK(judge["status"]=="FAIL" && log.contains("TXN=2 CYCLE=3 FIELD=result EXP=0fff ACT=1000"));
                }else CHECK(judge["status"]=="SMOKE_PASS" && audit["first_issue"].isNull());
                qInfo().noquote()<<status->text()<<judge["qualification"].toString()<<"formal_pass=false";
                const auto output=qEnvironmentVariable("SVUT_ON02_SCREENSHOTS");
                if(!output.isEmpty()){
                    const auto prefix=QDir(output).filePath(fault?"on02-fault":"on02-normal");
                    CHECK(QDir().mkpath(output));
                    for(const auto& pair:QList<QPair<QString,QByteArray>>{{".json",raw},{".log",log},{"-table.json",saved}}){
                        QFile file(prefix+pair.first);
                        CHECK(file.open(QIODevice::WriteOnly) && file.write(pair.second)==pair.second.size());
                    }
                    QApplication::processEvents();
                    CHECK(dialog->grab().save(QDir(output).filePath(fault?"on02-fault.png":"on02-normal.png")));
                }
                CHECK(status->text().contains("应检 4，已检 4"));
                if(fault) {
                    CHECK(status->text().contains("事务 2 · 拍 3 · result · DIFF"));
                    CHECK(status->text().contains("期望 4095，实测 -4096"));
                }else CHECK(status->text().contains("表格冒烟通过"));
                // Editing a previously good expectation must invalidate its result.
                QTest::mouseClick(grid->viewport(),Qt::LeftButton,Qt::NoModifier,grid->visualItemRect(grid->item(2,4)).center());
                QApplication::clipboard()->setText("4096");
                QTest::keyClick(grid,Qt::Key_V,Qt::ControlModifier);
                CHECK(!run->isEnabled() && !status->text().contains("通过"));
                CHECK(click(preview) && !run->isEnabled() && status->text().contains("第 2 行"));
                grid->setFocus();
                QApplication::clipboard()->setText("4095");
                QTest::keyClick(grid,Qt::Key_V,Qt::ControlModifier);
                CHECK(click(dialog->findChild<QPushButton*>("tableSave")) && run->isEnabled());
            }
            QTest::keyClick(dialog,Qt::Key_Escape);
            CHECK(QTest::qWaitFor([&]{return dialog.isNull();}));
        }
    }
    return 0;
}
