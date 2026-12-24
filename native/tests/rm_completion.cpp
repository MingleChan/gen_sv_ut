#include "gui/editor.hpp"
#include <QAbstractItemView>
#include <QApplication>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTest>
#include <QVBoxLayout>
#include <cstdio>

#define CHECK(x) do { if(!(x)){ std::fprintf(stderr,"RM completion line %d: %s\n",__LINE__,#x);return 1; } } while(false)
int main(int argc,char** argv) {
    QApplication app(argc,argv);
    QWidget host;
    auto layout=new QVBoxLayout(&host);
    QPlainTextEdit edit;
    QPushButton other("Other");
    layout->addWidget(&edit);
    layout->addWidget(&other);
    const QJsonObject dut{{"ports",QJsonArray{
        QJsonObject{{"name","din"},{"direction","input"}},QJsonObject{{"name","dout"},{"direction","output"}},
        QJsonObject{{"name","pad"},{"direction","inout"}}}},
        {"params",QJsonArray{QJsonObject{{"name","WIDTH"}}}}};
    svut::desktop::completeRm(&edit,dut);
    auto popup=host.findChild<QAbstractItemView*>("rmCompletionPopup");
    if(!popup) for(auto w:QApplication::allWidgets()) {
        if(w->objectName()=="rmCompletionPopup") popup=qobject_cast<QAbstractItemView*>(w);
    }
    CHECK(popup);
    host.resize(620,320);
    host.show();
    CHECK(QTest::qWaitForWindowActive(&host));
    auto reset=[&](QString value,int pos=-1){
        if(popup->isVisible()) QTest::keyClick(popup,Qt::Key_Escape);
        host.activateWindow();
        QApplication::processEvents();
        edit.setFocus();
        edit.setPlainText(value);
        auto cursor=edit.textCursor();
        cursor.setPosition(pos<0?value.size():pos);
        edit.setTextCursor(cursor);
    };
    auto shown=[&]{return QTest::qWaitFor([&]{return popup->isVisible() && popup->currentIndex().isValid();},800);};
    auto name=[&]{return popup->currentIndex().data(Qt::UserRole+1).toString();};
    reset("exp_txn. + 1",8);
    QTest::keyClick(&edit,Qt::Key_D);
    QTest::qWait(80);
    CHECK(!popup->isVisible());
    QTest::keyClick(&edit,Qt::Key_O);
    QTest::qWait(85);
    CHECK(!popup->isVisible());
    CHECK(shown() && name()=="dout");
    QTest::keyClick(popup,Qt::Key_Tab);
    CHECK(edit.toPlainText()=="exp_txn.dout + 1" && !popup->isVisible());
    auto items=[&]{
        QStringList out;
        for(int r=0;r<popup->model()->rowCount();++r)
            out<<popup->model()->index(r,0).data(Qt::UserRole+1).toString();
        return out;
    };
    reset("exp_txn.");
    QTest::keyClicks(&edit,"di");
    QTest::qWait(220);
    CHECK(!popup->isVisible()); // input signal must not appear under exp_txn.
    reset("exp_txn.");
    QTest::keyClicks(&edit,"txn_");
    QTest::qWait(220);
    CHECK(!popup->isVisible()); // generic txn metadata must not appear under exp_txn.
    reset("in_txn.");
    QTest::keyClicks(&edit,"do");
    QTest::qWait(220);
    CHECK(!popup->isVisible()); // output signal must not appear under in_txn.
    reset("in_txn.");
    QTest::keyClicks(&edit,"check_");
    QTest::qWait(220);
    CHECK(!popup->isVisible()); // check_* must not appear under in_txn.
    reset("in_txn.");
    QTest::keyClicks(&edit,"d");
    CHECK(shown() && items()==QStringList{"din"});
    QTest::keyClick(popup,Qt::Key_Tab);
    CHECK(edit.toPlainText()=="in_txn.din");
    reset("function void model_m(input dut_txn in_txn, inout dut_txn exp_txn);\nexp_txn.");
    QTest::keyClicks(&edit,"d");
    CHECK(shown() && items()==QStringList{"dout"});
    reset("function void model_m(input dut_txn in_txn, inout dut_txn exp_txn);\nin_txn.");
    QTest::keyClicks(&edit,"p");
    CHECK(shown() && items()==QStringList{"pad"});
    reset("exp_txn.");
    QTest::keyClicks(&edit,"check_do");
    CHECK(shown() && name()=="check_dout");
    QTest::keyClick(popup,Qt::Key_Return);
    CHECK(edit.toPlainText()=="exp_txn.check_dout" && !popup->isVisible());
    reset("function void f(input dut_txn win[$]);\nwin[2].");
    QTest::keyClicks(&edit,"check_pa");
    CHECK(shown() && name()=="check_pad");
    QTest::keyClick(popup,Qt::Key_Tab);
    CHECK(edit.toPlainText().endsWith("win[2].check_pad"));
    reset("logic here;");
    QTest::keyClick(&edit,Qt::Key_Tab);
    QTest::keyClick(&edit,Qt::Key_Enter);
    CHECK(edit.toPlainText()=="logic here;\t\n");
    reset("function void f(input int some_arg);\nlogic [3:0] local_value;\n");
    QTest::keyClicks(&edit,"local_v");
    CHECK(shown() && name()=="local_value");
    QTest::keyClick(popup,Qt::Key_Escape);
    CHECK(!popup->isVisible());
    reset("function void f(input int some_arg);\n");
    QTest::keyClicks(&edit,"some_a");
    CHECK(shown() && name()=="some_arg");
    reset("begin int scoped_value; end\n");
    QTest::keyClicks(&edit,"scoped_v");
    QTest::qWait(220);
    CHECK(!popup->isVisible());
    reset("// int bogus_var;\nstring s=\"int bogus_var;\";\n");
    QTest::keyClicks(&edit,"bogus_v");
    QTest::qWait(220);
    CHECK(!popup->isVisible());
    reset("");
    QTest::keyClicks(&edit,"WID");
    CHECK(shown() && name()=="WIDTH");
    reset("");
    QTest::keyClicks(&edit,"foreac");
    CHECK(shown() && name()=="foreach");
    reset("");
    QTest::keyClicks(&edit,"foreac");
    other.setFocus();
    QTest::qWait(220);
    CHECK(!popup->isVisible());
    reset("");
    QTest::keyClicks(&edit,"foreac");
    QTest::keyClick(&edit,Qt::Key_Left);
    QTest::qWait(220);
    CHECK(!popup->isVisible());
    reset("foreac");
    QTest::qWait(230);
    if(popup->isVisible()) QTest::keyClick(popup,Qt::Key_Escape);
    QTest::keyClick(&edit,Qt::Key_Space,Qt::ControlModifier);
    QTest::qWait(220);
    CHECK(!popup->isVisible());
    reset("");
    QTest::keyClicks(&edit,"foreac");
    CHECK(shown());
    QInputMethodEvent preedit(QStringLiteral("中"),{});
    QApplication::sendEvent(&edit,&preedit);
    CHECK(!popup->isVisible() && edit.toPlainText()=="foreac");
    QInputMethodEvent endIme;
    QApplication::sendEvent(&edit,&endIme);
    reset("");
    QTest::keyClicks(&edit,"foreac");
    CHECK(shown());
    edit.setReadOnly(true);
    QTest::keyClick(popup,Qt::Key_Return);
    CHECK(edit.toPlainText()=="foreac");
    return 0;
}
