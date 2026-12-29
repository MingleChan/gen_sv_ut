#include <QtWidgets>
#include <QtTest>
#include <stdexcept>
namespace {
QString base,wroot; QWidget* w=nullptr;
void require(bool b,const char* reason){if(!b)throw std::runtime_error(reason);}
template<class T>T* find(const char* n){return w->findChild<T*>(n);}
void click(QWidget* v){
 require(v&&v->isVisible()&&v->isEnabled(),"click absent");
 for(auto* p=v->parentWidget();p;p=p->parentWidget())
    if(auto* s=qobject_cast<QScrollArea*>(p))s->ensureWidgetVisible(v,8,8);
 QTest::qWait(50);const auto pos=v->rect().center();auto* actual=QApplication::widgetAt(v->mapToGlobal(pos));
 require(v->visibleRegion().contains(pos)&&actual&&(actual==v||v->isAncestorOf(actual)),"click not hit");
 QTest::mouseClick(v,Qt::LeftButton,{},pos);
}
void item(QAbstractItemView* v,const QModelIndex& x){require(v&&x.isValid(),"item");v->scrollTo(x);QTest::qWait(40);auto p=v->visualRect(x).center();require(v->viewport()->visibleRegion().contains(p)&&QApplication::widgetAt(v->viewport()->mapToGlobal(p))==v->viewport(),"row not hit");QTest::mouseClick(v->viewport(),Qt::LeftButton,{},p);}
void go(){
 try{
   for(auto* t:qApp->topLevelWidgets())if(t->isVisible()&&t->findChild<QListWidget*>("navigation")){w=t;break;}
   require(w,"window");w->resize(1320,780);w->move(30,20);QTest::qWait(300);
   auto* nav=find<QListWidget>("navigation");auto* grid=find<QTableView>("workingTable");
   QModelIndex ix;for(int i=0;i<nav->count();++i)if(nav->item(i)->text()=="测试用例")ix=nav->model()->index(i,0);
   require(ix.isValid(),"case leaf");item(nav,ix);QTest::qWait(500);
   auto* stack=w->findChild<QUndoStack*>();require(stack,"undo");
   auto rows=grid->model()->rowCount();require(rows==4,"expected fixture cases");
   auto pick=[&]{for(int r=0;r<grid->model()->rowCount();++r)if(grid->model()->index(r,0).data().toString()=="add_carry"){item(grid,grid->model()->index(r,0));return;}require(false,"missing case");};
   pick();QTest::keyClick(grid,Qt::Key_Delete);auto* confirm=find<QPushButton>("confirmDeletion");
   if(confirm&&confirm->isVisible())click(confirm);
   require(QTest::qWaitFor([&]{return grid->model()->rowCount()==rows-1;},1500),"remove");
   QTest::qWait(220);
   click(find<QPushButton>("caseAddShortcut"));
   auto* name=find<QLineEdit>("caseName");auto* kind=find<QComboBox>("caseInstruction");
   click(name);QTest::keyClicks(name,"TC_ADD_CARRY");require(name->text()=="TC_ADD_CARRY","name input");
   if(kind->currentText()!="ADD"){click(kind);QTest::qWait(100);QTest::keyClick(kind,Qt::Key_Home);QTest::keyClick(kind,Qt::Key_Return);}
   require(kind->currentText()=="ADD","kind");
   click(find<QPushButton>("caseFormApply"));
   auto* restore=find<QPushButton>("caseRestoreOriginal");require(restore&&restore->isVisible(),"explicit reuse");
   click(restore);require(QTest::qWaitFor([&]{return grid->model()->rowCount()==rows;},1500),"restore row");
   pick();require(grid->currentIndex().siblingAtColumn(3).data().toString().contains("ffff",Qt::CaseInsensitive),"original override");
   if(auto b=find<QPushButton>("caseFormCancel");b&&b->isVisible())click(b);
   auto clean=stack->cleanIndex();qInfo()<<"old baseline undo index"<<stack->index()<<"clean"<<clean;
   grid->setFocus();for(int n=0;n<10&&stack->index()>clean;++n){QTest::keyClick(grid,Qt::Key_Z,Qt::ControlModifier);QTest::qWait(30);}
   require(stack->index()==clean,"actual keyboard undo clean");
   QTest::qWait(550);require(w->grab().save(base+"/after-undo.png"),"screenshot");
   QFile f(wroot+"/ut_gui_config.json");require(f.open(QIODevice::ReadOnly),"read after");QFile o(base+"/after-config.json");require(o.open(QIODevice::WriteOnly)&&o.write(f.readAll())>0,"write observation");
   qInfo()<<"old baseline passed actual delete/restore/undo; config digest separately measured";
   qApp->exit(0);
 }catch(const std::exception& e){qWarning()<<e.what();if(w)w->grab().save(base+"/observer-stop.png");qApp->exit(2);}
}
void start(){base=qEnvironmentVariable("OLD_V21_BASE");if(base.isEmpty())return;wroot=base+"/project";qunsetenv("LD_PRELOAD");QTimer::singleShot(2200,go);}
}
Q_COREAPP_STARTUP_FUNCTION(start)
