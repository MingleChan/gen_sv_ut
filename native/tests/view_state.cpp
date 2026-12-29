#include "ux02_visible_routes.hpp"
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/view_state.hpp"
#include <QTest>
#include <QtWidgets>

#define CHECK(c) do { if (!(c)) { qCritical()<<__LINE__<<#c; return 1; } } while(false)

int main(int argc,char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid() && argc==3);
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("prefs")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,tmp.filePath("prefs"));
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.filePath("prefs"));
    QApplication app(argc,argv);
    const auto a=tmp.filePath("increment-demo"), b=tmp.filePath("other-demo");
    for (const auto& root:{a,b}) {
        CHECK(QProcess::execute(argv[1],{"-f",argv[2],"-o",root})==0);
    }
    const auto path=a+"/tb/env/dut_protocol.sv";
    QFile original(path);
    CHECK(original.open(QIODevice::ReadOnly));
    const auto snapshot=original.readAll();
    original.close();
    const auto captureDir=qEnvironmentVariable("SVUT_SHELL_CAPTURE_DIR");
    CHECK(captureDir.isEmpty() || QDir().mkpath(captureDir));
    const auto capture=[&](QWidget& widget,const QString& name) {
        app.processEvents();
        return captureDir.isEmpty() || widget.grab().save(QDir(captureDir).filePath(name+".png"));
    };
    using namespace svut::desktop;
    {
        QSettings("SVUT","Studio").setValue("projects",QStringList{a,a});
        Window w;
        auto loaded=[&]{return !w.loading();};
        auto nav=w.findChild<QListWidget*>("navigation");
        auto table=w.findChild<QTableView*>("workingTable");
        auto search=w.findChild<QLineEdit*>("filter");
        auto direction=w.findChild<QComboBox*>("portDirectionFilter");
        auto purpose=w.findChild<QComboBox*>("portPurposeFilter");
        auto header=table->horizontalHeader();
        w.resize(1320,780);
        w.show();
        CHECK(w.currentPage()==Overview && ux02_routes::leaf(nav,Overview)!=nullptr);
        app.processEvents();
        // The empty landing page no longer shows recent-Project task rows;
        // keep the same dedup/full-path and actual open behavior through the
        // existing visible Project > Recent submenu. No QAction::trigger().
        CHECK(w.findChildren<QPushButton*>("recentProject").isEmpty());
        auto* bar=w.findChild<QMenuBar*>("studioMenu");
        auto* project=w.findChild<QMenu*>("projectMenu");
        auto* recent=w.findChild<QMenu*>("recentProjectsMenu");
        CHECK(bar&&project&&recent);
        const auto menuRect=bar->actionGeometry(project->menuAction());
        CHECK(menuRect.isValid()&&bar->actionAt(menuRect.center())==project->menuAction()&&ux02_routes::hit(bar,menuRect.center()));
        QTest::mouseClick(bar,Qt::LeftButton,{},menuRect.center());
        CHECK(QTest::qWaitFor([&]{return project->isVisible()&&QApplication::activePopupWidget()==project;},3000));
        QTest::qWait(QApplication::doubleClickInterval()+50);
        CHECK(ux02_routes::selectMenuKey(project,recent->menuAction()));
        QTest::keyClick(project,Qt::Key_Right);
        CHECK(QTest::qWaitFor([&]{return recent->isVisible()&&QApplication::activePopupWidget()==recent;},3000));
        CHECK(recent->actions().size()==1);
        auto* entry=recent->actions().first();
        CHECK(entry->objectName()=="recentProjectAction"&&entry->data().toString()==a
              &&(entry->text()==a||entry->toolTip()==a));
        CHECK(ux02_routes::selectMenuKey(recent,entry));
        QTest::keyClick(recent,Qt::Key_Return);
        CHECK(QTest::qWaitFor(loaded,10000) && w.project()==a && w.currentPage()==Overview);
        CHECK(capture(w,"01-overview-actual"));
        QTest::keyClick(&w,Qt::Key_F,Qt::ControlModifier);
        CHECK(w.currentPage()==Overview);
        w.selectPage(Ports);
        CHECK(table->model()->columnCount()==5 && search->width()>250);
        CHECK(table->model()->headerData(3,Qt::Horizontal).toString()=="用途");
        CHECK(capture(w,"02-dut-actual"));
        auto row=[&](const QString& name) {
            for (int r=0;r<table->model()->rowCount();++r) {
                const auto idx=table->model()->index(r,0);
                if (idx.data().toString()==name) return idx;
            }
            return QModelIndex{};
        };
        auto action=[](QMenu* menu,const QString& title)->QAction*{
            if (!menu) return nullptr;
            for (auto a:menu->actions()) if(a->text()==title) return a;
            return nullptr;
        };
        auto contextMenu=[&](const QModelIndex& idx) {
            table->scrollTo(idx);
            app.processEvents();
            QMetaObject::invokeMethod(table,"customContextMenuRequested",Q_ARG(QPoint,table->visualRect(idx).center()));
            return w.findChild<QMenu*>("tableContextMenu");
        };
        auto clockMenu=contextMenu(row("clk"));
        CHECK(clockMenu && action(clockMenu,"配置随机激励") && !action(clockMenu,"配置随机激励")->isEnabled());
        clockMenu->close();
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        auto dataMenu=contextMenu(row("din"));
        CHECK(dataMenu && action(dataMenu,"配置随机激励")->isEnabled());
        auto annotate=action(dataMenu,"修改本机用途标注");
        CHECK(annotate && action(annotate->menu(),"追踪标记"));
        action(annotate->menu(),"追踪标记")->trigger();
        CHECK(row("din").siblingAtColumn(3).data().toString()=="追踪标记");
        dataMenu->close();
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        const auto columns=w.findChild<QPushButton*>("portColumns")->menu();
        QMetaObject::invokeMethod(columns,"aboutToShow");
        CHECK(action(columns,"依据") && !action(columns,"信号名称")->isEnabled());
        action(columns,"依据")->setChecked(false);
        CHECK(table->isColumnHidden(4));
        auto resizeColumn=[&](int value) {
            app.processEvents();
            const auto delta=value-header->sectionSize(0);
            const QPoint edge(header->sectionViewportPosition(0)+header->sectionSize(0)-2,header->height()/2);
            if (!header->viewport()->rect().contains(edge)) return false;
            QTest::mousePress(header->viewport(),Qt::LeftButton,Qt::NoModifier,edge);
            QTest::mouseMove(header->viewport(),edge+QPoint(delta,0));
            QTest::mouseRelease(header->viewport(),Qt::LeftButton,Qt::NoModifier,edge+QPoint(delta,0));
            return QTest::qWaitFor([&]{return table->columnWidth(0)==value;},1500);
        };
        CHECK(resizeColumn(312));
        header->moveSection(header->visualIndex(4),1);
        table->sortByColumn(0,Qt::DescendingOrder);
        search->setText("din");
        CHECK(table->model()->rowCount()==1);
        table->selectRow(0);
        w.selectPage(Instructions);
        auto* toggle=w.findChild<QPushButton*>("showTableFilter");
        CHECK(toggle && toggle->isVisible() && !search->isVisible());
        QTest::mouseClick(toggle,Qt::LeftButton);
        CHECK(search->isVisible());
        QTest::keyClick(search,Qt::Key_Escape);
        CHECK(!search->isVisible());
        w.selectPage(Ports);
        CHECK(table->columnWidth(0)==312 && header->visualIndex(4)==1 && table->isColumnHidden(4) &&
              search->text()=="din" && table->currentIndex().data().toString()=="din");
        w.resize(800,560);
        app.processEvents();
        CHECK(QTest::qWaitFor([&]{return w.size()==QSize(800,560) && !nav->isVisible() && search->width()>300;}));
        CHECK(capture(w,"03-dut-narrow-actual"));
        CHECK(resizeColumn(286));
        w.resize(1320,780);
        app.processEvents();
        CHECK(table->columnWidth(0)==312);
        w.openProject(a);
        CHECK(QTest::qWaitFor(loaded,10000) && search->text()=="din" && table->columnWidth(0)==312);
        CHECK(row("din").siblingAtColumn(3).data().toString()=="追踪标记");
        direction->setCurrentIndex(direction->findData("输出"));
        CHECK(table->model()->rowCount()==0 && !table->currentIndex().isValid());
        direction->setCurrentIndex(0);
        CHECK(table->model()->rowCount()==1);
        purpose->setCurrentIndex(purpose->findData("时钟"));
        CHECK(table->model()->rowCount()==0);
        purpose->setCurrentIndex(0);
        w.openProject(b);
        CHECK(QTest::qWaitFor(loaded,10000) && w.currentPage()==Overview);
        w.selectPage(Ports);
        CHECK(search->text().isEmpty() && table->columnWidth(0)==312 && table->model()->rowCount()>0);
        CHECK(row("din").siblingAtColumn(3).data().toString()!="追踪标记");
        auto* empty=table->findChild<QLabel*>("emptyTableHint");
        purpose->setCurrentIndex(purpose->findData("追踪标记"));
        CHECK(empty && empty->isVisible() && table->model()->rowCount()==0);
        search->setFocus();
        QTest::keyClick(search,Qt::Key_Escape);
        CHECK(!empty->isVisible() && purpose->currentIndex()==0 && table->model()->rowCount()>0);
        w.close();
    }
    {
        Window w;
        w.resize(1320,780);
        w.show();
        w.openProject(a);
        CHECK(QTest::qWaitFor([&]{return !w.loading();},10000));
        w.selectPage(Ports);
        auto table=w.findChild<QTableView*>("workingTable");
        auto search=w.findChild<QLineEdit*>("filter");
        CHECK(search->text()=="din" && table->columnWidth(0)==312);
        w.resize(800,560);
        app.processEvents();
        CHECK(table->columnWidth(0)==286);
        CHECK(w.close());
    }
    CHECK(original.open(QIODevice::ReadOnly) && original.readAll()==snapshot);
    CHECK(!QFileInfo::exists(a+"/ut_gui_config.json"));
    return 0;
}
