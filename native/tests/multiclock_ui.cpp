// P07 mounted actual Qt workflow consuming an independently generated
// physical capture. No mocked positive logs or direct button handlers.
#include "gui/window.hpp"
#include "gui/multiclock_panel.hpp"
#include <QtWidgets>
#include <QtTest>
#include <QCryptographicHash>
#include <QDirIterator>
using namespace svut::desktop;
using J=nlohmann::json;
#define CHECK(x) do{if(!(x))qFatal("P07 UI line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray bytes(const QString& p){QFile f(p);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
void put(const QString& p,const QByteArray& b){QFile f(p);CHECK(f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(b)==b.size());}
void copyTree(const QString& from,const QString& to){
    CHECK(QDir().mkpath(to));QDirIterator it(from,QDir::Files|QDir::Hidden|QDir::NoDotAndDotDot,QDirIterator::Subdirectories);
    while(it.hasNext()){auto p=it.next();auto dst=to+"/"+QDir(from).relativeFilePath(p);
        CHECK(!QFileInfo(p).isSymLink()&&QDir().mkpath(QFileInfo(dst).absolutePath())&&QFile::copy(p,dst));}
}
void hit(QWidget* w,const QPoint& p){
    CHECK(w);
    for(auto* parent=w->parentWidget();parent;parent=parent->parentWidget())if(auto* area=qobject_cast<QScrollArea*>(parent)){
        if(!w->visibleRegion().contains(p)&&(area->verticalScrollBar()->maximum()>0||area->horizontalScrollBar()->maximum()>0)){
            auto point=w->mapTo(area->widget(),p);area->ensureVisible(point.x(),point.y(),8,8);QTest::qWait(30);}
    }
    QTest::qWait(40);
    auto exact=[&]{auto* x=QApplication::widgetAt(w->mapToGlobal(p));return w->isVisible()&&w->isEnabled()&&
        w->visibleRegion().contains(p)&&x&&(x==w||w->isAncestorOf(x));};
    if(!QTest::qWaitFor(exact,1200)){
        qCritical()<<"P07 blocked hit"<<w->objectName()<<w->rect()<<w->visibleRegion()<<p<<w->mapToGlobal(p)
            <<(QApplication::widgetAt(w->mapToGlobal(p))?QApplication::widgetAt(w->mapToGlobal(p))->objectName():"nullptr");
        if(auto s=qEnvironmentVariable("SVUT_P07_RED_SHOT");!s.isEmpty())w->window()->grab().save(s);
        CHECK(false);
    }
}
void mouse(QWidget* w){CHECK(w&&!w->rect().isEmpty());auto p=w->rect().center();hit(w,p);QTest::mouseClick(w,Qt::LeftButton,{},p);}
void type(QLineEdit* p,const QString& s){mouse(p);QTest::keyClick(p,Qt::Key_A,Qt::ControlModifier);QApplication::clipboard()->setText(s);QTest::keyClick(p,Qt::Key_V,Qt::ControlModifier);CHECK(p->text()==s);}
void tab(QTabWidget* w,int row){auto* b=w->tabBar();auto p=b->tabRect(row).intersected(b->rect()).center();hit(b,p);CHECK(b->tabAt(p)==row);QTest::mouseClick(b,Qt::LeftButton,{},p);CHECK(w->currentIndex()==row);}
void cell(QTableWidget* t,int r,int c=0){
    auto* i=t->item(r,c);CHECK(i);t->scrollToItem(i,QAbstractItemView::PositionAtCenter);QTest::qWait(35);
    auto rect=t->visualItemRect(i).intersected(t->viewport()->rect());CHECK(!rect.isEmpty());auto p=rect.center();hit(t->viewport(),p);
    CHECK(t->itemAt(p)==i&&QApplication::widgetAt(t->viewport()->mapToGlobal(p))==t->viewport());
    QTest::mouseClick(t->viewport(),Qt::LeftButton,{},p);CHECK(t->currentItem()==i);
}
void editCell(QTableWidget* t,int r,int c,const QString& value){
    cell(t,r,c);QTest::keyClick(t,Qt::Key_F2);
    QLineEdit* editor=nullptr;CHECK(QTest::qWaitFor([&]{editor=qobject_cast<QLineEdit*>(QApplication::focusWidget());return editor&&t->isAncestorOf(editor)&&editor->isVisible();},1200));
    QTest::keyClick(editor,Qt::Key_A,Qt::ControlModifier);QApplication::clipboard()->setText(value);QTest::keyClick(editor,Qt::Key_V,Qt::ControlModifier);QTest::keyClick(editor,Qt::Key_Return);
    CHECK(QTest::qWaitFor([&]{return t->item(r,c)->text()==value;},1200));
}
QString s(const J& j,const char* k){return QString::fromStdString(j.at(k).get<std::string>());}
}
int main(int argc,char** argv){
    CHECK(argc==2);auto fixture=QFileInfo(QString::fromUtf8(argv[1])).absoluteFilePath();
    if(!QFileInfo(fixture+"/project/svut.project.json").isFile()){
        const auto base=fixture;const auto pointer=J::parse(bytes(base+"/latest-success.json").toStdString());
        fixture=QFileInfo(s(pointer,"work")).absoluteFilePath();auto rel=QDir(base).relativeFilePath(fixture);
        CHECK(!rel.startsWith("..")&&QFileInfo(fixture+"/evidence.json").isFile());
    }
    QTemporaryDir temp(fixture+"/ui-XXXXXX");CHECK(temp.isValid());
#ifdef Q_OS_UNIX
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(temp.filePath("config")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(temp.filePath("data")));
#endif
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    // Same nesting depth as actual generated project is necessary for the
    // canonical external relative RTL reference. Copy into work sibling.
    QTemporaryDir projectCopy(fixture+"/ui-project-XXXXXX");CHECK(projectCopy.isValid());
    auto project=projectCopy.path();copyTree(fixture+"/project",project);
    auto raw=temp.filePath("真实多时钟.log");CHECK(QFile::copy(fixture+"/normal/runtime.log",raw));auto original=bytes(raw);
    auto expectedSha=QCryptographicHash::hash(original,QCryptographicHash::Sha256).toHex();
    auto screen=QApplication::primaryScreen()->availableGeometry();Window w;w.move(screen.topLeft());
    w.resize(std::min(1100,screen.width()),std::min(760,screen.height()));w.show();w.openProject(project);
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==project;},15000));
    auto* action=w.findChild<QAction*>("multiclockAction");CHECK(action&&action->isEnabled());
    QMenu* menu=nullptr;for(auto* m:w.findChildren<QMenu*>())if(m->actions().contains(action)){menu=m;break;}
    auto* bar=w.findChild<QMenuBar*>("studioMenu");CHECK(menu&&bar&&bar->actions().contains(menu->menuAction()));
    auto mp=bar->actionGeometry(menu->menuAction()).center();hit(bar,mp);QTest::mouseClick(bar,Qt::LeftButton,{},mp);
    CHECK(QTest::qWaitFor([&]{return menu->isVisible();},3000));QTest::qWait(QApplication::doubleClickInterval()+50);
    auto ap=menu->actionGeometry(action).center();CHECK(menu->visibleRegion().contains(ap)&&menu->actionAt(ap)==action&&
        QApplication::activePopupWidget()==menu&&QApplication::widgetAt(menu->mapToGlobal(ap))==menu);
    QTest::keyClick(menu,Qt::Key_Home);for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=action;i++)QTest::keyClick(menu,Qt::Key_Down);
    CHECK(menu->activeAction()==action);QTest::keyClick(menu,Qt::Key_Return);
    MulticlockPanel* panel=nullptr;CHECK(QTest::qWaitFor([&]{panel=dynamic_cast<MulticlockPanel*>(w.findChild<QWidget*>("multiclockPanel"));return panel&&panel->isVisible();},6000));
    auto* mode=panel->findChild<QTabWidget*>("multiclockMode");auto* details=panel->findChild<QTabWidget*>("multiclockDetails");
    auto* path=panel->findChild<QLineEdit*>("multiclockLog");auto* load=panel->findChild<QPushButton*>("multiclockInspect");
    auto* domains=panel->findChild<QComboBox*>("multiclockDomain");auto* samples=panel->findChild<QTableWidget*>("multiclockSamples");
    auto* links=panel->findChild<QTableWidget*>("multiclockLinks");auto* jump=panel->findChild<QPushButton*>("multiclockJump");
    auto* target=panel->findChild<QPushButton*>("multiclockJumpTarget");auto* status=panel->findChild<QLabel*>("multiclockStatus");
    CHECK(mode&&details&&path&&load&&domains&&samples&&links&&jump&&target&&status);
    type(path,raw);mouse(load);CHECK(QTest::qWaitFor([&]{return load->isEnabled()&&domains->count()==4&&samples->rowCount()>10;},15000));
    const auto& report=panel->lastResult();CHECK(report.at("complete")==true&&report.at("cdc_signoff")==false&&s(report,"raw_sha256").toLatin1()==expectedSha);
    // Real mouse opens menu; keyboard selects the visibly listed actual aux domain.
    mouse(domains);CHECK(QTest::qWaitFor([&]{return domains->view()->isVisible();},1000));QTest::keyClick(domains,Qt::Key_End);
    QTest::keyClick(domains,Qt::Key_Up);QTest::keyClick(domains,Qt::Key_Return);
    CHECK(domains->currentData().toString()=="aux_clk");
    int sampleRow=-1;for(int r=0;r<samples->rowCount();++r)if(samples->item(r,3)->text()=="token:aux_token"){sampleRow=r;break;}
    CHECK(sampleRow>=0);cell(samples,sampleRow);
    if(auto shot=qEnvironmentVariable("SVUT_P07_REPORT_SHOT");!shot.isEmpty())CHECK(w.grab().save(shot));
    w.move(screen.topLeft());w.resize(std::min(800,screen.width()),std::min(560,screen.height()));QTest::qWait(100);cell(samples,sampleRow);
    if(auto shot=qEnvironmentVariable("SVUT_P07_NARROW_SHOT");!shot.isEmpty())CHECK(w.grab().save(shot));
    mouse(jump);
    auto* event=panel->findChild<QWidget*>("multiclockOriginalEvent");
    const bool located=QTest::qWaitFor([&]{return event&&event->isVisible()&&event->property("eventOriginalVerified").toBool()&&status->text().contains("已核验并定位");},15000);
    if(!located){
        qCritical()<<"P07 actual locator"<<status->text()<<
           (event?event->property("eventState").toString():"null")<<
           (event?event->property("eventOriginalVerified").toBool():false)<<
           (event?event->property("eventSourceSha256").toString():"null");
        if(auto shot=qEnvironmentVariable("SVUT_P07_RED_SHOT");!shot.isEmpty())w.grab().save(shot);
    }
    CHECK(located);
    auto* timeline=event->findChild<QTableView*>("eventTimelineTable");
    CHECK(timeline&&QTest::qWaitFor([&]{return timeline->currentIndex().isValid();},3000));
    auto seq=samples->item(sampleRow,5)->text().toULongLong();
    CHECK(timeline->currentIndex().data(Qt::UserRole).toULongLong()==seq);
    tab(details,1);CHECK(links->rowCount()>0);cell(links,0);
    auto selected=J::parse(links->item(0,0)->data(Qt::UserRole).toString().toStdString());
    mouse(target);
    CHECK(QTest::qWaitFor([&]{return event->property("eventOriginalVerified").toBool()&&status->text().contains("已核验并定位")&&
        timeline->currentIndex().data(Qt::UserRole).toULongLong()==selected.at("target_event_seq").get<qulonglong>();},15000));
    if(auto shot=qEnvironmentVariable("SVUT_P07_LINK_SHOT");!shot.isEmpty())CHECK(w.grab().save(shot));
    // Change original file after inspect; exact locator must refuse instead of
    // selecting a different event using a coincident local tick.
    tab(details,0);cell(samples,sampleRow);put(raw,original+"\nchanged original physical bytes\n");mouse(jump);
    CHECK(QTest::qWaitFor([&]{return status->text().contains("没有跳转")&&!event->property("eventOriginalVerified").toBool();},15000));
    put(raw,original);
    // Actual reviewed phase edit via real table F2, preview and explicit apply
    // on private copy only. No raw log is re-run by the UI.
    tab(mode,1);auto* read=panel->findChild<QPushButton*>("multiclockReadConfig");
    auto* config=panel->findChild<QTableWidget*>("multiclockConfig");auto* preview=panel->findChild<QPushButton*>("multiclockPreview");
    auto* apply=panel->findChild<QPushButton*>("multiclockApply");auto* diff=panel->findChild<QPlainTextEdit*>("multiclockDiff");
    auto* cfgState=panel->findChild<QLabel*>("multiclockConfigStatus");CHECK(read&&config&&preview&&apply&&diff&&cfgState);
    mouse(read);CHECK(QTest::qWaitFor([&]{return config->rowCount()==3&&preview->isEnabled();},15000));
    CHECK(config->item(1,5)->text()=="1250000");const auto before=bytes(project+"/svut.project.json");
    editCell(config,1,5,"3750000");mouse(preview);
    CHECK(QTest::qWaitFor([&]{return apply->isEnabled()&&!diff->toPlainText().isEmpty();},20000));
    CHECK(bytes(project+"/svut.project.json")==before&&cfgState->text().contains("未写入"));
    if(auto shot=qEnvironmentVariable("SVUT_P07_CONFIG_SHOT");!shot.isEmpty())CHECK(w.grab().save(shot));
    mouse(apply);
    CHECK(QTest::qWaitFor([&]{return bytes(project+"/svut.project.json")!=before;},20000));
    CHECK(J::parse(bytes(project+"/svut.project.json").toStdString()).at("clock_domains").at(1).at("phase_fs")=="3750000");
    qInfo()<<"P07 real mounted menu/domain/actual raw event/link target/stale refusal and reviewed phase apply PASS";
}
