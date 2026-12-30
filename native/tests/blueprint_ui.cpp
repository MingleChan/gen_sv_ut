#include "ux03_blueprint_cancel.hpp"
#include "f2_gui.hpp"
#include "on04_result_checks.hpp"
#include "gui/blueprint_panel.hpp"
#include "gui/window.hpp"
#include <QApplication>
#include <QAbstractItemView>
#include <QAbstractItemModel>
#include <QComboBox>
#include <QClipboard>
#include <QFileInfo>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QFile>
#include <QScrollArea>
#include <QScreen>
#include <QTest>
#include <QDebug>
#include <QElapsedTimer>
#define CHECK(x) do{if(!(x))qFatal("U05 UI line %d: %s",__LINE__,#x);}while(false)
int main(int argc,char** argv){
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QTemporaryDir tmp;CHECK(tmp.isValid()&&argc==3);
#ifdef Q_OS_UNIX
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
#endif
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    svut::desktop::Window window;
    window.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());window.show();
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project().isEmpty();},5000));
    auto* panel=static_cast<svut::desktop::BlueprintPanel*>(window.findChild<QWidget*>("blueprintPanel"));
    CHECK(panel&&!panel->isVisible());panel->setTools(argv[1],argv[2]);
    auto choice=panel->findChild<QComboBox*>("blueprintChoice"),variant=panel->findChild<QComboBox*>("blueprintVariant");
    auto dest=panel->findChild<QLineEdit*>("blueprintDestination");auto evidence=panel->findChild<QPlainTextEdit*>("blueprintResult");
    CHECK(choice&&variant&&dest&&evidence);
    auto mouse=[&](QWidget* w){
        CHECK(w&&w->isVisible()&&w->isEnabled());
        for(auto p=w->parentWidget();p;p=p->parentWidget())
            if(auto scroll=qobject_cast<QScrollArea*>(p))scroll->ensureWidgetVisible(w,12,12);
        QTest::qWait(35);
        auto point=w->rect().center(),global=w->mapToGlobal(point);auto* actual=QApplication::widgetAt(global);
        if(!w->visibleRegion().contains(point)||!QGuiApplication::primaryScreen()->geometry().contains(global)||
            (actual!=w&&!w->isAncestorOf(actual))){
            qCritical()<<"U05 inaccessible control"<<w->objectName()<<w->geometry()<<w->visibleRegion()<<global
                <<(actual?actual->objectName():QString("<none>"))<<"popup"<<QApplication::activePopupWidget();
            for(auto* hit=actual;hit;hit=hit->parentWidget())qCritical()<<"actual hit ancestor"<<hit->metaObject()->className()<<hit->objectName()<<hit->geometry();
            auto diagnostic=qEnvironmentVariable("SVUT_BLUEPRINT_UI_DIAGNOSTIC");if(diagnostic.isEmpty())diagnostic=tmp.filePath("inaccessible.png");
            qCritical()<<"U05 diagnostic screenshot"<<diagnostic<<window.grab().save(diagnostic);
        }
        CHECK(w->visibleRegion().contains(point)&&QGuiApplication::primaryScreen()->geometry().contains(global)&&
            (actual==w||w->isAncestorOf(actual)));
        QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,point);
    };
    // "Experience example" is navigation into the single Blueprint task,
    // not one of the three generate/review/run business actions. Exercise
    // the actual visible step in both directions before using the wizard.
    auto* examples=window.findChild<QPushButton*>("overviewExamples");
    CHECK(examples&&examples->isVisible()&&examples->isEnabled());mouse(examples);
    CHECK(QTest::qWaitFor([&]{return panel->isVisible()&&!examples->isVisible();},3000));
    auto* back=window.findChild<QPushButton*>("overviewBackToStart");
    CHECK(back&&back->isVisible());mouse(back);
    CHECK(QTest::qWaitFor([&]{return examples->isVisible()&&!panel->isVisible()&&window.project().isEmpty();},3000));
    mouse(examples);CHECK(QTest::qWaitFor([&]{return panel->isVisible()&&!examples->isVisible();},3000));
    qInfo()<<"U05 example entry and return are actual navigation, no project generated";
    CHECK(ux03BlueprintDiscardsRealResult(*panel,tmp.filePath("canceled-normal-alu")));
    auto choose=[&](QComboBox* box,int pos){
        // A real popup is a separate window. Sending Home/End/Enter to the
        // hidden combo under it can leave that popup covering the next step.
        // Use the actual item's visible viewport geometry and mouse click.
        CHECK(!QApplication::activePopupWidget());
        mouse(box);auto* view=box->view();CHECK(view);
        CHECK(QTest::qWaitFor([&]{return view->isVisible()&&view->viewport()->isVisible();},3000));
        auto item=box->model()->index(pos,box->modelColumn(),box->rootModelIndex());CHECK(item.isValid());
        view->scrollTo(item,QAbstractItemView::EnsureVisible);
        // Qt QComboBox blocks the release from the opening click for the
        // platform double-click interval. Simulate a user's distinct second
        // click after that actual popup-open guard, not an artificial direct
        // selection or a hidePopup workaround.
        QTest::qWait(QApplication::doubleClickInterval()+50);
        const auto local=view->visualRect(item).center(),global=view->viewport()->mapToGlobal(local);
        auto* actual=QApplication::widgetAt(global);
        qInfo()<<"U05 real popup item"<<box->objectName()<<pos<<view->visualRect(item)<<global<<(actual?actual->metaObject()->className():"<none>");
        CHECK(view->viewport()->visibleRegion().contains(local)&&QGuiApplication::primaryScreen()->geometry().contains(global)&&
            (actual==view->viewport()||view->viewport()->isAncestorOf(actual)));
        QTest::mouseMove(view->viewport(),local);
        QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,local);
        const bool committed=QTest::qWaitFor([&]{return !view->isVisible()&&!QApplication::activePopupWidget()&&box->currentIndex()==pos;},3000);
        if(!committed){
            qCritical()<<"U05 real popup selection not committed"<<box->objectName()<<"selected"<<box->currentIndex()<<"wanted"<<pos
                <<"view visible"<<view->isVisible()<<"popup"<<QApplication::activePopupWidget()<<"viewport position"<<local;
            auto diagnostic=qEnvironmentVariable("SVUT_BLUEPRINT_UI_DIAGNOSTIC");if(diagnostic.isEmpty())diagnostic=tmp.filePath("popup-unclosed.png");
            if(auto* popup=QApplication::activePopupWidget())qCritical()<<"U05 popup screenshot"<<diagnostic<<popup->grab().save(diagnostic);
            else qCritical()<<"U05 window screenshot"<<diagnostic<<window.grab().save(diagnostic);
        }
        CHECK(committed);
    };
    auto click=[&](const char* name){mouse(panel->findChild<QPushButton*>(name));};
    auto wait=[&](const char* state){
        const auto got=[&]{return panel->property("blueprintState").toString();};
        CHECK(QTest::qWaitFor([&]{return got()==state||got()!="working";},100000));
        if(got()!=state)qCritical()<<"U05 state"<<got()<<"expected"<<state<<panel->findChild<QLabel*>("blueprintStatus")->text();
        CHECK(got()==state);
    };
    const QStringList ids={"alu-pipeline","rv-fifo","csr-datapath","round-robin-arbiter","external-sram"};
    CHECK(choice->count()==ids.size()&&variant->count()==2);
    const auto shot=qEnvironmentVariable("SVUT_BLUEPRINT_UI_SHOT");
    QString lastRoot;
    for(int i=0;i<ids.size();++i)for(int fault=0;fault<2;++fault){
        // Real example task opened from Overview, actual item click; both variants for each
        // of the five physical Icarus profiles, no handler invocation.
        choose(choice,i);choose(variant,fault);
        CHECK(choice->currentData().toString()==ids[i]);
        const auto root=tmp.filePath(ids[i]+(fault?" fault 中文":" normal 中文"));lastRoot=root;
        mouse(dest);QTest::keyClick(dest,Qt::Key_A,Qt::ControlModifier);QApplication::clipboard()->setText(root);QTest::keyClick(dest,Qt::Key_V,Qt::ControlModifier);
        CHECK(QTest::qWaitFor([&]{return dest->text()==root&&!QApplication::activePopupWidget();},3000));
        QElapsedTimer clock;clock.start();
        click("blueprintGenerate");wait("generated");CHECK(QFileInfo(root+"/project/svut.project.json").isFile());
        click("blueprintPreview");wait("previewed");CHECK(evidence->toPlainText().contains("layout_sha256")&&evidence->toPlainText().contains("L1"));
        click("blueprintRun");wait(fault?"fault_reproduced":"smoke_pass");
        CHECK(evidence->toPlainText().contains(fault?"fault_reproduced":"smoke_pass"));
        CHECK(evidence->toPlainText().contains("\"formal_signoff\": false"));
        CHECK(clock.elapsed()<=180000&&window.project().isEmpty()); // no forced project switch mid-wizard
        CHECK(evidence->toPlainText().contains(ids[i]));
        if(i==2||i==4)CHECK(evidence->toPlainText().contains("auxiliary_receipts")&&evidence->toPlainText().contains("event_identity"));
        if(!shot.isEmpty())CHECK(window.grab().save(QFileInfo(shot).absolutePath()+"/u05-"+ids[i]+(fault?"-fault.png":"-normal.png")));
        qInfo()<<"U05 actual mounted Overview three mouse actions"<<ids[i]<<(fault?"fault":"normal")<<"ms"<<clock.elapsed();
    }
    if(!shot.isEmpty())CHECK(window.grab().save(shot));
    // The optional action opens only the actual generated project after the
    // final evidence is available; this is deliberately outside three steps.
    const auto project=lastRoot+"/project";
    click("blueprintOpen");
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&QFileInfo(window.project()).canonicalFilePath()==QFileInfo(project).canonicalFilePath();},15000));
    // The same wizard is also reachable from an open, clean project. Its
    // target must be independent of both the active and the last example.
    auto* menu=window.findChild<QMenu*>("projectMenu");
    auto* bar=window.findChild<QMenuBar*>("studioMenu");
    CHECK(menu&&bar&&!panel->isVisible());
    const auto active=QFileInfo(project).canonicalFilePath();
    auto irBytes=[&]{QFile f(project+"/svut.project.json");CHECK(f.open(QIODevice::ReadOnly));return f.readAll();};
    const auto frozen=irBytes();
    const auto point=bar->actionGeometry(menu->menuAction()).center();
    CHECK(ux02_routes::hit(bar,point));
    QTest::mouseClick(bar,Qt::LeftButton,{},point);
    CHECK(QTest::qWaitFor([&]{return menu->isVisible();},2000));
    auto* action=window.findChild<QAction*>("projectExamplesAction");
    CHECK(ux02_routes::menuHit(menu,action)&&action->isEnabled());
    QTest::mouseClick(menu,Qt::LeftButton,{},menu->actionGeometry(action).center());
    CHECK(QTest::qWaitFor([&]{return !menu->isVisible()&&panel->isVisible()&&back->isVisible();},3000));
    auto inputPath=[&](const QString& path){
        mouse(dest);QTest::keyClick(dest,Qt::Key_A,Qt::ControlModifier);
        QApplication::clipboard()->setText(path);QTest::keyClick(dest,Qt::Key_V,Qt::ControlModifier);
        CHECK(dest->text()==path);
    };
    choose(choice,0);choose(variant,0);
    inputPath(project+"/invalid-child");
    click("blueprintGenerate");wait("error");
    CHECK(!QFileInfo::exists(dest->text())&&panel->findChild<QLabel*>("blueprintStatus")->text().contains("当前工程"));
    inputPath(tmp.filePath("from-open-project"));
    click("blueprintGenerate");wait("generated");click("blueprintPreview");wait("previewed");
    click("blueprintRun");wait("smoke_pass");
    CHECK(QFileInfo(window.project()).canonicalFilePath()==active&&irBytes()==frozen);
    if(!shot.isEmpty())CHECK(window.grab().save(QFileInfo(shot).absolutePath()+"/ON04-from-project.png"));
    mouse(back);
    CHECK(QTest::qWaitFor([&]{return !panel->isVisible()&&window.findChild<QWidget*>("overviewBody")->isVisible();},3000));
    CHECK(QFileInfo(window.project()).canonicalFilePath()==active&&irBytes()==frozen);
    qInfo()<<"U05 open project round trip: nested destination blocked, real independent example, original IR unchanged";
    // Read every physical result in a new receiver via the visible file picker.
    window.hide();
    for(const auto& id:ids)for(bool fault:{false,true}) {
        const auto root=tmp.filePath(id+(fault?" fault 中文":" normal 中文"));
        QFile report(root+"/reports/run-1/result.json");CHECK(report.open(QIODevice::ReadOnly));
        const auto original=on04::Json::parse(report.readAll().toStdString());
        const auto& actual=original.at("backend_result");
        svut::desktop::Window receiver;
        f2_gui::openSaved(receiver,root+"/project",QSize(1260,820).boundedTo(
            QGuiApplication::primaryScreen()->availableGeometry().size()-QSize(12,20)));
        CHECK(ux02_routes::nav(receiver,svut::desktop::History));
        const auto ok=QTest::qWaitFor([&]{
            return on04::summary(receiver,actual.at("judgment"),actual.at("audit"),id);
        },8000);
        on04::report(receiver);
        CHECK(ok&&on04::text(receiver,"on04ResultQualification").contains("LIMITED"));
        CHECK(on04::details(receiver,original));
        if(!shot.isEmpty())CHECK(receiver.grab().save(QFileInfo(shot).absolutePath()+"/ON04-"+id+(fault?"-fault.png":"-normal.png")));
        if(!shot.isEmpty()){
            const auto target=QFileInfo(shot).absolutePath()+"/raw/"+id+(fault?"-fault":"-normal");
            CHECK(QDir().mkpath(target));
            for(const auto& name:QDir(root+"/reports/run-1").entryList(QDir::Files)){
                QSaveFile out(target+"/"+name);
                QFile src(root+"/reports/run-1/"+name);CHECK(src.open(QIODevice::ReadOnly));
                const auto content=src.readAll();CHECK(out.open(QIODevice::WriteOnly)&&out.write(content)==content.size()&&out.commit());
            }
        }
        if(id=="alu-pipeline"&&!fault){
            const auto path=root+"/scenario/scenario.stim";
            QFile f(path);CHECK(f.open(QIODevice::ReadOnly));const auto saved=f.readAll();f.close();
            CHECK(f.open(QIODevice::Append)&&f.write("\n")==1);f.close();
            CHECK(QTest::qWaitFor([&]{return on04::text(receiver,"on04ResultApplicability").contains("过期")&&
                on04::text(receiver,"trustApplicability").contains("过期");},4000));
            CHECK(on04::details(receiver,original));
            CHECK(f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(saved)==saved.size());f.close();
            CHECK(QTest::qWaitFor([&]{return on04::text(receiver,"on04ResultApplicability").contains("未发现变化")&&
                on04::text(receiver,"trustApplicability").contains("未发现变化");},4000));
            qInfo()<<"ON04 F1 external scenario changed then restored, original report retained";
        }
        if(id=="alu-pipeline"&&fault){
            QFile log(root+"/reports/run-1/simulation.log");CHECK(log.open(QIODevice::Append));
            CHECK(log.write("x",1)==1);log.close();
            CHECK(ux02_routes::mouse(receiver.findChild<QPushButton*>("runHistoryRefresh")));
            CHECK(QTest::qWaitFor([&]{return on04::text(receiver,"on04ResultApplicability").contains("未核验")
                &&on04::text(receiver,"trustApplicability").contains("未核验")
                &&on04::text(receiver,"on04ResultCounts").contains("已检 未知");},4000));
            CHECK(on04::details(receiver,original));
        }
        receiver.hide();
    }
}
