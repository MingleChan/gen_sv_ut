// ON02-02 independent real GUI negatives, reusing the existing F2 engine.
// No fake qualification, no substitution of DUT results into expectations,
// and no modification of the earlier 17 tests or product API.
#include "ux02_visible_routes.hpp"
#include "ux03_acceptance_fixture.hpp"
#include "core/project_ir.hpp"
#include <QtTest>
#include <QtWidgets>
using namespace svut::desktop;
using namespace ux03_fixture;
#define CHECK(x) do{if(!(x))qFatal("ON02 independent negative line %d: %s",__LINE__,#x);}while(false)
namespace {
void log(QString phase,QJsonObject o={}){o["phase"]=phase;qInfo().noquote()<<QJsonDocument(o).toJson(QJsonDocument::Compact);}
void capture(QWidget* w,const QString& name){
    const auto dest=qEnvironmentVariable("SVUT_ON02_NEGATIVE_SHOTS");
    if(dest.isEmpty())return;
    CHECK(QDir().mkpath(dest)&&w->grab().save(QDir(dest).filePath(name+".png")));
    log("actual-screenshot",{{"id",name}});
}
void click(QWidget* w){CHECK(ux02_routes::mouse(w));}
const QString vectors="1\t1\t2\t3\n1\t4095\t1\t4095\n1\t-4096\t-1\t-4096\n1\t-3\t2\t-1";
const QString unchecked="0\t1\t2\t\n0\t4095\t1\t\n0\t-4096\t-1\t\n0\t-3\t2\t";
struct Fixture{
    QString base,root,rtl,trace,raw,cli,src,table,ir;QByteArray originalRtl,originalIr;
    Fixture(const QString& p,const QString& executableCli,const QString& iv,const QString& vvp,const QString& f2)
        :base(p),root(p+"/project"),rtl(p+"/rtl/sat_add13.sv"),trace(p+"/tool.trace"),raw(p+"/physical.raw"),cli(executableCli),
         src(p+"/top.f"),table(root+"/svut.table.json"),ir(root+"/svut.project.json"){
        write(src,read(f2+"/top.f"));write(p+"/rtl/inputs.f",read(f2+"/rtl/inputs.f"));originalRtl=read(f2+"/rtl/sat_add13.sv");write(rtl,originalRtl);
        command(cli,{"project-ir","create",src,root,"-m","sat_add13","--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low"});
        originalIr=read(ir);CHECK(svut::table_check::layout(svut::ir::load(svut::sv::path_from_utf8(root.toStdString()))).columns.size()>=5);
        qputenv("ON02_REAL_IV",QFile::encodeName(iv));qputenv("ON02_REAL_VVP",QFile::encodeName(vvp));
        qputenv("ON02_TRACE",QFile::encodeName(trace));qputenv("ON02_RAW",QFile::encodeName(raw));
        executable(p+"/bin/iverilog",R"sh(#!/bin/sh
printf 'iverilog %s\n' "$*" >> "$ON02_TRACE"
exec "$ON02_REAL_IV" "$@"
)sh");
        executable(p+"/bin/vvp",R"sh(#!/bin/sh
printf 'vvp %s\n' "$*" >> "$ON02_TRACE"
temp=$(mktemp)
trap 'rm -f "$temp"' EXIT HUP INT TERM
"$ON02_REAL_VVP" "$@" >"$temp"
rc=$?
cat "$temp" >> "$ON02_RAW"
cat "$temp"
exit "$rc"
)sh");
        qputenv("PATH",QFile::encodeName(p+"/bin")+":"+qgetenv("PATH"));
    }
    QByteArray tools()const{return QFileInfo::exists(trace)?read(trace):QByteArray{};}
    QByteArray physical()const{return QFileInfo::exists(raw)?read(raw):QByteArray{};}
    void widthChange()const{
        auto text=originalRtl;
        CHECK(text.contains("output logic signed [12:0] result"));
        text.replace("output logic signed [12:0] result","output logic signed [13:0] result");
        write(rtl,text);
        CHECK(read(rtl)!=originalRtl&&read(ir)==originalIr);
    }
    void regeneratedIr()const{
        // Generate a genuine new 14-bit project contract from the changed
        // source. Replace the test-owned project's disk IR bytes to emulate
        // a real external reconfiguration, not an arbitrary corrupted JSON.
        const auto other=base+"/regenerated";
        command(cli,{"project-ir","create",src,other,"-m","sat_add13","--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low"});
        const auto newer=read(other+"/svut.project.json");CHECK(newer!=originalIr);
        const auto oldLayout=svut::table_check::layout(Json::parse(originalIr.toStdString()));
        const auto newLayout=svut::table_check::layout(Json::parse(newer.toStdString()));
        CHECK(oldLayout.binding!=newLayout.binding);
        CHECK(std::any_of(newLayout.columns.begin(),newLayout.columns.end(),[](const auto& c){return c.name=="result"&&c.bits==14;}));
        write(ir,newer);
    }
    void retain(const QString& name)const{
        const auto dir=qEnvironmentVariable("SVUT_ON02_NEGATIVE_SHOTS");
        if(dir.isEmpty())return;
        for(const auto& [suffix,b]:QList<QPair<QString,QByteArray>>{{"-tools.log",tools()},{"-physical.log",physical()}}){
            CHECK(!b.isEmpty());write(QDir(dir).filePath(name+suffix),b);
            log("actual-raw-sha256",{{"id",name+suffix},{"sha256",QString::fromLatin1(QCryptographicHash::hash(b,QCryptographicHash::Sha256).toHex())}});
        }
    }
};
struct Dialog{
    QDialog* d;QTableWidget* grid;QPushButton *preview,*run,*save;QLabel* status;int iv=-1,result=-1;
    explicit Dialog(QDialog* x):d(x),grid(x->findChild<QTableWidget*>("tableVectors")),
        preview(x->findChild<QPushButton*>("tablePreview")),run(x->findChild<QPushButton*>("tableRun")),
        save(x->findChild<QPushButton*>("tableSave")),status(x->findChild<QLabel*>("tableStatus")){
        CHECK(d&&grid&&preview&&run&&save&&status);
        for(int i=0;i<grid->columnCount();++i){const auto text=grid->horizontalHeaderItem(i)->text();
            if(text.contains(" in_valid "))iv=i;
            if(text.contains(" result "))result=i;}
        CHECK(iv>=0&&result>=0&&!grid->isColumnHidden(iv)&&!grid->isColumnHidden(result));
        bool limited=false;for(auto* l:d->findChildren<QLabel*>())if(l->isVisible()&&l->text().contains("LIMITED")&&l->text().contains("不作正式签核"))limited=true;
        CHECK(limited);
    }
    void cell(int row,int col){
        auto* i=grid->item(row,col);CHECK(i);grid->scrollToItem(i,QAbstractItemView::EnsureVisible);QTest::qWait(25);
        const auto r=grid->visualItemRect(i).intersected(grid->viewport()->visibleRegion().boundingRect());
        CHECK(r.isValid()&&grid->itemAt(r.center())==i&&ux02_routes::hit(grid->viewport(),r.center()));
        QTest::mouseClick(grid->viewport(),Qt::LeftButton,{},r.center());CHECK(grid->currentItem()==i);
    }
    void paste(const QString& data,int row,int col){
        cell(row,col);QApplication::clipboard()->setText(data);QTest::keyClick(grid,Qt::Key_V,Qt::ControlModifier);QTest::qWait(30);
    }
    void edit(int row,int col,const QString& data){
        cell(row,col);QTest::keyClick(grid,Qt::Key_F2);
        auto* input=qobject_cast<QLineEdit*>(QApplication::focusWidget());
        CHECK(input&&grid->isAncestorOf(input)&&input->isVisible());
        QTest::keyClick(input,Qt::Key_A,Qt::ControlModifier);
        if(data.isEmpty())QTest::keyClick(input,Qt::Key_Backspace);else QTest::keyClicks(input,data);
        QTest::keyClick(input,Qt::Key_Return);QTest::qWait(40);
        CHECK(grid->item(row,col)->text()==data);
    }
};
void runGood(Dialog& a,const Fixture& f,bool persist=false){
    const auto old=f.tools(),before=f.physical();click(persist?a.save:a.preview);
    CHECK(a.run->isEnabled()&&a.status->isVisible()&&a.status->text().contains("4 笔有效"));
    click(a.run);CHECK(QTest::qWaitFor([&]{return a.run->isEnabled()&&a.status->text().contains("表格冒烟通过");},60000));
    const auto delta=f.physical().mid(before.size());
    CHECK(f.tools()!=old&&f.tools().contains("iverilog")&&f.tools().contains("vvp")&&delta.contains("FIELD=result REQUIRED=4 CHECKED=4 MISSED=0 UNKNOWN=0 DIFF=0"));
    CHECK(a.status->text().contains("应检 4，已检 4"));
    log("physical-normal-before-negative",{{"fresh-actual-4-checks",true},{"actual-status",a.status->text()}});
}
void restoreGood(Dialog& a,const Fixture& f){a.edit(0,a.result,"0x1fff");a.paste(vectors,1,a.iv);runGood(a,f);}
bool containsAny(QString t,const QStringList& words){for(auto s:words)if(t.contains(s))return true;return false;}
void actualRequest(QWidget* button){
    // An implementation may revoke the control before the user attempts it.
    // Exercise the physically visible pointer path either way.
    const auto center=button->rect().center(),global=button->mapToGlobal(center);
    auto* actual=QApplication::widgetAt(global);
    CHECK(button->isVisible()&&button->visibleRegion().contains(center)&&button->screen()->availableGeometry().contains(global)&&actual&&
          (actual==button||button->isAncestorOf(actual)||actual->isAncestorOf(button)));
    if(button->isEnabled())click(button);
    else QTest::mouseClick(button,Qt::LeftButton,{},center);
}
void block(Dialog& a,const Fixture& f,const QByteArray& saved,const QString& id,const QStringList& reason, bool rowEdit=true){
    const auto before=f.tools(),prior=f.physical();
    if(rowEdit)CHECK(!a.run->isEnabled()&&!a.status->text().contains("表格冒烟通过"));
    actualRequest(a.preview);
    const auto state=a.status->text();log("negative-observed",{{"id",id},{"actual-reason",state},{"run-enabled",a.run->isEnabled()},{"old-pass-retained",state.contains("表格冒烟通过")}});
    capture(a.d,"ON02-negative-"+id);
    f.retain("pre-block-"+id);
    const bool precise=rowEdit?std::all_of(reason.begin(),reason.end(),[&](const auto& token){return state.contains(token);}):containsAny(state,reason);
    CHECK(a.status->isVisible()&&!a.status->visibleRegion().isEmpty()&&!a.run->isEnabled()&&!state.contains("表格冒烟通过")&&precise);
    // Request the physically visible disabled button via pointer. No actual
    // Icarus compiles/simulations and no table write may follow.
    actualRequest(a.run);QTest::qWait(300);
    CHECK(!a.run->isEnabled()&&f.tools()==before&&f.physical()==prior&&read(f.table)==saved);
    log("negative-block-confirmed",{{"id",id},{"zero-new-physical-execution",true},{"original-table-preserved",true},{"reason",state}});
}
QPointer<QDialog> open(Window& w){
    CHECK(ux02_routes::nav(w,Cases));auto* b=w.findChild<QPushButton*>("tableCheckOpen");
    CHECK(b&&b->isVisible()&&b->isEnabled());click(b);
    QPointer<QDialog> d=w.findChild<QDialog*>("tableCheckDialog");
    CHECK(d&&QTest::qWaitForWindowExposed(d));return d;
}
void closeDialog(QPointer<QDialog> d,bool discard=false){
    CHECK(d);QTimer timer;
    if(discard){timer.setInterval(20);QObject::connect(&timer,&QTimer::timeout,d,[&]{
        auto* m=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());if(!m)return;
        timer.stop();auto* yes=m->button(QMessageBox::Yes);CHECK(yes);click(yes);
    });timer.start();}
    QTest::keyClick(d,Qt::Key_Escape);CHECK(QTest::qWaitFor([&]{return d.isNull();},3000));timer.stop();
}
void rowNegatives(Dialog& a,const Fixture& f,const QByteArray& saved){
    a.edit(2,a.result,"");block(a,f,saved,"missing-expected",{"第 2 行","result","缺少数值"});restoreGood(a,f);
    a.paste(unchecked,1,a.iv);block(a,f,saved,"zero-obligations",{"至少需要一笔有效输入","功能检查"});restoreGood(a,f);
    a.edit(2,a.result,"4096");block(a,f,saved,"signed-overflow",{"第 2 行","result","13 位有符号"});restoreGood(a,f);
    a.edit(0,a.result,"0x0000");block(a,f,saved,"zero-mask",{"掩码不能全为零","result"});restoreGood(a,f);
    click(a.save);CHECK(read(f.table)==saved);
}
void widthNegative(Window& w,QPointer<QDialog> d,Dialog& a,const Fixture& f,const QByteArray& saved,bool sourceFirst){
    const auto before=f.tools(),oldRaw=f.physical();
    f.widthChange();
    if(!sourceFirst)f.regeneratedIr();
    // First actually request replay of the previously valid prepared
    // snapshot before doing a new preview. The old four-comparison pass
    // cannot stand for the stale source/IR, even when the user does not
    // proactively refresh. A 14-bit sign-extended DUT could still agree on
    // low 13 bits if silently truncated.
    const QStringList staleReasons=sourceFirst?QStringList{"sat_add13.sv"}:
        QStringList{"svut.project.json 已改变"};
    const auto preparedBeforeRequest=a.run->isEnabled();
    actualRequest(a.run);
    const bool staleBlocked=QTest::qWaitFor([&]{const auto text=a.status->text();return !a.run->isEnabled()&&
        !text.contains("表格冒烟通过")&&containsAny(text,staleReasons);},3000);
    if(!staleBlocked){
        log("negative-direct-stale-red",{{"branch",sourceFirst?"source":"ir"},{"old-run-was-enabled",preparedBeforeRequest},
            {"actual-status",a.status->text()},{"run-still-enabled",a.run->isEnabled()},
            {"actual-tool-trace-changed",f.tools()!=before},{"actual-physical-log-changed",f.physical()!=oldRaw}});
        capture(a.d,sourceFirst?"ON02-direct-source-reuse-red":"ON02-direct-ir-reuse-red");
        f.retain(sourceFirst?"direct-source-red":"direct-ir-red");
    }
    CHECK(staleBlocked);
    QTest::qWait(300);
    CHECK(a.status->isVisible()&&!a.status->visibleRegion().isEmpty()&&f.tools()==before&&f.physical()==oldRaw&&read(f.table)==saved);
    log("negative-direct-stale-run-blocked",{{"branch",sourceFirst?"source":"ir"},{"old-run-was-enabled",preparedBeforeRequest},
        {"reason",a.status->text()},{"zero-new-physical-execution",true},{"original-table-preserved",true}});
    block(a,f,saved,sourceFirst?"rtl-width-changed":"ir-width-changed",staleReasons,false);
    CHECK(f.tools()==before&&f.physical()==oldRaw);
    if(sourceFirst)f.regeneratedIr();
    closeDialog(d);
    // On reopen the valid older table must be rejected against the genuine
    // changed binding, not silently truncated or replaced. The user sees
    // and acknowledges the actual reason.
    const auto kind=sourceFirst?QString("source"):QString("ir");
    bool observed=false;QString reason;QTimer timer;timer.setInterval(20);
    QObject::connect(&timer,&QTimer::timeout,&w,[&]{
        auto* m=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());if(!m)return;
        timer.stop();observed=true;reason=m->text();capture(m,"ON02-negative-reopened-binding-"+kind);auto* ok=m->button(QMessageBox::Ok);CHECK(ok);click(ok);
    });
    timer.start();click(w.findChild<QPushButton*>("tableCheckOpen"));CHECK(QTest::qWaitFor([&]{return observed;},4000));timer.stop();
    CHECK(containsAny(reason,{"接口","位宽","参数不匹配"})&&read(f.table)==saved&&f.tools()==before&&f.physical()==oldRaw);
    CHECK(!w.findChild<QDialog*>("tableCheckDialog")||!w.findChild<QDialog*>("tableCheckDialog")->isVisible());
    log("negative-reopen-binding",{{"branch",kind},{"actual-reason",reason},{"zero-new-physical-execution",true},{"original-table-preserved",true}});
    // Test-owned fixture rollback for audit reproducibility.
    write(f.rtl,f.originalRtl);write(f.ir,f.originalIr);
    CHECK(read(f.rtl)==f.originalRtl&&read(f.ir)==f.originalIr&&read(f.table)==saved);
}
void scenario(const Fixture& f,const QString& branch){
    Window w;w.resize(1200,780);w.show();CHECK(QTest::qWaitForWindowExposed(&w,3000));
    w.openProject(f.root);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==f.root;},15000));
    auto dialog=open(w);Dialog a(dialog);a.paste(vectors,1,a.iv);runGood(a,f,true);
    CHECK(read(f.table).contains("4095"));const auto saved=read(f.table);
    capture(a.d,"ON02-negative-baseline-"+branch);f.retain("baseline-"+branch);
    if(branch=="rows"){rowNegatives(a,f,saved);closeDialog(dialog);}
    else widthNegative(w,dialog,a,f,saved,branch=="source");
    f.retain(branch);
}
}
int main(int argc,char** argv){
    QTemporaryDir t;CHECK(t.isValid()&&(argc==5||argc==6));
    for(auto name:{"HOME","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","XDG_RUNTIME_DIR"}){
        const auto dir=t.filePath(name);CHECK(QDir().mkpath(dir)&&QFile::setPermissions(dir,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));qputenv(name,QFile::encodeName(dir));
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,t.filePath("prefs"));
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
        const auto screen=t.filePath("screen.json");write(screen,R"json({"synchronousWindowSystemEvents":true,"windowFrameMargins":false,"screens":[{"name":"ON02","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json");qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(screen));
    }
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);
    const auto args=app.arguments();const auto diagnostic=argc==6?args[5]:QString{};
    CHECK(diagnostic.isEmpty()||QStringList({"rows","source","ir"}).contains(diagnostic));
    if(!diagnostic.isEmpty())log("diagnostic-only",{{"branch",diagnostic},{"not-accepted",true}});
    for(const auto& branch:QStringList({"rows","source","ir"}))if(diagnostic.isEmpty()||diagnostic==branch){
        Fixture f(t.filePath(branch),args[1],args[2],args[3],args[4]);scenario(f,branch);
    }
    log("boundary",{{"actual-physical-Icarus",true},{"negative-ui-contract",true},{"commercial-formal",false}});
    return diagnostic.isEmpty()?0:77;
}
