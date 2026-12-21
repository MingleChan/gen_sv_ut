#include "gui/window.hpp"
#include "gui/review.hpp"
#include "gui/editor.hpp"
#include "core/workbench.hpp"
#include "core/sv_text.hpp"
#include <QtWidgets>
#include <QTest>

#define CHECK(x) do { if (!(x)) { qCritical()<<__LINE__<<#x; return 1; } } while (false)
namespace {
bool write(const QString& path,const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size();
}
QByteArray read(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}

bool inspect(svut::desktop::Window& window,const QString& evidence,bool approve,
             std::function<void()> trigger) {
    bool verified=false;
    QTimer check;
    QObject::connect(&check,&QTimer::timeout,&window,[&]{
        auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog) return;
        check.stop();
        auto impact=dialog->findChild<QLabel*>("impact");
        auto diff=dialog->findChild<QPlainTextEdit*>("diff");
        const auto detail=evidence=="in_cond" && diff ? diff->toPlainText():impact ? impact->text():QString{};
        auto files=dialog->findChild<QTableWidget*>("reviewTable");
        auto confirm=dialog->findChild<QCheckBox*>("confirmImpact");
        auto apply=dialog->findChild<QPushButton*>("apply");
        if (detail.contains(evidence) && diff && diff->isReadOnly() && files &&
            files->editTriggers()==QAbstractItemView::NoEditTriggers && confirm && confirm->isVisible()
            && !confirm->isChecked() && apply && !apply->isEnabled()) {
            const auto shots=qEnvironmentVariable("SVUT_G3_SHOTS");
            if (!shots.isEmpty()) {
                const auto name=evidence=="in_cond"?"/conflict":dialog->windowTitle().contains("恢复")?"/shared-restore":"/shared";
                QApplication::processEvents();
                dialog->grab().save(shots+name+".png");
                if (dialog->property("anchoredReview").toBool()) {
                    auto frame=window.grab();
                    QPainter painter(&frame);
                    painter.drawPixmap(window.mapFromGlobal(dialog->mapToGlobal(QPoint{})),dialog->grab());
                    painter.end();
                    frame.save(shots+name+"-workbench.png");
                }
            }
            confirm->click();
            auto gutter=dialog->findChild<QWidget*>("diffNumbers");
            auto scope=dialog->findChild<QLabel*>("count");
            verified=apply->isEnabled() && files && gutter && gutter->isVisible() &&
                     scope && scope->text().contains("1 配置") &&
                     apply->text().contains(QString::number(files->rowCount())+" 项");
            if (dialog->property("anchoredReview").toBool()) {
                auto pane=window.findChild<QWidget*>("workspacePane");
                if (!pane) pane=window.findChild<QLabel*>("heading")->parentWidget();
                QRect target(pane->mapToGlobal(QPoint{}),pane->size());
                const auto central=window.centralWidget();
                target.setRight(central->mapToGlobal(QPoint(central->width()-1,0)).x());
                verified=verified && dialog->geometry()==target.intersected(window.screen()->availableGeometry());
            }
        }
        if (approve && verified) apply->click();
        else QTest::keyClick(dialog,Qt::Key_Escape);
    });
    check.start(10);
    trigger();
    return QTest::qWaitFor([&]{return !window.loading();},10000) && verified;
}
}
int main(int argc,char** argv) {
    QApplication app(argc,argv);
    const auto numbers=svut::desktop::diffLineNumbers(
        u"--- old/a\n+++ new/a\n@@ -6,3 +6,4 @@\n same\n-old\n+new\n+more\n same\n"
        u"@@ -22 +23 @@\n-last\n+replacement\n\n--- /dev/null\n+++ new/b\n@@ -0,0 +1,2 @@\n+first\n+second\n"
        u"+\\ 文件末尾无换行\n\n--- old/c\n+++ /dev/null\n@@ -1 +0,0 @@\n-removed\n");
    const QList<svut::desktop::DiffLine> expected={
        {},{},{},{6,6},{7,0},{0,7},{0,8},{8,9},{},{22,0},{0,23},
        {},{},{},{},{0,1},{0,2},{},{},{},{},{},{1,0},{}};
    CHECK(numbers.size()==expected.size());
    for (int i=0;i<numbers.size();++i)
        CHECK(numbers[i].oldLine==expected[i].oldLine && numbers[i].newLine==expected[i].newLine);
    QTemporaryDir temp;
    const auto args=app.arguments();
    CHECK(temp.isValid() && args.size()==3);
    auto a=temp.filePath("shared"), b=temp.filePath("conflict");
    for (const auto& root:{a,b}) CHECK(QProcess::execute(args[1],{"-f",args[2],"-o",root})==0);
    const auto parent=a+"/tb/tests/shared.sv";
    const auto original=QByteArray(R"sv(class shared_rm extends dut_rm_pipe #(3);
    virtual function void calc_pipe_expected(dut_txn t, int i, ref dut_txn e);
        e.check_dout = 1'b1;
    endfunction
endclass
class common_test extends base_test;
    virtual function void build();
        shared_rm rm;
        super.build();
        this.env.add_rm(rm, '{"ALU"});
    endfunction
endclass
class tc_one extends common_test;
    @DUT_REGISTER_TEST(tc_one)
endclass
class tc_two extends common_test;
    @DUT_REGISTER_TEST(tc_two)
endclass
)sv").replace('@',char(96)).replace("\n","\r\n");
    CHECK(write(parent,original));
    const auto protocol=a+"/tb/env/dut_protocol.sv";
    auto source=read(protocol);
    CHECK(source.contains("tbl = '{ '{\"default\", 0, '{0}} }"));
    source.replace("tbl = '{ '{\"default\", 0, '{0}} }",
                   "tbl = '{ '{\"ALU\", 1, '{1, 3}} }");
    source.replace("return kind == \"default\" && beat.beat_valid;",
                   "return kind == \"ALU\" && beat.beat_valid;");
    CHECK(write(protocol,source));
    svut::desktop::Window window;
    if (!qEnvironmentVariable("SVUT_G3_SHOTS").isEmpty()) window.setGeometry(30,35,1320,780);
    window.show();
    window.openProject(a);
    const auto wait=[&]{return QTest::qWaitFor([&]{return !window.loading();},10000);};
    CHECK(wait() && window.project()==a);
    auto table=window.findChild<QTableView*>();
    window.selectPage(svut::desktop::Cases);
    CHECK(table->model()->rowCount()==3);
    table->selectRow(1);
    window.findChild<QPushButton*>("caseRmJump")->click();
    CHECK(window.currentPage()==svut::desktop::Instructions);
    auto code=window.findChild<QPlainTextEdit*>("caseCode");
    CHECK(code && !code->isReadOnly() && code->toPlainText().contains("1'b1"));
    code->setPlainText(code->toPlainText().replace("1'b1","1'b0"));
    window.findChild<QPushButton*>("instructionRmApply")->click();
    window.findChild<QPushButton*>("returnToCase")->click();
    auto preview=[&]{window.findChild<QPushButton*>("preview")->click();};
    CHECK(inspect(window,"tc_two",false,preview) && read(parent)==original);
    CHECK(!QFile::exists(a+"/ut_gui_config.json") &&
          QDir(a).entryList({".ut-backup-*"},QDir::Dirs|QDir::Hidden).empty());
    CHECK(inspect(window,"tc_two",true,preview) && read(parent).contains("1'b0"));
    const auto backups=QDir(a).entryList({".ut-backup-*"},QDir::Dirs|QDir::Hidden);
    CHECK(backups.size()==1);
    const auto backup=a+"/"+backups[0]+"/tb/tests/shared.sv";
    auto undo=window.findChild<QAction*>("restore");
    auto status=window.findChild<QLabel*>("status");
    CHECK(read(backup)==original && write(backup,"// tampered"));
    undo->trigger();
    CHECK(wait() && status->text().contains("备份文件") && read(parent).contains("1'b0"));
    CHECK(write(backup,original));
    CHECK(inspect(window,"tc_two",true,[&]{undo->trigger();}));
    CHECK(read(parent)==original && !QFile::exists(a+"/ut_gui_config.json"));

    // Edit the same field independently in a saved draft and on disk.
    const auto root=svut::sv::path_from_utf8(b.toStdString());
    auto sync=svut::edit_project(root,{});
    auto doc=QJsonDocument::fromJson(QByteArray::fromStdString(sync.document)).object();
    auto gui=doc["gui"].toObject();
    gui["in_cond"]="in_valid";
    doc["gui"]=gui;
    svut::EditRequest request;
    request.action=svut::EditAction::draft;
    request.document=QJsonDocument(doc).toJson().toStdString();
    request.write=true;
    svut::edit_project(root,request);
    const auto cfg=b+"/ut_gui_config.json", proto=b+"/tb/env/dut_protocol.sv";
    const auto saved=read(cfg), updated=read(proto).replace("return (vif.mon_cb.ut_slot_active === 1'b1);",
            "return (vif.mon_cb.ut_slot_active === 1'b1) && (vif.mon_cb.din[1]);");
    CHECK(write(proto,updated));
    auto open=[&]{window.openProject(b);};
    CHECK(inspect(window,"in_cond",false,open) && window.project()==a && saved==read(cfg));
    CHECK(inspect(window,"in_cond",true,open) && window.project()==b && saved!=read(cfg));
    CHECK(read(proto)==updated && read(parent)==original);
    CHECK(QJsonDocument::fromJson(read(cfg)).object().value("gui")["in_cond"]=="din[1]");
    window.selectPage(svut::desktop::Regression);
    CHECK(table->model()->setData(table->model()->index(0,1),"876"));
    auto choose=[&](QMessageBox::StandardButton decision){
        QTimer::singleShot(0,[decision]{
            if (auto box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                box->button(decision)->click();
        });
    };
    const auto beforeClose=read(cfg);
    choose(QMessageBox::Cancel);
    CHECK(!window.close() && window.isVisible() && read(cfg)==beforeClose);
    choose(QMessageBox::Save);
    CHECK(!window.close() && wait() && !window.isVisible());
    const auto stored=QJsonDocument::fromJson(read(cfg)).object().value("gui");
    CHECK(stored["draft"].toBool() && stored["run"]["seed"]=="876" && read(proto)==updated);
    return 0;
}
