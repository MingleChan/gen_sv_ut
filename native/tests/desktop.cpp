#include "gui/window.hpp"
#include <QtWidgets>
#include <QTest>
#include <QAbstractItemModelTester>

#define CHECK(condition) do { if (!(condition)) { qCritical() << __LINE__ << #condition; return 1; } } while(false)

int main(int argc,char** argv) {
    QApplication app(argc,argv);
    const auto args=app.arguments();
    CHECK(args.size()==3);
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const auto root=tmp.filePath("工程 demo");
    CHECK(QProcess::execute(args[1],{"-f",args[2],"-o",root})==0);
    svut::desktop::Window window;
    window.show();
    auto nav=window.findChild<QListWidget*>();
    auto table=window.findChild<QTableView*>();
    auto filter=window.findChild<QLineEdit*>();
    auto status=window.findChild<QLabel*>("status");
    auto details=window.findChild<QPlainTextEdit*>();
    auto model=table->model();
    QAbstractItemModelTester tester(model,QAbstractItemModelTester::FailureReportingMode::Fatal);
    auto wait=[&]{ return QTest::qWaitFor([&]{return !window.loading();},10000); };
    CHECK(nav->count()==8 && model->rowCount()==0);
    window.openProject(root);
    CHECK(wait() && window.project()==root);
    CHECK(!QFile::exists(root+"/ut_gui_config.json"));
    CHECK(model->rowCount()==5 && model->columnCount()==4);
    CHECK(!model->flags(model->index(0,0)).testFlag(Qt::ItemIsEditable));
    QTest::qWait(120);
    const auto shot=qEnvironmentVariable("SVUT_SCREENSHOT");
    if (!shot.isEmpty()) CHECK(window.grab().save(shot));
    QTest::keyClicks(filter,"DIN");
    CHECK(model->rowCount()==1 && details->toPlainText().contains("din"));
    filter->setText("no-match");
    CHECK(model->rowCount()==0 && !details->toPlainText().contains("din"));
    filter->clear();
    CHECK(model->rowCount()==5);
    table->sortByColumn(0,Qt::DescendingOrder);
    CHECK(model->index(0,0).data().toString()=="rst_n");
    window.resize(800,560);
    for (int i=1;i<nav->count();++i) {
        QTest::keyClick(nav,Qt::Key_Down);
        app.processEvents();
        CHECK(nav->currentRow()==i && table->isVisible() && table->width()>300);
        if (i==3) CHECK(model->index(0,0).data().toString()=="tc_sanity");
    }
    CHECK(model->index(0,0).data().toString()=="W");
    window.openProject(tmp.filePath("missing"));
    CHECK(wait() && window.project()==root && status->text().contains("失败"));
    CHECK(model->index(0,0).data().toString()=="W");
    QFile cfg(root+"/ut_gui_config.json");
    CHECK(cfg.open(QIODevice::WriteOnly));
    cfg.write(R"({"gui":{"draft":true,"instrs":[{"name":"add"}],"cases":[{"name":"sample"}],
                  "stim":[{"sig":"din","typ":"fixed","val":"1"}],"run":{"seed":"42"}}})");
    cfg.close();
    window.openProject(root);
    CHECK(wait() && status->text().contains("草稿"));
    nav->setCurrentRow(1);
    CHECK(model->index(0,0).data().toString()=="add");
    nav->setCurrentRow(2);
    CHECK(model->index(0,2).data().toString()=="1");
    nav->setCurrentRow(3);
    CHECK(model->rowCount()==2);
    nav->setCurrentRow(4);
    CHECK(model->index(0,1).data().toString()=="42");
    CHECK(!window.grab().isNull());
    return 0;
}
