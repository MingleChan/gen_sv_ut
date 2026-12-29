// C05 actual Qt menu, imported measured branch gap, inline source jump,
// same-path same-line source revision and stale/unavailable view.
#include "gui/window.hpp"
#include "gui/code_coverage_panel.hpp"
#include "third_party/json.hpp"
#include <QApplication>
#include <QAction>
#include <QClipboard>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextCursor>
#include <QTextBlock>
#include <QDebug>
#define CHECK(x) do{if(!(x))qFatal("C05 UI line %d: %s",__LINE__,#x);}while(false)
namespace {
using J=nlohmann::json;
void put(const QString& path,const QByteArray& data,bool overwrite=false){
    QFile f(path);CHECK(f.open(QIODevice::WriteOnly|(overwrite?QIODevice::Truncate:QIODevice::NewOnly)));
    CHECK(f.write(data)==data.size());
}
J run(const QString& cli,const QStringList& args){
    QProcess p;p.start(cli,args);CHECK(p.waitForFinished(30000)&&p.exitStatus()==QProcess::NormalExit&&p.exitCode()==0);
    auto raw=p.readAllStandardOutput();return J::parse(raw.constBegin(),raw.constEnd());
}
}
int main(int argc,char** argv){
    QTemporaryDir tmp;CHECK(tmp.isValid());
#ifdef Q_OS_UNIX
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
#endif
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    const auto cli=QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
        ".exe"
#endif
    ;
    const auto rtl=tmp.filePath("c05.sv"),project=tmp.filePath("project");
    const QByteArray original="module c05(input logic clk,rst_n,sel, output logic y);\n"
        "always @(posedge clk) begin\n"
        "  if(sel) y<=1; else y<=0; // GAP\n"
        "end\n"
        "endmodule\n";
    put(rtl,original);run(cli,{"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n","--rst_pol","low"});
    const auto manifest=tmp.filePath("manifest.json"),input=tmp.filePath("cov.info"),snapshot=tmp.filePath("cov.json");
    run(cli,{"code-coverage","snapshot",project,"--run","ui_fixture","--backend","lcov","--tool-version","controlled text","--cwd",tmp.path(),"--out",manifest});
    put(input,("TN:ui_fixture\nSF:"+rtl+"\nDA:3,5\nBRDA:3,0,0,5\nBRDA:3,0,1,0\nLF:1\nLH:1\nBRF:2\nBRH:1\nend_of_record\n").toUtf8());
    run(cli,{"code-coverage","import",project,input,"--format","lcov","--manifest",manifest,"--out",snapshot});
    svut::desktop::Window window;window.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());window.show();window.openProject(project);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&!window.project().isEmpty();},15000));
    auto* action=window.findChild<QAction*>("codeCoverageAction");auto* menu=window.findChild<QMenu*>("verifyMenu");auto* bar=window.findChild<QMenuBar*>("studioMenu");
    CHECK(action&&action->isEnabled()&&menu&&bar&&menu->actions().contains(action));
    auto pt=bar->actionGeometry(menu->menuAction()).center();auto* hit=QApplication::widgetAt(bar->mapToGlobal(pt));
    CHECK(bar->visibleRegion().contains(pt)&&(hit==bar||bar->isAncestorOf(hit)));
    QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,pt);
    CHECK(QTest::qWaitFor([&]{return menu->isVisible();},3000));QTest::qWait(QApplication::doubleClickInterval()+50);
    pt=menu->actionGeometry(action).center();hit=QApplication::widgetAt(menu->mapToGlobal(pt));
    CHECK(menu->visibleRegion().contains(pt)&&(hit==menu||menu->isAncestorOf(hit))&&menu->actionAt(pt)==action);
    CHECK(QApplication::activePopupWidget()==menu);QTest::keyClick(menu,Qt::Key_Home);
    for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=action;++i)QTest::keyClick(menu,Qt::Key_Down);
    CHECK(menu->activeAction()==action);QTest::keyClick(menu,Qt::Key_Return);
    CHECK(QTest::qWaitFor([&]{auto* p=window.findChild<QWidget*>("codeCoveragePanel");return p&&p->isVisible();},5000));
    auto* panel=window.findChild<QWidget*>("codeCoveragePanel");
    auto mouse=[&](QWidget* w){
        CHECK(w&&w->isVisible()&&w->isEnabled());
        for(auto* p=w->parentWidget();p;p=p->parentWidget())if(auto* scroll=qobject_cast<QScrollArea*>(p))scroll->ensureWidgetVisible(w,5,5);
        QTest::qWait(35);auto point=w->rect().center();auto* actual=QApplication::widgetAt(w->mapToGlobal(point));
        CHECK(w->visibleRegion().contains(point)&&(actual==w||w->isAncestorOf(actual)));
        QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,point);
    };
    auto* file=panel->findChild<QLineEdit*>("codeCoveragePath");auto* load=panel->findChild<QPushButton*>("codeCoverageLoad");
    auto* refresh=panel->findChild<QPushButton*>("codeCoverageRefresh");auto* table=panel->findChild<QTableWidget*>("codeCoverageLines");
    auto* editor=panel->findChild<QPlainTextEdit*>("codeCoverageSource");auto* status=panel->findChild<QLabel*>("codeCoverageStatus");
    CHECK(file&&load&&refresh&&table&&editor&&status);
    mouse(file);QApplication::clipboard()->setText(snapshot);QTest::keyClick(file,Qt::Key_V,Qt::ControlModifier);CHECK(file->text()==snapshot);mouse(load);
    int gap=-1;
    CHECK(QTest::qWaitFor([&]{
        for(int r=0;r<table->rowCount();++r)for(int c=0;c<table->columnCount();++c)
            if(table->item(r,c)&&table->item(r,c)->data(Qt::UserRole).toString()=="PARTIAL"){gap=r;return true;}
        return false;
    },10000));CHECK(gap>=0);
    auto selectGap=[&](int row){
        for(auto* p=table->parentWidget();p;p=p->parentWidget())if(auto* scroll=qobject_cast<QScrollArea*>(p))scroll->ensureWidgetVisible(table,5,5);
        auto* cell=table->item(row,0);CHECK(cell);table->scrollToItem(cell,QAbstractItemView::EnsureVisible);QTest::qWait(35);
        auto pt=table->visualItemRect(cell).center();auto* hit=QApplication::widgetAt(table->viewport()->mapToGlobal(pt));
        CHECK(table->viewport()->visibleRegion().contains(pt)&&(hit==table->viewport()||table->viewport()->isAncestorOf(hit))&&table->itemAt(pt)==cell);
        QTest::mouseClick(table->viewport(),Qt::LeftButton,Qt::NoModifier,pt);
    };
    selectGap(gap);
    CHECK(QTest::qWaitFor([&]{return editor->isReadOnly()&&editor->textCursor().blockNumber()==2&&editor->textCursor().block().text().contains("GAP");},3000));
    auto* codePanel=dynamic_cast<svut::desktop::CodeCoveragePanel*>(panel);
    CHECK(codePanel);
    const auto candidate=codePanel->selectedUncoveredPoint();
    CHECK(candidate.is_object()&&candidate.at("metric")=="branch"&&candidate.at("line")==3&&candidate.at("snapshot")==snapshot.toStdString());

    const auto shot=qEnvironmentVariable("SVUT_C05_UI_SHOT");if(!shot.isEmpty())CHECK(panel->window()->grab().save(QFileInfo(shot).absolutePath()+"/c05-gap.png"));
    auto changed=original;changed.replace("y<=1; else y<=0","y<=0; else y<=1");put(rtl,changed,true);
    mouse(refresh);
    int stale=-1;CHECK(QTest::qWaitFor([&]{for(int r=0;r<table->rowCount();++r)for(int c=0;c<table->columnCount();++c)
      if(table->item(r,c)&&table->item(r,c)->data(Qt::UserRole).toString()=="STALE"){stale=r;return true;}return false;},10000));
    selectGap(stale);
    CHECK(codePanel->selectedUncoveredPoint().is_null());
    CHECK(QTest::qWaitFor([&]{return editor->toPlainText().isEmpty()||!editor->toPlainText().contains("y<=0; else y<=1");},3000));
    CHECK(status->text().contains("过期")||status->text().contains("不适用")||status->text().contains("STALE"));
    if(!shot.isEmpty())CHECK(panel->window()->grab().save(shot));
    qInfo()<<"C05 actual mounted menu, physical PARTIAL gap click and same-line stale source rejection";
}
