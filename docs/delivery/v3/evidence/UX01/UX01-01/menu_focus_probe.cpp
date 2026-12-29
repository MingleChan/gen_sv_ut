#include "gui/window.hpp"
#include <QtWidgets>
#include <QtTest>
using namespace svut::desktop;
class Probe: public QObject {public:bool eventFilter(QObject* watched,QEvent* e)override{
    if(e->type()==QEvent::Shortcut||e->type()==QEvent::ShortcutOverride)
        qInfo()<<"ev"<<e->type()<<watched<<watched->objectName();
    return false;}};
int main(int argc,char**argv){
    QTemporaryDir tmp; qputenv("HOME",tmp.path().toUtf8());qputenv("XDG_CONFIG_HOME",tmp.path().toUtf8());
    QApplication app(argc,argv);Probe p;app.installEventFilter(&p);
    Window w;w.resize(1600,930);w.show();QTest::qWaitForWindowExposed(&w);w.activateWindow();QTest::qWaitForWindowActive(&w);
    auto b=w.findChild<QMenuBar*>("studioMenu");auto m=w.findChild<QMenu*>("verifyMenu");
    auto r=b->actionGeometry(m->menuAction());QTest::mouseClick(b,Qt::LeftButton,Qt::NoModifier,r.center());
    QTest::qWaitFor([&]{return m->isVisible();},2000);qInfo()<<"opened"<<m->isVisible()<<QApplication::activePopupWidget()<<QApplication::focusWidget();
    QTest::keyClick(m,Qt::Key_Escape);QTest::qWait(20);
    qInfo()<<"after Escape"<<m->isVisible()<<QApplication::activePopupWidget()<<QApplication::focusWidget()<<"active"<<QApplication::activeWindow();
    w.activateWindow();QTest::qWaitForWindowActive(&w,2500);
    auto focus=QApplication::focusWidget();
    if(!focus||focus->window()!=&w||!focus->isVisible())focus=&w;
    qInfo()<<"chosen focus"<<focus<<focus->objectName()<<focus->isVisible()<<"menubar"<<b->hasFocus()<<b->activeAction()<<m->isVisible();
    QTimer::singleShot(0,&w,[&]{
        auto dlg=w.findChild<QDialog*>("commandPalette");
        qInfo()<<"timer"<<dlg<<QApplication::focusWidget();if(dlg)dlg->reject();
    });
    QTest::keyClick(focus,Qt::Key_K,Qt::ControlModifier);QTest::qWait(20);
    qInfo()<<"after attempt"<<QApplication::activePopupWidget()<<QApplication::focusWidget()<<b->activeAction()<<m->isVisible();
}
