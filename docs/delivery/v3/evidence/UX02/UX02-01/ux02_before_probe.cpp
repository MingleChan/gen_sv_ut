#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtWidgets>
#include <QtTest>
using namespace svut::desktop;
int main(int argc,char**argv){
 QTemporaryDir tmp;qputenv("HOME",tmp.path().toUtf8());qputenv("XDG_CONFIG_HOME",tmp.filePath("cfg").toUtf8());
 QApplication app(argc,argv);Window w;w.resize(1600,930);w.show();
 if(!QTest::qWaitForWindowExposed(&w))return 2;
 auto* nav=w.findChild<QListWidget*>("navigation");auto* context=w.findChild<QWidget*>("taskWorkspace");
 int buttons=0,coverage=0;QStringList zones;
 for(auto* b:context->findChildren<QPushButton*>())if(QRegularExpression("^workspaceStage[0-5]$").match(b->objectName()).hasMatch()&&b->isVisible())++buttons;
 for(int i=0;i<nav->count();++i){auto* item=nav->item(i);if(item->data(Qt::UserRole+1).toBool())zones<<item->text();
  if(item->data(Qt::UserRole).toInt()==Regression)++coverage;}
 qInfo()<<"red UX02 structural observed"<<"visible legacy stage buttons"<<buttons<<"sections"<<zones<<"run/coverage physical-page rows"<<coverage;
 const auto path=tmp.filePath("proj");QProcess p;p.start(argv[1],{"project-ir","create",argv[2],path});if(!p.waitForFinished(30000)||p.exitCode()!=0)return 2;
 w.openProject(path);if(!QTest::qWaitFor([&]{return !w.loading()&&w.project()==path;},20000))return 2;
 w.activateWindow();QTest::qWait(50);QTest::keyClick(&w,Qt::Key_2,Qt::ControlModifier);QTest::qWait(50);
 if(w.currentPage()!=Instructions){qCritical()<<"no instruction";return 2;}
 auto* table=w.findChild<QTableView*>("workingTable");
 if(!table||!table->isVisible()){qCritical()<<"no visible table";return 2;}
 if(!table->model()->rowCount()){
    auto* add=w.findChild<QPushButton*>("configAddAction");
    if(!add||!add->isVisible()||!add->isEnabled()){qCritical()<<"no actionable config add";return 2;}
    QTest::mouseClick(add,Qt::LeftButton);QTest::qWait(30);
 }
 if(!table->model()->rowCount()){qCritical()<<"no rows after add";return 2;}
 const auto ix=table->model()->index(0,0);const auto prior=ix.data().toString();
 table->scrollTo(ix);QTest::qWait(20);
 qInfo()<<"edit cell"<<ix.data()<<ix.flags()<<table->visualRect(ix)<<table->viewport()->rect()<<table->isColumnHidden(0);
 QTest::mouseClick(table->viewport(),Qt::LeftButton,Qt::NoModifier,table->visualRect(ix).center());QTest::qWait(30);
 QTest::keyClick(table,Qt::Key_F2);QTest::qWait(30);
 qInfo()<<"editor after F2"<<QApplication::focusWidget()<<table->findChildren<QLineEdit*>();
 auto* editor=qobject_cast<QLineEdit*>(QApplication::focusWidget());if(!editor){qCritical()<<"editor not obtained";return 2;}
 QTest::keyClick(editor,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(editor,"UX02_EDIT");qInfo()<<"before uncommitted route"<<"editor"<<editor->text()<<"model"<<ix.data().toString()<<"prior"<<prior;
 QTest::keyClick(editor,Qt::Key_3,Qt::ControlModifier);QTest::qWait(80);qInfo()<<"after Ctrl+3 page"<<w.currentPage();
 w.activateWindow();QTest::qWait(30);auto* focus=QApplication::focusWidget();QTest::keyClick(focus&&focus->window()==&w?focus:&w,Qt::Key_2,Qt::ControlModifier);QTest::qWait(80);
 auto current=table->model()->rowCount()?table->model()->index(0,0).data().toString():QString();
 qInfo()<<"return Ctrl+2 page"<<w.currentPage()<<"model"<<current<<"preserved"<<(current=="UX02_EDIT");
 return buttons==0&&zones.size()==4&&coverage==2&&current=="UX02_EDIT"?0:1;
}
