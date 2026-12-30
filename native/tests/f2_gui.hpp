#pragma once
// Share the visible file picker and preflight journey across F2 acceptance tests.
#include "ux02_visible_routes.hpp"
namespace f2_gui {
using svut::desktop::Window;
#define CHECK(x) do { if(!(x)) qFatal("F2 GUI line %d: %s",__LINE__,#x); } while(false)
template<class T>T* field(QWidget* parent,const char* id){
    auto* found=parent->findChild<T*>(id);CHECK(found);return found;
}
inline void click(QWidget* control){CHECK(ux02_routes::mouse(control));}
inline void text(QLineEdit* input,const QString& value){
    CHECK(input&&!input->isReadOnly());
    if(auto* dialog=qobject_cast<QFileDialog*>(input->window())){
        CHECK(QTest::qWaitForWindowExposed(dialog));
        CHECK(QTest::qWaitForWindowActive(dialog,4000));
    }
    click(input);
    CHECK(QTest::qWaitFor([&]{return input->hasFocus();},1500));
    QTest::keyClick(input,Qt::Key_A,Qt::ControlModifier);
    QApplication::clipboard()->setText(value);
    QTest::keyClick(input,Qt::Key_V,Qt::ControlModifier);
    if(input->text()!=value)
        qWarning()<<"F2 input"<<input->objectName()<<"received"<<input->text()<<"expected"<<value
                  <<"focus"<<QApplication::focusWidget()<<"active"<<QApplication::activeWindow()
                  <<"clipboard matches"<<(QApplication::clipboard()->text()==value);
    CHECK(input->text()==value);
}
inline void driveImport(Window& window,const QString& source,const QString& target,const std::function<void(QDialog*)>& operations){
    window.resize(1360,900);window.show();CHECK(QTest::qWaitForWindowExposed(&window));
    bool chooser=false,form=false,driving=false;
    QTimer timer;timer.setInterval(35);QElapsedTimer elapsed;elapsed.start();
    QObject::connect(&timer,&QTimer::timeout,&window,[&]{
        if(driving)return;
        QScopedValueRollback<bool> guard(driving,true);
        auto* modal=QApplication::activeModalWidget();
        if(elapsed.elapsed()>35000)qFatal("F2 timed out import %s",qPrintable(source));
        if(!chooser){
            if(auto* picker=qobject_cast<QFileDialog*>(modal);picker&&picker->isVisible()){
                text(field<QLineEdit>(picker,"fileNameEdit"),source);chooser=true;QTest::keyClick(picker->findChild<QLineEdit*>("fileNameEdit"),Qt::Key_Return);
            }return;
        }
        if(!form&&modal&&modal->objectName()=="newProjectSetup"){
            form=true;auto* dialog=qobject_cast<QDialog*>(modal);CHECK(dialog);CHECK(QTest::qWaitForWindowExposed(dialog));
            operations(dialog);return;
        }
        if(auto* warning=qobject_cast<QMessageBox*>(modal))
            qFatal("F2 unexpected modal instead of preserving input: %s",qPrintable(warning->text()));
    });
    timer.start();click(field<QPushButton>(&window,"overviewCreate"));
    CHECK(chooser&&form);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==target;},18000));
    timer.stop();
}
inline void openSaved(Window& window,const QString& target,const QSize& size={790,560}){
    window.resize(size);window.move(3,3);window.show();CHECK(QTest::qWaitForWindowExposed(&window));
    bool selected=false;QTimer timer;timer.setInterval(30);QElapsedTimer elapsed;elapsed.start();
    QObject::connect(&timer,&QTimer::timeout,&window,[&]{
        if(elapsed.elapsed()>30000)qFatal("F2 actual reopen timeout");
        if(selected)return;
        if(auto* d=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());d&&d->isVisible()){
            selected=true;
            text(field<QLineEdit>(d,"fileNameEdit"),target);QTest::keyClick(d->findChild<QLineEdit*>("fileNameEdit"),Qt::Key_Return);
        }
    });
    timer.start();click(field<QPushButton>(&window,"overviewOpen"));
    CHECK(selected&&QTest::qWaitFor([&]{return !window.loading()&&window.project()==target;},15000));timer.stop();
}

inline void create(Window& window,const QString& source,const QString& target){
    driveImport(window,source,target,[&](QDialog* form){
        text(field<QLineEdit>(form,"newProjectPath"),target);
        click(field<QPushButton>(form,"newProjectRecheck"));
        auto* details=field<QPlainTextEdit>(form,"newProjectImportDetails");
        auto* buttons=form->findChild<QDialogButtonBox*>();CHECK(buttons);
        auto* ok=buttons->button(QDialogButtonBox::Ok);
        CHECK(ok&&QTest::qWaitFor([&]{
            const auto j=QJsonDocument::fromJson(details->toPlainText().toUtf8()).object();
            return j["ready"].toBool()&&j["output"].toObject()["path"]==target&&ok->isEnabled();
        },15000));
        click(ok);
    });
}
#undef CHECK
}
