#pragma once
#include "ux02_visible_routes.hpp"

// Ordinary UX03 surface. A hidden implementation combo may be inspected
// as a postcondition, never selected directly to count as a mouse operation.
namespace ux03_routes {
inline bool openImport(svut::desktop::Window& window){
    auto* create=window.findChild<QPushButton*>("overviewCreate");
    return create&&create->isVisible()&&ux02_routes::mouse(create);
}
inline bool enterText(QLineEdit* edit,const QString& value){
    if(!edit||!ux02_routes::mouse(edit)||edit->isReadOnly())return false;
    QTest::keyClick(edit,Qt::Key_A,Qt::ControlModifier);
    QApplication::clipboard()->setText(value);QTest::keyClick(edit,Qt::Key_V,Qt::ControlModifier);
    return edit->text()==value;
}
inline bool chooseImportFile(QFileDialog* chooser,const QString& path){
    auto* input=chooser?chooser->findChild<QLineEdit*>("fileNameEdit"):nullptr;
    if(!input||!QTest::qWaitForWindowExposed(chooser)||!enterText(input,path))return false;
    QTest::keyClick(input,Qt::Key_Return);return true;
}
inline bool openAdvanced(QWidget* modal){
    if(!modal||!QTest::qWaitForWindowExposed(modal))return false;
    auto* toggle=modal->findChild<QToolButton*>("newProjectAdvancedToggle");
    auto* canonical=modal->findChild<QCheckBox*>("newProjectCanonical");
    if(!toggle||!canonical||!toggle->isVisible()||canonical->isVisible())return false;
    return ux02_routes::mouse(toggle)&&QTest::qWaitFor([&]{return canonical->isVisible();},2000);
}
inline bool runMode(QWidget* page,const QString& mode){
    if(!page)return false;
    auto* target=page->findChild<QComboBox*>("target");
    if(!target)return false;
    // The old non-mounted simulate dialog has always had one start and an
    // actual visible target combo; keep that real workflow as well. A mounted
    // page with the new selectors is not allowed to retain a duplicate combo.
    if(target->isVisible()){
        if(page->findChild<QPushButton*>("launchSingle")||page->findChild<QToolButton*>("runModeMore"))return false;
        const auto wanted=target->findText(mode);if(wanted<0)return false;
        if(!ux02_routes::mouse(target))return false;
        auto* view=target->view();
        if(!view||!QTest::qWaitFor([&]{return view->isVisible()&&view->viewport()->isVisible();},2500))return false;
        auto index=target->model()->index(wanted,target->modelColumn(),target->rootModelIndex());
        if(!index.isValid())return false;
        view->scrollTo(index);
        QTest::qWait(QApplication::doubleClickInterval()+50);
        const auto p=view->visualRect(index).center();
        if(view->indexAt(p)!=index||!ux02_routes::hit(view->viewport(),p))return false;
        QTest::mouseMove(view->viewport(),p);QTest::mouseClick(view->viewport(),Qt::LeftButton,{},p);
        return QTest::qWaitFor([&]{return target->currentText()==mode&&!view->isVisible();},2500);
    }
    const char* id=mode=="all"?"launchSingle":mode=="regress"?"launchBatch":mode=="comp"?"quickCompile":nullptr;
    if(id){
        auto* choose=page->findChild<QPushButton*>(id);
        if(!choose||!choose->isVisible()||!choose->isEnabled()||!ux02_routes::mouse(choose))return false;
    }else{
        auto* more=page->findChild<QToolButton*>("runModeMore");
        auto* menu=page->findChild<QMenu*>("runModeMoreMenu");
        auto* action=page->findChild<QAction*>("runMode."+mode);
        if(!more||!menu||!action||!more->isVisible()||!more->isEnabled())return false;
        QElapsedTimer elapsed;elapsed.start();QTimer poll;poll.setInterval(20);bool activated=false;
        QObject::connect(&poll,&QTimer::timeout,page,[&]{
            if(menu->isVisible()&&QApplication::activePopupWidget()==menu){
                poll.stop();QTest::qWait(QApplication::doubleClickInterval()+50);
                if(ux02_routes::selectMenuKey(menu,action)){
                    QTest::keyClick(menu,Qt::Key_Return);activated=true;
                }else ux02_routes::closeMenus(menu);
            }else if(elapsed.elapsed()>4000){poll.stop();ux02_routes::closeMenus(menu);}
        });
        poll.start();if(!ux02_routes::mouse(more))return false;
        if(!QTest::qWaitFor([&]{return !poll.isActive();},4500)||!activated)return false;
    }
    return QTest::qWaitFor([&]{return target->currentText()==mode;},1500);
}
}
