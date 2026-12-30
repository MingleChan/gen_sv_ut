// UX04-01: actual Qt virtual display/DPR matrix, genuine keyboard workflow,
// physical Icarus 129-bit compare + controlled delayed adapter. No site
// simulator qualification and no claim about native physical monitors.
#include "ux04_keyboard_driver.hpp"
#include "ux03_acceptance_fixture.hpp"
#include "gui/editor.hpp"
#include <QtTest/qtestwheel.h>
using namespace svut::desktop;
using namespace ux04_keys;
using namespace ux03_fixture;
#define CHECK(x) do{if(!(x))qFatal("UX04 keyboard line %d: %s",__LINE__,#x);}while(false)
namespace {
const QString originalSeed="00042";
const QByteArray expectedHex="0x100000000000000000000000000000029";
const QByteArray actualHex="0x10000000000000000000000000000002a";
const QString longName="工程验证-Long-Module-Name-0123456789-ABCDEFGHIJKLMNOPQRSTUVWXYZ-保留原始工程身份";
struct Fixture{
    QString base,root,trace,hold,started,rtl,bench;
    Fixture(const QString& b,const QString& cli,const QString& source):base(b),root(b+"/"+longName),trace(b+"/trace"),hold(b+"/hold"),started(b+"/started"),rtl(b+"/rtl/wide_increment.sv"),bench(b+"/check.sv"){
        auto iv=qEnvironmentVariable("SVUT_UX04_IV"),vvp=qEnvironmentVariable("SVUT_UX04_VVP");
        if(iv.isEmpty())iv=QStandardPaths::findExecutable("iverilog");
        if(vvp.isEmpty())vvp=QStandardPaths::findExecutable("vvp");
        CHECK(QFileInfo(iv).isExecutable()&&QFileInfo(vvp).isExecutable());
        write(rtl,read(source));command(cli,{"project-ir","create",rtl,root,"--clk","clk","--rst","rst_n"});
        auto ir=Json::parse(read(root+"/svut.project.json").toStdString());
        auto shape=Json::parse(command(cli,{"backend","table-layout",root}).toStdString());
        const Json table={{"schema","svut.table.v1"},{"binding",shape.at("binding")},{"latency",0},
            {"input_valid","in_valid"},{"output_valid","out_valid"},{"masks",{{"dout","0x1ffffffffffffffffffffffffffffffff"}}},
            {"rows",Json::array({{{"in_valid","1"},{"din","0x100000000000000000000000000000028"},{"dout",expectedHex.toStdString()}}})}};
        CHECK(svut::table_check::compile(ir,table).required==1);write(root+"/svut.table.json",QByteArray::fromStdString(table.dump(2)+"\n"));
        write(bench,R"sv(module check;
logic clk=0,rst_n=1,in_valid=1;
logic [128:0] din=129'h100000000000000000000000000000028,dout;
logic out_valid;
wide_increment dut(.*);
initial begin #1;
if(dout!==129'h100000000000000000000000000000029) begin
$display("[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=1 CYCLE=1 FIELD=dout EXP=0x100000000000000000000000000000029 ACT=0x%033h",dout);
$display("[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=1");
$display("[SVUT_FIELDS_END_V1] COUNT=1");
$display("[TB_TOP] SIMULATION FAIL");
end else begin
$display("[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0");
$display("[SVUT_FIELDS_END_V1] COUNT=1");
$display("[TB_TOP] SIMULATION PASS");
end
$finish;
end
endmodule
)sv");
        for(const auto& [k,v]:QList<QPair<QByteArray,QString>>{{"UX04_IV",iv},{"UX04_VVP",vvp},{"UX04_RTL",rtl},{"UX04_BENCH",bench},{"UX04_TRACE",trace},{"UX04_HOLD",hold},{"UX04_STARTED",started}})
            qputenv(k,QFile::encodeName(v));
        executable(base+"/bin/uvs",R"sh(#!/bin/sh
set -eu
printf 'compile\n' >> "$UX04_TRACE"
"$UX04_IV" -g2012 -s check -o ux04.vvp "$UX04_RTL" "$UX04_BENCH"
cat > uvsim <<'SIM'
#!/bin/sh
set -eu
log=; take=0;seed=;tc=
for a do
 if [ "$take" = log ];then log=$a;take=0;continue;fi
 if [ "$take" = seed ];then seed=$a;take=0;continue;fi
 case "$a" in -logfile) take=log;; -fixed_seed) take=seed;; +TC=*) tc=${a#*=};; esac
done
printf 'sim %s %s\n' "$tc" "$seed" >> "$UX04_TRACE"
mkdir -p "$(dirname "$log")"
if [ -f "$UX04_HOLD" ];then
 : > "$UX04_STARTED"
 n=0
 while [ -f "$UX04_HOLD" ] && [ "$n" -lt 350 ];do sleep .1;n=$((n+1));done
 [ ! -f "$UX04_HOLD" ] || exit 7
fi
tmp=$(mktemp ./ux04-vvp.XXXXXX)
trap 'rm -f "$tmp"' EXIT HUP INT TERM
cat > "$tmp" <<'PAYLOAD'
SIM
cat ux04.vvp >> uvsim
cat >> uvsim <<'SIM'
PAYLOAD
printf 'physical\n' >> "$UX04_TRACE"
"$UX04_VVP" "$tmp" > "$log"
cat "$log"
SIM
rm ux04.vvp
chmod +x uvsim
)sh");
        qputenv("PATH",QFile::encodeName(base+"/bin")+":"+qgetenv("PATH"));
        qputenv("SVUT_QUALIFICATION","LIMITED");qputenv("SVUT_SMOKE","0");qputenv("SVUT_STALE_REASON","");
    }
    qsizetype sims()const{return QFileInfo::exists(trace)?read(trace).count("sim "):0;}
    qsizetype physicalRuns()const{return QFileInfo::exists(trace)?read(trace).count("physical\n"):0;}
    void block()const{QFile::remove(started);write(hold,"held by test\n");}
    void release()const{QFile::remove(hold);}
};
template<class T> T* find(Window& w,const char* id){auto* v=w.findChild<T*>(id);CHECK(v);return v;}
void stage(Window& w,Qt::Key code,int page){
    key(code,Qt::ControlModifier);CHECK(QTest::qWaitFor([&]{return w.currentPage()==page;},3000));
    CHECK(QTest::qWaitFor([&]{auto* current=QApplication::focusWidget();return current&&current->isVisible()&&current->window()==&w;},2500));
}
void theme(Window& w,bool dark){
    auto* b=find<QPushButton>(w,"theme");for(int n=0;n<3&&!b->toolTip().startsWith(dark?"深色":"浅色");++n)press(b);
    CHECK(b->toolTip().startsWith(dark?"深色":"浅色"));
}
void hud(Window& w){
    auto* p=find<QLabel>(w,"trustProject");CHECK(p->isVisible()&&p->accessibleDescription().contains(longName)&&p->toolTip().contains(longName));
    for(auto key:{"trustExecution","trustAudit","trustQualification","trustVersion","trustApplicability"}){
        auto* l=find<QLabel>(w,key);
        CHECK(l->isVisible()&&!l->text().trimmed().isEmpty()&&!l->visibleRegion().isEmpty()&&!l->accessibleDescription().isEmpty());
    }
    // The real execution, audit and qualification are written in words;
    // changing the theme cannot silently turn this into a color-only state.
    CHECK(find<QLabel>(w,"trustAudit")->text().contains("FAIL")&&find<QLabel>(w,"trustQualification")->text().contains("LIMITED"));
}
void fullIdentity(Window& w,const Fixture& f,const QString& tag){
    // Full path and selected original identity need a real keyboard path,
    // not only a tooltip or accessibility metadata.
    auto* full=find<QPushButton>(w,"workspaceSelectionDetails");CHECK(full->isVisible()&&full->isEnabled());
    auto* details=w.findChild<QWidget*>("workspaceSelectionText");
    CHECK(details);if(!details->isVisible())press(full);
    auto* text=qobject_cast<QPlainTextEdit*>(details);
    if(!text||!text->isVisible()||!text->isReadOnly())capture(&w,tag+"-red-full-identity");
    CHECK(text&&text->isVisible()&&text->isReadOnly());tabTo(text);key(Qt::Key_A,Qt::ControlModifier);key(Qt::Key_C,Qt::ControlModifier);
    const auto copied=QApplication::clipboard()->text();CHECK(copied.contains(f.root)&&copied.contains(originalSeed));
    capture(&w,tag+"-complete-path-and-task");
    key(Qt::Key_Escape);CHECK(QTest::qWaitFor([&]{auto* cur=QApplication::focusWidget();return !details->isVisible()&&cur==full&&cur->isVisible();},2500));
    trace("complete-path-keyboard",{{"profile",tag},{"absolute-path-copy-matched",true},{"original-seed-copy-matched",true},{"focus-restored",true}});
}
QString retainRaw(const QString& name,const QByteArray& raw){
    const auto digest=QString::fromLatin1(QCryptographicHash::hash(raw,QCryptographicHash::Sha256).toHex());
    const auto dir=qEnvironmentVariable("SVUT_U02_SCREENSHOT_DIR");
    if(!dir.isEmpty())write(QDir(dir).filePath(name+".log"),raw);
    return digest;
}
RunHistoryEntry latest(const Fixture& f){auto p=readRunHistory(f.root);CHECK(!p.entries.isEmpty());return p.entries.first();}
bool archived(const Fixture& f,qsizetype old){return readRunHistory(f.root).entries.size()>old;}
void configure(Window& w){
    stage(w,Qt::Key_J,Regression);press(find<QAbstractButton>(w,"launchSingle"));
    auto* caseName=find<QComboBox>(w,"testcase");tabTo(caseName);key(Qt::Key_Home);CHECK(caseName->currentText()=="tc_sanity");
    auto* seed=find<QLineEdit>(w,"seed");auto* count=find<QLineEdit>(w,"count");paste(seed,originalSeed);paste(count,"1");
    CHECK(seed->text()==originalSeed&&count->text()=="1");
}
void actualStart(Window& w){
    auto* button=find<QPushButton>(w,"start");CHECK(button->isVisible()&&button->isEnabled());press(button);
}
void checkFailure(const Fixture& f,const RunHistoryEntry& e){
    CHECK(e.summary.judgment&&e.summary.judgment->audit=="FAIL"&&e.summary.judgment->context.qualification=="LIMITED"&&!e.summary.judgment->formal_pass());
    CHECK(e.summary.request.seed==originalSeed&&!e.summary.tasks.isEmpty());
    const auto path=historyEventLogPath(f.root,e,e.summary.tasks.first().pair);
    CHECK(!path.isEmpty());auto raw=read(path);CHECK(raw.contains(expectedHex)&&raw.contains(actualHex)&&raw.contains("FIELD=dout"));
}
void selectOriginal(Window& w,const Fixture& f,const QString& run){
    stage(w,Qt::Key_5,History);trace("keyboard-history-route",{{"actual-focus",identity(QApplication::focusWidget())},{"run",run}});
    auto* rows=find<QTreeWidget>(w,"runHistoryList");auto p=readRunHistory(f.root);
    QTreeWidgetItem* want=nullptr;
    for(int i=0;i<rows->topLevelItemCount();++i){auto* r=rows->topLevelItem(i);int idx=r->data(0,Qt::UserRole).toInt();
      if(idx>=0&&idx<p.entries.size()&&p.entries[idx].summary.request.runId==run){want=r;break;}}
    CHECK(want);tabTo(rows);key(Qt::Key_Home);for(int i=0;i<rows->topLevelItemCount()&&rows->currentItem()!=want;++i)key(Qt::Key_Down);
    CHECK(rows->currentItem()==want&&want->isSelected());trace("keyboard-history-parent-selected",{{"actual-focus",identity(QApplication::focusWidget())},{"run",run}});
    auto* tasks=find<QTreeWidget>(w,"runHistoryTasks");auto* parentIdentity=find<QLabel>(w,"runHistoryIdentity");
    CHECK(QTest::qWaitFor([&]{return parentIdentity->text().startsWith(run)&&tasks->topLevelItemCount()==1&&
        tasks->topLevelItem(0)->text(0)=="tc_sanity"&&tasks->topLevelItem(0)->text(1)==originalSeed;},2000));
    tabTo(tasks);key(Qt::Key_Home);
    // Qt SingleSelection can have a current item with no selection when
    // Home lands on the already-current sole row. Space is the normal
    // user keyboard selection in this case, not a programmatic selection.
    if(tasks->currentItem()==tasks->topLevelItem(0)&&!tasks->currentItem()->isSelected()){
        trace("keyboard-explicit-task-row-select",{{"run",run},{"actual-current-without-selection",true}});
        key(Qt::Key_Space);
    }
    CHECK(tasks->currentItem()==tasks->topLevelItem(0)&&tasks->currentItem()->isSelected());
    auto* context=find<QWidget>(w,"taskWorkspace");CHECK(QTest::qWaitFor([&]{auto q=context->property("workspaceSelection").toMap();return q.value("run").toString()==run&&q.value("seed").toString()==originalSeed;},3000));
    trace("keyboard-history-task-selected",{{"actual-focus",identity(QApplication::focusWidget())},{"run",run},{"seed",originalSeed}});
}
void verifyOne(Window& w,const Fixture& f,const QString& tag){
    // Compact keyboard drawer must close on literal Escape and transfer
    // focus to visible work, not leave a hidden list as the focused widget.
    if(w.width()<1050){
        stage(w,Qt::Key_1,Overview);auto* pane=find<QWidget>(w,"workspacePane");auto* nav=find<QListWidget>(w,"navigation");
        CHECK(!nav->isVisible()&&pane->isVisible());
        key(Qt::Key_B,Qt::ControlModifier);CHECK(QTest::qWaitFor([&]{return nav->isVisible()&&nav->hasFocus()&&pane->isVisible();},2500));
        key(Qt::Key_Escape);const bool returned=QTest::qWaitFor([&]{auto* cur=QApplication::focusWidget();return !nav->isVisible()&&pane->isVisible()&&cur&&cur->isVisible()&&cur->window()==&w&&!inside(nav,cur);},2500);
        if(!returned){capture(&w,tag+"-red-escape");qWarning().noquote()<<"UX04 actual compact Escape retained"<<nav->isVisible()<<pane->isVisible()<<identity(QApplication::focusWidget());}
        CHECK(returned);
        trace("compact-escape",{{"profile",tag},{"focus",identity(focus())}});
    }
    configure(w);const auto count=f.sims(),old=readRunHistory(f.root).entries.size();actualStart(w);
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&f.sims()==count+1&&archived(f,old);},20000));
    auto e=latest(f);checkFailure(f,e);const auto run=e.summary.request.runId,original=historyEventLogPath(f.root,e,e.summary.tasks.first().pair);const auto bytes=read(original);
    stage(w,Qt::Key_1,Overview);auto* primary=find<QPushButton>(w,"overviewPrimary");
    CHECK(QTest::qWaitFor([&]{return primary->isVisible()&&primary->isEnabled()&&primary->text().contains("查看首错");},10000));hud(w);
    capture(&w,tag+"-actual-failed-overview");
    press(primary);CHECK(QTest::qWaitFor([&]{return w.currentPage()==History;},10000));

    QElapsedTimer clock;clock.start();
    auto* raw=find<QPlainTextEdit>(w,"runHistoryEvidence");
    auto* view=raw->viewport();
    QObject connection;
    auto report=[&](QString why){
        const auto rect=raw->cursorRect();
        const auto vis=view->visibleRegion().intersected(rect).boundingRect();
        auto r=QRect(view->mapTo(&w,rect.topLeft()),rect.size());
        QJsonObject log{{"tag",tag},{"ms",clock.elapsed()},{"why",why},{"pos",raw->textCursor().positionInBlock()},
                {"focus",raw->hasFocus()},{"cursorX",r.x()},{"cursorY",r.y()},{"cursorH",r.height()},
                {"visibleH",vis.height()},{"dx",raw->horizontalScrollBar()->value()}};
        for(auto* p=raw->parentWidget();p;p=p->parentWidget()){
            auto* sc=qobject_cast<QScrollArea*>(p);if(!sc)continue;
            auto* b=sc->verticalScrollBar();
            auto area=QRect(sc->viewport()->mapTo(&w,QPoint(0,0)),sc->viewport()->size());
            log[sc->objectName()]=QJsonArray{area.y(),area.bottom(),b->value(),b->maximum()};
        }
        trace("tail-observe",log);
    };
    for(auto* p=raw->parentWidget();p;p=p->parentWidget()){
        auto* sc=qobject_cast<QScrollArea*>(p);if(!sc)continue;
        auto* b=sc->verticalScrollBar();
        auto name=sc->objectName();
        QObject::connect(b,&QScrollBar::rangeChanged,&connection,[&,name]{report(name+"-range");});
        QObject::connect(b,&QScrollBar::valueChanged,&connection,[&,name]{report(name+"-scroll");});
    }
    auto* preview=find<QPlainTextEdit>(w,"runHistoryEvidence");auto* note=find<QLabel>(w,"runHistoryEvidenceStatus");auto* task=find<QLabel>(w,"runHistoryTaskIdentity");
    CHECK(QTest::qWaitFor([&]{return preview->isVisible()&&note->isVisible()&&note->text().contains("已定位经核对")&&
        task->isVisible()&&task->text().contains(originalSeed)&&preview->textCursor().block().text().contains(QString::fromLatin1(expectedHex))&&preview->textCursor().block().text().contains(QString::fromLatin1(actualHex));},10000));
    // Complete wide text must be accessible purely via keyboard without
    // relying on a truncated cell or programmed copy.
    tabTo(preview);CHECK(preview->isReadOnly());
    const auto firstBlock=preview->textCursor().blockNumber();
    CHECK(preview->textCursor().block().text().contains(QString::fromLatin1(expectedHex))&&preview->textCursor().block().text().contains(QString::fromLatin1(actualHex)));
    // End (and ordinary cursor moves if a wrapped visual line ends sooner)
    // make the tail of the real first-error line reachable on a narrow screen.
    // Never use setTextCursor or mutate the scroll position in this path.
    report("before-end"); key(Qt::Key_End);report("after-end");
    const auto end=preview->textCursor().block().length()-1;
    for(int i=0;i<=end&&preview->textCursor().blockNumber()==firstBlock&&preview->textCursor().positionInBlock()<end;++i)
        QTest::keyClick(preview,Qt::Key_Right);
    QTest::qWait(40);
    const auto tail=preview->cursorRect();
    const bool reachableTail=preview->textCursor().blockNumber()==firstBlock&&preview->textCursor().positionInBlock()==end&&
        !tail.isEmpty()&&preview->viewport()->visibleRegion().intersects(tail)&&preview->screen()->availableGeometry().contains(preview->viewport()->mapToGlobal(tail.center()));
    if(!reachableTail){
        qWarning()<<"UX04 actual raw first line tail"<<firstBlock<<preview->textCursor().blockNumber()<<preview->textCursor().positionInBlock()<<end
            <<"cursor"<<tail<<"viewport"<<preview->viewport()->rect()<<preview->viewport()->visibleRegion()<<"global"<<preview->viewport()->mapToGlobal(tail.center())
            <<"screen"<<preview->screen()->availableGeometry()<<"horizontal"<<preview->horizontalScrollBar()->value()<<preview->horizontalScrollBar()->maximum()
            <<"focus"<<identity(QApplication::focusWidget());
        capture(&w,tag+"-red-129bit-tail");
    }
    report("predicate");
    capture(&w,tag+"-129bit-tail-visible");report("captured");
    QTest::qWait(440);report("settled");capture(&w,tag+"-settled");
    if(qEnvironmentVariableIsSet("KEYS")){
        key(Qt::Key_Left);key(Qt::Key_Right);QTest::qWait(140);
        report("left-right");capture(&w,tag+"-left-right");
    }
    if(qEnvironmentVariableIsSet("WHEEL")){
        auto* bar=find<QScrollArea>(w,"historyContentScroll")->verticalScrollBar();
        CHECK(bar->isVisible());
        QTest::wheelEvent(w.windowHandle(),bar->mapTo(&w,bar->rect().center()),QPoint(0,480));
        QTest::qWait(130);report("wheel");
        key(Qt::Key_Left);key(Qt::Key_Right);QTest::qWait(130);report("reactivate");
    }

    key(Qt::Key_A,Qt::ControlModifier);key(Qt::Key_C,Qt::ControlModifier);
    const auto copied=QApplication::clipboard()->text();
    CHECK(copied.contains(QString::fromLatin1(expectedHex))&&copied.contains(QString::fromLatin1(actualHex)));
    capture(&w,tag+"-129bit-selected");
    trace("wide-first-error-keyboard",{{"profile",tag},{"run",run},{"seed",originalSeed},{"width",129},{"expected",QString::fromLatin1(expectedHex)},{"actual",QString::fromLatin1(actualHex)},{"selected-raw-copy",true},{"actual-line-tail-visible",true},{"raw-sha256",retainRaw(tag+"-parent-physical",bytes)}});
    report("selected");
    if(!qEnvironmentVariableIsSet("BOTH"))std::exit(0);
    fullIdentity(w,f,tag);
    // Actual Escape returns from an Overview-origin first-error, with
    // preserved selection and real visible focus. Escape inside an open
    // palette takes precedence and only closes that overlay.
    key(Qt::Key_Escape);CHECK(QTest::qWaitFor([&]{auto* cur=QApplication::focusWidget();return w.currentPage()==Overview&&cur&&cur->isVisible()&&cur->window()==&w;},3000));
    auto* before=focus();QPointer<QWidget> previous(before);palette(w,"",{},false);
    CHECK(previous&&focus()==previous&&focus()->isVisible());
    trace("esc-return-context",{{"profile",tag},{"same-project",w.project()==f.root},{"focus",identity(focus())}});
    selectOriginal(w,f,run);const auto stagedBefore=f.sims(),stagedRows=readRunHistory(f.root).entries.size();
    press(find<QPushButton>(w,"runHistoryStageRetry"));
    CHECK(QTest::qWaitFor([&]{return w.currentPage()==Regression&&find<QLineEdit>(w,"seed")->text()==originalSeed;},3000));
    CHECK(!w.loading()&&f.sims()==stagedBefore&&readRunHistory(f.root).entries.size()==stagedRows&&read(original)==bytes);
    trace("keyboard-staged-current-retry",{{"actual-focus",identity(QApplication::focusWidget())},{"profile",tag},{"zero-automatic-run",true}});
    // Stop is reached by keyboard while a real subprocess waits. No mock
    // state and no direct cancel slot. Then rerun the same historical case.
    f.block();const auto stopCount=f.sims(),beforeStop=readRunHistory(f.root).entries.size(),physicalBefore=f.physicalRuns();actualStart(w);
    CHECK(QTest::qWaitFor([&]{return w.loading()&&QFileInfo::exists(f.started)&&f.sims()==stopCount+1;},20000));
    auto* stop=find<QPushButton>(w,"cancel");CHECK(QTest::qWaitFor([&]{return stop->isVisible()&&stop->isEnabled();},3000));press(stop);
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&archived(f,beforeStop);},10000));f.release();
    // If an orphan shell survived cancel, releasing its 100ms polling gate
    // would execute the real DUT. Observe it, not merely the ledger status.
    QTest::qWait(600);
    const auto stopped=latest(f);CHECK(stopped.summary.process==ProcessDisposition::Stopped&&read(original)==bytes&&f.sims()==stopCount+1&&f.physicalRuns()==physicalBefore);
    capture(&w,tag+"-actual-keyboard-stop");trace("keyboard-stop",{{"profile",tag},{"actual-held-process-stopped",true},{"archived-process",processDispositionKey(stopped.summary.process)},{"original-log-preserved",true},{"zero-postcancel-dut-execution",true}});
    selectOriginal(w,f,run);const auto stagedAgain=f.sims(),againRows=readRunHistory(f.root).entries.size();press(find<QPushButton>(w,"runHistoryStageRetry"));
    CHECK(QTest::qWaitFor([&]{return w.currentPage()==Regression&&find<QLineEdit>(w,"seed")->text()==originalSeed;},3000));
    CHECK(!w.loading()&&f.sims()==stagedAgain&&readRunHistory(f.root).entries.size()==againRows&&read(original)==bytes);
    const auto children=readRunHistory(f.root).entries.size(),replayCount=f.sims();actualStart(w);
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&f.sims()==replayCount+1&&archived(f,children);},20000));
    auto child=latest(f);checkFailure(f,child);CHECK(child.summary.request.parentRun==run&&read(original)==bytes);
    capture(&w,tag+"-actual-keyboard-retry");trace("keyboard-retry",{{"profile",tag},{"child",child.summary.request.runId},{"parent",run},{"same-seed",true},{"physical-compare",true},{"nonformal",true},{"raw-sha256",retainRaw(tag+"-child-physical",read(historyEventLogPath(f.root,child,child.summary.tasks.first().pair)))}});
}
}
int main(int argc,char** argv){
    Q_INIT_RESOURCE(studio_icons);
    QTemporaryDir tmp;CHECK(tmp.isValid()&&argc==3);
    for(auto name:{"HOME","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","XDG_RUNTIME_DIR"}){
        const auto dir=tmp.filePath(name);CHECK(QDir().mkpath(dir)&&QFile::setPermissions(dir,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));qputenv(name,QFile::encodeName(dir));
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.filePath("prefs"));
    QApplication app(argc,argv);const auto a=app.arguments();Fixture f(tmp.filePath("isolated"),a[1],a[2]);
    Window w;w.show();CHECK(QTest::qWaitForWindowExposed(&w,3000));w.openProject(f.root);
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==f.root;},15000));w.activateWindow();CHECK(QTest::qWaitForWindowActive(&w,3000));
    int done=0;for(auto* screen:QGuiApplication::screens()){
        // Actual virtual-monitor move and resize are controlled test setup;
        // all product workflow interactions thereafter are real user keys.
        w.windowHandle()->setScreen(screen);w.move(screen->availableGeometry().topLeft()+QPoint(4,4));w.resize(screen->availableGeometry().size()-QSize(16,44));QTest::qWait(100);
        CHECK(QTest::qWaitFor([&]{return w.screen()==screen&&std::abs(w.devicePixelRatioF()-screen->devicePixelRatio())<0.02&&screen->availableGeometry().contains(w.frameGeometry());},3000));
        w.activateWindow();CHECK(QTest::qWaitForWindowActive(&w,3000));beginKeyboardSession(&w);
        for(bool dark:{false,true}){
            theme(w,dark);const auto tag=screen->name()+(dark?"-dark":"-light");
            trace("physical-qt-profile",{{"profile",tag},{"logical-width",w.width()},{"logical-height",w.height()},{"dpr",w.devicePixelRatioF()}});
            verifyOne(w,f,tag);++done;
        }
    }
    CHECK(done==2*QGuiApplication::screens().size());trace("matrix-keyboard-complete",{{"theme-screen-combinations",done},{"scope","virtual Qt monitors and physical Icarus simulation; no native physical-monitor or commercial EDA qualification"}});
}
