#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/run_history.hpp"
#include "mini_wave_fixture.hpp"
#include <QtTest>
#include <QtWidgets>
#include <QCryptographicHash>
using namespace svut::desktop;
#define CHECK(x) do{if(!(x))qFatal("U01 real Window line %d: %s",__LINE__,#x);}while(false)
namespace {
QString runId(int i){return QString("d4112519-114d-4ef8-9ad0-%1").arg(i,12,10,QLatin1Char('0'));}
void write(const QString& path,const QByteArray& bytes){
    CHECK(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile f(path);CHECK(f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size());
}
void visible(QWidget* w){
    CHECK(w);for(auto* p=w->parentWidget();p;p=p->parentWidget())
        if(auto* scroll=qobject_cast<QScrollArea*>(p))scroll->ensureWidgetVisible(w,12,12);
    QTest::qWait(15);CHECK(w->isVisible()&&w->isEnabled()&&w->width()>0&&w->height()>0);
}
void click(QWidget* w){visible(w);QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,w->rect().center());}
void pick(QTreeWidget* tree,int row){
    CHECK(tree&&tree->topLevelItem(row));auto* item=tree->topLevelItem(row);visible(tree);
    tree->scrollToItem(item,QAbstractItemView::PositionAtCenter);QTest::qWait(15);
    auto rect=tree->visualItemRect(item).intersected(tree->viewport()->rect());
    CHECK(!rect.isEmpty()&&tree->itemAt(rect.center())==item);
    QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::NoModifier,rect.center());CHECK(tree->currentItem()==item);
}
void nav(Window& w,int page){
    auto* tree=w.findChild<QListWidget*>("navigation");CHECK(tree);
    for(int i=0;i<tree->count();++i)if(tree->item(i)->data(Qt::UserRole).toInt()==page){
        tree->scrollToItem(tree->item(i));QTest::qWait(15);auto rect=tree->visualItemRect(tree->item(i)).intersected(tree->viewport()->rect());
        CHECK(!rect.isEmpty());QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::NoModifier,rect.center());
        CHECK(w.currentPage()==page);return;
    }
    CHECK(false);
}
void pickTable(QTableView* table,int row){
    CHECK(table&&row<table->model()->rowCount());visible(table);
    const auto ix=table->model()->index(row,0);table->scrollTo(ix);QTest::qWait(15);
    auto rect=table->visualRect(ix).intersected(table->viewport()->rect());
    CHECK(!rect.isEmpty());QTest::mouseClick(table->viewport(),Qt::LeftButton,Qt::NoModifier,rect.center());CHECK(table->currentIndex().row()==row);
}
void history(const QString& root,int i,const QString& seed){
    auto [raw,seq]=mini_wave_fixture::events();
    auto run=runId(i);auto bytes=QByteArray::fromStdString(raw).replace("\"run-a\"",("\""+run+"\"").toUtf8()).replace("\"case_00042\"",("\"tc_sanity_"+seed+"\"").toUtf8());
    auto rel="run-"+run+"/sim_tc_sanity_"+seed+".log";
    write(root+"/sim/log/"+rel,bytes);
    RunHistoryEntry entry;entry.at=QString("2026-12-28T05:00:0%1Z").arg(i);entry.state="controlled E03 source";entry.exitCode=1;
    auto& request=entry.summary.request;request.runId=run;request.target="sim";request.kind=RunKind::Single;
    request.testcase="tc_sanity";request.seed=seed;request.transactions="1";request.requestedJobs=request.effectiveJobs=1;
    request.pairs={{request.testcase,seed}};entry.summary.tasks={{{request.testcase,seed},TaskState::Failed,true,4}};
    entry.summary.counts={1,1,0,1,0,0,0,0,0,true,true};entry.summary.process=ProcessDisposition::Nonzero;
    entry.proof.directory="run-"+run;entry.proof.logs.insert(rel,QCryptographicHash::hash(bytes,QCryptographicHash::Sha256));
    CHECK(persistRunHistory(root,entry));
}
}
int main(int argc,char**argv){
    QTemporaryDir tmp;CHECK(tmp.isValid()&&argc==3);
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    QSettings::setDefaultFormat(QSettings::IniFormat);for(auto f:{QSettings::IniFormat,QSettings::NativeFormat}){
        QSettings::setPath(f,QSettings::UserScope,tmp.filePath("prefs/user"));QSettings::setPath(f,QSettings::SystemScope,tmp.filePath("prefs/system"));
    }
    QApplication app(argc,argv);
    const auto a=tmp.filePath("A"),b=tmp.filePath("B");
    for(const auto& root:{a,b})CHECK(QProcess::execute(argv[1],{"project-ir","create",argv[2],root})==0);
    history(a,1,"00042");history(a,2,"00043");
    Window window;window.resize(1600,930);window.show();window.openProject(a);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==a;},10000));
    auto* strip=window.findChild<QWidget*>("taskWorkspace");CHECK(strip);
    const auto context=[&]{return strip->property("workspaceSelection").toMap();};
    const auto stage=[&](int s){auto* button=strip->findChild<QPushButton*>("workspaceStage"+QString::number(s));CHECK(button);click(button);CHECK(strip->property("workspaceStage").toInt()==s);};
    auto* table=window.findChild<QTableView*>("workingTable");CHECK(table);
    CHECK(context().value("parameterGroup").toString()=="default"&&context().value("project").toString()==a&&context().value("parameterIdentity").toString().size()==64);
    nav(window,Parameters);pickTable(table,0);
    const auto parameter=table->currentIndex().siblingAtColumn(0).data().toString();
    CHECK(!parameter.isEmpty()&&context().value("parameter").toString()==parameter&&context().value("parameterValue").toString()==table->currentIndex().siblingAtColumn(2).data().toString());
    // Old nav entries remain and the six-stage routes use actual page
    // visibility/selection. Ctrl+K and original undo stack are not replaced.
    QTest::keyClick(&window,Qt::Key_2,Qt::ControlModifier);CHECK(window.currentPage()==Instructions&&strip->property("workspaceStage").toInt()==1);
    const int before=table->model()->rowCount();
    click(window.findChild<QPushButton*>("configAddAction"));
    CHECK(table->model()->rowCount()==before+1);
    stage(2);CHECK(window.currentPage()==Stimulus);
    stage(0);CHECK(window.currentPage()==Parameters&&table->currentIndex().data().toString()==parameter);
    stage(1);CHECK(window.currentPage()==Instructions&&table->model()->rowCount()==before+1);
    table->setFocus();QTest::keyClick(table,Qt::Key_Z,Qt::ControlModifier);
    CHECK(table->model()->rowCount()==before);
    nav(window,Cases);CHECK(window.currentPage()==Cases&&strip->property("workspaceStage").toInt()==2);
    int tc=-1;for(int i=0;i<table->model()->rowCount();++i)if(table->model()->index(i,0).data().toString()=="tc_sanity")tc=i;
    if(tc<0)qCritical()<<table->model()->rowCount();
    CHECK(tc>=0);pickTable(table,tc);CHECK(context().value("case").toString()=="tc_sanity");
    QTest::keyClick(&window,Qt::Key_4,Qt::ControlModifier);CHECK(window.currentPage()==Regression&&strip->property("workspaceStage").toInt()==3);
    auto* config=window.findChild<QComboBox*>("testcase");CHECK(config&&config->currentText()=="tc_sanity");
    // Navigate to History in the actual existing command palette, not a
    // test-only selectPage invocation. Enter executes the stage entry.
    bool palette=false;
    QTimer::singleShot(0,&window,[&]{
        auto* dialog=window.findChild<QDialog*>("commandPalette");
        if(!dialog)return;
        auto* input=dialog->findChild<QLineEdit*>("commandPaletteInput");auto* list=dialog->findChild<QListWidget*>("commandPaletteList");
        CHECK(input&&list);input->setText("工作区 调试");QTest::qWait(5);CHECK(list->count()>0);
        palette=true;QTest::keyClick(input,Qt::Key_Return);
    });
    QTest::keyClick(&window,Qt::Key_K,Qt::ControlModifier);
    CHECK(palette&&window.currentPage()==History&&strip->property("workspaceStage").toInt()==4);
    auto* board=window.findChild<QWidget*>("runHistory");CHECK(board&&board->isVisible());
    auto* records=board->findChild<QTreeWidget*>("runHistoryList"),*tasks=board->findChild<QTreeWidget*>("runHistoryTasks");
    CHECK(records&&tasks&&records->topLevelItemCount()==2);
    pick(records,1);pick(tasks,0);
    auto* evidence=board->findChild<QWidget*>("eventEvidencePanel");CHECK(evidence);
    CHECK(QTest::qWaitFor([&]{return evidence->property("eventState").toString()=="ready";},5000));
    click(evidence->findChild<QPushButton*>("eventTimelineFirst"));
    auto* original=evidence->findChild<QPlainTextEdit*>("eventTimelineRecord");CHECK(original&&!original->toPlainText().isEmpty());
    const auto wire=original->toPlainText();const auto actual=timeline_fixture::J::parse(wire.toStdString());
    CHECK(context().value("run").toString()==runId(1)&&context().value("task").toString()=="tc_sanity_00042"&&context().value("seed").toString()=="00042");
    CHECK(context().value("channel").toString()=="ADD"&&context().value("transaction").toString()=="7"&&context().value("field").toString()=="bus");
    CHECK(context().value("eventSeq").toString()==QString::number(qulonglong(actual.at("event_seq").get<std::uint64_t>())));
    click(evidence->findChild<QPushButton*>("eventMiniWaveToggle"));
    auto* wave=evidence->findChild<QWidget*>("miniWavePanel");CHECK(wave);
    CHECK(QTest::qWaitFor([&]{return wave->property("miniWaveState").toString()=="ready";},5000));
    click(wave->findChild<QPushButton*>("miniWaveZoomIn"));
    const auto lo=wave->property("miniWaveFirstTick").toULongLong(),hi=wave->property("miniWaveLastTick").toULongLong();CHECK(hi>lo&&hi-lo<64);
    CHECK(QTest::qWaitFor([&]{return context().value("windowFirst").toString()==QString::number(lo)&&context().value("windowLast").toString()==QString::number(hi);},2000));
    stage(2);CHECK(window.currentPage()==Cases&&context().value("field").toString()=="bus");
    stage(0);CHECK(window.currentPage()==Parameters&&context().value("parameter").toString()==parameter);
    // The first Ctrl+K opened a real modal. Offscreen window activation
    // must be restored just as a user would focus the Studio window again.
    // Still send the actual keyboard shortcut and assert its complete
    // route and non-launch behavior, never call a stage slot as a shortcut.
    qInfo()<<"U01 pre Ctrl+6"<<window.currentPage()<<strip->property("workspaceStage")<<window.loading()
           <<"active"<<window.isActiveWindow()<<"focus"<<QApplication::focusWidget();
    CHECK(!window.loading()&&!QApplication::activeModalWidget());
    window.activateWindow();CHECK(QTest::qWaitForWindowActive(&window));
    auto* access=strip->findChild<QPushButton*>("workspaceStage0");
    CHECK(access&&access->isVisible()&&access->isEnabled());access->setFocus();
    QTest::keyClick(access,Qt::Key_6,Qt::ControlModifier);
    qInfo()<<"U01 post Ctrl+6"<<window.currentPage()<<strip->property("workspaceStage")<<window.loading()
           <<"active"<<window.isActiveWindow()<<"focus"<<QApplication::focusWidget();
    CHECK(window.currentPage()==Regression&&strip->property("workspaceStage").toInt()==5&&!window.loading());
    // W4.2: the shared coverage stage is a real same-level workspace, not a
    // modal or a disconnected preview. Original History task/window survives.
    auto* coverageTabs=window.findChild<QTabWidget*>("coverageWorkspaceTabs");
    CHECK(coverageTabs&&coverageTabs->isVisible()&&coverageTabs->count()>=3);
    CHECK(coverageTabs->tabText(0)=="激励漏斗"&&coverageTabs->tabText(1)=="场景覆盖"&&coverageTabs->tabText(2)=="RTL 源码反标");
    CHECK(!QApplication::activeModalWidget()&&context().value("run").toString()==runId(1));

    auto* coverage=strip->findChild<QPushButton*>("workspaceCoverageConfig");CHECK(coverage&&coverage->isVisible());
    click(coverage);CHECK(window.findChild<QComboBox*>("mode")->currentText()=="coverage"&&!window.loading());
    CHECK(!coverageTabs->isVisible()&&window.findChild<QComboBox*>("mode")->isVisible());
    CHECK(context().value("run").toString()==runId(1)&&context().value("windowFirst").toString()==QString::number(lo));
    // New archive becomes visible on a same-project round-trip, while
    // the old exact task/index and actual zoom remain selected.
    history(a,3,"00044");
    stage(4);CHECK(window.currentPage()==History&&board->isVisible());
    CHECK(records->topLevelItemCount()==3&&records->currentItem()==records->topLevelItem(2)&&tasks->currentItem()==tasks->topLevelItem(0));
    CHECK(original->toPlainText()==wire&&wave->property("miniWaveFirstTick").toULongLong()==lo&&wave->property("miniWaveLastTick").toULongLong()==hi);
    CHECK(context().value("transaction").toString()=="7"&&context().value("field").toString()=="bus");
    if(auto shots=qEnvironmentVariable("SVUT_U01_SCREENSHOT_DIR");!shots.isEmpty()){
        CHECK(QDir().mkpath(shots)&&window.grab().save(QDir(shots).filePath("U01-history-restored.png")));
    }
    // Legacy palette entry remains callable with keyboard and does not
    // replace the shared selected History transaction.
    bool legacy=false;
    QTimer::singleShot(0,&window,[&]{
        auto* dialog=window.findChild<QDialog*>("commandPalette");if(!dialog)return;
        auto* input=dialog->findChild<QLineEdit*>("commandPaletteInput");
        auto* list=dialog->findChild<QListWidget*>("commandPaletteList");
        CHECK(input&&list);input->setText("DUT 端口");QTest::qWait(5);CHECK(list->count()>0);
        legacy=true;QTest::keyClick(input,Qt::Key_Return);
    });
    QTest::keyClick(window.focusWidget()?window.focusWidget():&window,Qt::Key_K,Qt::ControlModifier);
    CHECK(legacy&&window.currentPage()==Ports&&context().value("transaction").toString()=="7");
    stage(4);CHECK(original->toPlainText()==wire&&context().value("field").toString()=="bus");
    pick(records,0);pick(tasks,0);
    CHECK(context().value("run").toString()==runId(3)&&context().value("field").toString().isEmpty()&&context().value("windowFirst").toString().isEmpty());
    QPointer<QWidget> oldBoard=board;
    window.openProject(b);CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==b;},10000));
    CHECK(window.currentPage()==Overview&&oldBoard.isNull()&&strip->property("workspaceStage").toInt()==0);
    CHECK(context().value("project").toString()==b&&context().value("run").toString().isEmpty()&&context().value("task").toString().isEmpty());
    CHECK(context().value("seed").toString().isEmpty()&&context().value("field").toString().isEmpty()&&context().value("windowFirst").toString().isEmpty()&&context().value("parameter").toString().isEmpty());
    stage(4);auto* fresh=window.findChild<QWidget*>("runHistory");CHECK(fresh&&fresh->findChild<QTreeWidget*>("runHistoryList")->topLevelItemCount()==0);
    qInfo()<<"U01 six real routes, old nav, Ctrl+K/undo, canonical parameter + TC, original History event and resized actual time window survive navigation, project switch clears";
}
