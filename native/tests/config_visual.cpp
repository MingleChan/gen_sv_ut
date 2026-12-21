// Design comparison fixture, not a golden screenshot test. Load generated public
// RTL in the same Window used by the desktop app; never synthesize UI pixels.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtWidgets>
#include <QTest>

#define CHECK(c) do { if (!(c)) { qCritical() << __LINE__ << #c; return 1; } } while (false)
using namespace svut::desktop;

static bool write(const QString& path,const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size();
}

int main(int argc,char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
#ifdef Q_OS_UNIX
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.path()));
#endif
    QApplication app(argc,argv);
    const auto args=app.arguments();
    CHECK(args.size()==4);
    const auto output=QDir(args[3]).absolutePath();
    CHECK(QDir().mkpath(output));

    // Match the design's representative ALU and long-signal example. The
    // generated project stays temporary, never on the user's project path.
    QFile fixture(args[2]);
    CHECK(fixture.open(QIODevice::ReadOnly));
    auto rtl=fixture.readAll();
    CHECK(rtl.contains("output logic valid_o, carry_o,"));
    rtl.replace("output logic valid_o, carry_o,",
                "input logic [7:0] issue_queue_request_trace_tag_i,\n    output logic valid_o, carry_o,");
    const auto designRtl=tmp.filePath("demo_alu.sv");
    const auto root=tmp.filePath("alu_lab");
    CHECK(write(designRtl,rtl) && QProcess::execute(args[1],{"-f",designRtl,"-o",root})==0);
    auto rm=[](const QString& expression) {
        const auto s=QStringLiteral(
            "virtual function void calc_expected(dut_txn in_txn,\n"
            "    ref dut_txn exp_txn);\n"
            "    exp_txn = init_exp_from_in(in_txn);\n"
            "    {exp_txn.carry_o, exp_txn.result_o} =\n"
            "        %1;\n"
            "    exp_txn.check_result_o = 1'b1;\n"
            "    exp_txn.check_carry_o = 1'b1;\n"
            "endfunction\n");
        return s.arg(expression);
    };
    auto row=[](const QString& name,const QString& cond) {
        return QJsonObject{{"name",name},{"beats","1"},{"cond",cond},{"lat","2"}};
    };
    auto testcase=[](const QString& name,const QString& kind,const QString& code,
                     const QJsonArray& custom=QJsonArray{}) {
        return QJsonObject{{"name",name},{"kind",kind},{"rm_code",code},{"custom",custom}};
    };
    const auto add=rm("{1'b0, in_txn.data_a_i} + {1'b0, in_txn.data_b_i}");
    const auto xor_=rm("{1'b0, in_txn.data_a_i ^ in_txn.data_b_i}");
    const QJsonArray carry{QJsonObject{{"sig","data_a_i"},{"val","16'hffff"}}};
    const QJsonObject gui{{"draft",true},{"in_cond","valid_i"},
        {"instrs",QJsonArray{row("ADD","valid_i && !opcode_i"),row("XOR","valid_i && opcode_i")}},
        {"stim",QJsonArray{QJsonObject{{"sig","data_a_i"},{"typ","inside"},{"val","[0:127]"}},
                          QJsonObject{{"sig","valid_i"},{"typ","dist"},{"val","0:50, 1:50"}}}},
        {"cases",QJsonArray{testcase("add_smoke","ADD",add),testcase("add_carry","ADD",add,carry),
                           testcase("xor_mask","XOR",xor_)}},
        {"run",QJsonObject{{"case","tc_add_smoke"},{"seed","101"},{"txn_num","100"}}}};
    CHECK(write(root+"/ut_gui_config.json",QJsonDocument(QJsonObject{{"gui",gui}}).toJson()));
    Window window;
    window.resize(1320,780);
    window.show();
    window.openProject(root);
    CHECK(QTest::qWaitFor([&]{return !window.loading();},10000) && window.project()==root);
    auto table=window.findChild<QTableView*>();
    CHECK(table);
    QJsonObject sizes;
    auto shot=[&](const QString& name,int width=1320,int height=780) {
        window.resize(width,height);
        QTest::qWait(35);
        const auto pixels=window.grab();
        if (pixels.devicePixelRatio()!=1.0 || pixels.size()!=QSize(width,height)) {
            qCritical() << name << pixels.size() << pixels.devicePixelRatio();
            return false;
        }
        QJsonObject rects;
        for (const auto x:window.findChildren<QWidget*>()) {
            const auto key=x->objectName();
            if (key.isEmpty() || key.startsWith("qt_") || !x->isVisibleTo(&window))
                continue;
            const auto at=x->mapTo(&window,QPoint{});
            rects[key]=QJsonArray{at.x(),at.y(),x->width(),x->height()};
        }
        sizes[name]=rects;
        return pixels.save(QDir(output).filePath(name+".png"));
    };

    auto button=[&](const char* id){return window.findChild<QPushButton*>(id);};
    auto edit=[&](const char* id){return window.findChild<QLineEdit*>(id);};
    auto history=window.findChild<QUndoStack*>();
    auto scroll=window.findChild<QScrollArea*>("configSurface");
    auto rightScroll=window.findChild<QScrollArea*>("instructionConditionScroll");
    window.selectPage(Instructions);
    table->selectRow(0);
    auto expression=edit("expression");
    auto sampling=edit("sampling");
    CHECK(expression && sampling && scroll && rightScroll && history);
    expression->setFocus(Qt::OtherFocusReason);
    CHECK(shot("04-conditions"));
    auto candidate=window.findChild<QTableView*>("conditionPins");
    CHECK(candidate && candidate->model()->rowCount()==5);
    const auto candidateBottom=candidate->mapTo(&window,QPoint(0,candidate->height())).y();
    auto one=button("conditionOne");
    CHECK(one && one->mapTo(&window,QPoint()).y()>=candidateBottom);
    const auto listAt=QRect(table->mapTo(&window,QPoint()),table->size());
    auto* rightBar=rightScroll->verticalScrollBar();
    const auto previousScroll=rightBar->value();
    if (rightBar->maximum()>previousScroll) {
        QTest::keyClick(rightBar,Qt::Key_End);
        CHECK(QTest::qWaitFor([&]{return rightBar->value()==rightBar->maximum();},600));
        CHECK(QRect(table->mapTo(&window,QPoint()),table->size())==listAt);
    }
    CHECK(shot("S4-candidates-scrolled"));
    rightScroll->ensureWidgetVisible(candidate,0,12);
    QApplication::processEvents();
    CHECK(candidate->model()->index(0,0).data()=="valid_i");
    const auto original=expression->text();
    expression->selectAll();
    const auto pin=candidate->visualRect(candidate->model()->index(1,0)).center();
    CHECK(candidate->viewport()->visibleRegion().contains(pin));
    QTest::mouseClick(candidate->viewport(),Qt::LeftButton,Qt::NoModifier,pin);
    QTest::mouseDClick(candidate->viewport(),Qt::LeftButton,Qt::NoModifier,pin);
    if(expression->text()!="opcode_i") qCritical()<<"Double click yielded:"<<expression->text();
    CHECK(expression->text()=="opcode_i");
    button("conditionCancel")->click();
    CHECK(expression->text()==original);
    const auto secondCheck=table->visualRect(table->model()->index(1,4)).center();
    QTest::mouseClick(table->viewport(),Qt::LeftButton,Qt::NoModifier,secondCheck);
    CHECK(table->selectionModel()->selectedRows().size()==2);
    button("merge")->click();
    CHECK(!button("conditionApplyGeneration")->isEnabled());
    CHECK(shot("05-generate"));
    auto opts=window.findChildren<QPushButton*>("conditionMergeChoice");
    CHECK(opts.size()==4);
    opts.at(1)->click();
    const auto expected=QString("(valid_i && !opcode_i) || (valid_i && opcode_i)");
    auto generated=window.findChild<QPlainTextEdit*>("conditionGenerated");
    CHECK(generated && generated->toPlainText()==expected);
    button("conditionApplyGeneration")->click();
    CHECK(sampling->text()==expected);
    table->selectRow(0);
    CHECK(shot("06-applied"));
    history->undo();
    CHECK(sampling->text()=="valid_i");
    window.resize(800,560);
    QTest::qWait(20);
    rightScroll->ensureWidgetVisible(candidate,0,12);
    scroll->ensureWidgetVisible(candidate,0,12);
    CHECK(scroll->verticalScrollBar()->maximum()>0);
    CHECK(shot("04-conditions-800x560",800,560));

    window.resize(1320,780);
    window.selectPage(Stimulus);
    table->selectRow(0);
    button("stimRange")->click();
    auto hi=edit("stimRangeUpper");
    auto preview=window.findChild<QPlainTextEdit*>("constraintPreview");
    CHECK(hi && preview);
    hi->setText("255");
    CHECK(preview->toPlainText()=="data_a_i inside {[0:255]};");
    CHECK(shot("07-range"));
    button("stimApply")->click();
    CHECK(table->model()->index(0,2).data()=="[0:255]" && table->model()->index(0,3).data()=="16");
    table->selectRow(1);
    button("stimProbability")->click();
    auto pct=edit("stimPercentage");
    CHECK(pct);
    pct->setText("90");
    CHECK(preview->toPlainText()=="valid_i dist { 0 := 10, 1 := 90 };");
    CHECK(shot("08-probability"));
    window.resize(800,560);
    QTest::qWait(20);
    scroll->ensureWidgetVisible(button("stimApply"),0,12);
    CHECK(scroll->verticalScrollBar()->maximum()>0);
    const auto at=button("stimApply")->mapTo(scroll->viewport(),QPoint(0,0));
    CHECK(scroll->viewport()->rect().contains(at));
    CHECK(shot("08-probability-800x560",800,560));
    window.resize(1320,780);scroll->verticalScrollBar()->setValue(0);
    button("theme")->click();
    CHECK(shot("08-probability-dark"));
    window.selectPage(Instructions);
    CHECK(shot("04-conditions-dark"));
    CHECK(write(QDir(output).filePath("config-widget-rects.json"),QJsonDocument(sizes).toJson()));
    return 0;
}
