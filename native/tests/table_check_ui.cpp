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
    QTemporaryDir tmp;
    CHECK(tmp.isValid() && argc==5);
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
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
        QProcess create;
        create.start(args[1],{"project-ir","create",dir+"/top.f",project,"-m","sat_add13",
                              "--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low"});
        CHECK(create.waitForFinished() && create.exitCode()==0);
        svut::desktop::Window w;
        w.resize(790,560);
        w.move(3,3);
        w.show();
        CHECK(QTest::qWaitForWindowExposed(&w));
        w.openProject(project);
        CHECK(QTest::qWaitFor([&]{return !w.loading() && w.project()==project;},10000));
        auto* nav=w.findChild<QListWidget*>("navigation");
        CHECK(nav);
        if(!nav->isVisible()) CHECK(click(w.findChild<QPushButton*>("navFold")));
        QListWidgetItem* item=nullptr;
        for(int i=0;i<nav->count();++i)
            if(nav->item(i)->data(Qt::UserRole).toInt()==svut::desktop::Cases) item=nav->item(i);
        CHECK(item);
        nav->scrollToItem(item);
        QTest::mouseClick(nav->viewport(),Qt::LeftButton,Qt::NoModifier,nav->visualItemRect(item).center());
        auto* open=w.findChild<QPushButton*>("tableCheckOpen");
        CHECK(QTest::qWaitFor([&]{return open && open->isVisible() && w.currentPage()==svut::desktop::Cases;}));
        for(int pass=0;pass<2;++pass){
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
                CHECK(click(dialog->findChild<QPushButton*>("tableSave")));
                CHECK(QFileInfo::exists(project+"/svut.table.json"));
            }else{
                CHECK(grid->item(3,4)->text()=="-4096");
                CHECK(click(preview) && run->isEnabled());
                CHECK(click(run));
                CHECK(QTest::qWaitFor([&]{return run->isEnabled();},60000));
                qInfo().noquote()<<status->text();
                const auto output=qEnvironmentVariable("SVUT_ON02_SCREENSHOTS");
                if(!output.isEmpty()){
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
