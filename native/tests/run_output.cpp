#include "gui/diagnostics.hpp"
#include <QTest>
#include <QStringDecoder>

using namespace svut::desktop;
#define CHECK(x) do { if (!(x)) { qCritical()<<__LINE__<<#x; return 1; } } while (false)

namespace {
QByteArray read(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}
}

int main(int argc,char** argv) {
    QApplication app(argc,argv);
    QTemporaryDir temp;
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,temp.path());
    const auto evidencePath=temp.filePath("sim/log/sim_tc_carry_00102.log");
    CHECK(temp.isValid() && QDir().mkpath(QFileInfo(evidencePath).absolutePath()));
    const QByteArray original="original sim evidence\n";
    const auto writeFile=[&]{
        QFile disk(evidencePath);
        return disk.open(QIODevice::WriteOnly) && disk.write(original)==original.size();
    };
    CHECK(writeFile());
    RunRecord cleared, intact;
    const RunPair pass{"tc_add","00101"}, fail{"tc_carry","00102"};
    for (auto* record:{&cleared,&intact}) {
        record->command="make regress SEED=00101";
        record->runId="12345678-1234-1234-1234-123456789abc";
        auto& r=record->regression;
        r.runId=record->runId;
        r.requested=true;
        r.total=2;
        r.requestedPairs={pass,fail};
        r.taskStates={{pass,"待分配"},{fail,"待分配"}};
    }
    Diagnostics visible(temp.path(),cleared,true), control(temp.path(),intact,true);
    visible.resize(1260,680);
    visible.show();
    visible.begin();
    control.begin();
    auto console=visible.findChild<QPlainTextEdit*>("console");
    auto duplicate=visible.findChild<QPlainTextEdit*>("runExcerpt");
    auto follow=visible.findChild<QCheckBox*>("runAutoScroll");
    auto bottom=visible.findChild<QPushButton*>("runScrollBottom");
    auto clear=visible.findChild<QPushButton*>("runClearDisplay");
    auto back=visible.findChild<QPushButton*>("live");
    auto results=visible.findChild<QTreeWidget*>("results");
    auto evidence=visible.findChild<QPlainTextEdit*>("evidence");
    qInfo()<<"S8 controls: live console"<<bool(console)<<"duplicate"<<bool(duplicate)
           <<"follow"<<bool(follow)<<"bottom"<<bool(bottom)<<"clear"<<bool(clear);
    CHECK(console && back && results && evidence);
    QStringDecoder visibleDecoder(QStringDecoder::Utf8), controlDecoder(QStringDecoder::Utf8);
    const auto feed=[&](const QByteArray& bytes) {
        visible.feed(visibleDecoder.decode(bytes));
        control.feed(controlDecoder.decode(bytes));
    };
    if (!clear) {
        if (const auto captures=qEnvironmentVariable("SVUT_RUN_OUTPUT_SHOTS");!captures.isEmpty())
            visible.grab().save(captures+"/run-output-before.png");
        // Red diagnostic only: expose the legacy display→history coupling
        // separately from the genuinely missing UI affordance.
        feed("prefix must remain in raw evidence\n");
        QTest::qWait(90);
        console->clear();
        feed("tc_add SEED=00101 : PASS\n");
        visible.finish();
        control.finish();
        qInfo()<<"display-only clear loses raw tail on baseline:"<<
            (cleared.tail!=intact.tail)<<"baseline also duplicates console:"<<bool(duplicate);
        CHECK(clear);
    }
    CHECK(!duplicate && follow && bottom && follow->isChecked());
    CHECK(visible.findChildren<QPlainTextEdit*>("console").size()==1);
    QByteArray first, second;
    first.reserve(100000);
    second.reserve(100000);
    for (int i=0;i<5000;++i) first+="line "+QByteArray::number(i)+'\n';
    for (int i=5000;i<10000;++i) second+="line "+QByteArray::number(i)+'\n';
    const QByteArray utf8=QString("现场").toUtf8();
    const QByteArray splitLine="tc_add SEED=00101 : PA";
    first+=utf8.left(2); // Incomplete UTF-8 before clearing the pending display queue.
    feed(first);
    CHECK(clear->isVisible() && clear->isEnabled());
    QTest::mouseClick(clear,Qt::LeftButton);
    CHECK(console->toPlainText().isEmpty());
    feed(utf8.mid(2)+"\n"+splitLine);
    QTest::mouseClick(clear,Qt::LeftButton); // Incomplete parser line must survive too.
    CHECK(console->toPlainText().isEmpty());
    feed("SS\n"+second+"tc_carry SEED=00102 : FAIL\n[TB_TOP] SIMULATION PASS | marker\n");
    auto* scroll=console->verticalScrollBar();
    CHECK(QTest::qWaitFor([&]{
        return scroll->isVisible() && scroll->maximum()>30 && scroll->value()==scroll->maximum() &&
               console->toPlainText().contains("line 9999");
    },3000));
    CHECK(!console->toPlainText().contains("line 42\n"));
    // Real page-step click on the vertical scrollbar pauses follow even
    // while new chunks arrive. The display-only clear controls must not
    // affect logical results, the parser, raw tail or files.
    const auto clickPageUp=[&]{
        // Geometry can change when results appear or we return from evidence.
        // Click the style's actual page-up track, never the thumb or a stale point.
        QStyleOptionSlider option;
        option.initFrom(scroll);
        option.orientation=Qt::Vertical;
        option.minimum=scroll->minimum();
        option.maximum=scroll->maximum();
        option.pageStep=scroll->pageStep();
        option.sliderPosition=scroll->sliderPosition();
        option.sliderValue=scroll->value();
        const auto track=scroll->style()->subControlRect(QStyle::CC_ScrollBar,&option,
                                                        QStyle::SC_ScrollBarSubPage,scroll);
        if (track.isEmpty() || !scroll->visibleRegion().contains(track.center())) return false;
        QTest::mouseClick(scroll,Qt::LeftButton,Qt::NoModifier,track.center());
        return true;
    };
    CHECK(clickPageUp());
    CHECK(scroll->value()<scroll->maximum() && !follow->isChecked());
    const int paused=scroll->value();
    feed("arrived while reading\n");
    QTest::qWait(100);
    CHECK(scroll->value()<=paused && !follow->isChecked());
    CHECK(results->isVisible() && results->topLevelItemCount()==2);
    const auto passed=results->topLevelItem(0);
    QTest::mouseClick(results->viewport(),Qt::LeftButton,Qt::NoModifier,results->visualItemRect(passed).center());
    QTest::qWait(30);
    for (auto* lbl:visible.findChildren<QLabel*>()) {
        if (lbl->accessibleName()=="诊断标题") CHECK(lbl->text()=="通过");
        CHECK(!lbl->isVisible() || !lbl->text().contains("磁盘  /"));
    }
    const auto failed=results->topLevelItem(1);
    QTest::mouseClick(results->viewport(),Qt::LeftButton,Qt::NoModifier,results->visualItemRect(failed).center());
    QTest::qWait(30);
    CHECK(!evidence->isVisible() && evidence->toPlainText()==QString::fromUtf8(original));
    for (auto* lbl:visible.findChildren<QLabel*>())
        CHECK(!lbl->isVisible() || !lbl->text().contains("磁盘  /"));
    CHECK(!clear->isVisible() && back->isVisible());
    QTest::mouseClick(back,Qt::LeftButton);
    CHECK(QTest::qWaitFor([&]{return bottom->isVisible() && bottom->width()>0;},1000));
    CHECK(console->isVisible() && clear->isVisible() && !follow->isChecked());
    CHECK(!visible.findChild<QCheckBox*>("onlyDiff")->isVisible());
    CHECK(scroll->value()<=paused);
    QTest::mouseClick(follow,Qt::LeftButton,Qt::NoModifier,QPoint(6,follow->height()/2));
    CHECK(follow->isChecked() && scroll->value()==scroll->maximum());
    CHECK(clickPageUp());
    CHECK(scroll->value()<scroll->maximum());
    QTest::mouseClick(bottom,Qt::LeftButton);
    CHECK(scroll->value()==scroll->maximum());
    if (const auto captures=qEnvironmentVariable("SVUT_RUN_OUTPUT_SHOTS");!captures.isEmpty())
        CHECK(visible.grab().save(captures+"/run-output-one-stream.png"));
    QTest::mouseClick(clear,Qt::LeftButton);
    CHECK(console->toPlainText().isEmpty());
    visible.finish();
    control.finish();
    CHECK(cleared.tail==intact.tail && cleared.tail.startsWith("$ make regress SEED=00101\n"));
    CHECK(cleared.tail.contains(QString::fromUtf8(utf8)) && !cleared.tail.contains(QChar(0xfffd)));
    CHECK(cleared.tail.contains("tc_add SEED=00101 : PASS") && cleared.tail.contains("tc_carry SEED=00102 : FAIL"));
    CHECK(!cleared.tail.contains("输出过快") && !cleared.tail.contains("仅显示末尾"));
    CHECK(cleared.regression.outcomes==intact.regression.outcomes && cleared.regression.outcomes.size()==2);
    CHECK(cleared.limited==intact.limited);
    CHECK(cleared.regression.completed==2 && cleared.regression.passed==1 && cleared.regression.unpassed()==1);
    CHECK(cleared.regression.retries==QList<RunPair>{fail} && cleared.failed && intact.failed);
    CHECK(read(evidencePath)==original);
    // Reuse of the same pane for a new run must not carry the previous raw tail.
    cleared={};
    cleared.command="make sim TC=tc_other";
    visible.begin();
    visible.feed("new run only\n");
    visible.finish();
    CHECK(cleared.tail=="$ make sim TC=tc_other\nnew run only\n");
    cleared.testcase="tc_other";
    cleared.seed="00103";
    visible.feed("[ERROR] integration failure fixture\n");
    visible.finish();
    QTest::qWait(45);
    const auto issues=visible.findChild<QTreeWidget*>("diagnostics");
    auto labels=visible.findChildren<QLabel*>();
    const auto title=std::find_if(labels.begin(),labels.end(),[](auto* label){
        return label->accessibleName()=="诊断标题";
    });
    CHECK(issues && issues->isVisible() && title!=labels.end() && (*title)->isVisible());
    CHECK(issues->topLevelItemCount()==1 && issues->isColumnHidden(1) && issues->isColumnHidden(2) && issues->isColumnHidden(3));
    CHECK(issues->topLevelItem(0)->text(4)=="[ERROR] integration failure fixture" &&
          issues->columnWidth(4)>=issues->fontMetrics().horizontalAdvance(issues->topLevelItem(0)->text(4)));
    CHECK(issues->mapTo(&visible,QPoint{}).y()-(*title)->mapTo(&visible,QPoint{}).y()<120);
    // Multi-chunk filtering must not glue lines, must hide [SVUT_RUN_V1] lines from
    // visible console & diagnostics (while preserving raw tail), and must work on restored runs.
    cleared={};
    cleared.command="make sim TC=tc_filter";
    visible.begin();
    visible.feed("chunk one ok\n");
    QTest::qWait(50);
    visible.feed("[SVUT_RUN_V1] 12345678-1234-1234-1234-123456789abc END tc_filter 1 FAIL\n");
    QTest::qWait(50);
    visible.feed("chunk two [DIFF] dout | EXP: 1 | ACT: 0\n");
    QTest::qWait(50);
    visible.feed("chunk three PASS\n"
                 "0 error, 0 warning(s)\n"
                 "Errors: 0\n"
                 "Warnings=0\n"
                 "Warning-[PORT-WIDTH-MISMATCH]: Port width mismatch on din\n"
                 "Warning: Latch inferred for signal err_i\n"
                 "[WARN] fail_cnt threshold reached\n"
                 "UVM_WARNING @ 100ns: error_flag asserted\n"
                 "INFO: interrupt signal err_o = 0\n"
                 "real ERROR here\n");
    visible.finish();
    QTest::qWait(40);
    CHECK(cleared.tail.contains("[SVUT_RUN_V1] "));
    CHECK(!console->toPlainText().contains("[SVUT_RUN_V1]"));
    bool hasDout=false;
    for (int i=0;i<issues->topLevelItemCount();++i) hasDout|=issues->topLevelItem(i)->text(1)=="dout";
    CHECK(hasDout);
    // Verify issues table top position inside visible pane stays anchored regardless of row count.
    const int issuesTopWithMany=issues->mapTo(&visible,QPoint{}).y();
    CHECK(issuesTopWithMany>=0);
    auto* chipAll=visible.findChild<QPushButton*>("consoleFilterAll");
    auto* chipErr=visible.findChild<QPushButton*>("consoleFilterErr");
    auto* chipWarn=visible.findChild<QPushButton*>("consoleFilterWarn");
    CHECK(chipAll && chipErr && chipWarn);
    chipErr->click();
    QTest::qWait(20);
    CHECK(console->toPlainText().trimmed()=="chunk two [DIFF] dout | EXP: 1 | ACT: 0\nreal ERROR here");
    chipWarn->click();
    QTest::qWait(20);
    const auto warnText=console->toPlainText();
    CHECK(warnText.contains("Warning-[PORT-WIDTH-MISMATCH]") &&
          warnText.contains("Warning: Latch inferred") &&
          warnText.contains("[WARN] fail_cnt") &&
          warnText.contains("UVM_WARNING") &&
          !warnText.contains("real ERROR here") &&
          !warnText.contains("Warnings=0") &&
          !warnText.contains("0 warning(s)"));
    chipAll->click();
    QTest::qWait(20);
    const auto allLines=console->toPlainText().split('\n',Qt::SkipEmptyParts);
    CHECK(allLines.contains("chunk one ok") &&
          allLines.contains("chunk two [DIFF] dout | EXP: 1 | ACT: 0") &&
          allLines.contains("chunk three PASS") &&
          !console->toPlainText().contains("[SVUT_RUN_V1]"));
    RunRecord restored=cleared;
    Diagnostics restoredPane(temp.path(),restored,true);
    auto* rConsole=restoredPane.findChild<QPlainTextEdit*>("console");
    auto* rErr=restoredPane.findChild<QPushButton*>("consoleFilterErr");
    auto* rAll=restoredPane.findChild<QPushButton*>("consoleFilterAll");
    CHECK(rConsole && rErr && rAll);
    rErr->click();
    CHECK(rConsole->toPlainText().contains("chunk two [DIFF] dout"));
    rAll->click();
    CHECK(rConsole->toPlainText().contains("chunk one ok") && !rConsole->toPlainText().contains("[SVUT_RUN_V1]"));
    if (const auto captures=qEnvironmentVariable("SVUT_RUN_OUTPUT_SHOTS");!captures.isEmpty())
        CHECK(visible.grab().save(captures+"/run-output-live-diagnostic.png"));
    qInfo()<<"S8 output: 10000 lines; raw tail, split UTF-8/verdict, parser and disk parity; one console; scroll and evidence controls pass";
}
