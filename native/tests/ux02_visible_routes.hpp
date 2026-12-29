#pragma once
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtTest>
#include <QtWidgets>

// The test uses real displayed navigation items (including the separate
// Run and Coverage leaves) and the actual popup. No hidden compatibility
// buttons, QAction::trigger(), Window::selectPage() or private slot shortcuts.
namespace ux02_routes {
using namespace svut::desktop;
inline bool hit(QWidget* w,QPoint p){
    if(!w||!w->isVisible()||!w->isEnabled()||!w->visibleRegion().contains(p))return false;
    auto* actual=QApplication::widgetAt(w->mapToGlobal(p));
    return actual&&(actual==w||w->isAncestorOf(actual))&&w->screen()->availableGeometry().contains(w->mapToGlobal(p));
}
inline bool mouse(QWidget* w){
    if(!w||!w->isVisible()||!w->isEnabled())return false;
    for(auto* p=w->parentWidget();p;p=p->parentWidget())
        if(auto* s=qobject_cast<QScrollArea*>(p))s->ensureWidgetVisible(w,6,6);
    QTest::qWait(25);auto point=w->rect().center();
    if(!hit(w,point)){qWarning()<<"UX02 visible button inaccessible"<<w->objectName()<<w->geometry();return false;}
    QTest::mouseClick(w,Qt::LeftButton,{},point);
    return true;
}
inline QListWidgetItem* leaf(QListWidget* nav,int page,int stage=-1){
    if(!nav)return nullptr;
    for(int i=0;i<nav->count();++i){auto* it=nav->item(i);
        if(it->flags().testFlag(Qt::ItemIsSelectable)&&it->data(Qt::UserRole).isValid()&&
            it->data(Qt::UserRole).toInt()==page&&
            (stage<0?(page!=Regression||it->data(Qt::UserRole+4).toInt()==3):it->data(Qt::UserRole+4).toInt()==stage))
            return it;
    }return nullptr;
}
inline bool nav(Window& w,int page,int stage=-1){
    auto* list=w.findChild<QListWidget*>("navigation");
    if(!list)return false;
    if(!list->isVisible()&&!mouse(w.findChild<QPushButton*>("navFold")))return false;
    if(!QTest::qWaitFor([&]{return list->isVisible()&&list->viewport()->height()>35&&!list->viewport()->visibleRegion().isEmpty();},3000))return false;
    auto* item=leaf(list,page,stage);if(!item){qWarning()<<"UX02 leaf unavailable"<<page<<stage;return false;}
    list->scrollToItem(item,QAbstractItemView::PositionAtCenter);QTest::qWait(30);
    const auto r=list->visualItemRect(item).intersected(list->viewport()->rect());
    if(!r.isValid()||list->itemAt(r.center())!=item||!hit(list->viewport(),r.center()))return false;
    QTest::mouseClick(list->viewport(),Qt::LeftButton,{},r.center());
    return QTest::qWaitFor([&]{
        if(w.currentPage()!=page)return false;
        auto* context=w.findChild<QWidget*>("taskWorkspace");
        return stage<0||(context&&context->property("workspaceStage").toInt()==stage);
    },2500);
}
inline bool key(Window& w,Qt::Key code,Qt::KeyboardModifiers mods=Qt::ControlModifier){
    w.activateWindow();if(!QTest::qWaitForWindowActive(&w,2500))return false;
    auto* focus=QApplication::focusWidget();
    if(!focus||focus->window()!=&w||!focus->isVisible())focus=&w;
    QTest::keyClick(focus,code,mods);QTest::qWait(35);return true;
}
inline bool review(Window& w){return key(w,Qt::Key_Return); // caller retains the original positive/blocked/review guards
}
inline QAction* reviewAction(Window& w){return w.findChild<QAction*>("reviewRouteAction");}
inline bool menuHit(QMenu* menu,QAction* action){
    if(!menu||!action||!menu->isVisible()||!action->isVisible()||
        QApplication::activePopupWidget()!=menu||!menu->actions().contains(action))return false;
    const auto r=menu->actionGeometry(action);const auto point=r.center();
    if(!r.isValid()||menu->actionAt(point)!=action||!menu->visibleRegion().contains(point))return false;
    auto* actual=QApplication::widgetAt(menu->mapToGlobal(point));
    return actual&&(actual==menu||menu->isAncestorOf(actual))&&
        menu->screen()->availableGeometry().contains(menu->mapToGlobal(point));
}
inline bool selectMenuKey(QMenu* menu,QAction* action){
    if(!menuHit(menu,action)||!action->isEnabled())return false;
    QTest::keyClick(menu,Qt::Key_Home);
    for(int i=0;i<=menu->actions().size()+1&&menu->activeAction()!=action;++i)QTest::keyClick(menu,Qt::Key_Down);
    return menu->activeAction()==action;
}
inline bool pathToAction(QMenu* m,QAction* wanted,QList<QAction*>& path,int depth=0){
    if(!m||depth>4)return false;
    for(auto* a:m->actions()){
        if(!a->isVisible())continue;
        path.push_back(a);if(a==wanted)return true;
        if(a->menu()&&pathToAction(a->menu(),wanted,path,depth+1))return true;
        path.pop_back();
    }return false;
}
inline QMenu* exposeAction(QMenu* root,QAction* leaf){
    QList<QAction*> path;if(!pathToAction(root,leaf,path)||path.isEmpty())return nullptr;
    auto* m=root;
    QTest::qWait(QApplication::doubleClickInterval()+50);
    for(int i=0;i<path.size()-1;++i){
        auto* step=path[i];if(!step->menu()||!selectMenuKey(m,step))return nullptr;
        auto* sub=step->menu();
        QTest::keyClick(m,Qt::Key_Right);
        if(!QTest::qWaitFor([&]{return sub->isVisible()&&QApplication::activePopupWidget()==sub;},2200))return nullptr;
        m=sub;QTest::qWait(50);
    }
    return menuHit(m,leaf)?m:nullptr;
}
inline void closeMenus(QMenu* root){
    for(int i=0;i<6&&root->isVisible();++i){
        auto* p=QApplication::activePopupWidget();if(!qobject_cast<QMenu*>(p))break;
        QTest::keyClick(p,Qt::Key_Escape);QTest::qWait(15);
    }
}
inline bool interact(Window& w,int page,const char* id,bool execute,
                    const std::function<void(QMenu*,QAction*)>& inspect,int stage=-1){
    if(page>=0&&!nav(w,page,stage))return false;
    auto* b=w.findChild<QToolButton*>("zoneTaskActions");auto* root=w.findChild<QMenu*>("zoneTaskMenu");
    auto* a=w.findChild<QAction*>(id);
    if(!b||!root||!a||!b->isVisible()||!b->isEnabled())return false;
    bool completed=false,observed=false;QTimer watcher;watcher.setInterval(20);QElapsedTimer elapsed;elapsed.start();
    QObject::connect(&watcher,&QTimer::timeout,&w,[&]{
        if(root->isVisible()&&QApplication::activePopupWidget()==root){
            observed=true;watcher.stop();
            if(auto* containing=exposeAction(root,a)){
                if(execute){if(selectMenuKey(containing,a)){QTest::keyClick(containing,Qt::Key_Return);completed=true;}}
                else {inspect(containing,a);completed=true;}
            }else qWarning()<<"UX02 action path not visibly accessible"<<id;
            if(!execute||!completed)closeMenus(root);
        }else if(elapsed.elapsed()>4000){watcher.stop();closeMenus(root);}
    });
    watcher.start();
    if(!mouse(b))return false;
    const bool done=QTest::qWaitFor([&]{return !watcher.isActive();},4500);watcher.stop();
    return observed&&done&&completed;
}
inline bool inspect(Window& w,int page,const char* id,const std::function<void(QMenu*,QAction*)>& callback,int stage=-1){
    return interact(w,page,id,false,callback,stage);
}
inline bool action(Window& w,int page,const char* id,int stage=-1){
    return interact(w,page,id,true,{},stage);
}
}
