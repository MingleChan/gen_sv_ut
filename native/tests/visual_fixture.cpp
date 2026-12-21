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
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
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
                          QJsonObject{{"sig","valid_i"},{"typ","dist"},{"val","0:10, 1:90"}}}},
        {"cases",QJsonArray{testcase("add_smoke","ADD",add),testcase("add_carry","ADD",add,carry),
                           testcase("xor_mask","XOR",xor_)}},
        {"run",QJsonObject{{"case","tc_add_smoke"},{"seed","101"},{"txn_num","100"}}}};
    CHECK(write(root+"/ut_gui_config.json",QJsonDocument(QJsonObject{{"gui",gui}}).toJson()));
    Window window;
    window.resize(1320,780);
    window.show();
    QTest::qWait(50);
    CHECK(window.grab().save(QDir(output).filePath("00-welcome.png")));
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
    window.selectPage(Overview);
    CHECK(shot("01-overview"));
    window.selectPage(Ports);
    // The long input is index six in the representative design. Resolve by
    // visible model value rather than assuming order or relying on coordinates.
    for (int i=0;i<table->model()->rowCount();++i)
        if (table->model()->index(i,0).data().toString()=="issue_queue_request_trace_tag_i")
            table->selectRow(i);
    CHECK(shot("02-ports"));
    auto* theme=window.findChild<QPushButton*>("theme");
    CHECK(theme);
    theme->click();
    CHECK(shot("02-ports-dark"));
    theme->click();
    theme->click();
    auto filter=window.findChild<QLineEdit*>("filter");
    CHECK(filter);
    filter->setFocus();
    filter->setText("issue_queue_request_trace_tag_i");
    CHECK(QTest::qWaitFor([&]{return table->model()->rowCount()==1;},1500));
    table->selectRow(0);
    CHECK(shot("03-narrow",800,560));
    filter->clear();
    window.resize(1320,780);
    window.selectPage(Instructions);
    table->selectRow(0);
    CHECK(shot("04-conditions"));
    CHECK(shot("04-conditions-narrow",800,560));
    window.resize(1320,780);
    window.selectPage(Stimulus);
    table->selectRow(0);
    if (auto range=window.findChild<QPushButton*>("stimRange")) range->click();
    CHECK(shot("07-stimulus"));
    window.selectPage(Cases);
    for (int i=0;i<table->model()->rowCount();++i)
        if (table->model()->index(i,0).data().toString().contains("add_carry"))
            table->selectRow(i);
    if (auto preview=window.findChild<QPushButton*>("caseTabPreview")) preview->click();
    CHECK(shot("10-case-rm"));
    window.selectPage(Parameters);
    CHECK(shot("24-parameters"));
    window.selectPage(Regression);
    CHECK(shot("25-start"));
    window.selectPage(History);
    CHECK(shot("19-history"));
    window.selectPage(Review);
    CHECK(QTest::qWaitFor([&]{
        const auto review=window.findChild<QWidget*>("reviewPage");
        const auto list=review?review->findChild<QTableWidget*>("reviewTable"):nullptr;
        const auto notice=review?review->findChild<QLabel*>("reviewStatus"):nullptr;
        // The older visual fixture carries illustrative hand-entered RM.
        // Capture its honest guard/error, or the real diff if prepared.
        return review && review->isVisible() && !QApplication::activeModalWidget() &&
               ((list && list->isVisible() && list->rowCount()>0) ||
                (notice && notice->isVisible() && !notice->text().isEmpty()
                 && !notice->text().startsWith("正在读取并准备差异")));
    },10000));
    CHECK(shot("20-review"));
    CHECK(write(QDir(output).filePath("widget-rects.json"),QJsonDocument(sizes).toJson()));
    return 0;
}
