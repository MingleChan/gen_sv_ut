#pragma once
#include "gui/window.hpp"
#include <QtCore>
#include <QtWidgets>
#include <QtTest>
#include <functional>
#include <cmath>

// Genuine user key input only. No setFocus, selectPage, hidden QAction,
// QWidget::click, direct slot invocation or scrolling APIs in the keyboard path.
namespace ux04_keys {
inline void check(bool ok,QString why) {
    if(!ok)qFatal("UX04 keyboard: %s",qPrintable(why));
}
inline QString lastActualKey,lastKeyboardTarget;
inline QWidget* focus(){
    auto* f=QApplication::focusWidget();
    if(!f||!f->isVisible()||!f->isEnabled()){
        qWarning()<<"UX04 actual focus lost after"<<lastActualKey<<"toward"<<lastKeyboardTarget<<"focus"<<f
            <<"active"<<QApplication::activeWindow()<<"popup"<<QApplication::activePopupWidget()<<"modal"<<QApplication::activeModalWidget();
    }
    check(f&&f->isVisible()&&f->isEnabled(),"lost real keyboard focus");return f;
}
inline QString identity(QWidget* f){
    return f?(f->objectName().isEmpty()?QString::fromLatin1(f->metaObject()->className()):f->objectName()):QString("<none>");
}
inline bool onScreen(QWidget* w){
    if(!w||!w->isVisible()||!w->isEnabled())return false;
    const auto v=w->visibleRegion().boundingRect().intersected(w->rect());
    return !v.isEmpty()&&w->screen()->availableGeometry().contains(w->mapToGlobal(v.center()));
}
inline void key(Qt::Key k,Qt::KeyboardModifiers mod=Qt::NoModifier){
    auto* f=focus();lastActualKey=QKeySequence(QKeyCombination(mod,k)).toString()+" on "+identity(f);QTest::keyClick(f,k,mod);QTest::qWait(25);
}
inline void beginKeyboardSession(QWidget* window){
    // Before the first user key (or after controlled monitor migration), a
    // QPA active top-level may have no child focus. Deliver the real first
    // Tab to that active window. All subsequent workflow transitions require
    // normal visible focus, not an injected focus on the target.
    check(window&&QApplication::activeWindow()==window,"top-level is not active before user key");
    if(!QApplication::focusWidget()||!QApplication::focusWidget()->isVisible()){
        QTest::keyClick(window,Qt::Key_Tab);QTest::qWait(35);
    }
    check(QApplication::focusWidget()&&QApplication::focusWidget()->isVisible()&&QApplication::focusWidget()->window()==window,
          "initial actual Tab did not produce visible focus");
}
inline bool inside(QWidget* outer,QWidget* actual){
    return outer&&actual&&(outer==actual||outer->isAncestorOf(actual));
}
inline void tabTo(QWidget* target){
    lastKeyboardTarget=identity(target);
    check(target&&target->isVisible()&&target->isEnabled(),"target hidden/disabled: "+identity(target));
    QStringList traversed;
    for(int n=0;n<190;++n){
        auto* f=focus();
        if(inside(target,f)){
            if(!onScreen(f)){
                qWarning()<<"UX04 actual focused geometry"<<identity(f)<<f->rect()<<f->visibleRegion()<<f->mapToGlobal(f->rect().center())<<f->screen()->availableGeometry();
                for(auto* p=f;p;p=p->parentWidget())qWarning()<<"UX04 focus ancestor"<<identity(p)<<p->geometry()<<p->minimumSize()<<p->visibleRegion();
                const auto dir=qEnvironmentVariable("SVUT_U02_SCREENSHOT_DIR");
                if(!dir.isEmpty())f->window()->grab().save(QDir(dir).filePath("red-focused-"+identity(target)+".png"));
            }
            check(onScreen(f),"focused control is actually clipped: "+identity(target));
            return;
        }
        traversed<<identity(f);
        // Text editors may consume a literal Tab. Ctrl+Tab is Qt's
        // standard user key to leave a multiline text editing control.
        const auto* plain=qobject_cast<QPlainTextEdit*>(f);const auto* rich=qobject_cast<QTextEdit*>(f);
        if(plain||rich){
            const bool literalTabMovesFocus=plain?(plain->tabChangesFocus()||plain->isReadOnly()):(rich->tabChangesFocus()||rich->isReadOnly());
            key(Qt::Key_Tab,literalTabMovesFocus?Qt::NoModifier:Qt::ControlModifier);
            if(QApplication::focusWidget()==f&&literalTabMovesFocus)key(Qt::Key_Tab,Qt::ControlModifier);
            if(QApplication::focusWidget()==f){
                qWarning().noquote()<<"UX04 actual multiline focus trapped"<<identity(f)<<"traversed"<<traversed.join(" -> ");
                check(false,"no Tab/standard Ctrl+Tab escape from multiline field");
            }
        }else key(Qt::Key_Tab);
    }
    qWarning().noquote()<<"UX04 actual focus traversal"<<traversed.join(" -> ");
    check(false,"target not reached by Tab: "+identity(target));
}
inline void press(QWidget* target){
    tabTo(target);key(Qt::Key_Space);
}
inline void paste(QWidget* target,const QString& text){
    tabTo(target);key(Qt::Key_A,Qt::ControlModifier);
    QApplication::clipboard()->setText(text);key(Qt::Key_V,Qt::ControlModifier);
}
inline void palette(svut::desktop::Window& w,const QString& text,const QString& exactId={},bool accept=true){
    bool observed=false;QTimer inspect;inspect.setInterval(15);
    QObject::connect(&inspect,&QTimer::timeout,&w,[&]{
        auto* d=w.findChild<QDialog*>("commandPalette");if(!d||!d->isVisible())return;
        inspect.stop();auto* input=d->findChild<QLineEdit*>("commandPaletteInput");auto* list=d->findChild<QListWidget*>("commandPaletteList");
        QElapsedTimer sw;sw.start();
        const auto info=[&](){
            qInfo()<<"palette-geometry"<<sw.elapsed()<<QApplication::platformName()
                   <<identity(QApplication::focusWidget())<<identity(QApplication::activeWindow())
                   <<d->windowHandle()->isExposed()<<d->geometry()
                   <<input->isVisible()<<onScreen(input)<<input->visibleRegion()<<input->mapToGlobal(input->rect().center())
                   <<list->isVisible()<<onScreen(list)<<list->visibleRegion()<<list->mapToGlobal(list->rect().center())
                   <<d->screen()->availableGeometry();
        };
        info();
        QTest::qWaitFor([&]{return d->windowHandle()->isExposed()&&onScreen(input)&&onScreen(list)&&inside(input,QApplication::focusWidget());},2200);
        info();
        d->grab().save(QDir(qEnvironmentVariable("SVUT_U02_SCREENSHOT_DIR")).filePath("focus-probe-"+QString::number(w.property("studioDark").toBool())+".png"));
        check(input&&list&&onScreen(input)&&onScreen(list)&&inside(input,focus()),"palette did not focus its real input");
        paste(input,text);check(input->text()==text,"palette input lost");
        if(!exactId.isEmpty()){
            check(list->currentItem()&&list->currentItem()->data(Qt::UserRole+1).toString()==exactId,
                  "wrong first result: "+(list->currentItem()?list->currentItem()->text():QString("<empty>")));
            check(list->currentItem()->data(Qt::UserRole+2).toBool(),"intended action disabled");
        }
        observed=true;key(accept?Qt::Key_Return:Qt::Key_Escape);
    });
    inspect.start();key(Qt::Key_K,Qt::ControlModifier);
    if(!observed)check(QTest::qWaitFor([&]{return observed;},2500),"actual Ctrl+K did not open palette");
    inspect.stop();check(!w.findChild<QDialog*>("commandPalette")||!w.findChild<QDialog*>("commandPalette")->isVisible(),"palette stayed open");
}
inline void trace(QString phase,QJsonObject payload={}){
    payload["phase"]=std::move(phase);qInfo().noquote()<<QJsonDocument(payload).toJson(QJsonDocument::Compact);
}
inline void capture(QWidget* w,const QString& tag){
    const auto dir=qEnvironmentVariable("SVUT_U02_SCREENSHOT_DIR");
    if(dir.isEmpty())return;
    auto p=w->grab();
    check(!p.isNull()&&std::abs(p.devicePixelRatio()-w->devicePixelRatioF())<0.02&&
        std::abs(p.width()-w->width()*w->devicePixelRatioF())<=2&&
        std::abs(p.height()-w->height()*w->devicePixelRatioF())<=2,"invalid actual QPA screenshot DPR");
    check(QDir().mkpath(dir)&&p.save(QDir(dir).filePath(tag+".png")),"cannot save screenshot");
    trace("actual-screenshot",{{"id",tag},{"dpr",p.devicePixelRatio()},{"width",p.width()},{"height",p.height()}});
}
}
