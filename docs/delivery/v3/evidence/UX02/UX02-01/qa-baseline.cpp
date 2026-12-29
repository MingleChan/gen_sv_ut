#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtWidgets>
#include <QtTest>
using namespace svut::desktop;
#define CHECK(x) do{if(!(x)){qCritical()<<"baseline probe failed setup"<<__LINE__<<#x;return 2;}}while(false)
int main(int argc,char**argv){
 QTemporaryDir tmp;CHECK(tmp.isValid()&&argc==2);qputenv("HOME",QFile::encodeName(tmp.path()));qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("cfg")));qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
 QApplication app(argc,argv);QProcess fixture;const auto b=tmp.filePath("blueprint");fixture.start(argv[1],{"blueprint","generate","alu-pipeline",b,"--variant","normal"});CHECK(fixture.waitForFinished(30000)&&fixture.exitCode()==0);
 Window w;w.resize(1500,900);w.move(10,10);w.show();CHECK(QTest::qWaitForWindowExposed(&w));w.openProject(b+"/project");CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==b+"/project";},10000));
 auto* nav=w.findChild<QListWidget*>("navigation");CHECK(nav&&nav->isVisible());
 QStringList sections;int leaves=0,stage=0;
 for(int i=0;i<nav->count();++i){auto row=nav->item(i);if(row->data(Qt::UserRole+1).toBool())sections<<row->text();else ++leaves;}
 for(int i=0;i<6;++i){auto* s=w.findChild<QPushButton*>("workspaceStage"+QString::number(i));stage+=(s&&s->isVisible());}
 qInfo().noquote()<<"actual baseline headers"<<sections.join("|")<<"leaf count"<<leaves<<"old visible stage buttons"<<stage;
 for(int i=0;i<nav->count();++i)if(nav->item(i)->data(Qt::UserRole).toInt()==Instructions&&!nav->item(i)->data(Qt::UserRole+1).toBool()){
    nav->scrollToItem(nav->item(i));QTest::qWait(15);auto r=nav->visualItemRect(nav->item(i));QTest::mouseClick(nav->viewport(),Qt::LeftButton,Qt::NoModifier,r.center());break;}
 CHECK(w.currentPage()==Instructions);auto* table=w.findChild<QTableView*>("workingTable");auto* add=w.findChild<QPushButton*>("configAddAction");CHECK(table&&table->isVisible()&&add&&add->isVisible()&&add->isEnabled());
 QTest::mouseClick(add,Qt::LeftButton);QTest::qWait(20);CHECK(table->model()->rowCount()>0);
 auto ix=table->model()->index(0,0);table->scrollTo(ix);QTest::qWait(15);QTest::mouseClick(table->viewport(),Qt::LeftButton,Qt::NoModifier,table->visualRect(ix).center());CHECK(table->currentIndex()==ix);
 QTest::keyClick(table,Qt::Key_F2);QTest::qWait(20);auto* editor=qobject_cast<QLineEdit*>(QApplication::focusWidget());CHECK(editor&&table->isAncestorOf(editor));
 const auto before=ix.data().toString();QTest::keyClick(editor,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(editor,"UX02_EDIT");CHECK(editor->text()=="UX02_EDIT"&&ix.data().toString()==before);
 QTest::keyClick(editor,Qt::Key_3,Qt::ControlModifier);QTest::qWait(30);const auto afterPage=w.currentPage();
 for(int i=0;i<nav->count();++i)if(nav->item(i)->data(Qt::UserRole).toInt()==Instructions&&!nav->item(i)->data(Qt::UserRole+1).toBool()){
    nav->scrollToItem(nav->item(i));QTest::qWait(15);auto r=nav->visualItemRect(nav->item(i));QTest::mouseClick(nav->viewport(),Qt::LeftButton,Qt::NoModifier,r.center());break;}
 CHECK(w.currentPage()==Instructions&&table->model()->rowCount()>0);
 const auto retained=table->model()->index(0,0).data().toString();
 qInfo().noquote()<<"actual active F2 editor before"<<before<<"typed UX02_EDIT shortcut Ctrl+3 landed page"<<afterPage<<"restored model"<<retained;
 if(sections.size()!=4||stage!=0||afterPage!=Stimulus||retained!="UX02_EDIT"){qInfo()<<"baseline UX02 reproduction RED";return 1;}
 qCritical()<<"unexpected baseline passes all expectations; inspect source version";return 2;
}
