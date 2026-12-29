#include "ux03_visible_paths.hpp"
#include "ux02_visible_routes.hpp"
// Run on a real screen or Xvfb with QT_SCALE_FACTOR and optional SVUT_CAPTURE_DIR.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtWidgets>
#include <QTest>
#include <cmath>
#include <algorithm>

#define CHECK(c) do { if (!(c)) { qCritical()<<__LINE__<<#c; return 1; } } while(false)

int main(int argc,char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
#ifdef Q_OS_UNIX
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.path()));
#endif
    QApplication app(argc,argv);
    const auto args=app.arguments();
    const bool measure=args.size()==4 && args.last()=="--measure";
    const bool focus=args.size()==4 && args.last()=="--focus";
    CHECK(args.size()==3 || measure || focus);
    const auto root=tmp.filePath("验证 工程");
    CHECK(QProcess::execute(args[1],{"-f",args[2],"-o",root})==0);
    const QByteArray draft=R"json({"gui":{
        "draft":true,"in_cond":"in_valid",
        "instrs":[{"name":"inc","beats":"1","cond":"in_valid","lat":"2"}],
        "stim":[{"sig":"in_valid","typ":"fixed","val":"1"},{"sig":"din","typ":"rand","val":""}],
        "cases":[{"name":"inc_demo","kind":"inc","custom":[{"sig":"din","val":"41"}],
        "rm_code":"virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);\n    exp_txn = init_exp_from_in(in_txn);\n    exp_txn.dout = in_txn.din + 1'b1;\n    exp_txn.check_dout = 1'b1;\nendfunction\n"}],
        "run":{"case":"tc_inc_demo","seed":"42","txn_num":"100"}}})json";
    QFile cfg(root+"/ut_gui_config.json");
    CHECK(cfg.open(QIODevice::WriteOnly) && cfg.write(draft)==draft.size());
    cfg.close();
    const auto output=qEnvironmentVariable("SVUT_CAPTURE_DIR");
    CHECK(output.isEmpty() || QDir().mkpath(output));
    const auto screen=app.primaryScreen()->availableGeometry().size();
    QElapsedTimer clock;
    clock.start();
    svut::desktop::Window w;
    w.show();
    w.openProject(root);
    CHECK(QTest::qWaitFor([&]{return !w.loading();},10000) && w.project()==root);
    auto nav=w.findChild<QListWidget*>();
    auto table=w.findChild<QTableView*>();
    auto button=[&](const char* id){return w.findChild<QPushButton*>(id);};
    if (focus) {
        auto luminance=[](QColor color) {
            const auto linear=[](double c) {return c<=0.04045?c/12.92:std::pow((c+0.055)/1.055,2.4);};
            return 0.2126*linear(color.redF())+0.7152*linear(color.greenF())+0.0722*linear(color.blueF());
        };
        auto timing=w.findChild<QWidget*>("timingView");
        w.selectPage(svut::desktop::Instructions);
        button("configAuxAction")->click();
        w.activateWindow();
        CHECK(timing && QTest::qWaitForWindowActive(&w));
        for (auto size:{QSize(1260,800),QSize(800,560)}) {
            w.resize(size);
            for (int mode=0;mode<3;++mode) {
                if (mode) button("theme")->click();
                if (mode==2) button("theme")->click(); // Skip system theme on return.
                auto surface=w.findChild<QScrollArea*>("configSurface");
                CHECK(surface && timing->isVisible());
                auto inner=w.findChild<QScrollArea*>("instructionConditionScroll");
                CHECK(inner);
                inner->ensureWidgetVisible(timing,0,12);
                surface->ensureWidgetVisible(timing,0,12);
                timing->setFocus(Qt::TabFocusReason);
                app.processEvents();
                CHECK(timing->hasFocus() && w.size()==size);
                CHECK(!button("draft"));
                CHECK(ux02_routes::reviewAction(w));
                CHECK(!button("preview")||!button("preview")->isVisible());
                // The review primary now belongs to Project; it remains
                // reachable by Ctrl+Enter in compact and full layouts.
                CHECK(button("open") && !button("open")->isVisible());
                auto file=w.findChild<QMenu*>("fileMenu");
                CHECK(file);
                const auto constActions=file->actions();
                for (const auto& shortcut:{QKeySequence(QKeySequence::Open),QKeySequence("Ctrl+Return")})
                    CHECK(std::any_of(constActions.cbegin(),constActions.cend(),[&](QAction* action){return action->shortcut()==shortcut;}));
                // Sample both rows of the rendered stroke against adjacent pixels.
                const auto image=w.grab().toImage();
                CHECK(image.devicePixelRatio()==1);
                const auto edge=timing->mapTo(&w,QPoint(60,0));
                auto sample=[&](int dy){return luminance(image.pixelColor(edge+QPoint(0,dy)))+0.05;};
                for (int i:{0,1}) {
                    const auto a=sample(i), b=sample(i?2:-1);
                    CHECK(qMax(a,b)/qMin(a,b)>=3.0);
                }
            }
        }
        return 0;
    }
    bool fits=true;
    auto capture=[&](QWidget* widget,const QString& name){
        QCoreApplication::processEvents();
        qInfo().noquote()<<name<<screen<<widget->size()<<widget->devicePixelRatioF();
        if (widget->width()>screen.width() || widget->height()>screen.height()) fits=false;
        if (!output.isEmpty() && !widget->grab().save(output+"/"+name+".png")) fits=false;
    };
    capture(&w,"initial");
    const auto opened=clock.nsecsElapsed();
    clock.restart();
    if (!output.isEmpty() && !measure) w.resize(screen.boundedTo(QSize(1920,1080)));
    const QStringList names{"ports","timing","stimulus","cases","run","overview","parameters","history","review"};
    CHECK(nav && table);
    int navPages=0;
    for (int i=0;i<nav->count();++i) {
        if(nav->item(i)->data(Qt::UserRole).toInt()>=0) ++navPages;
    }
    CHECK(navPages==names.size()+1); // explicit coverage leaf, sharing Regression page
    for (int i=0;i<names.size();++i) {
        w.selectPage(i);
        table->selectRow(i==svut::desktop::Cases?1:0);
        capture(&w,names[i]);
        if (i==svut::desktop::Overview) CHECK(!table->isVisible());
        else if (i==svut::desktop::Review) {
            const auto page=w.findChild<QWidget*>("reviewPage");
            CHECK(page && page->isVisible() && !QApplication::activeModalWidget());
        }
        else if (i==svut::desktop::Regression) {
            const auto page=w.findChild<QWidget*>("runPage");
            CHECK(page && page->isVisible());
        } else if (i==svut::desktop::History) {
            const auto list=w.findChild<QTreeWidget*>("runHistoryList");
            CHECK(list && list->isVisible());
        } else CHECK(table->isVisible() && table->viewport()->width()>200 && table->viewport()->height()>15);
        if (i==svut::desktop::Cases) {
            CHECK(table->horizontalHeader()->visualIndex(4)==0);
            CHECK(table->columnWidth(4)>=40 && table->columnWidth(4)<=80);
            const auto firstName=table->visualRect(table->model()->index(0,0));
            CHECK(table->viewport()->rect().intersected(firstName).width()>=qMin(firstName.width(),140));
        }
    }
    const auto pages=clock.nsecsElapsed();
    w.selectPage(svut::desktop::Ports);
    auto filter=w.findChild<QLineEdit*>("filter");
    CHECK(filter);
    const int matchesBeforeIme=table->model()->rowCount();
    CHECK(matchesBeforeIme>0);
    filter->setFocus();
    QInputMethodEvent composition("xin", {});
    QApplication::sendEvent(filter,&composition);
    CHECK(filter->text().isEmpty());
    QInputMethodEvent commit;
    commit.setCommitString("信号");
    QApplication::sendEvent(filter,&commit);
    CHECK(filter->text()=="信号" && !table->model()->rowCount());
    filter->clear();
    CHECK(table->model()->rowCount()==matchesBeforeIme);
    w.selectPage(svut::desktop::Cases);
    table->selectRow(1);
    qint64 prepared=0;
    auto inspect=[&](const char* action,const QString& name){
        if(QString::fromLatin1(action)=="preview"){if(!ux02_routes::review(w))return false;}else button(action)->click();
        if (auto* regen=button("reviewRegenerate"); regen && regen->isVisible() && regen->isEnabled())
            QTest::mouseClick(regen,Qt::LeftButton);
        auto* pane=w.findChild<QWidget*>("reviewPage");
        if (!pane || !QTest::qWaitFor([&]{
            const auto* files=pane->findChild<QTableWidget*>("reviewTable");
            const auto* apply=pane->findChild<QPushButton*>("apply");
            return pane->isVisible() && apply && apply->isEnabled() && files && files->rowCount()>0;
        },10000) || app.activeModalWidget() || w.loading()) return false;
        capture(&w,name);
        auto* target=pane->findChild<QPushButton*>(measure?"apply":"reviewCancel");
        if (!target || !target->isVisible() || !target->isEnabled() ||
            !target->visibleRegion().contains(target->rect().center())) return false;
        if (measure) {prepared=clock.nsecsElapsed();clock.restart();}
        QTest::mouseClick(target,Qt::LeftButton);
        return QTest::qWaitFor([&]{return !w.loading();},10000);
    };
    CHECK(button("editCase"));
    button("editCase")->click();
    auto form=w.findChild<QWidget*>("caseForm");
    CHECK(form && form->isVisible() && !app.activeModalWidget());
    auto caseName=form->findChild<QLineEdit*>("caseName");
    auto caseInstr=form->findChild<QComboBox*>("caseInstruction");
    CHECK(caseName && !caseName->isVisible() && caseInstr && !caseInstr->isVisible());
    capture(&w,"case-editor");
    auto cancel=w.findChild<QPushButton*>("caseFormCancel");
    auto applyCase=w.findChild<QPushButton*>("caseFormApply");
    CHECK(cancel && !cancel->isVisible() && applyCase && !applyCase->isVisible());
    button("caseTabPreview")->click();
    CHECK(!form->isVisible());
    CHECK(ux02_routes::nav(w,svut::desktop::Regression,3));
    auto runPage=w.findChild<QWidget*>("runPage");
    CHECK(runPage && runPage->isVisible() && !app.activeModalWidget());
    CHECK(ux03_routes::runMode(runPage,"regress"));
    capture(&w,"simulation");
    if (!measure) {
        const auto savedSize=w.size();
        w.resize(800,560);
        app.processEvents();
        CHECK(w.size()==QSize(800,560));
        // With the compact run page at 800 px both primary and disk
        // acknowledgement must be fully contained inside the window.
        for (const auto id:{"start","ackDisk"}) {
            auto control=runPage->findChild<QWidget*>(id);
            CHECK(control && control->isVisible() &&
                  w.rect().contains(QRect(control->mapTo(&w,QPoint{}),control->size())));
        }
        capture(&w,"compact-simulation");
        w.resize(savedSize);
    }
    w.selectPage(svut::desktop::Cases);
    table->selectRow(1);
    if (measure) {
        clock.restart();
        const auto saved=clock.nsecsElapsed();
        clock.restart();
        CHECK(inspect("preview","review"));
        const auto applied=clock.nsecsElapsed();
        CHECK(prepared && QFileInfo::exists(root+"/tb/tests/tc_inc_demo.sv"));
        CHECK(cfg.open(QIODevice::ReadOnly));
        const auto data=QJsonDocument::fromJson(cfg.readAll()).object();
        CHECK(!data.value("gui")["draft"].toBool() && !data.value("file_hashes").toObject().isEmpty());
        CHECK(fits && w.close());
        qInfo()<<"FLOW_NS"<<opened<<pages<<saved<<prepared<<applied;
        return 0;
    }
    CHECK(inspect("preview","review"));
    button("theme")->click();
    button("density")->click();
    capture(&w,"compact-cases");
    w.selectPage(svut::desktop::Instructions);
    if (!w.findChild<QWidget*>("timingView")->isVisible()) button("configAuxAction")->click();
    CHECK(w.findChild<QWidget*>("timingView")->isVisible());
    capture(&w,"compact-timing");
    button("density")->click();
    button("theme")->click();
    button("theme")->click();
    CHECK(w.close() && cfg.open(QIODevice::ReadOnly) &&
          !QJsonDocument::fromJson(cfg.readAll()).object().value("gui")["draft"].toBool());
    CHECK(!QFileInfo::exists(root+"/tb/tests/tc_inc_demo.sv"));
    CHECK(fits);
    return 0;
}
