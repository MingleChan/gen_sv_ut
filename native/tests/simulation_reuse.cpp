#include "ux03_visible_paths.hpp"
// Drive the real panel, generated Makefile and native CLI. Only UVS is mocked.
#include "gui/simulation.hpp"
#include "gui/run_history.hpp"
#include "gui/diagnostics.hpp"
#include "core/project.hpp"
#include "core/workbench.hpp"
#include <QtWidgets>
#include <QTest>
#include <filesystem>

namespace {
void require(bool ok,const QString& message) {
    if (!ok) throw std::runtime_error(message.toStdString());
}

QByteArray read(const QString& path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly),path);
    return file.readAll();
}

void write(const QString& path,const QByteArray& data,bool executable=false) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(data)==data.size(),path);
    if (executable) require(file.setPermissions(QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner),path);
}

void replace(const QString& path,QByteArray from,QByteArray to) {
    const auto data=read(path);
    require(from.size()==to.size() && data.contains(from),path);
    const auto modified=std::filesystem::last_write_time(path.toStdString());
    write(path,QByteArray(data).replace(from,to));
    std::filesystem::last_write_time(path.toStdString(),modified);
}

void exercise(QDialog* panel, const QString& project,const QString& rtl) {
    const auto sim=project+"/sim/";
    auto start=panel->findChild<QPushButton*>("start"), stop=panel->findChild<QPushButton*>("cancel");
    auto state=panel->findChild<QLabel*>("runStatus");
    auto output=panel->findChild<QPlainTextEdit*>("console");
    auto target=panel->findChild<QComboBox*>("target"), mode=panel->findChild<QComboBox*>("mode");
    require(target&&mode,"legacy run controls");
    panel->findChild<QComboBox*>("testcase")->setCurrentText("tc_sanity");
    auto lines=[&](const QString& file) {return read(sim+file).count('\n');};
    auto wait=[&]{require(QTest::qWaitFor([&]{return start->isEnabled();},8000),"panel timeout");};
    int builds=0,runs=0;
    auto run=[&](QString action,bool compile,bool success=true) {
        require(ux03_routes::runMode(panel,action),"actual legacy run target");
        start->click();
        wait();
        builds+=compile;
        runs+=success && action!="comp";
        const auto console=output->toPlainText();
        qInfo().noquote()<<mode->currentText()<<action<<"builds"<<lines("builds")<<"runs"<<lines("runs")<<state->text();
        require(state->text().contains(success?"完成":"失败") &&
                lines("builds")==builds && lines("runs")==runs,console);
        if (success && action!="comp")
            require(console.contains(QString("executed=%1.").arg(builds)),console);
    };
    // Unknown binary on first open, then verified reuse across changes to runtime parameters.
    write(sim+"uvsim","#!/bin/sh\necho stale >> runs\n",true);
    run("sim",true);
    panel->findChild<QLineEdit*>("seed")->setText("47");
    run("sim",false);
    require(output->toPlainText().contains("SEED=47") && output->toPlainText().contains("[SVUT_CACHE_V1]"),"runtime options and actual native verdict");
    run("all",false);
    replace(rtl,"din +","din -");
    run("sim",true);
    run("comp",false); // unchanged inputs: comp reuses verified uvsim
    run("sim",false);
    replace(sim+"uvsim","executed=2.","executed=0.");
    run("sim",true);
    const auto env=project+"/tb/env/";
    write(env+"dut_txn.sv",read(env+"dut_txn.sv")+"\n"+char(96)+"include \"extra.svh\"\n");
    write(env+"extra.svh","// one\n");
    run("sim",true);
    replace(env+"extra.svh","one","two");
    run("sim",true);
    write(project+"/rtl/rtl.f",read(project+"/rtl/rtl.f")+"\n// revised list\n");
    run("sim",true);
    run("sim",false);
    const auto recipe=read(sim+"Makefile");
    write(sim+"Makefile",recipe+"\n# user build\n");
    run("sim",true);
    require(output->toPlainText().contains("$ make all "),"custom recipe reused");
    write(sim+"Makefile",recipe);
    run("sim",true);

    // Stop during the preflight. A delayed result must not launch another process.
    start->click();
    require(stop->isEnabled() && !start->isEnabled(),"not checking");
    stop->click();
    wait();
    require(state->text().contains("已停止"),"preflight cancel");
    run("sim",false); // inputs unchanged: comp verifies and reuses uvsim

    for (auto selected:{"normal"}) {
        mode->setCurrentText(selected);
        run("sim",false);
        run("sim",false);
        replace(rtl,"din -","din +");
        run("sim",true);
        replace(rtl,"din +","din -");
        write(sim+"action","fail");
        run("sim",true,false);
        write(sim+"action","noop");
        run("sim",true,false);
        write(sim+"action","ok");
        run("sim",true);
        // Even a zero exit must not allow simulation if inputs changed mid-build.
        write(sim+"action","change");
        write(rtl,read(rtl)+"\n");
        run("sim",true,false);
        write(sim+"action","ok");
        run("sim",true);

        write(sim+"action","slow");
        write(rtl,read(rtl)+"\n");
        start->click();
        require(QTest::qWaitFor([&]{return output->toPlainText().contains("slow-compile");},6000),"not compiling");
        stop->click();
        wait();
        ++builds;
        require(state->text().contains("已停止") && lines("runs")==runs,"ran after cancellation");
        write(sim+"action","ok");
        run("sim",true);
        run("sim",false);
    }
    mode->setCurrentText("debug");
    run("sim",true);
    run("all",false); // debug mode reuses uvsim when sources/options/db are unchanged
    mode->setCurrentText("coverage");
    run("sim",true);
    run("all",false); // coverage mode reuses uvsim when sources/options/cdb are unchanged
    mode->setCurrentText("normal");
    run("sim",true);
    run("sim",false);
}
void exerciseStrictPage(const QString& project) {
    const auto sim=project+"/sim/";
    const auto diskDoc=QJsonDocument::fromJson(QByteArray::fromStdString(
        svut::edit_project(project.toStdString(),{}).document)).object();
    auto snapshot=[diskDoc]{ return svut::desktop::RunSnapshot{diskDoc,false,false}; };
    auto record=std::make_shared<svut::desktop::RunRecord>();
    QWidget host;
    auto* layout=new QVBoxLayout(&host);
    auto* page=svut::desktop::createRunPage(&host,project,record,snapshot,{},{});
    require(page!=nullptr,"strict run page");
    layout->addWidget(page);
    host.resize(1200,720);
    host.show();
    auto* start=page->findChild<QPushButton*>("start");
    auto* target=page->findChild<QComboBox*>("target");
    auto* mode=page->findChild<QComboBox*>("mode");
    auto* tc=page->findChild<QComboBox*>("testcase");
    auto* cases=page->findChild<QLineEdit*>("cases");
    auto* seeds=page->findChild<QLineEdit*>("seeds");
    auto* jobs=page->findChild<QLineEdit*>("jobs");
    auto* output=page->findChild<QPlainTextEdit*>("console");
    require(start && target && mode && tc && cases && seeds && jobs && output,"strict controls");
    tc->setCurrentText("tc_sanity");
    cases->setText("tc_sanity");
    seeds->setText("101");
    jobs->setText("1");
    auto lines=[&](const QString& file){ return read(sim+file).count('\n'); };
    auto wait=[&]{ require(QTest::qWaitFor([&]{ return start->isEnabled(); },10000),"strict timeout"); };
    const auto runStrict=[&](const QString& t,const QString& m,int expectedBuilds,const QString& label){
        require(ux03_routes::runMode(page,t),"actual mounted run mode");
        mode->setCurrentText(m);
        start->click();
        wait();
        const int actual=lines("builds");
        qInfo().noquote()<<"strict"<<label<<t<<m<<"builds"<<actual<<"expected"<<expectedBuilds;
        require(actual==expectedBuilds,QString("%1: builds=%2 expected=%3\n%4")
            .arg(label).arg(actual).arg(expectedBuilds).arg(output->toPlainText()));
    };
    auto actualHit=[&]{
        require(output->toPlainText().contains("[SVUT_CACHE_V1]")&&output->toPlainText().contains("\"decision\":\"HIT\""),"actual native HIT required");
        auto* label=page->findChild<QLabel*>("cacheReceiptSummary");
        auto* copy=page->findChild<QPushButton*>("cacheReceiptCopy");
        require(label&&copy&&label->text().contains("HIT")&&copy->isEnabled(),"actual receipt must appear in Run UI");
        copy->click();auto j=QJsonDocument::fromJson(QApplication::clipboard()->text().toUtf8()).object();
        require(j.value("schema")=="svut.cache.decision.v1"&&j.value("decision")=="HIT"&&
            j.value("inspection_only")==false&&j.value("differences").toArray().isEmpty(),"actual immutable full cache diff receipt");
    };
    int builds=lines("builds");
    // 1. Fresh Makefile.tpl: consecutive normal/debug/coverage single simulations & regressions must NEVER recompile.
    runStrict("all","normal",builds,"normal-1");
    actualHit();
    runStrict("all","normal",builds,"normal-2");
    actualHit();
    // Even after a simulation failure, next normal simulation must not recompile.
    write(sim+"sim_fail","1");
    runStrict("all","normal",builds,"normal-after-fail-1");
    QFile::remove(sim+"sim_fail");
    runStrict("all","normal",builds,"normal-after-fail-2");
    // Consecutive debug single simulations: 1 compile to switch to debug, 0 on 2nd run (skips comp).
    ++builds;
    runStrict("all","debug",builds,"debug-1");
    runStrict("all","debug",builds,"debug-2");
    actualHit();
    {
        const auto hist=svut::desktop::readRunHistory(project,4);
        require(hist.entries.size()>=2,"expected history records for debug-1 and debug-2");
        for (int i=0;i<2;++i) {
            const auto& entry=hist.entries.at(i);
            require(!entry.summary.tasks.isEmpty(),"debug history entry must have a task");
            const auto ev=svut::desktop::verifyHistoryEvidence(project,entry,entry.summary.tasks.first().pair,true);
            require(!ev.wavePath.isEmpty() && ev.waveProblem.isEmpty(),
                    QString("debug run %1 wave proof missing: %2").arg(i).arg(ev.waveProblem));
        }
    }
    // Consecutive coverage single simulations: 1 compile to switch to coverage, 0 on 2nd run (skips comp).
    ++builds;
    runStrict("all","coverage",builds,"cov-1");
    runStrict("all","coverage",builds,"cov-2");
    actualHit();
    // Consecutive regressions (default COV=1, WAVE=0): reuses coverage build (0 compile!) and passes SKIP_COMP=1!
    runStrict("regress","normal",builds,"regress-1");
    actualHit();
    runStrict("regress","normal",builds,"regress-2");
    actualHit();

    // 2. Simulate GUI restart (brand new RunRecord & createRunPage with empty in-memory proof): 0 recompiles!
    {
        auto freshRecord=std::make_shared<svut::desktop::RunRecord>();
        QWidget freshHost;
        auto* freshLayout=new QVBoxLayout(&freshHost);
        auto* freshPage=svut::desktop::createRunPage(&freshHost,project,freshRecord,snapshot,{},{});
        require(freshPage!=nullptr,"fresh strict run page");
        freshLayout->addWidget(freshPage);
        freshHost.resize(1200,720);
        freshHost.show();
        auto* fStart=freshPage->findChild<QPushButton*>("start");
        auto* fTarget=freshPage->findChild<QComboBox*>("target");
        auto* fMode=freshPage->findChild<QComboBox*>("mode");
        auto* fTc=freshPage->findChild<QComboBox*>("testcase");
        auto* fCases=freshPage->findChild<QLineEdit*>("cases");
        auto* fSeeds=freshPage->findChild<QLineEdit*>("seeds");
        auto* fJobs=freshPage->findChild<QLineEdit*>("jobs");
        auto* fOut=freshPage->findChild<QPlainTextEdit*>("console");
        require(fStart&&fTarget&&fMode&&fTc&&fCases&&fSeeds&&fJobs&&fOut,"fresh restart run controls");
        fTc->setCurrentText("tc_sanity");
        fCases->setText("tc_sanity");
        fSeeds->setText("101");
        fJobs->setText("1");
        require(ux03_routes::runMode(freshPage,"all"),"fresh restart actual single mode");
        fMode->setCurrentText("coverage");
        fStart->click();
        require(QTest::qWaitFor([&]{ return fStart->isEnabled(); },10000),"fresh restart sim timeout");
        require(lines("builds")==builds && fOut->toPlainText().contains("\"decision\":\"HIT\""),
                "GUI restart single sim must reuse .uvs-key with 0 recompiles");
        require(ux03_routes::runMode(freshPage,"regress"),"fresh restart actual batch mode");
        fStart->click();
        require(QTest::qWaitFor([&]{ return fStart->isEnabled(); },10000),"fresh restart regress timeout");
        require(lines("builds")==builds && fOut->toPlainText().contains("\"decision\":\"HIT\""),
                "GUI restart regress must reuse .uvs-key with 0 recompiles");
    }

    // 3. Real-world user-edited Makefile (UNICORE_GIT_ROOT, DPI_SRCS, DEFINES) + complex rtl.f (-v, -y, +libext+, -sverilog, multi-token).
    const auto origMf=read(sim+"Makefile");
    const auto origRtlf=read(project+"/rtl/rtl.f");
    const auto extraDir=project+"/rtl/extra_rtl";
    const auto libDir=project+"/rtl/lib_cells";
    require(QDir().mkpath(extraDir) && QDir().mkpath(libDir),"mkdir extra rtl/lib dirs");
    write(extraDir+"/pkg_extra.sv","package pkg_extra; endpackage\n");
    write(extraDir+"/sub_cell.v","module sub_cell; endmodule\n");
    write(libDir+"/cell_a.v","module cell_a; endmodule\n");
    write(project+"/tb/dpi_ref.c","int dpi_ref(void) { return 0; }\n");
    auto editedMf=origMf;
    editedMf.replace("export UNICORE_GIT_ROOT :=","export UNICORE_GIT_ROOT := "+extraDir.toUtf8());
    editedMf.replace("DPI_SRCS       :=","DPI_SRCS       := ../tb/dpi_ref.c");
    editedMf.replace("DEFINES        ?=","DEFINES        ?= USER_MACRO=1");
    write(sim+"Makefile",editedMf);
    write(project+"/rtl/rtl.f",origRtlf+
          "\n-sverilog +libext+.v+.sv\n"
          "-v $UNICORE_GIT_ROOT/sub_cell.v -y ../rtl/lib_cells\n"
          "$UNICORE_GIT_ROOT/pkg_extra.sv\n");
    ++builds;
    runStrict("all","normal",builds,"custom-rtl-normal-1");
    runStrict("all","normal",builds,"custom-rtl-normal-2");
    actualHit();
    ++builds; // switch from COV=0 to REGRESS_COV=1
    runStrict("regress","normal",builds,"custom-rtl-regress-1");
    runStrict("regress","normal",builds,"custom-rtl-regress-2");
    actualHit();
    // Modifying DPI C source or -y library file MUST trigger 1 recompile, then 0 on next run.
    write(project+"/tb/dpi_ref.c","int dpi_ref(void) { return 1; }\n");
    ++builds;
    runStrict("all","normal",builds,"dpi-changed-1");
    runStrict("all","normal",builds,"dpi-changed-2");
    write(libDir+"/cell_a.v","module cell_a; wire w; endmodule\n");
    ++builds;
    runStrict("all","normal",builds,"lib-changed-1");
    runStrict("all","normal",builds,"lib-changed-2");
    write(project+"/rtl/rtl.f",origRtlf);

    // 4. Legacy pre-380fbd8 Makefile (has fast00 branch that deletes .uvs-key and invokes $(UVS) directly, NO SKIP_COMP):
    //    Direct legacy compiler cannot prove E02's native build manifest. Preserve
    //    the full top-level path and rebuild instead of issuing a synthetic hit.
    auto legacyMf=origMf;
    // Remove SKIP_COMP guards and restore pre-380fbd8 comp rule (fast00 vs else rm -f .uvs-key; $(UVS) $(COMP_OPTS)).
    const auto allIdx=legacyMf.indexOf("ifeq ($(SKIP_COMP), 1)");
    const auto compIdx=legacyMf.indexOf("\ncomp:");
    require(allIdx>=0 && compIdx>allIdx,"locate SKIP_COMP all block");
    legacyMf.replace(allIdx,compIdx-allIdx,"all: comp\n\t@$(MAKE) --no-print-directory sim\n");
    legacyMf.replace("ifneq ($(SKIP_COMP), 1)\n","");
    const auto incIdx=legacyMf.indexOf("INC_DIRS=\"$(INC_DIRS)\"\nendif\n");
    if (incIdx>=0) legacyMf.replace(incIdx,QByteArray("INC_DIRS=\"$(INC_DIRS)\"\nendif\n").size(),"INC_DIRS=\"$(INC_DIRS)\"\n");
    const auto compStart=legacyMf.indexOf("\ncomp:\n");
    const auto runAlias=legacyMf.indexOf("\n# run ");
    require(compStart>=0 && runAlias>compStart,"locate comp body");
    const QByteArray oldComp=
        "\ncomp:\n"
        "\t@mkdir -p $(LOG_DIR)\n"
        "ifeq ($(COV), 1)\n"
        "\t@mkdir -p $(COV_DIR)\n"
        "\t@rm -rf $(COV_DIR)/uvs.cdb $(COV_DIR)/.comp_base.cdb\n"
        "endif\n"
        "ifeq ($(MODE)$(WAVE)$(COV)$(strip $(DPI_SRCS)),fast00)\n"
        "\t\"$(SVUT)\" uvs compile $(UVS) $(COMP_OPTS)\n"
        "else\n"
        "\t@rm -f .uvs-key\n"
        "\t$(UVS) $(COMP_OPTS)\n"
        "endif\n"
        "ifeq ($(COV), 1)\n"
        "\t@cp -a $(COV_DIR)/uvs.cdb $(COV_DIR)/.comp_base.cdb\n"
        "endif\n";
    legacyMf.replace(compStart,runAlias-compStart,oldComp);
    require(!legacyMf.contains("SKIP_COMP") && legacyMf.contains("fast00"),"legacy Makefile constructed");
    // An arbitrary legacy top-level regression hook cannot be bypassed by
    // a GUI cache shortcut. It must execute even when the inputs repeat.
    legacyMf.replace("regress:\n","regress:\n\t@echo top-level >> legacy-hooks\n");
    write(sim+"Makefile",legacyMf);
    QFile::remove(sim+".uvs-key");
    ++builds;
    runStrict("all","normal",builds,"legacy-normal-1");
    ++builds;
    runStrict("all","normal",builds,"legacy-normal-2");
    ++builds;
    runStrict("all","debug",builds,"legacy-debug-1");
    ++builds;
    runStrict("all","debug",builds,"legacy-debug-2");
    ++builds;
    runStrict("regress","normal",builds,"legacy-regress-1");
    ++builds;
    runStrict("regress","normal",builds,"legacy-regress-2");
    require(!output->toPlainText().contains("\"decision\":\"HIT\""),"legacy raw compiler must not fabricate native hit");
    require(lines("legacy-hooks")==2,"E02 legacy custom top-level hook must run on BOTH cold and warm regression");
    // Restore original Makefile.
    write(sim+"Makefile",origMf);
}
} // namespace

int main(int argc,char** argv) try {
    QTemporaryDir tmp;
    require(argc==2 && tmp.isValid(),"test setup");
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("appdata")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    QApplication app(argc,argv);
    const auto rtl=tmp.filePath("increment.sv"), project=tmp.filePath("ut");
    require(QFile::copy(app.arguments()[1],rtl),"copy rtl");
    const auto sample=tmp.filePath("digest");
    for (int size:{0,63,64,65,65535,65536,65537,131073}) {
        QByteArray data(size,'X');
        if (size) data.back()='Z';
        write(sample,data);
        require(svut::sha256_file(sample.toStdString())==
                QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex().toStdString(),"streaming digest");
    }
    QProcess generator;
    generator.start(app.applicationDirPath()+"/svut",{"-f",rtl,"-o",project});
    require(generator.waitForFinished(10000) && generator.exitCode()==0,"generation failed");
    write(tmp.filePath("uvs"),R"sh(#!/bin/sh
set -eu
echo build >> builds
n=$(wc -l <builds)
case "$(cat action)" in
    fail) exit 2 ;;
    noop) exit 0 ;;
    slow) echo slow-compile; sleep 30 ;;
    change) echo '// changed during build' >> "$DUT" ;;
esac
mkdir -p design.ddb cov/uvs.cdb
echo "ddb-build-$n" > design.ddb/data.bin
cat > uvsim <<SIM
#!/bin/sh
log=""
wave=""
while [ \$# -gt 0 ]; do
    case "\$1" in
        -logfile) shift; log="\$1" ;;
        +usdbfile=*) wave="\${1#+usdbfile=}" ;;
    esac
    shift
done
echo executed=$n.
echo run >> runs
if [ -n "\$wave" ]; then
    mkdir -p "\$(dirname "\$wave")"
    echo "usdb-wave-build-$n" > "\$wave"
fi
if [ -f sim_fail ]; then
    [ -n "\$log" ] && echo '[TB_TOP] SIMULATION FAIL' > "\$log"
    exit 1
fi
[ -n "\$log" ] && printf '%s\n' '[SVUT_FIELD_V1] CH=default FIELD=y REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0' '[SVUT_FIELDS_END_V1] COUNT=1' '[TB_TOP] SIMULATION PASS  | DUT: increment | TIME: 100' > "\$log"
printf '%s\n' '[SVUT_FIELD_V1] CH=default FIELD=y REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0' '[SVUT_FIELDS_END_V1] COUNT=1' '[TB_TOP] SIMULATION PASS  | DUT: increment | TIME: 100'
SIM
chmod +x uvsim
)sh",true);
    write(project+"/sim/action","ok");
    write(project+"/sim/runs","");
    write(project+"/sim/builds","");
    qputenv("PATH",tmp.path().toUtf8()+":"+qgetenv("PATH"));
    qputenv("DUT",rtl.toUtf8());
    for (auto key:{"MAKEFLAGS","MFLAGS","GNUMAKEFLAGS","MAKEFILES","WAVE","COV","DEFINES"}) qunsetenv(key);
    bool ok=false;
    QTimer::singleShot(0,&app,[&]{
        auto panel=qobject_cast<QDialog*>(app.activeModalWidget());
        if (!panel) return;
        try { exercise(panel,project,rtl); ok=true; }
        catch (const std::exception& e) { qWarning().noquote()<<e.what(); }
        panel->done(0);
    });
    svut::desktop::simulate(nullptr,project,{},false);
    if (ok) {
        ok=false;
        try { exerciseStrictPage(project); ok=true; }
        catch (const std::exception& e) { qWarning().noquote()<<e.what(); }
    }
    return ok?0:1;
} catch (const std::exception& e) {
    qWarning()<<e.what();
    return 1;
}
