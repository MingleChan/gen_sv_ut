#include "gui/window.hpp"
#include <QtTest>
#include <QtWidgets>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <functional>
using svut::desktop::Window;
#define CHECK(c) do{if(!(c))qFatal("M01 real Qt UI line %d: %s",__LINE__,#c);}while(false)
namespace {
QByteArray read(QString p){QFile f(p);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
QJsonObject json(QString p){return QJsonDocument::fromJson(read(p)).object();}
template<class T>T* child(QWidget& w,const char* name){auto* p=w.findChild<T*>(name);CHECK(p);return p;}
void hit(QWidget* w,QPoint p){auto* target=QApplication::widgetAt(w->mapToGlobal(p));if(!target||!w->visibleRegion().contains(p))qWarning()<<w->objectName()<<p<<w->visibleRegion()<<target;CHECK(w->isVisible()&&w->isEnabled()&&w->visibleRegion().contains(p)&&target&&(target==w||w->isAncestorOf(target)));}
QPoint reveal(QWidget* w,std::function<QPoint()> target){QTest::qWait(35);for(auto* p=w->parentWidget();p;p=p->parentWidget())if(auto* area=qobject_cast<QScrollArea*>(p)){area->ensureWidgetVisible(w);QTest::qWait(25);auto* v=area->viewport();auto pos=v->mapFromGlobal(w->mapToGlobal(target()));if(pos.y()<0||pos.y()>=v->height()){auto* b=area->verticalScrollBar();b->setValue(b->value()+pos.y()-v->height()/2);}if(pos.x()<0||pos.x()>=v->width()){auto* b=area->horizontalScrollBar();b->setValue(b->value()+pos.x()-v->width()/2);}QTest::qWait(25);}auto point=target();hit(w,point);return point;}
void click(QWidget* w){auto p=reveal(w,[w]{return w->rect().center();});QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,p);}
void type(QLineEdit* w,const QString& text){click(w);QTest::keyClick(w,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(w,text);CHECK(w->text()==text);}
void check(QCheckBox* w){auto p=reveal(w,[w]{QStyleOptionButton opt;opt.initFrom(w);opt.text=w->text();return w->style()->subElementRect(QStyle::SE_CheckBoxIndicator,&opt,w).center();});QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,p);CHECK(w->isChecked());}
void open(Window& w,QWidget* panel){auto* menu=child<QMenu>(w,"verifyMenu");auto* bar=child<QMenuBar>(w,"studioMenu");auto* action=w.findChild<QAction*>("aiAssistAction");CHECK(action&&action->isEnabled());auto p=bar->actionGeometry(menu->menuAction()).center();hit(bar,p);QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,p);CHECK(QTest::qWaitFor([&]{return menu->isVisible();},2500));QTest::qWait(QApplication::doubleClickInterval()+50);auto item=menu->actionGeometry(action).center();CHECK(menu->actionAt(item)==action&&menu->visibleRegion().contains(item)&&QApplication::activePopupWidget()==menu);QTest::keyClick(menu,Qt::Key_Home);for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=action;++i)QTest::keyClick(menu,Qt::Key_Down);CHECK(menu->activeAction()==action);QTest::keyClick(menu,Qt::Key_Return);CHECK(QTest::qWaitFor([&]{return panel->isVisible();},4000));}
}
int main(int argc,char**argv){QApplication app(argc,argv);CHECK(argc==3);auto fixture=json(QString::fromLocal8Bit(argv[2]));auto str=[&](const char* key){auto v=fixture[key].toString();CHECK(!v.isEmpty());return v;};
 Window window;window.resize(800,560);window.show();window.openProject(str("project"));CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==str("project");},20000));
 auto* panel=child<QWidget>(window,"aiAssistPanel");open(window,panel);auto* policy=child<QLineEdit>(*panel,"aiPolicyPath");auto* request=child<QLineEdit>(*panel,"aiRequestPath");auto* session=child<QLineEdit>(*panel,"aiSessionPath");auto* preview=child<QPushButton>(*panel,"aiPreview");auto* send=child<QPushButton>(*panel,"aiSend");auto* cancel=child<QPushButton>(*panel,"aiCancel");auto* approved=child<QCheckBox>(*panel,"aiApproved");auto* body=child<QPlainTextEdit>(*panel,"aiRequestBody");auto* status=child<QLabel>(*panel,"aiPrivacyStatus");
 auto count=[&]{auto c=json(str("counter"));return qMakePair(c["connections"].toInt(),c["requests"].toInt());};const auto initial=count();CHECK(initial.first==fixture["baseline_connections"].toInt()&&initial.second==fixture["baseline_requests"].toInt());CHECK(status->text().contains("OFF")&&!send->isEnabled());
 auto state=[&](QString want){CHECK(QTest::qWaitFor([&]{return !panel->property("aiBusy").toBool()&&panel->property("aiPrivacyState").toString()==want;},60000));};
 type(policy,str("policy"));type(request,str("request"));type(session,str("send_session")+"-stale");click(preview);state("WAIT_APPROVAL");check(approved);CHECK(send->isEnabled());type(request,str("request")+".changed");state("OFF");CHECK(!send->isEnabled()&&!approved->isChecked()&&body->toPlainText().isEmpty()&&count()==initial);type(request,str("request"));
 type(session,str("cancel_session"));click(preview);state("WAIT_APPROVAL");CHECK(count()==initial&&!send->isEnabled()&&body->toPlainText().toUtf8()==read(str("cancel_session")+"/request.body"));click(cancel);state("CANCELLED");CHECK(count()==initial&&!send->isEnabled());
 type(session,str("send_session"));click(preview);state("WAIT_APPROVAL");CHECK(count()==initial&&!send->isEnabled()&&body->toPlainText().toUtf8()==read(str("send_session")+"/request.body"));check(approved);CHECK(send->isEnabled());click(send);state("RECEIVED");CHECK(QTest::qWaitFor([&]{return count()==qMakePair(initial.first+1,initial.second+1);},5000));CHECK(!send->isEnabled()&&status->text().contains("未经验证"));
 if(auto shot=qEnvironmentVariable("SVUT_AI_UI_SHOT");!shot.isEmpty())CHECK(window.grab().save(shot));qInfo()<<"M01 mounted Qt actual recorder, zero preapproval/cancel, one reviewed POST PASS";return 0;}
