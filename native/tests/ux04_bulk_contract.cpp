// UX04-02: exercise the existing scenario editor with an actual keyboard
// paste of 100x2 typed cells, not a synthetic model patch.
#include "ux04_keyboard_driver.hpp"
#include "ux02_visible_routes.hpp"
#include "ux03_acceptance_fixture.hpp"
#include "gui/editor.hpp"
using namespace svut::desktop;
using namespace ux04_keys;
using namespace ux03_fixture;
#define CHECK(x) do{if(!(x))qFatal("UX04 independent bulk line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray raw(QPlainTextEdit* w){return w->document()->toRawText().replace(QChar::ParagraphSeparator,'\n').toUtf8();}
int column(QAbstractItemModel* m,const QString& name){for(int i=0;i<m->columnCount();++i)if(m->headerData(i,Qt::Horizontal).toString()==name)return i;return -1;}
void click(QWidget* w){CHECK(ux02_routes::mouse(w));}
void cell(QTableView* table,int row,int col,Qt::KeyboardModifiers mods={}){
    const auto i=table->model()->index(row,col);CHECK(i.isValid());
    // Scroll viewport only to reveal a selection for the actual mouse;
    // the product must independently locate any invalid cell afterward.
    table->scrollTo(i,QAbstractItemView::EnsureVisible);QTest::qWait(40);
    auto rect=table->visualRect(i).intersected(table->viewport()->visibleRegion().boundingRect());
    CHECK(rect.isValid()&&table->indexAt(rect.center())==i&&ux02_routes::hit(table->viewport(),rect.center()));
    QTest::mouseClick(table->viewport(),Qt::LeftButton,mods,rect.center());
}
void select100(QTableView* t,int x,int y,bool reverse=false){
    if(reverse){cell(t,99,y);cell(t,0,x,Qt::ShiftModifier);}
    else {cell(t,0,x);cell(t,99,y,Qt::ShiftModifier);}
    CHECK(t->selectionModel()->selectedIndexes().size()==200);
    if(reverse)CHECK(t->currentIndex()==t->model()->index(0,x));
}
void openScene(QDialog* d,const QString& path){
    auto* open=d->findChild<QPushButton*>("scenarioOpen");CHECK(open);
    bool selected=false;QTimer watch;watch.setInterval(20);
    QObject::connect(&watch,&QTimer::timeout,d,[&]{
        auto* chooser=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        if(!chooser||!chooser->isVisible())return;
        watch.stop();auto* input=chooser->findChild<QLineEdit*>("fileNameEdit");CHECK(input&&input->isVisible());
        click(input);QTest::keyClick(input,Qt::Key_A,Qt::ControlModifier);QApplication::clipboard()->setText(path);
        QTest::keyClick(input,Qt::Key_V,Qt::ControlModifier);CHECK(input->text()==path);selected=true;QTest::keyClick(input,Qt::Key_Return);
    });
    watch.start();click(open);CHECK(QTest::qWaitFor([&]{return selected;},2500));watch.stop();
}
}
int main(int argc,char** argv){
    QTemporaryDir temp;CHECK(temp.isValid()&&argc==2);
    for(auto name:{"HOME","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","XDG_RUNTIME_DIR"}){
        const auto dir=temp.filePath(name);CHECK(QDir().mkpath(dir)&&QFile::setPermissions(dir,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));
        qputenv(name,QFile::encodeName(dir));
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.filePath("prefs"));
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
        const auto screen=temp.filePath("bulk-screen.json");
        write(screen,R"json({"synchronousWindowSystemEvents":true,"windowFrameMargins":false,"screens":[{"name":"UX04-bulk","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json");
        qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(screen));
    }
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);
    const auto cli=QFileInfo(app.arguments()[1]).absoluteFilePath(),root=temp.filePath("project"),dut=temp.filePath("wide.sv");
    write(dut,"module dut(input logic clk,rst_n,input logic[4:0] operation,input logic signed[64:0] x,input logic[128:0] y,output logic[128:0] result);assign result=y;endmodule\n");
    command(cli,{"project-ir","create",dut,root,"--clk","clk","--rst","rst_n"});
    const QByteArray high="0x100000000000000000000000000000001";const QByteArray overflow="0x200000000000000000000000000000000";
    QByteArray initial,changed;QString legal,illegal;
    for(int i=0;i<100;++i){
        QByteArray old="active=1 pin.operation=1 pin.x=0 pin.y=1 # row "+QByteArray::number(i+1)+"\n";initial+=old;
        // Preserve comment/format and each unsigned 129-bit value exactly.
        auto neo=old;neo.replace("pin.x=0","pin.x=-2");neo.replace("pin.y=1","pin.y="+(i==0?high:QByteArray("2")));changed+=neo;
        legal+="-2\t"+QString::fromLatin1(i==0?high:QByteArray("2"))+"\n";
        illegal+="-2\t"+QString::fromLatin1(i==99?overflow:QByteArray("2"))+"\n";
    }
    const auto src=temp.filePath("original.stim"),expected=temp.filePath("expected.stim"),cliOut=temp.filePath("independent");
    write(src,initial);write(expected,changed);command(cli,{"scenario",expected,"--project",root,"--seed","00042","-o",cliOut});
    const auto expectedMemh=read(cliOut+"/scenario.memh");
    Window w;w.show();w.resize(1300,800);CHECK(QTest::qWaitForWindowExposed(&w,4000));
    w.openProject(root);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==root;},15000));
    w.activateWindow();CHECK(QTest::qWaitForWindowActive(&w,3000));beginKeyboardSession(&w);
    const auto before=fingerprint(root);
    bool done=false;QTimer watch;watch.setInterval(20);
    QObject::connect(&watch,&QTimer::timeout,&w,[&]{
        auto* d=w.findChild<QDialog*>("scenarioEditorDialog");
        if(!d||!d->isVisible())return;
        watch.stop();CHECK(w.currentPage()==Stimulus);
        auto* source=d->findChild<QPlainTextEdit*>("scenarioSource");auto* preview=d->findChild<QPlainTextEdit*>("scenarioPreview");
        auto* tabs=d->findChild<QTabWidget*>("scenarioEditorTabs");auto* grid=d->findChild<QTableView*>("scenarioBulkGrid");
        auto* status=d->findChild<QLabel*>("scenarioStatus");
        auto* undo=d->findChild<QPushButton*>("scenarioUndo");auto* exporter=d->findChild<QPushButton*>("scenarioExport");
        auto* seed=d->findChild<QLineEdit*>("scenarioSeed");auto* validate=d->findChild<QPushButton*>("scenarioValidate");
        CHECK(source&&preview&&tabs&&grid&&status&&undo&&exporter&&seed&&validate);
        openScene(d,src);CHECK(raw(source)==initial);click(seed);QTest::keyClick(seed,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(seed,"00042");
        click(validate);CHECK(exporter->isEnabled()&&!undo->isEnabled()&&preview->toPlainText().toLatin1().count('\n')==100);
        const auto beforeMemh=preview->toPlainText().toLatin1();
        const auto tab=tabs->tabBar()->tabRect(1).center();CHECK(ux02_routes::hit(tabs->tabBar(),tab));QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,{},tab);QTest::qWait(50);
        const int x=column(grid->model(),"pin.x"),y=column(grid->model(),"pin.y");CHECK(x>=1&&y==x+1&&tabs->currentIndex()==1);
        select100(grid,x,y);QApplication::clipboard()->setText(legal);QTest::keyClick(grid,Qt::Key_V,Qt::ControlModifier);QTest::qWait(50);
        CHECK(raw(source)==changed&&preview->toPlainText().toLatin1()==expectedMemh&&undo->isEnabled()&&exporter->isEnabled());
        capture(d,"UX04-legal-100");trace("100-row-legal",{{"cells",200},{"actual-independent-memh",true}});
        QTest::keyClick(grid,Qt::Key_Z,Qt::ControlModifier);CHECK(QTest::qWaitFor([&]{return raw(source)==initial&&preview->toPlainText().toLatin1()==beforeMemh&&exporter->isEnabled();},4000));
        CHECK(!undo->isEnabled()&&tabs->currentIndex()==1&&w.currentPage()==Stimulus);
        // Reverse the same selection before the bad paste. A coincidental
        // current index on the last cell must not pass as automatic focus
        // recovery. The real error location is row 100 / pin.y, not here.
        select100(grid,x,y,true);CHECK(grid->currentIndex()!=grid->model()->index(99,y));
        trace("invalid-pre-paste-different-focus",{{"row",grid->currentIndex().row()+1},{"field",grid->model()->headerData(grid->currentIndex().column(),Qt::Horizontal).toString()}});
        QApplication::clipboard()->setText(illegal);QTest::keyClick(grid,Qt::Key_V,Qt::ControlModifier);QTest::qWait(80);
        CHECK(raw(source)==initial&&preview->toPlainText().toLatin1()==beforeMemh&&!undo->isEnabled()&&exporter->isEnabled());
        const auto reason=status->text();trace("100-row-invalid-observed",{{"reason",reason},{"actual-row",grid->currentIndex().row()+1},{"actual-column",grid->model()->headerData(grid->currentIndex().column(),Qt::Horizontal).toString()}});
        const bool exactReason=status->isVisible()&&!status->visibleRegion().isEmpty()&&
            reason.contains("100")&&reason.contains("pin.y")&&reason.contains("范围")&&
            QRegularExpression("(?:^|[^0-9a-zA-Z])0(?:[^0-9a-zA-Z]|$)").match(reason).hasMatch()&&
            (reason.contains("0x1ffffffffffffffffffffffffffffffff",Qt::CaseInsensitive)||
             reason.contains("680564733841876926926749214863536422911"));
        if(!exactReason)capture(d,"UX04-red-invalid-reason");
        CHECK(exactReason);
        auto located=[&]{
            const auto index=grid->currentIndex();const auto shown=grid->visualRect(index).intersected(grid->viewport()->visibleRegion().boundingRect());
            return index==grid->model()->index(99,y)&&(grid->hasFocus()||grid->isAncestorOf(QApplication::focusWidget()))&&
              shown.isValid()&&grid->indexAt(shown.center())==index&&ux02_routes::hit(grid->viewport(),shown.center());
        };
        if(!located()){
            // If the product supplies an explicit in-place error affordance,
            // follow it. No manually selecting the right row for it.
            QAbstractButton* jump=nullptr;for(auto* b:d->findChildren<QAbstractButton*>())
                if(b->isVisible()&&b->isEnabled()&&(b->objectName()=="scenarioLocateError"||b->objectName()=="scenarioBulkLocateError"||b->text().contains("定位错误")||b->text().contains("定位字段"))){jump=b;break;}
            CHECK(jump);click(jump);
        }
        const bool actualLocation=QTest::qWaitFor(located,2000);
        if(!actualLocation){
            const auto idx=grid->currentIndex();const auto rect=grid->visualRect(idx);const auto visible=grid->viewport()->visibleRegion();
            const auto shown=rect.intersected(visible.boundingRect());auto* hit=QApplication::widgetAt(grid->viewport()->mapToGlobal(shown.center()));
            qWarning()<<"UX04 bulk actual error focus"<<identity(QApplication::focusWidget())<<"grid"<<grid->hasFocus()<<"current"<<idx.row()<<idx.column()
                <<"wanted"<<99<<y<<"cell"<<rect<<"viewport"<<grid->viewport()->rect()<<visible<<"shown"<<shown
                <<"hit"<<identity(hit)<<"global"<<grid->viewport()->mapToGlobal(shown.center())<<"screen"<<grid->screen()->availableGeometry()
                <<"at"<<grid->indexAt(shown.center()).row()<<grid->indexAt(shown.center()).column();
            for(auto* p=static_cast<QWidget*>(grid);p;p=p->parentWidget())qWarning()<<"UX04 bulk ancestor"<<identity(p)<<p->geometry()<<p->visibleRegion();
            capture(d,"UX04-red-invalid-focus");
        }
        CHECK(actualLocation&&tabs->currentIndex()==1&&w.currentPage()==Stimulus);
        capture(d,"UX04-invalid-focused");trace("100-row-invalid-rollback",{{"raw-zero-residue",true},{"preview-zero-residue",true},
            {"single-undo",true},{"row",100},{"field","pin.y"},{"allowed-range",reason},{"actual-focus",true},{"same-task",true}});
        CHECK(read(src)==initial&&fingerprint(root)==before);
        // User closes without a write. Source is original and no pending
        // text changes remain. The actual Escape path must dismiss modal.
        QTest::keyClick(QApplication::focusWidget(),Qt::Key_Escape);done=true;
    });
    watch.start();palette(w,"case.scene","case.scene");CHECK(QTest::qWaitFor([&]{return done;},30000));watch.stop();
    CHECK(QTest::qWaitFor([&]{auto* d=w.findChild<QDialog*>("scenarioEditorDialog");return !d||!d->isVisible();},3000));
    CHECK(w.currentPage()==Stimulus&&fingerprint(root)==before&&read(src)==initial);
    trace("bulk-boundary",{{"scope","physical Qt typed table + independent CLI compilation; no disk write or task switch"}});
}
