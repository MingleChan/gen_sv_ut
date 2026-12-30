#pragma once
#include "gui/run_history.hpp"
#include "on04_f2_ui_driver.hpp"
#include "history_visible_rows.hpp"
#include "ux03_visible_paths.hpp"

namespace f4 {
using namespace svut::desktop;
using namespace on04_f2;
#define F4_CHECK(condition) do { if(!(condition)) qFatal("F4 line %d %s: %s",__LINE__,__FILE__,#condition); } while(false)

inline void prepare(const QStringList& args,const QTemporaryDir& tmp) {
    F4_CHECK(args.size()==5);
    const auto files=args[4]+"/";
    const auto bin=tmp.filePath("bin");
    write(bin+"/uvs",read(files+"uvs-adapter.sh"));
    F4_CHECK(QFile::setPermissions(bin+"/uvs",QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));
    qputenv("PATH",QFile::encodeName(bin)+':'+qgetenv("PATH"));
    qputenv("F4_IVERILOG",QFile::encodeName(args[2]));
    qputenv("F4_VVP",QFile::encodeName(args[3]));
    qputenv("SVUT_QUALIFICATION","LIMITED");
    qputenv("SVUT_SMOKE","0");
    qunsetenv("SVUT_STALE_REASON");
    qunsetenv("DEFINES");
    for(const auto& name:QStringList{"A","B"}) {
        const auto base=tmp.filePath(name)+"/";
        const QByteArray step=name=="A"?"1":"3";
        write(base+"increment.sv",read(files+"increment.sv"));
        write(base+"check.sv",read(files+"check.sv"));
        write(base+"step",step);
        write(base+"kind","small");
        QProcess create;
        create.start(args[1],{"project-ir","create",base+"increment.sv",base+"project",
            "--clk","clk","--rst","rst_n","--rst_pol","low","-P","STEP="+QString::fromLatin1(step)});
        F4_CHECK(create.waitForFinished(20000));
        if(create.exitCode())qWarning()<<create.readAllStandardError();
        F4_CHECK(create.exitCode()==0);
        const auto ir=json(read(base+"project/svut.project.json"));
        F4_CHECK(ir["parameter_sets"].toArray().first().toObject()["values"].toObject()["STEP"].toString()==QString::fromLatin1(step));
    }
}
inline void choose(QComboBox* combo,const QString& label) {
    const int i=combo->findText(label);
    F4_CHECK(i>=0);
    click(combo);
    auto* view=combo->view();
    F4_CHECK(QTest::qWaitFor([&]{return view->isVisible();},2000));
    const auto index=combo->model()->index(i,combo->modelColumn(),combo->rootModelIndex());
    view->scrollTo(index);
    QTest::qWait(QApplication::doubleClickInterval()+60);
    const auto p=view->visualRect(index).center();
    F4_CHECK(view->indexAt(p)==index&&ux02_routes::hit(view->viewport(),p));
    QTest::mouseMove(view->viewport(),p);
    QTest::mouseClick(view->viewport(),Qt::LeftButton,{},p);
    F4_CHECK(QTest::qWaitFor([&]{return !view->isVisible()&&combo->currentText()==label;},2000));
}
inline QWidget* page(Window& w,const QString& seed) {
    nav(w,Regression);
    auto* run=field<QWidget>(w,"runPage");
    F4_CHECK(ux03_routes::runMode(run,"all"));
    choose(field<QComboBox>(*run,"testcase"),"tc_sanity");
    F4_CHECK(ux03_routes::enterText(field<QLineEdit>(*run,"seed"),seed));
    F4_CHECK(ux03_routes::enterText(field<QLineEdit>(*run,"count"),"50"));
    return run;
}
inline RunHistoryEntry newest(Window& w,int total,const QString& seed) {
    F4_CHECK(QTest::qWaitFor([&]{return !w.loading()&&readRunHistory(w.project()).total==total;},18000));
    const auto entry=readRunHistory(w.project()).entries.first();
    F4_CHECK(entry.summary.request.testcase=="tc_sanity"&&entry.summary.request.seed==seed&&entry.summary.request.transactions=="50");
    return entry;
}
inline RunHistoryEntry launch(Window& w,const QString& seed,int total) {
    auto* run=page(w,seed);
    auto* start=field<QPushButton>(*run,"start");
    F4_CHECK(QTest::qWaitFor([&]{return start->isVisible()&&start->isEnabled();},3000));
    click(start);
    return newest(w,total,seed);
}
inline QString logPath(const QString& project,const RunHistoryEntry& e){
    return historyEventLogPath(project,e,e.summary.tasks.first().pair);
}
inline QVariantMap selection(Window& w) {
    return field<QWidget>(w,"taskWorkspace")->property("workspaceSelection").toMap();
}
} // namespace f4
