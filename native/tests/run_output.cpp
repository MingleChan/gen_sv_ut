#include "gui/diagnostics.hpp"
#include "gui/table_widths.hpp"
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
    // D01: split a wire event between reads, and isolate its fields from
    // legacy snapshots, aggregate counters, and unrelated events.
    {
        RunRecord events;
        events.testcase="tc_debug";
        events.seed="0007";
        Diagnostics panel(temp.path(),events,true);
        panel.begin();
        const QString skip="[SVUT_ISSUE_V1] KIND=SKIP CH=ADD TXN=17 CYCLE=42 FIELD=carry_o EXP=1 ACT=0";
        const QString extra="[SVUT_ISSUE_V1] KIND=EXTRA CH=- TXN=- CYCLE=91 FIELD=- EXP=- ACT=zx";
        panel.feed("[SCB MISMATCH][ch=old] RM txn_id=99\nTrigger Input Snapshot : { other=1 }\n");
        panel.feed(skip.left(22));
        panel.feed(skip.mid(22)+"\r\n"+extra+"\n");
        panel.feed("[SVUT_FIELD_V1] CH=ADD FIELD=carry_o REQUIRED=10 CHECKED=9 MISSED=1 UNKNOWN=0 DIFF=0\n");
        panel.feed("[DIFF] other_port | EXP: 1 | ACT: 0\n");
        panel.finish();
        auto tree=panel.findChild<QTreeWidget*>("diagnostics");
        CHECK(tree && tree->topLevelItemCount()==3 && events.failed && events.eventCount==2);
        auto first=tree->topLevelItem(0);
        CHECK(first==tree->currentItem() && first->text(0)=="ADD  #17" && first->text(1)=="carry_o");
        CHECK(first->text(2)=="1" && first->text(3)=="0" && first->text(4).contains("漏检"));
        CHECK(first->data(0,Qt::UserRole).toString()==skip && first->text(4).contains("周期 42"));
        CHECK(panel.failureContext().contains("SEED=0007") && !panel.failureContext().contains("other"));
        tree->setCurrentItem(tree->topLevelItem(1));
        const auto actual=panel.failureContext();
        CHECK(actual.contains(extra) && actual.contains("多余输出") && actual.contains("周期 91"));
        CHECK(!actual.contains("#17") && !actual.contains("carry_o") && !actual.contains("other"));
        CHECK(tree->topLevelItem(2)->text(0).isEmpty() && tree->topLevelItem(2)->text(4).isEmpty());
        for (const auto& kind:QStringList{"DIFF","UNKNOWN","MISSING","VALID_X"}) {
            RunRecord one;
            one.parse(QString(skip).replace("SKIP",kind).replace("CYCLE=42","CYCLE=-")
                      .replace("ACT=0","ACT=Xz"));
            CHECK(one.eventCount==1 && one.issues.front().cells[3]=="Xz");
            CHECK(one.issues.front().cells[4].contains("周期 未采集"));
            CHECK((one.issues.front().kind==QMap<QString,QString>({{"DIFF","数值不匹配"},{"UNKNOWN","未知值"},
                  {"MISSING","缺少输出"},{"VALID_X","有效信号未知"}}).value(kind)));
        }
        for (const auto& line:QStringList{"prefix "+skip,skip+" ",skip+" [DIFF] fake | EXP: 1 | ACT: 0",
                QString(skip).replace("KIND=SKIP","KIND=INVALID"),QString(skip).replace("17","17z"),
                QString(skip).replace("ACT=0","ACT=?"),QString(skip).replace("42","18446744073709551616")}) {
            RunRecord bad;
            bad.parse(line);
            CHECK(bad.issues.isEmpty() && bad.issueProblem.contains("格式无效"));
        }
        RunRecord saturated;
        for (int i=0;i<2000;++i) saturated.parse("[DIFF] legacy | EXP: 1 | ACT: 0");
        saturated.parse(skip);
        CHECK(saturated.limited && saturated.issues.size()==2000 && saturated.issues.last().raw==skip);
        qInfo()<<"D01 six issue types, selection, malformed events and row limit passed";
    }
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
    bool pendingAudit=false;
    for (auto* lbl:visible.findChildren<QLabel*>()) {
        if (lbl->accessibleName()=="诊断标题") {
            CHECK(lbl->text()=="日志标记 PASS · 待核验");
            pendingAudit=true;
        }
        CHECK(!lbl->isVisible() || !lbl->text().contains("磁盘  /"));
    }
    CHECK(pendingAudit);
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
    // Issue 4: jumpFirstConsoleErr must skip command echoes, INFO/DEBUG lines with error/fail
    // variable names, warnings, zero-count summaries, and PASS lines, and jump to the first real error.
    cleared={};
    cleared.command="make all MODE=normal TC=tc_error_case SEED=101";
    visible.begin();
    visible.feed("uvs compile -sv -logfile log/run-1/comp.log -filelist ../rtl/rtl.f\n"
                 "./uvsim -logfile log/sim_tc_fail_101.log +TC=tc_fail\n"
                 "[INFO] err_cnt=1 bus_fail=0 check_mismatch=1\n"
                 "[DEBUG] error_flag=1\n"
                 "Warning: signal fail_en has latch\n"
                 "UVM_WARNING: error_count=3\n"
                 "Errors: 0, Warnings: 0\n"
                 "error_cnt = 1'b0\n"
                 "  tc_error_case            SEED=101        : PASS\n"
                 "  [ERROR] actual first error line\n"
                 "  [ERROR] second error line\n");
    visible.finish();
    QTest::qWait(40);
    auto* jumpFirst=visible.findChild<QPushButton*>("jumpFirstConsoleErr");
    CHECK(jumpFirst);
    // Trigger jump from Warning filter mode to verify filter reset + accurate positioning.
    chipWarn->click();
    QTest::qWait(20);
    jumpFirst->click();
    QTest::qWait(20);
    CHECK(chipAll->isChecked() && !follow->isChecked());
    CHECK(console->textCursor().block().text().trimmed()=="[ERROR] actual first error line");
    CHECK(console->extraSelections().size()==1 &&
          console->extraSelections().first().cursor.block().text().trimmed()=="[ERROR] actual first error line");

    // When no real error exists, jumpFirstConsoleErr must clear stale highlight instead of jumping to INFO/WARN.
    cleared={};
    cleared.command="make sim TC=tc_clean_error_name SEED=101";
    visible.begin();
    visible.feed("[INFO] err_cnt=0 fail_flag=1\n"
                 "Warning: minor mismatch_cnt warning\n"
                 "0 errors, 1 warning\n");
    visible.finish();
    QTest::qWait(40);
    jumpFirst->click();
    QTest::qWait(20);
    CHECK(console->extraSelections().isEmpty());

    // Issue 5: openSelectedLogFile keyword search must keep full log context, clear stale error
    // highlight, highlight exact keyword spans (not shifted by synthetic line prefixes), and navigate.
    const QString searchLogPath=temp.filePath("sim/log/sim_tc_other_00103.log");
    {
        QFile f(searchLogPath);
        CHECK(f.open(QIODevice::WriteOnly));
        f.write("line1 normal info about dout signal\n"
                "line2 context without keyword\n"
                "line3 [WARN] warning with DOUT and dout twice\n"
                "err_row [ERROR] mismatch on dout expected 10\n"
                "line5 trailing context\n");
    }
    cleared={};
    cleared.command="make sim TC=tc_other SEED=00103";
    cleared.testcase="tc_other";
    cleared.seed="00103";
    visible.begin();
    visible.feed("ok\n");
    visible.finish();
    bool searchVerified=false;
    QTimer::singleShot(0,&app,[&]{
        auto* dlg=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dlg || dlg->objectName()!="logFileDialog") { qWarning()<<"no logFileDialog"; if (dlg) dlg->reject(); return; }
        auto* view=dlg->findChild<QPlainTextEdit*>("logFileView");
        auto* search=dlg->findChild<QLineEdit*>("logSearch");
        auto* countLbl=dlg->findChild<QLabel*>("logSearchCount");
        auto* prevBtn=dlg->findChild<QPushButton*>("logSearchPrev");
        auto* nextBtn=dlg->findChild<QPushButton*>("logSearchNext");
        auto* errBtn=dlg->findChild<QPushButton*>("logFilterErr");
        if (!view || !search || !countLbl || !prevBtn || !nextBtn || !errBtn) { dlg->reject(); return; }
        QTest::qWait(30);
        // Full log mode: search "dout" -> 4 matches (line1, line3 x2, line4), full context preserved.
        search->setText("dout");
        QTest::qWait(20);
        bool ok=view->toPlainText().contains("line2 context without keyword") &&
                view->toPlainText().contains("line5 trailing context") &&
                countLbl->text()=="1 / 4" &&
                view->extraSelections().size()==4;
        for (const auto& sel:view->extraSelections()) {
            ok &= !sel.format.boolProperty(QTextFormat::FullWidthSelection) &&
                  sel.cursor.selectedText().compare("dout",Qt::CaseInsensitive)==0;
        }
        // Navigate next & prev across matches.
        const int firstPos=view->textCursor().position();
        nextBtn->click();
        QTest::qWait(10);
        ok &= countLbl->text()=="2 / 4" && view->textCursor().position()!=firstPos;
        prevBtn->click();
        QTest::qWait(10);
        ok &= countLbl->text()=="1 / 4" && view->textCursor().position()==firstPos;
        // Filtered Error mode: synthetic "4: " prefix must NOT shift highlight or match "4".
        errBtn->click();
        QTest::qWait(20);
        ok &= countLbl->text()=="1 / 1" && view->extraSelections().size()==1 &&
              view->extraSelections().first().cursor.selectedText()=="dout";
        search->setText("4");
        QTest::qWait(20);
        ok &= countLbl->text()=="0 / 0" && view->extraSelections().isEmpty();
        searchVerified=ok;
        dlg->accept();
    });
    visible.openSelectedLogFile();
    CHECK(searchVerified);

    // Issue 3 acceptance: onlyDiff in Run failure card must always show [DIFF] items:
    // (a) Live stream with >2000 preceding warnings/errors (rowLimit starvation) + real dut_scb format + ANSI/EXP=
    cleared={};
    cleared.command="make all MODE=normal TC=tc_diff_stress SEED=101";
    cleared.testcase="tc_diff_stress";
    cleared.seed="101";
    visible.begin();
    // Simulate TableWidths attached while 0 diffs exist (columns 1, 2, 3 initially hidden).
    auto* diagPolicy=TableWidths::lookup(issues);
    if (!diagPolicy) diagPolicy=TableWidths::attach(issues,issues->header(),false,true);
    diagPolicy->configure("diagnostics",{"source","name","expected","actual","message"},false);
    QString manyWarns;
    manyWarns.reserve(2200*36);
    for (int i=0;i<2200;++i) manyWarns+=QString("Warning: rtl signal warn #%1\n").arg(i);
    visible.feed(manyWarns);
    visible.feed("========================================================================\n"
                 "  [SCB MISMATCH][ch=default] RM txn_id=9 (@ 100ns) vs DUT out_seq=9 (@ 110ns)\n"
                 "------------------------------------------------------------------------\n"
                 "  Trigger Input Snapshot : { din=0x5 }\n"
                 "------------------------------------------------------------------------\n"
                 "  [DIFF] dout                 | EXP: 0x6 | ACT: 0x5\n"
                 "  \x1b[31m[DIFF] valid | EXP=1 | ACT=0\x1b[0m\n"
                 "  [TB_TOP] SIMULATION FAIL\n");
    visible.finish();
    // Simulate resize / narrow->wide TableWidths layout refresh: cols 1, 2, 3 must NOT be re-hidden!
    diagPolicy->configure("diagnostics",{"source","name","expected","actual","message"},true);
    QTest::qWait(40);
    auto* onlyDiff=visible.findChild<QCheckBox*>("onlyDiff");
    CHECK(onlyDiff && onlyDiff->isVisible());
    CHECK(!issues->isColumnHidden(1) && !issues->isColumnHidden(2) && !issues->isColumnHidden(3));
    onlyDiff->setChecked(true);
    QTest::qWait(20);
    QStringList visibleDiffSignals;
    int hiddenNonDiff=0;
    for (int i=0;i<issues->topLevelItemCount();++i) {
        auto* item=issues->topLevelItem(i);
        if (!item->isHidden()) visibleDiffSignals<<item->text(1)+"="+item->text(2)+"/"+item->text(3);
        else ++hiddenNonDiff;
    }
    CHECK(visibleDiffSignals.contains("dout=0x6/0x5") && visibleDiffSignals.contains("valid=1/0") &&
          visibleDiffSignals.size()==2 && hiddenNonDiff>0);
    CHECK(!issues->isColumnHidden(1) && !issues->isColumnHidden(2) && !issues->isColumnHidden(3));
    // Toggling onlyDiff off and back on must consistently show diff rows.
    onlyDiff->setChecked(false);
    QTest::qWait(20);
    onlyDiff->setChecked(true);
    QTest::qWait(20);
    int visibleCountAfterToggle=0;
    for (int i=0;i<issues->topLevelItemCount();++i)
        if (!issues->topLevelItem(i)->isHidden()) ++visibleCountAfterToggle;
    CHECK(visibleCountAfterToggle==2);

    // (b) Large (>600 KiB, exceeding tailLimit 512 KiB) disk log with early [DIFF] + parallel regression
    //     where live stdout has 0 [DIFF] lines: checking onlyDiff auto-selects failed row and displays early [DIFF]!
    const auto bigLogPath=temp.filePath("sim/log/sim_tc_big_101.log");
    {
        QFile big(bigLogPath);
        CHECK(big.open(QIODevice::WriteOnly));
        big.write("  [SCB MISMATCH][ch=pipe] RM txn_id=3 (@ 30ns) vs DUT out_seq=3 (@ 40ns)\n"
                  "  Trigger Input Snapshot : { a=0x10 }\n"
                  "  [DIFF] dout | EXP: 0xaa | ACT: 0xbb\n");
        const QByteArray pad(120,'x');
        for (int i=0;i<5000;++i) big.write("[INFO] filler line "+pad+"\n");
        big.write("  [TB_TOP] SIMULATION FAIL\n");
    }
    CHECK(QFileInfo(bigLogPath).size()>550*1024);
    cleared={};
    cleared.command="make regress REGRESS_JOBS=4";
    cleared.regression.requested=true;
    cleared.regression.total=1;
    visible.begin();
    // Parallel regression stdout has only verdict line, no [DIFF] lines!
    visible.feed("  tc_big                   SEED=101        : FAIL\n");
    visible.finish();
    QTest::qWait(30);
    CHECK(results->topLevelItemCount()==1 && results->currentItem()==nullptr);
    onlyDiff->setChecked(true);
    QTest::qWait(30);
    CHECK(results->currentItem()==results->topLevelItem(0));
    CHECK(!issues->isColumnHidden(1) && !issues->isColumnHidden(2) && !issues->isColumnHidden(3));
    bool foundEarlyBigDiff=false;
    for (int i=0;i<issues->topLevelItemCount();++i) {
        auto* item=issues->topLevelItem(i);
        if (!item->isHidden() && item->text(1)=="dout" && item->text(2)=="0xaa" && item->text(3)=="0xbb")
            foundEarlyBigDiff=true;
    }
    CHECK(foundEarlyBigDiff);

    if (const auto captures=qEnvironmentVariable("SVUT_RUN_OUTPUT_SHOTS");!captures.isEmpty())
        CHECK(visible.grab().save(captures+"/run-output-live-diagnostic.png"));
    qInfo()<<"S8 output & Issue 3 onlyDiff acceptance passed";
}
