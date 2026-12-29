#include "gui/event_values.hpp"
#include "event_value_fixture.hpp"
#include <QtWidgets>
#include <QTest>
#include <QClipboard>
namespace {
void choose(QComboBox* control,int index){
    control->setFocus(Qt::TabFocusReason);
    QTest::keyClick(control,Qt::Key_Home);
    for(int i=0;i<index;++i)QTest::keyClick(control,Qt::Key_Down);
}
bool enter(QSpinBox* control,int value){
    auto* edit=control->findChild<QLineEdit*>();
    if(!edit)return false;
    QTest::mouseClick(edit,Qt::LeftButton);
    QTest::keyClick(edit,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(edit,QString::number(value));
    QTest::keyClick(edit,Qt::Key_Tab);
    return control->value()==value;
}
bool capture(QWidget& panel,const QString& name){
    const auto path=qEnvironmentVariable("SVUT_D03_SCREENSHOT_DIR");
    return path.isEmpty()||(QDir().mkpath(path)&&panel.grab().save(QDir(path).filePath(name+".png")));
}
}
#define CHECK(c) do {if(!(c)){qCritical()<<__LINE__<<#c;return 1;}}while(false)

int main(int argc,char** argv){
    QApplication app(argc,argv);
    CHECK(argc==2);
    using d03_fixture::event;
    using namespace svut::event_values;
    svut::desktop::EventValuePanel panel;
    panel.resize(1040,760);panel.show();
    auto* format=panel.findChild<QComboBox*>("eventValueFormat");
    auto* fraction=panel.findChild<QSpinBox*>("eventValueFraction");
    auto* filter=panel.findChild<QComboBox*>("eventValueFilter");
    auto* bit=panel.findChild<QSpinBox*>("eventValueBit");
    auto* jump=panel.findChild<QPushButton*>("eventValueJump");
    auto* copy=panel.findChild<QPushButton*>("eventValueCopyRaw");
    auto* table=panel.findChild<QTableView*>("eventValueBitTable");
    auto* expected=panel.findChild<QPlainTextEdit*>("eventValueExpected");
    auto* actual=panel.findChild<QPlainTextEdit*>("eventValueActual");
    auto* mask=panel.findChild<QPlainTextEdit*>("eventValueMask");
    auto* state=panel.findChild<QLabel*>("eventValueState");
    auto* identity=panel.findChild<QLabel*>("eventValueIdentity");
    auto* summary=panel.findChild<QLabel*>("eventValueSummary");
    CHECK(format&&fraction&&filter&&bit&&jump&&copy&&table&&expected&&actual&&mask&&state&&identity&&summary);
    CHECK(!copy->isEnabled()&&!format->isEnabled()&&table->model()->rowCount()==0);

    // Accepted actual S13 backend evidence is read by the product E03
    // indexer from its original recorded file before selecting the D03 view.
    auto real=d03_fixture::real_event(argv[1]);
    panel.setEvent(real);
    QTest::qWait(25);
    CHECK(panel.property("eventValueRunId").toString()==QString::fromStdString(real.run));
    CHECK(panel.property("eventValueSeq").toULongLong()==17&&identity->text().contains("rsp_data")&&
          identity->text().contains("tick 16"));
    CHECK(expected->toPlainText()=="0x55"&&actual->toPlainText()=="0x55"&&mask->toPlainText()=="0xFF");
    CHECK(state->text().contains("8 位")&&summary->text().contains("已知相同 8"));
    CHECK(actual->isReadOnly()&&table->model()->rowCount()==8);
    QTest::mouseClick(copy,Qt::LeftButton);
    CHECK(QApplication::clipboard()->text()==QString::fromStdString(std::string(svut::events::row_tag)+real.wire));
    CHECK(capture(panel,"D03-real-backend"));
    choose(format,1);CHECK(format->currentData().toInt()==int(Format::binary));
    CHECK(expected->toPlainText()=="0b01010101");
    QTest::mouseClick(expected->viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(12,12));
    QTest::keyClick(expected,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClick(expected,Qt::Key_C,Qt::ControlModifier);
    CHECK(QApplication::clipboard()->text()=="0b01010101");
    choose(format,2);CHECK(actual->toPlainText()=="85"); // exact unsigned raw
    choose(format,3);CHECK(actual->toPlainText()=="85"); // exact signed raw

    // Independently created valid V2 mixed-state record. The real model must
    // display selected known mismatches and raw X/Z/ignored bits separately.
    const auto mixed=event(9,"1xz0010xz","0zx1011x0","101101010","UNKNOWN");
    panel.setEvent(mixed);choose(format,0);
    CHECK(expected->toPlainText()=="0x1[xz00][10xz]"&&actual->toPlainText()=="0x0[zx10][11x0]");
    CHECK(state->text().contains("9 位")&&state->text().contains("补 3 位"));
    CHECK(actual->property("valuePadding").toUInt()==3&&table->model()->rowCount()==9);
    CHECK(summary->text().contains("已知差异 2")&&summary->text().contains("X/Z 未知 2")&&
          summary->text().contains("原始 X/Z 4")&&summary->text().contains("屏蔽 2"));
    CHECK(table->model()->index(0,0).data().toInt()==8&&table->model()->index(8,0).data().toInt()==0);
    choose(filter,1);CHECK(table->model()->rowCount()==2);
    const auto highest=table->model()->index(0,0);
    const auto rect=table->visualRect(highest);
    CHECK(rect.isValid());
    QTest::mouseClick(table->viewport(),Qt::LeftButton,Qt::NoModifier,rect.center());
    CHECK(bit->value()==8&&table->currentIndex().data(Qt::UserRole).toInt()==8);
    CHECK(table->model()->index(0,4).data().toString()=="已知差异");
    CHECK(table->model()->index(0,4).data(Qt::AccessibleTextRole).toString().contains("物理位 8"));
    choose(filter,2);CHECK(table->model()->rowCount()==4);
    const auto hiddenUnknown=table->model()->index(0,4).data().toString();
    CHECK(hiddenUnknown.contains("掩码排除")&&hiddenUnknown.contains("原始 X/Z"));
    CHECK(enter(bit,2));QTest::mouseClick(jump,Qt::LeftButton);
    CHECK(filter->currentIndex()==0&&table->model()->rowCount()==9&&table->currentIndex().data(Qt::UserRole).toInt()==2);
    CHECK(table->model()->index(table->currentIndex().row(),4).data().toString().contains("原始差异（未比较）"));
    QTest::mouseClick(copy,Qt::LeftButton);
    CHECK(QApplication::clipboard()->text()==QString::fromStdString(std::string(svut::events::row_tag)+mixed.wire));
    CHECK(capture(panel,"D03-mixed-unknown-masked"));
    choose(format,3);
    CHECK(actual->property("valueState").toString()=="unknown"&&actual->toPlainText().contains("X/Z"));
    choose(format,4);
    CHECK(fraction->isEnabled()&&actual->property("valueState").toString()=="unknown");
    CHECK(mask->toPlainText()=="0b101101010");

    const auto signedQ=event(9,"000000000","100000001","111111111");
    panel.setEvent(signedQ);
    CHECK(format->currentData().toInt()==int(Format::signed_q)&&enter(fraction,4));
    CHECK(actual->toPlainText()=="-15.9375"&&expected->toPlainText()=="0");
    CHECK(state->text().contains("2^4")&&actual->property("valueWidth").toULongLong()==9);
    CHECK(capture(panel,"D03-negative-Q"));

    // At narrow geometry both the long value and the physical-bit table
    // remain navigable; padding must not appear as additional bit rows.
    const auto high=event(1024,std::string(1024,'0'),"1"+std::string(1023,'0'),std::string(1024,'1'));
    panel.resize(520,710);panel.setEvent(high);choose(format,1);QTest::qWait(40);
    CHECK(actual->toPlainText()==QString::fromStdString("0b1"+std::string(1023,'0')));
    CHECK(actual->horizontalScrollBar()->maximum()>0&&table->model()->rowCount()==1024);
    CHECK(enter(bit,1023));QTest::mouseClick(jump,Qt::LeftButton);
    CHECK(table->currentIndex().data(Qt::UserRole).toInt()==1023);
    CHECK(enter(bit,0));QTest::mouseClick(jump,Qt::LeftButton);
    CHECK(table->currentIndex().data(Qt::UserRole).toInt()==0&&table->verticalScrollBar()->value()>0);
    choose(format,4);CHECK(enter(fraction,1024));CHECK(actual->toPlainText()=="-0.5");
    CHECK(enter(bit,1023));QTest::mouseClick(jump,Qt::LeftButton);
    CHECK(capture(panel,"D03-wide-1024-bit"));

    // Replacing a selected event with unavailable/over-limit/cancelled
    // evidence clears every previous value/row rather than fabricating zero.
    const auto over=event(1025,std::string(1025,'0'),std::string(1025,'1'),std::string(1025,'1'));
    panel.setEvent(over);
    CHECK(state->text().contains("1025")&&table->model()->rowCount()==0&&!format->isEnabled()&&copy->isEnabled());
    CHECK(actual->property("valueState").toString()=="unsupported"&&actual->toPlainText()!="-0.5");
    auto malformed=signedQ;malformed.actual="1";
    panel.setEvent(malformed);
    CHECK(!copy->isEnabled()&&table->model()->rowCount()==0&&actual->property("valueState").toString()=="invalid");
    svut::events::Event legacy;legacy.kind="ISSUE";legacy.result="SKIP";
    panel.setEvent(legacy);
    CHECK(!copy->isEnabled()&&table->model()->rowCount()==0&&actual->property("valueState").toString()=="missing");
    panel.setEvent(real);panel.reset("事件索引已取消");
    CHECK(state->text()=="事件索引已取消"&&!copy->isEnabled()&&!format->isEnabled()&&table->model()->rowCount()==0);
    CHECK(!panel.property("eventValueSeq").isValid()&&!identity->text().contains(QString::fromStdString(real.run)));
    CHECK(actual->toPlainText()=="— 未采集");
    qInfo()<<"D03 actual Qt keyboard/mouse, exact copy, original source, 1024-bit jump, stale clearing PASS";
    return 0;
}
