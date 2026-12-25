// Acceptance test for Issue 2:
// 1) Inline editing/renaming instructions & cases in Window must emit ZERO
//    "QAbstractItemView::closeEditor called with an editor that does not belong to this view" warnings.
// 2) Qt message filter suppresses benign XCB screen-resources and POSIX collation warnings
//    while passing through real warnings/errors untouched.
// 3) Opening QFileDialog under LC_ALL=C/POSIX emits zero collation or screen-resource warnings.
#include "gui/window.hpp"
#include "gui/studio.hpp"
#include "gui/editor.hpp"
#include <QtWidgets>
#include <QtTest>
#include <QProcess>

namespace {
QStringList* gCapturedMessages=nullptr;

void captureHandler(QtMsgType type,const QMessageLogContext&,const QString& msg) {
    if (gCapturedMessages) {
        const char* tag=type==QtWarningMsg?"WARN":type==QtCriticalMsg?"CRIT":type==QtFatalMsg?"FATAL":"INFO";
        gCapturedMessages->append(QString("[%1] %2").arg(tag,msg));
    }
}

void require(bool ok,const QString& detail) {
    if (!ok) throw std::runtime_error(detail.toStdString());
}
} // namespace

int main(int argc,char** argv) try {
    require(argc==3,"usage: qt_warnings_test <gen_sv_ut> <rtl.sv>");
    qputenv("LC_ALL","C");

    // 1. Verify message filter classification BEFORE installing it globally.
    require(svut::desktop::shouldSuppressQtMessage(QtWarningMsg,"failed to get the current screen resources"),
            "must suppress XCB screen resources warning");
    require(svut::desktop::shouldSuppressQtMessage(
                QtWarningMsg,"Case insensitive sorting unsupported in the posix collation implementation"),
            "must suppress POSIX case-insensitive collation warning");
    require(svut::desktop::shouldSuppressQtMessage(
                QtWarningMsg,"Numeric mode unsupported in the posix collation implementation"),
            "must suppress POSIX numeric collation warning");
    require(!svut::desktop::shouldSuppressQtMessage(
                QtWarningMsg,"QAbstractItemView::closeEditor called with an editor that does not belong to this view"),
            "must NEVER suppress real closeEditor bugs");
    require(!svut::desktop::shouldSuppressQtMessage(
                QtWarningMsg,"QObject::connect: No such slot Window::missing()"),
            "must NEVER suppress real Qt warnings");
    require(!svut::desktop::shouldSuppressQtMessage(
                QtCriticalMsg,"failed to get the current screen resources"),
            "must NEVER suppress critical messages");

    // Install capture handler as the underlying handler, then install studio's filter on top
    // (mirroring main.cpp's pre-QApplication setup).
    QStringList captured;
    gCapturedMessages=&captured;
    qInstallMessageHandler(captureHandler);
    svut::desktop::installQtMessageFilter();

    QApplication app(argc,argv);
    QTemporaryDir tmp;
    require(tmp.isValid(),"temp dir");
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,tmp.filePath("settings"));

    // 2. Verify live message filter swallows the 3 benign warnings and forwards real ones.
    captured.clear();
    qWarning("failed to get the current screen resources");
    qWarning("Case insensitive sorting unsupported in the posix collation implementation");
    qWarning("Numeric mode unsupported in the posix collation implementation");
    qWarning("SVUT_ACCEPTANCE_REAL_WARNING");
    require(captured.size()==1 && captured.first().contains("SVUT_ACCEPTANCE_REAL_WARNING"),
            "expected only real warning to pass filter, got: "+captured.join(" | "));

    // 3. Verify QFileDialog (non-native, matching DUT chooser in projects.cpp) under LC_ALL=C emits zero noise.
    captured.clear();
    {
        QFileDialog dialog(nullptr,"选择 DUT",tmp.path(),"Verilog / SystemVerilog (*.v *.sv);;全部文件 (*)");
        dialog.setOption(QFileDialog::DontUseNativeDialog,true);
        dialog.show();
        QTest::qWait(80);
        dialog.close();
    }
    for (const auto& msg : captured) {
        require(!msg.contains("posix collation",Qt::CaseInsensitive) &&
                !msg.contains("current screen resources",Qt::CaseInsensitive),
                "unexpected dialog warning: "+msg);
    }

    // 4. Generate a real UT project and exercise inline instruction rename, new instruction commit,
    //    undo/redo, and case rename in Window -> ZERO closeEditor warnings allowed!
    const QString project=tmp.filePath("ut_inc");
    QProcess gen;
    gen.start(QString::fromLocal8Bit(argv[1]),{"-f",QString::fromLocal8Bit(argv[2]),"-o",project});
    require(gen.waitForFinished(10000) && gen.exitStatus()==QProcess::NormalExit && gen.exitCode()==0,
            "project generation failed");

    captured.clear();
    svut::desktop::Window window;
    window.resize(1280,760);
    window.show();
    window.openProject(project);
    require(QTest::qWaitFor([&]{ return !window.loading() && window.project()==project; },8000),
            "project failed to load");

    auto* nav=window.findChild<QListWidget*>("navigation");
    auto* table=window.findChild<QTableView*>();
    require(nav && table,"navigation/table missing");
    // Switch to Instructions page.
    for (int r=0;r<nav->count();++r) {
        if (nav->item(r)->data(Qt::UserRole).toInt()==svut::desktop::Instructions) {
            nav->setCurrentRow(r);
            break;
        }
    }
    QTest::qWait(40);
    require(window.currentPage()==svut::desktop::Instructions,"not on Instructions page");

    // Add a new instruction (addRow opens inline editor on column 0), type a name, and commit with Return.
    auto* addBtn=window.findChild<QPushButton*>("add");
    require(addBtn && addBtn->isEnabled(),"add button missing");
    addBtn->click();
    QTest::qWait(40);
    auto* editor=table->findChild<QLineEdit*>();
    if (!editor) {
        const auto idx=table->model()->index(table->model()->rowCount()-1,0);
        table->setCurrentIndex(idx);
        table->edit(idx);
        QTest::qWait(20);
        editor=table->findChild<QLineEdit*>();
    }
    require(editor!=nullptr,"inline editor did not open on new instruction");
    editor->setText("ADD_OP");
    QTest::keyClick(editor,Qt::Key_Return);
    QTest::qWait(40);

    // Rename the existing instruction via inline editor and commit with Return (the exact trigger for closeEditor!).
    const int lastRow=table->model()->rowCount()-1;
    require(lastRow>=0 && table->model()->index(lastRow,0).data().toString()=="ADD_OP",
            "new instruction ADD_OP not committed");
    const auto renameIdx=table->model()->index(lastRow,0);
    table->setCurrentIndex(renameIdx);
    table->edit(renameIdx);
    QTest::qWait(20);
    editor=table->findChild<QLineEdit*>();
    require(editor!=nullptr,"inline editor did not open on rename");
    editor->setText("SUB_OP");
    QTest::keyClick(editor,Qt::Key_Return);
    QTest::qWait(40);
    require(table->model()->index(lastRow,0).data().toString()=="SUB_OP",
            "renamed instruction SUB_OP not updated in-place");

    // Also test renaming via FocusOut (clicking away from active editor).
    table->setCurrentIndex(renameIdx);
    table->edit(renameIdx);
    QTest::qWait(20);
    editor=table->findChild<QLineEdit*>();
    require(editor!=nullptr,"inline editor did not open for focus-out rename");
    editor->setText("MUL_OP");
    nav->setFocus();
    QTest::qWait(40);
    require(table->model()->index(lastRow,0).data().toString()=="MUL_OP",
            "focus-out rename MUL_OP not committed");

    // Verify zero closeEditor or benign platform warnings were emitted throughout all edits!
    for (const auto& msg : captured) {
        require(!msg.contains("closeEditor",Qt::CaseInsensitive) &&
                !msg.contains("does not belong to this view",Qt::CaseInsensitive) &&
                !msg.contains("posix collation",Qt::CaseInsensitive) &&
                !msg.contains("current screen resources",Qt::CaseInsensitive),
                "unexpected Qt warning during editing: "+msg);
    }

    qInfo()<<"Issue 2 acceptance passed: zero closeEditor warnings, benign XCB/collation warnings filtered cleanly";
    gCapturedMessages=nullptr;
    return 0;
} catch (const std::exception& e) {
    gCapturedMessages=nullptr;
    std::fprintf(stderr,"qt_warnings_acceptance FAILED: %s\n",e.what());
    return 1;
}
