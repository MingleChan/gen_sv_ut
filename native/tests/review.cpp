#include "ux02_visible_routes.hpp"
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

bool clickReview(QWidget* control) {
    if (!control || !control->isVisible() || !control->isEnabled() ||
        !control->visibleRegion().contains(control->rect().center())) return false;
    QTest::mouseClick(control,Qt::LeftButton);
    return true;
}

QMap<QString,QByteArray> manifest(const QString& root) {
    QMap<QString,QByteArray> result;
    QDirIterator files(root,QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot|QDir::Hidden,
                       QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const auto path=files.next();
        result.insert(QDir(root).relativeFilePath(path),
                      files.fileInfo().isDir()?QByteArray("D:"):"F:"+read(path));
    }
    return result;
}

bool inspect(svut::desktop::Window& window,const QString& evidence,bool approve,
             std::function<void()> trigger,std::function<bool()> beforeAction={}) {
    trigger();
    auto* pane=window.findChild<QWidget*>("reviewPage");
    if (!pane || !QTest::qWaitFor([&]{
        auto* files=pane->findChild<QTableWidget*>("reviewTable");
        return pane->isVisible() && files && files->isVisible() && files->rowCount()>0;
    },10000) || QApplication::activeModalWidget() || window.loading() ||
        window.currentPage()!=svut::desktop::Review) return false;
    auto impact=pane->findChild<QLabel*>("impact");
    auto diff=pane->findChild<QPlainTextEdit*>("diff");
    const auto detail=evidence=="in_cond" && diff ? diff->toPlainText():impact ? impact->text():QString{};
    auto files=pane->findChild<QTableWidget*>("reviewTable");
    auto confirm=pane->findChild<QCheckBox*>("confirmImpact");
    auto apply=pane->findChild<QPushButton*>("apply");
    const bool inspected=detail.contains(evidence) && diff && diff->isReadOnly() &&
        files && files->editTriggers()==QAbstractItemView::NoEditTriggers && confirm &&
        confirm->isVisible() && !confirm->isChecked() && apply && !apply->isEnabled();
    if (!inspected) return false;
    const auto shots=qEnvironmentVariable("SVUT_G3_SHOTS");
    if (!shots.isEmpty()) {
        const auto title=pane->findChild<QLabel*>("reviewTitle");
        const auto name=evidence=="in_cond"?"/conflict":
            title && title->text().contains("恢复")?"/shared-restore":"/shared";
        QApplication::processEvents();
        window.grab().save(shots+name+"-workbench.png");
    }
    if (!clickReview(confirm)) return false;
    auto gutter=pane->findChild<QWidget*>("diffNumbers");
    auto scope=pane->findChild<QLabel*>("count");
    if (!apply->isEnabled() || !gutter || !gutter->isVisible() || !scope ||
        !scope->text().contains("1 配置") ||
        !apply->text().contains(QString::number(files->rowCount())+" 项")) return false;
    if (beforeAction && !beforeAction()) return false;
    const bool clicked=approve?clickReview(apply):clickReview(pane->findChild<QPushButton*>("reviewCancel"));
    if (clicked && approve) {
        if (apply->isEnabled()) return false;
        QTest::mouseClick(apply,Qt::LeftButton); // duplicate click must not fire a second write
    }
    return clicked && QTest::qWaitFor([&]{return !window.loading();},10000);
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
    window.setGeometry(30,35,1320,780);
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
    auto preview=[&]{
        if(!ux02_routes::review(window))qFatal("UX02 real legacy review keyboard route failed");
        if (auto* regen=window.findChild<QPushButton*>("reviewRegenerate"); regen && regen->isVisible())
            (void)clickReview(regen);
    };
    // Cancelling a Preview review must revert the GUI modification back to disk SV.
    CHECK(inspect(window,"tc_two",false,preview) && read(parent)==original);
    CHECK(QDir(a).entryList({".ut-backup-*"},QDir::Dirs|QDir::Hidden).empty());
    window.selectPage(svut::desktop::Cases);
    table->selectRow(1);
    window.findChild<QPushButton*>("caseRmJump")->click();
    CHECK(code->toPlainText().contains("1'b1") && !code->toPlainText().contains("1'b0"));
    // Re-apply the edit to test lock rejection, writeback, and restore.
    code->setPlainText(code->toPlainText().replace("1'b1","1'b0"));
    window.findChild<QPushButton*>("instructionRmApply")->click();
    window.findChild<QPushButton*>("returnToCase")->click();
    const auto beforeFailedWrite=manifest(a);
    CHECK(inspect(window,"tc_two",true,preview,[&]{return QDir(a).mkdir(".ut-write-lock");}));
    CHECK(window.findChild<QLabel*>("status")->text().contains("Project busy"));
    CHECK(QDir(a).rmdir(".ut-write-lock") && manifest(a)==beforeFailedWrite);
    CHECK(inspect(window,"tc_two",true,preview) && read(parent).contains("1'b0"));
    const auto backups=QDir(a).entryList({".ut-backup-*"},QDir::Dirs|QDir::Hidden);
    CHECK(backups.size()==1);
    const auto backup=a+"/"+backups[0]+"/tb/tests/shared.sv";
    auto undo=window.findChild<QAction*>("restore");
    auto status=window.findChild<QLabel*>("status");
    CHECK(read(backup)==original && write(backup,"// tampered"));
    undo->trigger();
    CHECK(QTest::qWaitFor([&]{return status->text().contains("备份文件");},10000) && read(parent).contains("1'b0"));
    CHECK(write(backup,original));
    CHECK(inspect(window,"tc_two",true,[&]{undo->trigger();}));
    CHECK(read(parent)==original &&
          (!QFile::exists(a+"/ut_gui_config.json") ||
           !QJsonDocument::fromJson(read(a+"/ut_gui_config.json")).object().value("gui")["draft"].toBool()));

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
    open();
    auto* page=window.findChild<QWidget*>("reviewPage");
    auto* accept=page->findChild<QPushButton*>("apply");
    auto* consent=page->findChild<QCheckBox*>("confirmImpact");
    CHECK(QTest::qWaitFor([&]{return consent->isVisible() && consent->isEnabled() && !window.loading();},10000));
    CHECK(clickReview(consent) && accept->isEnabled());
    CHECK(write(proto,updated+"// another edit\n"));
    CHECK(QTest::qWaitFor([&]{return !accept->isEnabled() && !consent->isChecked();},4000));
    CHECK(saved==read(cfg) && window.project()==a && read(proto)==updated+"// another edit\n");
    CHECK(clickReview(page->findChild<QPushButton*>("reviewCancel")) && write(proto,updated));
    CHECK(inspect(window,"in_cond",true,open) && window.project()==b && saved!=read(cfg));
    CHECK(read(proto)==updated && read(parent)==original);
    CHECK(QJsonDocument::fromJson(read(cfg)).object().value("gui")["in_cond"]=="din[1]");
    window.selectPage(svut::desktop::Regression);
    CHECK(table->model()->setData(table->model()->index(0,1),"876"));
    // Closing auto-saves pending GUI edits into draft without popping a modal prompt.
    CHECK(window.close() && !window.isVisible());
    const auto stored=QJsonDocument::fromJson(read(cfg)).object().value("gui");
    CHECK(stored["draft"].toBool() && stored["run"]["seed"]=="876" && read(proto)==updated);
    return 0;
}
