#include "on04_f2_ui_driver.hpp"

using namespace on04_f2;

namespace {
const QString golden = "1\t1\t2\t3\n1\t4095\t1\t4095\n1\t-4096\t-1\t-4096\n1\t-3\t2\t-1";

QString capture(const Fixture& fixture,Evidence& evidence,const QString& name) {
    const auto id=fixture.records().last();
    const QDir dir(fixture.archive().filePath(id));
    for(const auto& file:dir.entryList(QDir::Files))write(evidence.path(name+"/"+file),read(dir.filePath(file)));
    const auto manifest=read(dir.filePath("receipt.json"));
    ON04_CHECK(id.endsWith(sha(manifest))&&json(manifest)["result_sha256"]==sha(read(dir.filePath("result.json"))));
    ON04_CHECK(read(dir.filePath("inputs.json"))==read(fixture.table));
    evidence.event("record",{{"case",name},{"id",id},{"manifest",json(manifest)}});
    return id;
}

QString initial(Window& window,const Fixture& fixture,Evidence& evidence){
    nav(window,Cases);
    click(field<QPushButton>(window,"tableCheckOpen"));
    QPointer<QDialog> dialog=field<QDialog>(window,"tableCheckDialog");
    ON04_CHECK(QTest::qWaitForWindowExposed(dialog));
    auto* grid=field<QTableWidget>(*dialog,"tableVectors");
    clickCell(grid,1,column(grid,"in_valid"));
    QApplication::clipboard()->setText(golden);
    QTest::keyClick(grid,Qt::Key_V,Qt::ControlModifier);
    click(field<QPushButton>(*dialog,"tableSave"));
    click(field<QPushButton>(*dialog,"tableRun"));
    auto* status=field<QLabel>(*dialog,"tableStatus");
    ON04_CHECK(QTest::qWaitFor([&]{return fixture.records().size()==1&&status->text().contains("期望 4095，实测 -4096");},60000));
    evidence.capture(*dialog,"wraparound");
    const auto id=capture(fixture,evidence,"parent");
    QTest::keyClick(dialog,Qt::Key_Escape);
    ON04_CHECK(QTest::qWaitFor([&]{return dialog.isNull();},4000));
    nav(window,History);
    return id;
}

QDialog* openFailure(Window& window,const QString& id,Evidence& evidence) {
    ON04_CHECK(QTest::qWaitFor([&]{
        return field<QComboBox>(window,"on04ResultSelection")->currentData()==id&&
            field<QLabel>(window,"on04ResultNext")->text().contains("事务 2 · 拍 3 · result");
    },6000));
    auto* first=window.findChild<QPushButton*>("on05TableFirst");
    evidence.capture(window,"failure-summary");
    evidence.event("open-failure",{{"id",id},{"visible",isExposed(first)}});
    ON04_CHECK(isExposed(first)&&first->isEnabled());
    click(first);
    auto* dialog=field<QDialog>(window,"on05TableDialog");
    ON04_CHECK(QTest::qWaitForWindowExposed(dialog));
    const auto selected=visibleLabel(*dialog,"on05TableIssue");
    ON04_CHECK(selected.contains("事务 2")&&selected.contains("拍 3")&&selected.contains("result")&&
               selected.contains("4095")&&selected.contains("-4096")&&selected.contains("DIFF"));
    const auto input=visibleLabel(*dialog,"on05TableInputs");
    ON04_CHECK(input.contains("a=4095")&&input.contains("b=1"));
    evidence.event("selected",{{"issue",selected},{"input",input},{"clicks",1}});
    return dialog;
}
}

int main(int argc,char** argv) {
    QTemporaryDir temp;
    ON04_CHECK(temp.isValid()&&argc==5&&QElapsedTimer::isMonotonic());
    initialize(temp);
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    const auto args=app.arguments();
    const auto path=QFileInfo(args[2]).absolutePath()+QDir::listSeparator()+
                    QFileInfo(args[3]).absolutePath()+QDir::listSeparator()+qEnvironmentVariable("PATH");
    ON04_CHECK(qputenv("PATH",QFile::encodeName(path))&&QFileInfo(args[1]).canonicalFilePath()==
               QFileInfo(QCoreApplication::applicationDirPath()+"/svut").canonicalFilePath());
    Evidence evidence(qEnvironmentVariable("SVUT_ON05_TABLE_EVIDENCE",QDir::current().filePath("on05-table-evidence")));
    Fixture fixture(temp.filePath("f2"),args[4],true);
    Window window;
    importProject(window,fixture,evidence,"f2");
    const auto id=initial(window,fixture,evidence);
    auto* dialog=openFailure(window,id,evidence);
    evidence.capture(*dialog,"selected");
    return 0;
}
