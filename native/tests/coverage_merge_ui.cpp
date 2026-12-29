// Mounted Studio C04 route: real mouse/keyboard, real previously generated
// original capsules and source event; never invoke a button handler directly.
#include "gui/window.hpp"
#include "gui/coverage_merge_panel.hpp"
#include <QtWidgets>
#include <QtTest>
#include <QCryptographicHash>
#include <QDirIterator>
using namespace svut::desktop;
using J=nlohmann::json;
#define CHECK(x) do{if(!(x))qFatal("C04 UI line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray bytes(const QString& p){QFile f(p);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
QString str(const J& j,const char* k){return QString::fromStdString(j.at(k).get<std::string>());}
void copyTree(const QString& from,const QString& to){
    CHECK(QDir().mkpath(to));QDirIterator it(from,QDir::Files|QDir::NoDotAndDotDot,QDirIterator::Subdirectories);
    while(it.hasNext()){auto p=it.next();auto rel=QDir(from).relativeFilePath(p);auto dest=to+"/"+rel;
        CHECK(!QFileInfo(p).isSymLink()&&QDir().mkpath(QFileInfo(dest).absolutePath())&&QFile::copy(p,dest));}
}
void exposeHit(QWidget* w,const QPoint& hit){
    CHECK(w);
    for(auto* p=w->parentWidget();p;p=p->parentWidget())if(auto* area=qobject_cast<QScrollArea*>(p)){
        if(!w->visibleRegion().contains(hit)&&(area->verticalScrollBar()->maximum()>0||area->horizontalScrollBar()->maximum()>0)){
            CHECK(area->widget());auto pos=w->mapTo(area->widget(),hit);area->ensureVisible(pos.x(),pos.y(),8,8);QTest::qWait(20);
        }
    }
    QTest::qWait(40);
}
void exactHit(QWidget* w,const QPoint& point,const QString& desc){
    exposeHit(w,point);
    auto valid=[&]{auto* hit=QApplication::widgetAt(w->mapToGlobal(point));return w->isVisible()&&w->isEnabled()&&
        w->visibleRegion().contains(point)&&hit&&(hit==w||w->isAncestorOf(hit));};
    if(!QTest::qWaitFor(valid,1200)){
        auto* hit=QApplication::widgetAt(w->mapToGlobal(point));
        qCritical()<<"C04 inaccessible"<<desc<<w->objectName()<<w->rect()<<w->visibleRegion()<<"local"<<point<<"global"<<w->mapToGlobal(point)
            <<"window"<<w->window()->frameGeometry()<<"screen"<<w->screen()->geometry()<<"actual"<<(hit?hit->objectName():"null")<<(hit?hit->metaObject()->className():"null");
        for(auto* p=w;p;p=p->parentWidget())qCritical()<<"C04 ancestor"<<p->objectName()<<p->metaObject()->className()<<p->geometry()<<p->minimumSize()<<p->visibleRegion();
        if(auto s=qEnvironmentVariable("SVUT_C04_RED_SHOT");!s.isEmpty())w->window()->grab().save(s);
        CHECK(false);
    }
}
void mouse(QWidget* w){
    CHECK(w&&!w->rect().isEmpty());auto center=w->rect().center();exactHit(w,center,w->objectName());
    QTest::mouseClick(w,Qt::LeftButton,{},center);
}
void type(QLineEdit* w,const QString& s){mouse(w);QTest::keyClick(w,Qt::Key_A,Qt::ControlModifier);
    QApplication::clipboard()->setText(s);QTest::keyClick(w,Qt::Key_V,Qt::ControlModifier);CHECK(w->text()==s);}
void pick(QTableWidget* t,int r){
    auto* i=t->item(r,0);CHECK(i);t->scrollToItem(i,QAbstractItemView::PositionAtCenter);QTest::qWait(35);
    auto rect=t->visualItemRect(i).intersected(t->viewport()->rect());CHECK(!rect.isEmpty());
    const auto point=rect.center();exactHit(t->viewport(),point,t->objectName()+" row "+QString::number(r));
    CHECK(t->itemAt(point)==i&&QApplication::widgetAt(t->viewport()->mapToGlobal(point))==t->viewport());
    QTest::mouseClick(t->viewport(),Qt::LeftButton,{},point);CHECK(t->currentRow()==r);
}
void tab(QTabWidget* tabs,int index){
    auto* bar=tabs->tabBar();auto rect=bar->tabRect(index).intersected(bar->rect());CHECK(!rect.isEmpty());
    auto point=rect.center();exactHit(bar,point,tabs->objectName()+" tab "+QString::number(index));
    CHECK(bar->tabAt(point)==index&&QApplication::widgetAt(bar->mapToGlobal(point))==bar);
    QTest::mouseClick(bar,Qt::LeftButton,{},point);CHECK(tabs->currentIndex()==index);QTest::qWait(35);
}
void fold(QGroupBox* box){
    QStyleOptionGroupBox opt;opt.initFrom(box);opt.text=box->title();opt.rect=box->rect();
    opt.subControls=QStyle::SC_GroupBoxCheckBox|QStyle::SC_GroupBoxLabel|QStyle::SC_GroupBoxFrame;
    opt.state|=box->isChecked()?QStyle::State_On:QStyle::State_Off;
    auto indicator=box->style()->subControlRect(QStyle::CC_GroupBox,&opt,QStyle::SC_GroupBoxCheckBox,box);
    CHECK(!indicator.isEmpty());auto point=indicator.center();exactHit(box,point,"capture fold indicator");
    CHECK(QApplication::widgetAt(box->mapToGlobal(point))==box);bool before=box->isChecked();
    QTest::mouseClick(box,Qt::LeftButton,{},point);CHECK(box->isChecked()!=before);QTest::qWait(40);
}
}
int main(int argc,char** argv){
    CHECK(argc==3);QTemporaryDir temp;CHECK(temp.isValid());
#ifdef Q_OS_UNIX
    qputenv("XDG_DATA_HOME",QFile::encodeName(temp.filePath("data")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(temp.filePath("config")));
#endif
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.filePath("settings"));
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    auto fixture=J::parse(bytes(QString::fromUtf8(argv[2])).toStdString());
    const auto project=str(fixture,"project");
    const auto cap1=temp.filePath("真实包一"),cap2=temp.filePath("真实包二"),duplicate=temp.filePath("重复包");
    copyTree(QString::fromStdString(fixture.at("capsules")[0].get<std::string>()),cap1);
    copyTree(QString::fromStdString(fixture.at("capsules")[1].get<std::string>()),cap2);
    copyTree(cap1,duplicate);
    const auto screen=QApplication::primaryScreen()->availableGeometry();
    Window w;w.move(screen.topLeft());w.resize(std::min(1100,screen.width()),std::min(760,screen.height()));w.show();w.openProject(project);
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==project;},15000));
    // Enter via real verification menu. Offscreen popup receives ordinary
    // keyboard navigation after the real menu click and hit check.
    auto* action=w.findChild<QAction*>("coverageMergeAction");CHECK(action);
    QMenu* menu=nullptr;for(auto* m:w.findChildren<QMenu*>())if(m->actions().contains(action)){menu=m;break;}
    auto* bar=w.findChild<QMenuBar*>("studioMenu");CHECK(menu&&bar&&bar->actions().contains(menu->menuAction()));
    auto mp=bar->actionGeometry(menu->menuAction()).center();exactHit(bar,mp,"verify menu");
    QTest::mouseClick(bar,Qt::LeftButton,{},mp);CHECK(QTest::qWaitFor([&]{return menu->isVisible()&&action->isEnabled();},3000));
    QTest::qWait(QApplication::doubleClickInterval()+50);auto ap=menu->actionGeometry(action).center();
    CHECK(menu->visibleRegion().contains(ap)&&menu->actionAt(ap)==action&&QApplication::activePopupWidget()==menu);
    CHECK(QApplication::widgetAt(menu->mapToGlobal(ap))==menu);
    QTest::keyClick(menu,Qt::Key_Home);for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=action;i++)QTest::keyClick(menu,Qt::Key_Down);
    CHECK(menu->activeAction()==action);QTest::keyClick(menu,Qt::Key_Return);
    CoverageMergePanel* panel=nullptr;
    CHECK(QTest::qWaitFor([&]{panel=dynamic_cast<CoverageMergePanel*>(w.findChild<QWidget*>("coverageMergePanel"));return panel&&panel->isVisible();},8000));
    auto* tabs=w.findChild<QTabWidget*>("coverageWorkspaceTabs");CHECK(tabs&&tabs->currentWidget()==panel);
    auto* input=panel->findChild<QLineEdit*>("coverageMergeImportPath");
    auto* add=panel->findChild<QPushButton*>("coverageMergeAdd");auto* summarize=panel->findChild<QPushButton*>("coverageMergeSummarize");
    auto* imported=panel->findChild<QListWidget*>("coverageMergeCapsules");auto* groups=panel->findChild<QTableWidget*>("coverageMergeGroups");
    auto* points=panel->findChild<QTableWidget*>("coverageMergePoints");auto* tasks=panel->findChild<QTableWidget*>("coverageMergeTasks");
    auto* jump=panel->findChild<QPushButton*>("coverageMergeFirstHit");auto* detail=panel->findChild<QTabWidget*>("coverageMergeDetails");
    auto* state=panel->findChild<QLabel*>("coverageMergeStatus");CHECK(input&&add&&summarize&&imported&&groups&&points&&tasks&&jump&&detail&&state);
    auto append=[&](const QString& p){type(input,p);mouse(add);};
    append(cap1);append(cap2);append(duplicate);CHECK(imported->count()==3&&groups->rowCount()==0);
    mouse(summarize);CHECK(QTest::qWaitFor([&]{return summarize->isEnabled()&&groups->rowCount()==1;},30000));
    CHECK(panel->lastResult().at("unique_runs")==2&&panel->lastResult().at("duplicate_runs")==1);
    CHECK(groups->item(0,5)->text().contains("完整"));pick(groups,0);
    tab(detail,1);CHECK(tasks->rowCount()==2);
    QSet<QString> seedNames;for(int r=0;r<tasks->rowCount();r++)seedNames.insert(tasks->item(r,1)->text());
    CHECK(seedNames==QSet<QString>({"00042","42"}));
    tab(detail,0);int target=-1;
    for(int i=0;i<points->rowCount();i++)if(points->item(i,0)->text()=="target_min2")target=i;
    CHECK(target>=0&&points->item(target,3)->text()=="2"&&points->item(target,4)->text()=="2");
    pick(points,target);CHECK(jump->isEnabled());
    if(auto s=qEnvironmentVariable("SVUT_C04_MERGE_SHOT");!s.isEmpty())CHECK(w.grab().save(s));
    w.move(screen.topLeft());w.resize(std::min(800,screen.width()),std::min(560,screen.height()));QTest::qWait(100);pick(points,target);
    if(auto s=qEnvironmentVariable("SVUT_C04_NARROW_SHOT");!s.isEmpty())CHECK(w.grab().save(s));
    mouse(jump);
    auto* event=panel->findChild<QWidget*>("coverageMergeEvent");
    CHECK(QTest::qWaitFor([&]{return event&&event->isVisible()&&event->property("eventOriginalVerified").toBool()&&state->text().contains("已核验并定位");},30000));
    auto* timeline=event->findChild<QTableView*>("eventTimelineTable");CHECK(timeline&&QTest::qWaitFor([&]{return timeline->isVisible()&&timeline->currentIndex().isValid();},2000));
    auto locator=fixture.at("locator");
    CHECK(event->property("eventRunId").toString()==str(locator,"run_id")&&event->property("eventTaskId").toString()==str(locator,"task_id"));
    CHECK(event->property("eventSourceSha256").toString()==str(locator,"raw_sha256"));
    if(auto s=qEnvironmentVariable("SVUT_C04_LOCATOR_SHOT");!s.isEmpty())CHECK(w.grab().save(s));
    // Mutate the exact retained source AFTER the successful summary. The
    // first-hit action must revalidate, clear the prior index, and refuse.
    QString used;
    for(auto cap:{cap1,cap2})if(J::parse(bytes(cap+"/manifest.json").toStdString()).at("capsule_sha256")==locator.at("capsule_sha256"))used=cap;
    CHECK(!used.isEmpty());auto raw=used+"/"+str(locator,"raw_file");auto old=bytes(raw);
    auto edit=[&](const QByteArray& b){QFile f(raw);CHECK(f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(b)==b.size());};
    tab(detail,0);pick(points,target);edit(old+"\nchanged after real summary\n");mouse(jump);
    bool refused=QTest::qWaitFor([&]{return jump->isEnabled()&&state->text().contains("核验未通过");},10000);
    edit(old);CHECK(refused&&!event->property("eventOriginalVerified").toBool()&&bytes(raw)==old&&panel->isVisible());
    // Real failed task and incompatible configuration(s) remain separate.
    const auto failure=temp.filePath("失败任务");copyTree(str(fixture,"failed"),failure);append(failure);
    for(const auto& x:fixture.at("incompatible")){auto p=temp.filePath("异配-"+QString::number(imported->count()));copyTree(QString::fromStdString(x.get<std::string>()),p);append(p);}
    mouse(summarize);CHECK(QTest::qWaitFor([&]{return summarize->isEnabled()&&groups->rowCount()>0;},30000));
    CHECK(!panel->lastResult().at("complete").get<bool>()&&groups->rowCount()==1+int(fixture.at("incompatible").size()));
    bool incomplete=false;for(int i=0;i<groups->rowCount();i++)if(groups->item(i,5)->text().contains("部分"))incomplete=true;CHECK(incomplete);
    // Explicit capture after user opens inline controls; no background run.
    auto* capture=panel->findChild<QPushButton*>("coverageMergeCapture");CHECK(capture);
    auto* captureBox=qobject_cast<QGroupBox*>(capture->parentWidget()->parentWidget());CHECK(captureBox&&captureBox->isCheckable());
    fold(captureBox);CHECK(QTest::qWaitFor([&]{return captureBox->isChecked()&&capture->isVisible();},1000));
    auto* origin=panel->findChild<QLineEdit*>("coverageMergeOrigin");auto* destination=panel->findChild<QLineEdit*>("coverageMergeDestination");
    type(origin,str(fixture,"original_receipt"));auto output=temp.filePath("鼠标冻结包");type(destination,output);
    auto beforeCount=imported->count();mouse(capture);CHECK(QTest::qWaitFor([&]{return imported->count()==beforeCount+1&&QFileInfo(output+"/manifest.json").isFile();},30000));
    CHECK(panel->lastResult().is_null()); // source captured and joined, not silently merged
    qInfo()<<"C04 mounted actual mouse import, duplicate, exact raw first hit/stale refusal, failure/incompatible and explicit capture PASS";
}
