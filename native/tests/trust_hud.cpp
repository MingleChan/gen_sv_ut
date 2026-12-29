#include "ux03_visible_paths.hpp"
// U04 actual Window/real run path. Simulator producer is a controlled test
// fixture; archived E01 audit is obtained from actual Studio QProcess.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/run_history.hpp"
#include "gui/wave_context.hpp"
#include "sim/sim.hpp"
#include "sim/cache_explain.hpp"
#include "core/sv_text.hpp"
#include "gui/trust_hud.hpp"
#include <QtWidgets>
#include <QtTest>
#include <filesystem>
#include <cmath>
using namespace svut::desktop;
#define CHECK(x) do{if(!(x)){qCritical()<<__LINE__<<#x;return 1;}}while(false)
namespace {
QByteArray read(const QString& path){QFile file(path);return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();}
bool write(const QString& path,const QByteArray& data){
    if(!QDir().mkpath(QFileInfo(path).absolutePath()))return false;
    QFile f(path);return f.open(QIODevice::WriteOnly)&&f.write(data)==data.size();
}
bool replace(const QString& path,const QByteArray& data){
    const auto nativePath=std::filesystem::path(path.toStdString());
    const auto originalTime=std::filesystem::last_write_time(nativePath);
    const auto oldPerm=QFile::permissions(path);
    QSaveFile f(path);
    if(!f.open(QIODevice::WriteOnly)||f.write(data)!=data.size()||!f.commit())return false;
    if(!QFile::setPermissions(path,oldPerm))return false;
    std::error_code ec;std::filesystem::last_write_time(nativePath,originalTime,ec);
    return !ec && std::filesystem::last_write_time(nativePath)==originalTime;
}
bool executable(const QString& path,const QByteArray& data){
    return write(path,data)&&QFile::setPermissions(path,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner);
}
bool click(QWidget* w){
    if(!w||!w->isVisible()||!w->isEnabled())return false;
    QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,w->rect().center());return true;
}
bool wait(const std::function<bool()>& f,int timeout=10000){return QTest::qWaitFor(f,timeout);}
double luminance(QRgb c) {
    const auto channel=[](int n){const double p=n/255.0;return p<=0.04045?p/12.92:std::pow((p+0.055)/1.055,2.4);};
    return 0.2126*channel(qRed(c))+0.7152*channel(qGreen(c))+0.0722*channel(qBlue(c));
}
// Measure rendered text pixels of the actual visible status label, not an
// expected palette role or the color claimed by its stylesheet. A solid
// label background is the most frequent RGB; allow antialiasing but insist
// on enough genuinely visible high-contrast glyph pixels.
bool visibleContrast(QLabel* label,bool dark) {
    if(!label||!label->isVisible()||label->text().isEmpty())return false;
    const auto image=label->grab().toImage().convertToFormat(QImage::Format_RGB32);
    if(image.isNull())return false;
    QHash<QRgb,int> counts;QRgb background=0;int maximum=0;
    for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
        const auto pixel=image.pixel(x,y);const int number=++counts[pixel];
        if(number>maximum){maximum=number;background=pixel;}
    }
    const double base=luminance(background);
    int strong=0;double peak=1.;
    for(auto it=counts.cbegin();it!=counts.cend();++it){
        const auto value=luminance(it.key());
        const auto contrast=(qMax(base,value)+0.05)/(qMin(base,value)+0.05);
        if(contrast>=4.5)strong+=it.value();
        peak=qMax(peak,contrast);
    }
    qInfo()<<"U04 actual painted status contrast"<<(dark?"dark":"light")<<"bg"<<QColor(background)
           <<"peak"<<peak<<"high-contrast glyph pixels"<<strong<<"text"<<label->text();
    return (dark?base<0.15:base>0.65) && peak>=4.5 && strong>=20;
}
bool fitsNarrowHUD(QWidget* hud) {
    for(auto* item:hud->findChildren<QLabel*>()){
        if(!item->isVisible()||item->width()<=0||!item->wordWrap()||
           !hud->rect().contains(QRect(item->mapTo(hud,QPoint(0,0)),item->size()))||
           (item->hasHeightForWidth()&&item->heightForWidth(item->width())>item->height()+2)){
            qCritical()<<"U04 narrow HUD label clipped"<<item->objectName()<<item->size()
                       <<item->heightForWidth(item->width())<<hud->size();
            return false;
        }
    }
    return true;
}
}
int main(int argc,char**argv){
    QTemporaryDir temp;CHECK(temp.isValid()&&argc>=3);
    qputenv("XDG_DATA_HOME",QFile::encodeName(temp.filePath("data")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(temp.filePath("cfg")));
    qputenv("SVUT_QUALIFICATION","FULL");qputenv("SVUT_SMOKE","0");qputenv("SVUT_STALE_REASON","");
    qputenv("DEFINES","HUD_TEST=1");
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    const auto cli=QFileInfo(app.arguments().at(1)).absoluteFilePath();
    const auto origin=QFileInfo(app.arguments().at(2)).absoluteFilePath();
    const auto rtl=temp.filePath("rtl/increment.sv"),header=temp.filePath("rtl/hidden/nested.svh");
    CHECK(write(rtl,"`include \"defs.svh\"\n"+read(origin)));
    CHECK(write(temp.filePath("rtl/defs.svh"),"`include \"hidden/nested.svh\"\n"));
    CHECK(write(header,"`define HUD_UNOPENED 1\n"));
    const auto project=temp.filePath("project"),other=temp.filePath("other"),legacy=temp.filePath("legacy");
    CHECK(QProcess::execute(cli,{"project-ir","create",rtl,project})==0);
    CHECK(QProcess::execute(cli,{"project-ir","create",rtl,other})==0);
    CHECK(QProcess::execute(cli,{"-f",rtl,"-o",legacy})==0);
    // Real GNU make, stock recipe and real native compile cache/receipt.
    // Only UVS compilation and the simulator are controlled fixture tools.
    const auto uvs=temp.filePath("bin/uvs"),simulator=temp.filePath("simulator-fixture");
    CHECK(executable(simulator,R"sh(#!/bin/sh
set -eu
log=;take=0
for a do
 if [ "$take" = 1 ];then log=$a;take=0;continue;fi
 if [ "$a" = -logfile ];then take=1;fi
done
[ -n "$log" ]
mkdir -p "$(dirname "$log")"
printf '%s\n' '[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0' '[SVUT_FIELDS_END_V1] COUNT=1' '[TB_TOP] SIMULATION PASS' >"$log"
cat "$log"
if [ "${HUD_REPLACE_AFTER_RUN:-0}" = 1 ];then
    # A ran and emitted a valid PASS. Publish different executable B after
    # the actual simulation, without any compiler proof for B.
    cp "$HUD_SIM_FIXTURE" uvsim.replacement
    printf '\n# U04 replacement B\n' >> uvsim.replacement
    chmod +x uvsim.replacement
    mv -f uvsim.replacement uvsim
fi
)sh"));
    qputenv("HUD_SIM_FIXTURE",QFile::encodeName(simulator));
    const auto realCopy=QStandardPaths::findExecutable("cp");
    CHECK(!realCopy.isEmpty());
    qputenv("HUD_REAL_CP",QFile::encodeName(realCopy));
    // The stock coverage compile target performs a final cp -a after
    // native compile has emitted its stamp. Replace the executable precisely
    // at this real recipe edge, before the GUI's separated-compile check.
    CHECK(executable(temp.filePath("bin/cp"),R"sh(#!/bin/sh
set -eu
"$HUD_REAL_CP" "$@"
if [ "${HUD_REPLACE_AT_COMPILE:-0}" = 1 ] && [ "$#" = 3 ] &&
   [ "$1" = -a ] && [ "$2" = cov/uvs.cdb ] && [ "$3" = cov/.comp_base.cdb ];then
    "$HUD_REAL_CP" "$HUD_SIM_FIXTURE" uvsim.replacement
    printf '\n# U04 replacement after compiler stamp\n' >> uvsim.replacement
    chmod +x uvsim.replacement
    mv -f uvsim.replacement uvsim
fi
)sh"));
    CHECK(executable(uvs,R"sh(#!/bin/sh
# backend fixture one
set -eu
cp "$HUD_SIM_FIXTURE" uvsim
printf '\n# compiled identity %s\n' "$(date +%s%N)" >> uvsim
chmod +x uvsim
mkdir -p cov/uvs.cdb
printf 'fixture\n' >cov/uvs.cdb/db
)sh"));
    qputenv("PATH",QFile::encodeName(QFileInfo(uvs).absolutePath())+":"+qgetenv("PATH"));
    Window window;window.resize(1440,900);window.show();window.openProject(project);
    CHECK(wait([&]{return !window.loading()&&window.project()==project;}));
    auto* hud=window.findChild<QWidget*>("trustHud");CHECK(hud&&hud->isVisible());
    const auto label=[&](const char* n){return hud->findChild<QLabel*>(n);};
    for(auto name:{"trustProject","trustParameter","trustSource","trustBackend","trustExecution",
                   "trustAudit","trustQualification","trustVersion","trustApplicability"})CHECK(label(name)&&label(name)->isVisible());
    const auto text=[&](const char* n){return label(n)->text();};
    const auto state=[&]{return hud->property("applicability").toString();};
    // A genuinely verified source/compile identity is independent of a
    // protected commercial "FULL" authority. The local fixture asks for
    // FULL, but must remain COMPLETE / LIMITED / UNCHECKED.
    const auto currentUnqualified=[&]{return state()=="CURRENT_UNQUALIFIED"&&
        text("trustExecution").contains("SUCCESS")&&text("trustAudit").contains("COMPLETE")&&
        text("trustQualification").contains("LIMITED")&&
        text("trustApplicability").contains("UNCHECKED")&&
        !text("trustApplicability").contains("原始正式 PASS");};
    const auto startRun=[&](bool regression=false){
        window.selectPage(Regression);
        auto page=window.findChild<QWidget*>("runPage");
        auto tc=page?page->findChild<QComboBox*>("testcase"):nullptr;
        auto seed=page?page->findChild<QLineEdit*>("seed"):nullptr;
        auto target=page?page->findChild<QComboBox*>("target"):nullptr;
        auto start=page?page->findChild<QPushButton*>("start"):nullptr;
        if(!tc||!seed||!target||!start)return false;
        if(!ux03_routes::runMode(page,regression?"regress":"all"))return false;
        tc->setCurrentText("tc_sanity");seed->setText("0031");
        if(regression) {
            auto* cases=page->findChild<QLineEdit*>("cases");
            auto* seeds=page->findChild<QLineEdit*>("seeds");
            auto* jobs=page->findChild<QLineEdit*>("jobs");
            auto* mode=page->findChild<QComboBox*>("mode");
            if(!cases||!seeds||!jobs||!mode)return false;
            cases->setText("tc_sanity");seeds->setText("0042");jobs->setText("1");mode->setCurrentText("normal");
            for(auto* box:page->findChildren<QCheckBox*>())
                if(box->text()=="波形"||box->text()=="覆盖率")box->setChecked(false);
        }
        return wait([&]{return start->isVisible()&&start->isEnabled();},3000)&&click(start)&&
               wait([&]{return !window.loading()&&start->isEnabled();},15000);
    };
    CHECK(startRun());
    window.selectPage(Ports);
    CHECK(wait(currentUnqualified,15000));
    // A newer legitimate native build B (same source/compile input, actual
    // newly published executable and complete manifest) is NOT the
    // executable that produced the immutable previous run's proof A.
    // Exercise the actual stock make compiler and the live HUD, not a hand-
    // written stamp or an isolated synthetic cache decision.
    {
        const auto first=readRunHistory(project).entries.first();
        CHECK(first.trustIdentity.value("verified",false));
        auto prior=trustRunRequest(project,"normal/0/0",first.summary.request,studioRunEnvironment());
        const auto& original=first.trustIdentity.at("build");
        prior.originalCompileKey=original.at("input_key").get<std::string>();
        prior.originalBinaryDigest=original.at("binary_identity").get<std::string>();
        const auto captured=svut::trust::capture(prior);
        CHECK(captured.build.value("verified",false));
        auto unbound=prior;unbound.originalCompileKey.clear();unbound.originalBinaryDigest.clear();
        CHECK(!svut::trust::capture(unbound).build.value("verified",true));
        const auto sim=project+"/sim";
        CHECK(QFile::remove(sim+"/.uvs-key"));
        QProcess rebuilt;rebuilt.setWorkingDirectory(sim);rebuilt.setProcessEnvironment(studioRunEnvironment());
        rebuilt.start("make",{"--no-print-directory","comp","MODE=normal","WAVE=0","COV=0","LOG_DIR=log/compile-proof-recheck"});
        CHECK(rebuilt.waitForFinished(15000)&&rebuilt.exitStatus()==QProcess::NormalExit&&rebuilt.exitCode()==0);
        const auto actual=svut::sim::cache_explanation(svut::sv::path_from_utf8(sim.toStdString()));
        CHECK(actual.at("decision")=="REBUILT" && actual.at("current").at("key").get<std::string>()==prior.originalCompileKey);
        const auto changed=svut::trust::capture(prior);
        CHECK(svut::trust::difference(captured.identity,changed.identity).empty()&&!changed.build.value("verified",true));
        auto newBinding=unbound;
        CHECK(svut::trust::bind_compile_receipt(newBinding,actual)&&newBinding.originalCompileKey==prior.originalCompileKey&&
              newBinding.originalBinaryDigest!=prior.originalBinaryDigest&&svut::trust::capture(newBinding).build.value("verified",false));
        CHECK(wait([&]{return state()=="STALE"&&text("trustApplicability").contains("编译产物");},15000));
        CHECK(startRun());window.selectPage(Ports);
        CHECK(wait(currentUnqualified,15000));
    }
    CHECK(hud->isVisible()&&text("trustSource").contains("磁盘")&&text("trustProject").contains("project")&&
          text("trustParameter").contains("default")&&text("trustBackend").contains("UVS")&&
          text("trustExecution").contains("SUCCESS")&&text("trustAudit").contains("COMPLETE")&&
          text("trustQualification").contains("LIMITED")&&currentUnqualified());
    const auto originalVersion=text("trustVersion");
    auto history=readRunHistory(project);CHECK(!history.entries.isEmpty());
    const auto original=history.entries.first();
    const auto historyRoot=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/runs/"+original.projectKey;
    const auto files=QDir(historyRoot).entryList({"*-"+original.summary.request.runId+".json"},QDir::Files);
    CHECK(files.size()==1);const auto originalFile=historyRoot+"/"+files.first();const auto saved=read(originalFile);CHECK(!saved.isEmpty());
    auto stored=QJsonDocument::fromJson(saved).object();
    const auto originalJudgment=stored.value("judgment").toObject();
    CHECK(stored.value("trustIdentity").isObject()&&originalJudgment.value("execution").toString()=="SUCCESS"&&
          originalJudgment.value("audit").toString()=="COMPLETE"&&originalJudgment.value("qualification").toString()=="LIMITED"&&
          originalJudgment.value("qualification_request").toString()=="FULL"&&
          !originalJudgment.value("qualification_basis").toString().isEmpty()&&
          originalJudgment.value("status").toString()=="UNCHECKED"&&originalJudgment.value("formal_pass").isBool()&&
          !originalJudgment.value("formal_pass").toBool()&&!originalJudgment.value("smoke_pass").toBool());
    const auto proof=stored["trustIdentity"].toObject();
    CHECK(proof["verified"].toBool()&&proof["build"].toObject()["verified"].toBool()&&
          !read(project+"/sim/.uvs-key").isEmpty()&&!read(project+"/sim/uvsim").isEmpty());
    // D10 fixed control labels are from the original U04-pinned IR, never
    // name guesses from the current or another project.
    const auto originalId=original.summary.request.runId;
    const auto bound=boundWaveHints(project,original.trustIdentity,originalId);
    const auto fixed=[&](const char* name,const char* role){
        return std::any_of(bound.begin(),bound.end(),[&](const auto& h){return h.fixed&&h.name==name&&h.role==role;});
    };
    CHECK(fixed("clk","时钟")&&fixed("rst_n","复位"));
    CHECK(boundWaveHints(other,original.trustIdentity,originalId).empty());
    CHECK(boundWaveHints(project,original.trustIdentity,"foreign").empty());
    const auto pinPath=project+"/svut.project.json";const auto pinBytes=read(pinPath);
    CHECK(replace(pinPath,pinBytes+" "));
    CHECK(boundWaveHints(project,original.trustIdentity,originalId).empty());
    CHECK(replace(pinPath,pinBytes));
    // Actual editing and cancellation, not a fabricated draft flag.
    window.selectPage(Instructions);
    auto* sample=window.findChild<QLineEdit*>("sampling");
    auto* cancelSample=window.findChild<QPushButton*>("conditionCancelSampling");
    CHECK(sample&&cancelSample&&sample->isVisible()&&sample->isEnabled());
    const auto samplingBefore=sample->text();
    QTest::mouseClick(sample,Qt::LeftButton);
    QTest::keyClick(sample,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(sample,samplingBefore=="in_valid"?"!in_valid":"in_valid");
    CHECK(wait([&]{return state()=="DRAFT"&&text("trustSource").contains("草稿")&&text("trustApplicability").contains("草稿未验证");}));
    CHECK(read(originalFile)==saved&&click(cancelSample));
    CHECK(wait(currentUnqualified)&&sample->text()==samplingBefore);
    window.selectPage(Ports);
    // Each source class is observed independently from the original real
    // run; changes are restored, rather than obtaining expected from HUD.
    auto checkChange=[&](const QString& file,QByteArray bytes,const QString& reason){
        const auto before=read(file);
        if(before.isEmpty()||before==bytes||!replace(file,bytes))return false;
        const bool stale=wait([&]{return state()=="STALE"&&text("trustApplicability").contains(reason);},10000);
        if(!stale)qCritical()<<"expected stale reason"<<reason<<state()<<text("trustApplicability");
        if(!replace(file,before))return false;
        return stale&&read(originalFile)==saved&&wait(currentUnqualified,10000);
    };
    auto h=read(header);h.replace("HUD_UNOPENED 1","HUD_UNOPENED 2");
    CHECK(h.size()==read(header).size()&&checkChange(header,h,"头文件"));
    auto r=read(rtl);r.replace("din + 1'b1","din - 1'b1");
    CHECK(r.size()==read(rtl).size()&&checkChange(rtl,r,"RTL"));
    const auto ir=project+"/svut.project.json";
    auto irDoc=QJsonDocument::fromJson(read(ir)).object();
    auto param=irDoc.value("parameter_sets").toArray();auto selected=param.first().toObject();
    auto values=selected.value("values").toObject();values["W"]="17";selected["values"]=values;param[0]=selected;
    auto edit=irDoc;edit["parameter_sets"]=param;
    CHECK(checkChange(ir,QJsonDocument(edit).toJson(),"参数"));
    edit=irDoc;edit["schema_minor"]=1;CHECK(checkChange(ir,QJsonDocument(edit).toJson(),"IR"));
    const auto dutIf=project+"/tb/env/dut_if.sv",rm=project+"/tb/env/dut_rm.sv",scene=project+"/tb/tests/tc_sanity.sv";
    CHECK(checkChange(dutIf,read(dutIf)+"\n// new template observation\n","模板"));
    CHECK(checkChange(rm,read(rm)+"\n// new RM observation\n","RM"));
    CHECK(checkChange(scene,read(scene)+"\n// new testcase scene observation\n","场景"));
    qputenv("DEFINES","HUD_TEST=2");
    CHECK(wait([&]{return state()=="STALE"&&text("trustApplicability").contains("宏");}));
    qputenv("DEFINES","HUD_TEST=1");CHECK(wait(currentUnqualified));
    // Unbound export must not invalidate this ordinary run.
    CHECK(write(project+"/unused/scenario.memh","01\n"));
    QTest::qWait(1800);CHECK(currentUnqualified()||state()=="CHECKING");
    // A replaced actual compiled binary (even with identical size/mtime)
    // must revoke this current result, not merely leave SOURCE=CURRENT.
    const auto binary=project+"/sim/uvsim";
    auto damaged=read(binary);damaged.replace("compiled identity","compiled identitY");
    CHECK(damaged.size()==read(binary).size()&&checkChange(binary,damaged,"编译产物"));
    // Same path/same size restored mtime tool replacement must be detected.
    auto nextTool=read(uvs);nextTool.replace("fixture one","fixture two");CHECK(replace(uvs,nextTool));
    CHECK(wait([&]{return state()=="STALE"&&text("trustApplicability").contains("工具");}));
    window.selectPage(History);
    auto list=window.findChild<QTreeWidget*>("runHistoryList");CHECK(list&&list->topLevelItemCount()>0);
    QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,list->visualItemRect(list->topLevelItem(0)).center());
    CHECK(wait([&]{return text("trustSource").contains("历史")&&state()=="HISTORICAL_STALE"&&text("trustApplicability").contains("工具");}));
    CHECK(read(originalFile)==saved&&text("trustAudit").contains("COMPLETE"));
    CHECK(startRun());
    window.selectPage(Instructions);
    CHECK(wait([&]{return currentUnqualified()&&text("trustVersion")!=originalVersion;},15000));
    CHECK(read(originalFile)==saved);
    // Qualified presentation must not confuse an execution result and audit
    // completeness with formal qualification, including under theme changes.
    qputenv("SVUT_QUALIFICATION","LIMITED");
    CHECK(startRun());
    window.selectPage(Ports);
    CHECK(wait(currentUnqualified));
    CHECK(text("trustApplicability").contains("非正式 PASS")&&read(originalFile)==saved);
    CHECK(!window.property("studioDark").toBool()&&visibleContrast(label("trustApplicability"),false));
    if(argc==4)CHECK(window.grab().save(app.arguments().at(3)+".light.png"));
    window.resize(780,560);QTest::qWait(75);
    CHECK(fitsNarrowHUD(hud)&&visibleContrast(label("trustApplicability"),false));
    window.resize(1440,900);QTest::qWait(75);
    CHECK(click(window.findChild<QPushButton*>("theme")));
    CHECK(wait([&]{return currentUnqualified()&&window.property("studioDark").toBool();})&&
          text("trustApplicability").contains("非正式 PASS"));
    CHECK(visibleContrast(label("trustApplicability"),true));
    if(argc==4)CHECK(window.grab().save(app.arguments().at(3)));
    window.resize(780,560);QTest::qWait(75);
    CHECK(fitsNarrowHUD(hud)&&visibleContrast(label("trustApplicability"),true));
    if(argc==4)CHECK(window.grab().save(app.arguments().at(3)+".dark-narrow.png"));
    window.resize(1440,900);QTest::qWait(75);
    qputenv("SVUT_QUALIFICATION","FULL");
    // Cold native-stock regression with a previously compiled binary. The
    // actual compiled A publishes COMPLETE raw checks (unqualified), then atomically
    // replaces itself with B. A GUI fallback must never synthesize a new
    // native stamp for B just because the regression exited successfully.
    qputenv("DEFINES","HUD_TEST=3");
    qputenv("HUD_REPLACE_AFTER_RUN","1");
    CHECK(startRun(true));
    qunsetenv("HUD_REPLACE_AFTER_RUN");
    CHECK(read(binary).contains("# U04 replacement B"));
    const auto cwd=std::filesystem::path((project+"/sim").toStdString());
    const auto key=svut::sim::fingerprint(cwd,{"uvs","-sv","-top","tb_top","-timescale","1ns/1ps",
        "-filelist","../rtl/rtl.f","-filelist","../tb/tb.f","-define","HUD_TEST=3","-logfile","log/comp.log"});
    const auto actualBinary=svut::sim::executable_id(cwd/"uvsim");
    CHECK(!key.empty()&&!actualBinary.empty()&&!svut::sim::stamp_matches(cwd,key,actualBinary));
    window.selectPage(Ports);
    CHECK(wait([&]{return state()=="UNVERIFIED"&&text("trustApplicability").contains("编译产物");},15000));
    const auto replaced=readRunHistory(project).entries.first();
    CHECK(replaced.summary.request.kind==RunKind::Regression&&replaced.summary.counts.passed==0&&
          replaced.summary.counts.unchecked==1&&replaced.summary.tasks.size()==1&&
          replaced.summary.tasks.first().state==TaskState::Unchecked&&replaced.summary.tasks.first().judgment&&
          replaced.summary.tasks.first().judgment->audit=="COMPLETE"&&
          replaced.summary.tasks.first().judgment->context.qualification=="LIMITED"&&
          !replaced.summary.tasks.first().judgment->formal_pass()&&!replaced.summary.tasks.first().judgment->smoke_pass()&&
          !replaced.trustIdentity.value("verified",true)&&
          !replaced.trustIdentity.at("build").value("verified",true)&&read(originalFile)==saved);
    // The adjacent explicit compiler-only route also must fail closed
    // when native compile's proof is invalidated in the stock recipe.
    qputenv("HUD_REPLACE_AT_COMPILE","1");
    window.selectPage(Regression);
    auto* runPage=window.findChild<QWidget*>("runPage");
    CHECK(runPage);
    auto* compileTarget=runPage->findChild<QComboBox*>("target");
    auto* compileMode=runPage->findChild<QComboBox*>("mode");
    auto* compileStart=runPage->findChild<QPushButton*>("start");
    auto* compileStatus=runPage->findChild<QLabel*>("runStatus");
    CHECK(compileTarget&&compileMode&&compileStart&&compileStatus);
    CHECK(ux03_routes::runMode(runPage,"comp"));compileMode->setCurrentText("coverage");
    CHECK(wait([&]{return compileStart->isVisible()&&compileStart->isEnabled();})&&click(compileStart));
    CHECK(wait([&]{return !window.loading()&&compileStart->isEnabled();},15000));
    qunsetenv("HUD_REPLACE_AT_COMPILE");
    CHECK(read(binary).contains("# U04 replacement after compiler stamp"));
    CHECK(compileStatus->text().contains("编译核验失败"));
    const auto covKey=svut::sim::fingerprint(cwd,{"uvs","-sv","-top","tb_top","-timescale","1ns/1ps",
        "-filelist","../rtl/rtl.f","-filelist","../tb/tb.f","-define","HUD_TEST=3","-logfile","log/comp.log",
        "-cov","stmt,cond,tgl,fsm,assert,group","-covdir","cov/uvs.cdb"});
    CHECK(!covKey.empty()&&!svut::sim::stamp_matches(cwd,covKey,svut::sim::executable_id(cwd/"uvsim")));
    window.openProject(other);CHECK(wait([&]{return !window.loading()&&window.project()==other;}));
    CHECK(wait([&]{return state()!="CURRENT"&&state()!="CURRENT_UNQUALIFIED"&&text("trustProject").contains("other");}));
    CHECK(!text("trustAudit").contains("COMPLETE"));
    // A real old-format project remains runnable and the old original E01
    // verdict is retained, but unchanged absence of canonical IR is
    // UNVERIFIED rather than either CURRENT or a fictitious stale change.
    window.openProject(legacy);CHECK(wait([&]{return !window.loading()&&window.project()==legacy;}));
    CHECK(startRun());
    window.selectPage(Ports);
    CHECK(wait([&]{return state()=="UNVERIFIED"&&text("trustAudit").contains("COMPLETE")&&
                           text("trustApplicability").contains("IR 未采集");},15000));
    qInfo()<<"U04 real Window/start/history/noncurrent input checks, 9 categories, immutable archive, new run and project isolation";
    return 0;
}
