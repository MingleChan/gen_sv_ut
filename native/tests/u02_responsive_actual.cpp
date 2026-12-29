#include "ux02_visible_routes.hpp"
// U02: real Studio smoke workflow under measured Qt logical viewport and DPI.
// The only backend adapter runs the previously built physical Verilator fixture.
// No commercial EDA, native Windows, or physical-monitor claim.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/run_history.hpp"
#include "gui/trust_hud.hpp"
#include "sim/judge.hpp"
#include "core/sv_text.hpp"
#include <QtTest>
#include <QtWidgets>
#include <QUuid>
#include <QCryptographicHash>
#include <filesystem>
#include <cmath>
using namespace svut::desktop;
using J=nlohmann::json;
#define CHECK(x) do{if(!(x))qFatal("U02 actual line %d: %s",__LINE__,#x);}while(false)
namespace{
QString q(const std::string& s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
QString str(const J& j,const char* k){return q(j.at(k).get<std::string>());}
QByteArray bytes(const QString& p){QFile file(p);CHECK(file.open(QIODevice::ReadOnly));return file.readAll();}
J json(const QString& p){return J::parse(bytes(p).toStdString());}
void put(const QString& p,const QByteArray& b){QFile file(p);CHECK(file.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&file.write(b)==b.size());}
void exposeHit(QWidget* w,const QPoint& hit){
 CHECK(w);for(auto* p=w->parentWidget();p;p=p->parentWidget())if(auto* area=qobject_cast<QScrollArea*>(p)){
    if(!w->visibleRegion().contains(hit)&&(area->verticalScrollBar()->maximum()>0||area->horizontalScrollBar()->maximum()>0)){
        CHECK(area->widget());const auto pos=w->mapTo(area->widget(),hit);area->ensureVisible(pos.x(),pos.y(),6,6);QTest::qWait(15);
    } // a zero-range inner scroll can still be clipped by an outer scroll; final actual hit remains mandatory
 }
 QTest::qWait(40);
}
void expose(QWidget* w){CHECK(w);exposeHit(w,w->rect().center());}
void actualMouse(QWidget* w){
 expose(w);CHECK(w->isVisible()&&w->isEnabled()&&!w->rect().isEmpty());const auto p=w->rect().center();auto got=QApplication::widgetAt(w->mapToGlobal(p));
 if(got!=w||!w->visibleRegion().contains(p)){
    qCritical()<<"U02 inaccessible"<<w->objectName()<<w->rect()<<w->visibleRegion()<<"window"<<w->window()->size()<<"screen"<<w->screen()->geometry()<<w->devicePixelRatioF()<<"got"<<(got?got->objectName():"null");
    auto path=qEnvironmentVariable("SVUT_U02_SCREENSHOT_DIR");if(!path.isEmpty())w->window()->grab().save(QDir(path).filePath("red-"+w->objectName()+".png"));
 }
 CHECK(got==w&&w->visibleRegion().contains(p));QTest::mouseClick(w,Qt::LeftButton,{},p);
}
void reachable(QWidget* w){
 expose(w);CHECK(w&&w->isVisible());const auto hit=w->rect().center();auto* actual=QApplication::widgetAt(w->mapToGlobal(hit));
 if(!w->visibleRegion().contains(hit)||actual!=w){qCritical()<<"U02 clipped coverage action"<<w->objectName()<<w->geometry()<<w->visibleRegion()<<"actual"<<(actual?actual->objectName():"null");if(auto dir=qEnvironmentVariable("SVUT_U02_SCREENSHOT_DIR");!dir.isEmpty())w->window()->grab().save(QDir(dir).filePath("red-"+w->objectName()+".png"));}
 CHECK(w->visibleRegion().contains(hit)&&actual==w);
}
void fold(QGroupBox* box){
 expose(box);CHECK(box&&box->isCheckable()&&box->isVisible());QStyleOptionGroupBox option;option.initFrom(box);option.text=box->title();option.rect=box->rect();option.subControls=QStyle::SC_GroupBoxCheckBox|QStyle::SC_GroupBoxLabel|QStyle::SC_GroupBoxFrame;option.state|=box->isChecked()?QStyle::State_On:QStyle::State_Off;
 auto indicator=box->style()->subControlRect(QStyle::CC_GroupBox,&option,QStyle::SC_GroupBoxCheckBox,box);auto p=indicator.center();exposeHit(box,p);CHECK(!indicator.isEmpty()&&box->visibleRegion().contains(p)&&QApplication::widgetAt(box->mapToGlobal(p))==box);bool before=box->isChecked();QTest::mouseClick(box,Qt::LeftButton,{},p);CHECK(box->isChecked()!=before);QTest::qWait(40);
}
void actualItem(QTreeWidget* table,QTreeWidgetItem* row){
 CHECK(table&&row);expose(table);table->scrollToItem(row);QTest::qWait(35);auto rect=table->visualItemRect(row).intersected(table->viewport()->rect()).intersected(table->viewport()->visibleRegion().boundingRect());
 const auto global=table->viewport()->mapToGlobal(rect.center());auto* hit=QApplication::widgetAt(global);
 if(rect.isEmpty()||table->itemAt(rect.center())!=row||hit!=table->viewport()){
    qCritical()<<"U02 inaccessible tree item"<<table->objectName()<<"visual"<<table->visualItemRect(row)<<"viewport"<<table->viewport()->rect()<<"visible"<<table->viewport()->visibleRegion()<<"intersection"<<rect<<"global"<<global<<"actual"<<(hit?hit->objectName():"null")<<"actual class"<<(hit?hit->metaObject()->className():"null");
    for(auto* p=static_cast<QWidget*>(table);p;p=p->parentWidget())qCritical()<<"U02 ancestor"<<p->objectName()<<p->metaObject()->className()<<p->geometry()<<p->minimumSize()<<p->visibleRegion();
    if(auto dir=qEnvironmentVariable("SVUT_U02_SCREENSHOT_DIR");!dir.isEmpty())table->window()->grab().save(QDir(dir).filePath("red-tree-"+table->objectName()+".png"));
 }
 CHECK(!rect.isEmpty()&&table->itemAt(rect.center())==row&&hit==table->viewport());QTest::mouseClick(table->viewport(),Qt::LeftButton,{},rect.center());CHECK(table->currentItem()==row);
}
void actualTab(QTabWidget* tabs,int i){
 CHECK(tabs&&tabs->isVisible()&&i<tabs->count());auto* b=tabs->tabBar();
 // A real compact drawer transition queues the tab-bar reflow. The tab
 // rectangle before exposeHit's event-loop wait can be the prior scroll
 // offset (negative x). Re-measure the actual target after layout settles;
 // never reuse the old pixel or substitute a direct tab selection.
 auto p=b->tabRect(i).center();exposeHit(b,p);p=b->tabRect(i).center();exposeHit(b,p);
 p=b->tabRect(i).center();auto* actual=QApplication::widgetAt(b->mapToGlobal(p));
 const auto physicallyHits=[&]{return b->tabAt(p)==i&&b->visibleRegion().contains(p)&&actual==b&&b->screen()->availableGeometry().contains(b->mapToGlobal(p));};
 if(!physicallyHits()){
    qCritical()<<"U02 inaccessible tab"<<tabs->objectName()<<i<<tabs->tabText(i)<<"rect"<<b->tabRect(i)<<"bar"<<b->rect()<<"visible"<<b->visibleRegion()<<"global"<<b->mapToGlobal(p)<<"hit"<<(actual?actual->objectName():"null")<<(actual?actual->metaObject()->className():"null");
    for(auto* parent=static_cast<QWidget*>(b);parent;parent=parent->parentWidget())qCritical()<<"U02 tab ancestor"<<parent->objectName()<<parent->metaObject()->className()<<parent->geometry()<<parent->visibleRegion();
    if(auto dir=qEnvironmentVariable("SVUT_U02_SCREENSHOT_DIR");!dir.isEmpty())tabs->window()->grab().save(QDir(dir).filePath("red-tab-"+tabs->objectName()+"-"+QString::number(i)+".png"));
 }
 CHECK(physicallyHits());QTest::mouseClick(b,Qt::LeftButton,{},p);CHECK(tabs->currentIndex()==i);QTest::qWait(35);
}
void screenshot(Window& w,const QString& name){
 const auto dir=qEnvironmentVariable("SVUT_U02_SCREENSHOT_DIR");auto screen=w.screen();CHECK(screen);
 auto p=w.grab();CHECK(std::abs(p.devicePixelRatio()-w.devicePixelRatioF())<0.02&&std::abs(p.width()-w.width()*w.devicePixelRatioF())<=2&&std::abs(p.height()-w.height()*w.devicePixelRatioF())<=2);
 qInfo()<<"U02 actual"<<name<<"screen"<<screen->name()<<screen->availableGeometry()<<"window"<<w.frameGeometry()<<"DPR"<<w.devicePixelRatioF()<<"pixels"<<p.size();
 CHECK(screen->availableGeometry().contains(w.frameGeometry()));if(!dir.isEmpty())CHECK(QDir().mkpath(dir)&&p.save(QDir(dir).filePath(name+".png")));
}
void selectRun(const QString& project,QTreeWidget* rows,const QString& run){
 const auto records=readRunHistory(project);for(int i=0;i<rows->topLevelItemCount();++i){auto row=rows->topLevelItem(i);const auto n=row->data(0,Qt::UserRole).toInt();
    if(n>=0&&n<records.entries.size()&&records.entries[n].summary.request.runId==run){actualItem(rows,row);return;}}
 CHECK(false);
}
void stateTheme(Window& w,bool dark){
 auto* b=w.findChild<QPushButton*>("theme");CHECK(b);for(int i=0;i<3&&!b->toolTip().startsWith(dark?"深色":"浅色");++i)actualMouse(b);CHECK(b->toolTip().startsWith(dark?"深色":"浅色"));
}
void navPort(Window& w){
 auto* list=w.findChild<QListWidget*>("navigation");auto* pane=w.findChild<QWidget*>("workspacePane");CHECK(list&&pane);
 if(!list->isVisible())actualMouse(w.findChild<QPushButton*>("navFold"));
 CHECK(QTest::qWaitFor([&]{return list->isVisible()&&list->viewport()->height()>35&&!list->viewport()->visibleRegion().isEmpty();},3000));
 if(w.width()<1050)CHECK(!pane->isVisible());
 // Opening the drawer and theme repolish can queue a splitter/viewport
 // relayout. Wait for real geometry, scroll the desired row, then ACTUALLY
 // verify target hit; never call selectPage or click hidden items.
 QTest::qWait(60);
 for(int i=0;i<list->count();++i){auto* row=list->item(i);if(row->data(Qt::UserRole).toInt()!=Ports)continue;
    list->scrollToItem(row,QAbstractItemView::PositionAtCenter);QTest::qWait(50);
    const auto rect=list->visualItemRect(row).intersected(list->viewport()->rect()).intersected(list->viewport()->visibleRegion().boundingRect());
    const auto global=list->viewport()->mapToGlobal(rect.center());auto* hit=QApplication::widgetAt(global);
    if(rect.isEmpty()||list->itemAt(rect.center())!=row||hit!=list->viewport()){
        qCritical()<<"U02 inaccessible nav row"<<row->text()<<"current"<<(list->currentItem()?list->currentItem()->text():QString())<<"visual"<<list->visualItemRect(row)<<"viewport"<<list->viewport()->rect()<<"visible"<<list->viewport()->visibleRegion()<<"scroll"<<list->verticalScrollBar()->value()<<list->verticalScrollBar()->maximum()<<"global"<<global<<"actual"<<(hit?hit->objectName():"null")<<(hit?hit->metaObject()->className():"null");
        for(auto* p=static_cast<QWidget*>(list);p;p=p->parentWidget())qCritical()<<"U02 nav ancestor"<<p->objectName()<<p->metaObject()->className()<<p->geometry()<<p->visibleRegion();
        if(auto dir=qEnvironmentVariable("SVUT_U02_SCREENSHOT_DIR");!dir.isEmpty())w.grab().save(QDir(dir).filePath("red-navigation-ports.png"));
    }
    CHECK(!rect.isEmpty()&&list->itemAt(rect.center())==row&&hit==list->viewport()&&list->viewport()->visibleRegion().contains(rect.center()));QTest::mouseClick(list->viewport(),Qt::LeftButton,{},rect.center());CHECK(w.currentPage()==Ports);
    if(w.width()<1050)CHECK(QTest::qWaitFor([&]{return !list->isVisible()&&pane->isVisible();},3000));
    return;
 }
 CHECK(false);
}
void keyboardRail(Window& w,const QString& tag){
 if(w.width()>=1050)return;
 auto* list=w.findChild<QListWidget*>("navigation");auto* pane=w.findChild<QWidget*>("workspacePane");CHECK(list&&pane&&!list->isVisible()&&pane->isVisible());
 // A separate deliberate Ctrl+B session preserves keyboard traversal and
 // Ctrl+F without permanently consuming the ordinary narrow work area.
 w.activateWindow();CHECK(QTest::qWaitForWindowActive(&w));
 QTest::keyClick(&w,Qt::Key_B,Qt::ControlModifier);
 CHECK(QTest::qWaitFor([&]{return list->isVisible()&&pane->isVisible()&&list->hasFocus();},3000));
 QTest::keyClick(list,Qt::Key_Down);
 CHECK(QTest::qWaitFor([&]{return w.currentPage()==Parameters&&list->viewport()->rect().contains(list->visualItemRect(list->currentItem()));},3000));
 QTest::keyClick(list,Qt::Key_Up);
 CHECK(QTest::qWaitFor([&]{return w.currentPage()==Ports&&list->viewport()->rect().contains(list->visualItemRect(list->currentItem()));},3000));
 QTest::keyClick(list,Qt::Key_F,Qt::ControlModifier);
 auto* filter=w.findChild<QLineEdit*>("filter");
 CHECK(filter&&QTest::qWaitFor([&]{return filter->hasFocus()&&filter->isVisible()&&pane->isVisible()&&list->isVisible();},3000));
 screenshot(w,tag+"-keyboard-rail");
 QTest::keyClick(filter,Qt::Key_B,Qt::ControlModifier);
 CHECK(QTest::qWaitFor([&]{return !list->isVisible()&&pane->isVisible()&&w.currentPage()==Ports;},3000));
}
}
int main(int argc,char** argv){
 CHECK(argc==3);QTemporaryDir tmp;CHECK(tmp.isValid());
 qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
 QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.filePath("preferences"));
 QApplication app(argc,argv);const auto cli=QFileInfo(app.arguments()[1]).absoluteFilePath();
 const auto descriptor=json(app.arguments()[2]);const auto f=descriptor.contains("primary")?descriptor.at("primary"):descriptor;
 const auto project=tmp.filePath("工程验证-Long-Module-Name-0123456789-ABCDEFGHIJKLMNOPQRSTUVWXYZ"),simulator=str(f,"simulator"),seed=QString("00042"),tc=QString("tc_sanity"),task=tc+"_"+seed;
 CHECK(QFileInfo(simulator).isExecutable());std::filesystem::copy(svut::sv::path_from_utf8(str(f,"project").toStdString()),svut::sv::path_from_utf8(project.toUtf8().toStdString()),std::filesystem::copy_options::recursive);
 const auto run=QUuid::createUuid().toString(QUuid::WithoutBraces),dir="run-"+run;
 const auto make=tmp.filePath("make"),uvs=tmp.filePath("uvs");
 put(uvs,"#!/bin/sh\necho 'controlled actual Verilator backend adapter'\nexit 0\n");
 put(make,R"sh(#!/bin/sh
set -eu
run=${SVUT_EVENT_RUN:-}
for a do
 case "$a" in LOG_DIR=*) log=${a#*=};; TC=*) tc=${a#*=};; SEED=*) seed=${a#*=};; E03_RUN_ID=*) run=${a#*=};; esac
done
: "${run:?original run required}" "${tc:?case required}" "${seed:?seed required}" "${log:?log directory required}"
mkdir -p "$log"
"$SVUT_TEST_ACTUAL_BINARY" +CASE=funnel +MAX_ERR=1000 "+SVUT_EVENT_RUN=$run" "+SVUT_EVENT_TASK=${tc}_${seed}" > "$log/sim_${tc}_${seed}.log" 2>&1
)sh");
 for(auto p:{make,uvs})CHECK(QFile::setPermissions(p,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
 qputenv("PATH",QFile::encodeName(tmp.path())+":"+qgetenv("PATH"));qputenv("SVUT",QFile::encodeName(cli));qputenv("SVUT_TEST_ACTUAL_BINARY",QFile::encodeName(simulator));
 qputenv("SVUT_QUALIFICATION","LIMITED");qputenv("SVUT_SMOKE","0");qputenv("SVUT_STALE_REASON","");qputenv("MODE","normal");
 auto env=studioRunEnvironment();env.insert("SVUT_EVENT_RUN",run);env.insert("SVUT_RUN_EVENTS",run);
 QProcess worker;worker.setProcessEnvironment(env);worker.setWorkingDirectory(project+"/sim");worker.start(cli,{"uvs","regress",make,"log/"+dir,"elastic_pipe","1",tc,seed,"0","0","17","NEVER_MATCH"});
 CHECK(worker.waitForStarted(10000)&&worker.waitForFinished(60000)&&worker.exitStatus()==QProcess::NormalExit&&worker.exitCode()==1);
 const auto archive=project+"/sim/log/"+dir,log=archive+"/sim_"+task+".log";const auto raw=bytes(log);CHECK(raw.contains("[C01_PHYSICAL] OFFER=100 ACCEPT=70 COMPLETE=70 ABORT=30"));
 const auto digest=QCryptographicHash::hash(raw,QCryptographicHash::Sha256);
 std::string actualDigest;auto original=svut::judge::read_task(svut::sv::path_from_utf8(archive.toStdString()),tc.toStdString(),seed.toStdString(),run.toStdString(),&actualDigest);
 CHECK(actualDigest==digest.toHex().toStdString()&&J::parse(original.json()).at("audit")=="FAIL");
 QProcess read;read.start(cli,{"coverage","analyze",project,log,"--run",run,"--task",task,"--log-sha256",QString::fromLatin1(digest.toHex()),"--proof-dir",archive,"--case",tc,"--seed",seed});
 CHECK(read.waitForStarted(10000)&&read.waitForFinished(60000)&&read.exitCode()==0);auto result=J::parse(read.readAllStandardOutput().toStdString());
 J first;for(const auto& p:result.at("points"))if(p.at("id")=="target_cross")first=p.at("stimulated").at("first");CHECK(first.is_object()&&first.at("event_seq").is_number_unsigned());const auto expected=QString::number(first.at("event_seq").get<qulonglong>());
 RunHistoryEntry entry;entry.at=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);entry.state="实际受控 Verilator 回归";entry.exitCode=1;
 auto& req=entry.summary.request;req.runId=run;req.target="regress";req.kind=RunKind::Regression;req.transactions="17";req.pairs={{tc,seed}};req.requestedJobs=req.effectiveJobs=1;
 entry.summary.tasks={{{tc,seed},TaskState::Failed,true,1,original}};entry.summary.counts.tasks=entry.summary.counts.completed=entry.summary.counts.unpassed=1;entry.summary.counts.collected=true;entry.summary.process=ProcessDisposition::Nonzero;
 entry.source=captureSource(project,runProfile("normal",false,false));entry.proof.directory=dir;entry.proof.logs.insert(dir+"/sim_"+task+".log",digest);CHECK(persistRunHistory(project,entry));
 Window w;w.show();w.openProject(project);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==project;},10000));
 auto* strip=w.findChild<QWidget*>("taskWorkspace");CHECK(strip);auto context=[&]{return strip->property("workspaceSelection").toMap();};auto stage=[&](int n){const int p[]={Overview,Instructions,Stimulus,Regression,History,Regression};CHECK(ux02_routes::nav(w,p[n],n));CHECK(strip->property("workspaceStage").toInt()==n);};
 auto screens=QGuiApplication::screens();CHECK(!screens.empty());int children=0;QVariantMap migrationContext;
 for(auto* screen:screens){
    w.windowHandle()->setScreen(screen);w.move(screen->availableGeometry().topLeft()+QPoint(4,4));
    CHECK(QTest::qWaitFor([&]{return w.screen()==screen&&std::abs(w.devicePixelRatioF()-screen->devicePixelRatio())<0.02;},3000));
    // Run the requested logical viewport (screen minus decoration), not an
    // oversized test client on a smaller virtual monitor. Moving between DPI
    // screens itself is checked before any resize on later screens.
    if(screen==screens.front())w.resize(screen->availableGeometry().size()-QSize(16,44));
    QTest::qWait(100);CHECK(screen->availableGeometry().contains(w.frameGeometry())&&w.project()==project);
    CHECK(qAbs(w.property("studioIconDpr").toDouble()-w.devicePixelRatioF())<0.02);
    if(!migrationContext.isEmpty())for(auto key:{"run","task","seed","eventSeq","domain","channel","transaction","beat","field","windowFirst","windowLast"})CHECK(context().value(key)==migrationContext.value(key));
    for(bool dark:{false,true}){
       stateTheme(w,dark);const auto tag=screen->name()+(dark?"-dark":"-light");
       // Three-layout behavior must be reachable by actual navigation and
       // useful controls; no test-only selectPage(). Numeric/font postcondition
       // catches old default table formatting even where geometry happens to fit.
       navPort(w);keyboardRail(w,tag);auto inspector=w.findChild<QWidget*>("inspector");auto table=w.findChild<QTableView*>("workingTable");auto toggle=w.findChild<QPushButton*>("toggleInfo");CHECK(inspector&&table&&toggle&&table->isVisible());
       if(w.width()>=1500){CHECK(inspector->isVisible()&&w.property("responsiveTier")=="wide");}
       else if(w.width()<1050){CHECK(w.property("responsiveTier")=="compact"&&!inspector->isVisible()&&toggle->text().contains("详情"));actualMouse(toggle);CHECK(inspector->isVisible()&&!table->isVisible());actualMouse(toggle);CHECK(!inspector->isVisible()&&table->isVisible());}
       else{CHECK(w.property("responsiveTier")=="medium"&&toggle->text().contains("详情抽屉"));if(inspector->isVisible()){CHECK(inspector->width()<=340);actualMouse(toggle);CHECK(!inspector->isVisible());}actualMouse(toggle);CHECK(inspector->isVisible()&&inspector->width()<=340);}
       auto* rail=w.findChild<QLabel*>("railProject");auto* trustProject=w.findChild<QLabel*>("trustProject");CHECK(rail&&trustProject);
       const auto fullProject=QFileInfo(project).fileName();CHECK(trustProject->accessibleDescription().contains(fullProject)&&trustProject->toolTip().contains(fullProject));
       if(rail->isVisible()){
           CHECK(rail->accessibleDescription().contains(fullProject)&&rail->toolTip().contains(fullProject));
           if(rail->fontMetrics().horizontalAdvance(rail->accessibleDescription())>rail->width())CHECK(rail->text().contains(QChar(0x2026)));
       }
       screenshot(w,tag+"-ports");
       stage(4);auto* board=w.findChild<QWidget*>("runHistory");CHECK(board&&board->isVisible());auto* rows=board->findChild<QTreeWidget*>("runHistoryList"),*tasks=board->findChild<QTreeWidget*>("runHistoryTasks");CHECK(rows&&tasks);
       selectRun(project,rows,run);actualItem(tasks,tasks->topLevelItem(0));CHECK(context().value("run").toString()==run&&context().value("seed").toString()==seed);
       stage(5);auto* tabs=w.findChild<QTabWidget*>("coverageWorkspaceTabs");CHECK(tabs&&tabs->isVisible()&&tabs->count()>=5&&tabs->tabText(0)=="激励漏斗"&&tabs->tabText(1)=="场景覆盖"&&tabs->tabText(2).contains("源码反标")&&tabs->tabText(3)=="缺口草稿"&&tabs->tabText(4)=="回归覆盖汇总");
       actualTab(tabs,0);auto* analyze=tabs->findChild<QPushButton*>("coverageAnalyze");auto* funnel=tabs->findChild<QTableWidget*>("coverageFunnel");CHECK(analyze&&funnel);actualMouse(analyze);
       CHECK(QTest::qWaitFor([&]{auto status=tabs->findChild<QLabel*>("coverageStatus");return analyze->isEnabled()&&status&&status->text().contains("原始判定：FAIL");},30000));
       int n=-1;for(int i=0;i<funnel->rowCount();++i)if(funnel->item(i,0)&&funnel->item(i,0)->data(Qt::UserRole)=="accepted")n=i;
       CHECK(n>=0&&funnel->item(n,1)->text()=="70"&&funnel->item(n,2)->text().contains("输入事务"));const auto digit=funnel->item(n,1);
       CHECK((digit->textAlignment()&Qt::AlignRight)!=0&&QFontMetrics(digit->font()).horizontalAdvance("1")==QFontMetrics(digit->font()).horizontalAdvance("8"));
       screenshot(w,tag+"-funnel");
       actualTab(tabs,2);auto* annot=tabs->findChild<QWidget*>("codeCoveragePanel");CHECK(annot&&annot->isVisible());auto* source=annot->findChild<QPlainTextEdit*>("codeCoverageSource");CHECK(source&&source->isVisible()&&source->isReadOnly()&&source->viewport()->height()>20);screenshot(w,tag+"-code");
       // Both newly mounted W4.3 workflows remain on the same level and
       // their disabled/unapproved controls are geometrically reachable.
       // This is a responsive interaction check, not a fake C03/C04 result.
       actualTab(tabs,3);auto* gap=tabs->findChild<QWidget*>("coverageGapPanel");CHECK(gap&&gap->isVisible());
       for(auto id:{"coverageGapMode","coverageGapPreview","coverageGapApply","coverageGapRun","coverageGapVerify"})reachable(gap->findChild<QWidget*>(id));
       screenshot(w,tag+"-gap");
       actualTab(tabs,4);auto* merge=tabs->findChild<QWidget*>("coverageMergePanel");CHECK(merge&&merge->isVisible());
       auto* capture=merge->findChild<QPushButton*>("coverageMergeCapture");auto* mode=merge->findChild<QComboBox*>("coverageMergeMode");QGroupBox* box=nullptr;
       for(auto* candidate:merge->findChildren<QGroupBox*>())if(candidate->title().startsWith("从原始运行冻结"))box=candidate;CHECK(box&&capture&&mode);
       reachable(merge->findChild<QPushButton*>("coverageMergeAdd"));reachable(merge->findChild<QPushButton*>("coverageMergeSummarize"));
       if(!box->isChecked())fold(box);reachable(mode);reachable(capture);if(box->isChecked())fold(box);
       auto* list=merge->findChild<QListWidget*>("coverageMergeCapsules");CHECK(list&&list->isVisible()&&list->viewport()->height()>18);expose(list->viewport());CHECK(!list->viewport()->visibleRegion().isEmpty());auto* details=merge->findChild<QTabWidget*>("coverageMergeDetails");CHECK(details&&details->isVisible());
       actualTab(details,1);screenshot(w,tag+"-merge");
       actualTab(tabs,1);auto* points=tabs->findChild<QTableWidget*>("coveragePoints");auto* jump=tabs->findChild<QPushButton*>("coverageJumpStimulated");int found=-1;CHECK(points&&jump);
       for(int i=0;i<points->rowCount();++i)if(points->item(i,0)&&points->item(i,0)->data(Qt::UserRole)=="target_cross")found=i;
       CHECK(found>=0);auto* item=points->item(found,0);points->scrollToItem(item,QAbstractItemView::PositionAtCenter);QTest::qWait(40);auto hit=points->visualItemRect(item).center();CHECK(points->viewport()->visibleRegion().contains(hit)&&points->itemAt(hit)==item&&QApplication::widgetAt(points->viewport()->mapToGlobal(hit))==points->viewport());QTest::mouseClick(points->viewport(),Qt::LeftButton,{},hit);screenshot(w,tag+"-points");actualMouse(jump);
       CHECK(QTest::qWaitFor([&]{return w.currentPage()==History&&context().value("run").toString()==run&&context().value("eventSeq").toString()==expected;},12000));CHECK(context().value("task").toString()==task&&context().value("seed").toString()==seed);
       auto* timeline=board->findChild<QTableView*>("eventTimelineTable");CHECK(timeline&&timeline->currentIndex().isValid());auto seq=timeline->currentIndex().siblingAtColumn(0);CHECK(seq.data(Qt::DisplayRole).toString()==expected&&(seq.data(Qt::TextAlignmentRole).toInt()&Qt::AlignRight));
       auto font=seq.data(Qt::FontRole).value<QFont>();CHECK(QFontMetrics(font).horizontalAdvance("1")==QFontMetrics(font).horizontalAdvance("8"));screenshot(w,tag+"-located");
       auto* retry=board->findChild<QPushButton*>("runHistoryStageRetry");CHECK(retry);actualMouse(retry);CHECK(w.currentPage()==Regression);
       auto* start=w.findChild<QPushButton*>("start");auto* seedBox=w.findChild<QLineEdit*>("seed");CHECK(start&&seedBox&&seedBox->text()==seed);expose(seedBox);auto seedHit=seedBox->rect().center();CHECK(seedBox->visibleRegion().contains(seedHit)&&QApplication::widgetAt(seedBox->mapToGlobal(seedHit))==seedBox);const auto beforePage=readRunHistory(project);const int before=beforePage.entries.size();QSet<QString> previousRuns;for(const auto& r:beforePage.entries)previousRuns.insert(r.summary.request.runId);actualMouse(start);
       CHECK(QTest::qWaitFor([&]{return !w.loading()&&readRunHistory(project).entries.size()>before;},60000));auto led=readRunHistory(project);bool child=false;
       for(auto& record:led.entries){auto r=record.summary.request;if(r.parentRun!=run||r.runId==run||previousRuns.contains(r.runId)||r.seed!=seed||r.testcase!=tc)continue;auto p=historyEventLogPath(project,record,{tc,seed});auto verified=verifyHistoryEvidence(project,record,{tc,seed},false);if(!p.isEmpty()&&verified.logProblem.isEmpty()&&bytes(p).contains("[C01_PHYSICAL] OFFER=100 ACCEPT=70 COMPLETE=70 ABORT=30"))child=true;}
       CHECK(child&&bytes(log)==raw);++children;screenshot(w,tag+"-rerun");
    }
    if(screen!=screens.back()){
       stage(4);auto* board=w.findChild<QWidget*>("runHistory");auto* rows=board->findChild<QTreeWidget*>("runHistoryList"),*tasks=board->findChild<QTreeWidget*>("runHistoryTasks");selectRun(project,rows,run);actualItem(tasks,tasks->topLevelItem(0));
       auto* evidence=board->findChild<QWidget*>("eventEvidencePanel");CHECK(evidence&&QTest::qWaitFor([&]{return evidence->property("eventState").toString()=="ready";},10000));
       auto* firstError=evidence->findChild<QPushButton*>("eventTimelineFirst");actualMouse(firstError);CHECK(context().value("run").toString()==run&&!context().value("eventSeq").toString().isEmpty());
       migrationContext=context();screenshot(w,screen->name()+"-before-migrate");
    }
 }
 CHECK(children==screens.size()*2);qInfo()<<"U02 actual physical-model child reruns"<<children<<"all original scopes preserved; QPA virtual screen/DPR not native physical-monitor signoff";
}
