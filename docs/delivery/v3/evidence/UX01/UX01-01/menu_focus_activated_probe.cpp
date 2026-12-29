#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtWidgets>
#include <QtTest>
using namespace svut::desktop;
class Probe: public QObject {public:bool eventFilter(QObject* w,QEvent* e)override{
 if(e->type()==QEvent::Shortcut||e->type()==QEvent::ShortcutOverride||e->type()==QEvent::FocusIn||e->type()==QEvent::FocusOut){
   auto* obj=qobject_cast<QWidget*>(w); if(obj)qInfo()<<"ev"<<e->type()<<obj<<obj->objectName();
   else qInfo()<<"ev"<<e->type()<<w<<w->objectName();
 }
 return false;}};
#define CHECK(x) do{if(!(x)){qFatal("line %d: %s",__LINE__,#x);}}while(false)
void status(const char* label,Window&w,QMenu*m){qInfo()<<label<<"page"<<w.currentPage()<<"menuvisible"<<m->isVisible()<<"popup"<<QApplication::activePopupWidget()<<"focus"<<QApplication::focusWidget()<<"active"<<QApplication::activeWindow();}
int main(int argc,char**argv){
 QTemporaryDir tmp; qputenv("HOME",tmp.path().toUtf8());qputenv("XDG_CONFIG_HOME",tmp.path().toUtf8());
 QApplication app(argc,argv);
 Window w;w.resize(1600,930);w.show();CHECK(QTest::qWaitForWindowExposed(&w));w.activateWindow();CHECK(QTest::qWaitForWindowActive(&w));
 auto path=tmp.filePath("prj");QProcess p;p.start(argv[1],{"project-ir","create",argv[2],path});CHECK(p.waitForFinished(30000)&&p.exitCode()==0);
 w.openProject(path);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==path;},20000));
 auto b=w.findChild<QMenuBar*>("studioMenu");auto m=w.findChild<QMenu*>("verifyMenu");
 Probe observer;app.installEventFilter(&observer);
 auto nav=[&](int p){
   auto* list=w.findChild<QListWidget*>("navigation");
   for(int i=0;i<list->count();++i)if(list->item(i)->data(Qt::UserRole).toInt()==p){
      auto* item=list->item(i);list->scrollToItem(item);QTest::qWait(20);
      QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,list->visualItemRect(item).center());QTest::qWait(20);CHECK(w.currentPage()==p);return;}
   CHECK(false);
 };
 auto keyboard=[&](const char* label){
   status(label,w,m);w.activateWindow();CHECK(QTest::qWaitForWindowActive(&w,2500));
   auto focus=QApplication::focusWidget();if(!focus||focus->window()!=&w||!focus->isVisible())focus=&w;
   qInfo()<<"chosen focus"<<focus<<focus->objectName();
   QTimer::singleShot(0,&w,[&]{auto dlg=w.findChild<QDialog*>("commandPalette");qInfo()<<"timer"<<dlg;if(dlg)dlg->reject();});
   QTest::keyClick(focus,Qt::Key_K,Qt::ControlModifier);QTest::qWait(40);status("after key",w,m);
 };
 nav(Overview);auto r=b->actionGeometry(m->menuAction());QTest::mouseClick(b,Qt::LeftButton,Qt::NoModifier,r.center());
 CHECK(QTest::qWaitFor([&]{return m->isVisible();},2000));auto a=m->actions().first();CHECK(a->isEnabled());
 for(int i=0;m->activeAction()!=a&&i<15;++i)QTest::keyClick(m,Qt::Key_Down);
 CHECK(m->activeAction()==a);QTest::keyClick(m,Qt::Key_Return);QTest::qWait(35);status("after Return",w,m);
 nav(Overview);keyboard("after nav Overview");
 nav(Ports);auto* t=w.findChild<QTableView*>("workingTable");
 for(int i=0;i<t->model()->rowCount();++i){auto idx=t->model()->index(i,0);if(idx.data().toString()=="dout"){t->scrollTo(idx);QTest::qWait(20);QTest::mouseClick(t->viewport(),Qt::LeftButton,Qt::NoModifier,t->visualRect(idx).center());break;}}
 keyboard("after selected output");
}
