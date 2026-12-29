#include "ux03_visible_paths.hpp"
#include "gui/diagnostics.hpp"
#include <QTest>

using namespace svut::desktop;

namespace {
#define CHECK(test) do { if (!(test)) { qCritical()<<__LINE__<<#test; return false; } } while(false)

QString read(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(file.readAll());
}

bool exercise(QDialog* panel,const QString& root,RunRecord& record) {
    const auto start=panel->findChild<QPushButton*>("start");
    const auto cancel=panel->findChild<QPushButton*>("cancel");
    const auto debug=panel->findChild<QPushButton*>("debugSelected");
    const auto retry=panel->findChild<QPushButton*>("retryFailed");
    const auto results=panel->findChild<QTreeWidget*>("results");
    const auto ack=panel->findChild<QCheckBox*>("ackDisk");
    const auto count=panel->findChild<QLineEdit*>("count");
    const auto status=panel->findChild<QLabel*>("runStatus");
    const auto wait=[&]{return QTest::qWaitFor([&]{return start->isEnabled();},5000);};
    auto runs=[&]{return read(root+"/runs").split('\n',Qt::SkipEmptyParts);};
    CHECK(!debug->isVisible() && !retry->isVisible());
    ack->click();
    CHECK(ux03_routes::runMode(panel,"regress"));
    count->setText("321");
    start->click();
    CHECK(wait() && retry->isEnabled() && !debug->isEnabled());
    CHECK(results->topLevelItemCount()==7);
    results->setCurrentItem(results->topLevelItem(1)); // Removed case
    debug->click();
    CHECK(status->text().contains("失效") && runs().empty());
    results->setCurrentItem(results->topLevelItem(0)); // PASS is valid for single debug
    ack->click();
    CHECK(!retry->isEnabled() && !debug->isEnabled());
    ack->click();
    count->setText("999");
    CHECK(debug->isEnabled());
    debug->click();
    CHECK(!retry->isEnabled() && !debug->isEnabled() && !start->isEnabled());
    CHECK(wait() && runs()==QStringList{"debug tc_b 11 321"});
    CHECK(results->topLevelItemCount()==7 && record.regression.completed==7);
    retry->click();
    CHECK(wait());
    const QStringList expected{"debug tc_b 11 321","debug tc_a 11 321","debug tc_b 22 321",
                               "debug tc_a 33 321","debug tc_b 44 321"};
    CHECK(runs()==expected);
    CHECK(status->text().contains("异常 2") && status->text().contains("跳过 1"));
    CHECK(read(root+"/log/sim_tc_a_11.log")=="original\n");
    CHECK(read(root+"/wave/wave_tc_a_11.usdb")=="original\n");
    const auto path=record.regression.debugDirs.value({"tc_a","11"});
    CHECK(path.startsWith("replay-"));
    CHECK(read(root+"/log/"+path+"/sim_tc_a_11.log")=="debug\n");
    results->setCurrentItem(results->topLevelItem(2));
    CHECK(panel->findChild<QPlainTextEdit*>("evidence")->toPlainText()=="original\n");
    auto compare=panel->findChild<QPushButton*>("replayLog");
    CHECK(compare->isVisible() && compare->isEnabled());
    compare->click();
    CHECK(panel->findChild<QPlainTextEdit*>("evidence")->toPlainText()=="debug\n");
    compare->click();
    CHECK(panel->findChild<QPlainTextEdit*>("evidence")->toPlainText()=="original\n");
    panel->findChild<QPushButton*>("waveform")->click();
    CHECK(wait() && read(root+"/opened")=="wave/"+path+"\n");
    CHECK(retry->isEnabled());
    QFile block(root+"/block");
    CHECK(block.open(QIODevice::WriteOnly));
    block.close();
    retry->click();
    CHECK(QTest::qWaitFor([&]{return cancel->isEnabled() && runs().size()==6;},3000));
    cancel->click();
    CHECK(wait() && status->text().contains("停止"));
    QTest::qWait(100);
    CHECK(runs().size()==6 && runs().last()==expected.at(1));
    CHECK(results->topLevelItemCount()==7 && retry->isEnabled());
    CHECK(record.regression.debugDirs.value({"tc_a","11"})!=path);
    CHECK(read(root+"/log/"+path+"/sim_tc_a_11.log")=="debug\n");
    return true;
}

// Drive the bundled Makefile and native regression parser together. Only
// the EDA commands are simulated. The two failing pairs form a diagonal.
bool diagonal(QDialog* panel,const QString& sim,RunRecord& record) {
    const auto start=panel->findChild<QPushButton*>("start");
    const auto wait=[&]{return QTest::qWaitFor([&]{return start->isEnabled();},8000);};
    CHECK(ux03_routes::runMode(panel,"regress"));
    panel->findChild<QLineEdit*>("cases")->setText("tc_a tc_b");
    panel->findChild<QLineEdit*>("seeds")->setText("11 22");
    panel->findChild<QLineEdit*>("count")->setText("67");
    start->click();
    CHECK(wait());
    const auto summary=read(sim+"/log/regress_summary.log");
    // The real bundled native runner consumes the controlled raw logs.
    // Both normal comparisons execute successfully but have no protected
    // site authority. These are UNCHECKED, not two formal PASS claims.
    const QList<RunPair> order{{"tc_a","11"},{"tc_a","22"},{"tc_b","11"},{"tc_b","22"}};
    const QList<RunPair> diagonalFailures{{"tc_a","11"},{"tc_b","22"}};
    CHECK(summary.contains("判定策略: strict")&&
          summary.contains("Total=4, PASS=0, SMOKE_PASS=0, UNCHECKED=2, FAIL=2, ERROR=0, TIMEOUT=0"));
    CHECK(record.regression.passed==0&&record.regression.smokePassed==0&&
          record.regression.unchecked==2&&record.regression.failed==2&&record.regression.retries==order);
    QHash<RunPair,QString> originalLogs;
    auto results=panel->findChild<QTreeWidget*>("results");
    CHECK(results->topLevelItemCount()==4);
    QList<RunPair> visibleFailures;
    for(int i=0;i<order.size();++i){
        const auto pair=order[i];const auto tag=pair.first+"_"+pair.second;
        auto* row=results->topLevelItem(i);
        const auto verdict=diagonalFailures.contains(pair)?QString("FAIL"):QString("UNCHECKED");
        CHECK(row->text(0)==pair.first&&row->text(1)==pair.second&&row->text(2)==verdict);
        if(row->text(2)=="FAIL")visibleFailures<<pair;
        CHECK(summary.contains(QRegularExpression("(?m)^\\s*"+pair.first+"\\s+SEED="+pair.second+"\\s*:\\s*"+verdict+"$")));
        const auto raw=sim+"/log/sim_"+tag+".log";
        originalLogs[pair]=read(raw);
        CHECK(!originalLogs[pair].isEmpty());
        auto observed=svut::audit::read_file(raw.toStdString());
        CHECK(observed.verdict==(diagonalFailures.contains(pair)?"FAIL":"COMPLETE"));
    }
    CHECK(visibleFailures==diagonalFailures);
    // Explicit legacy “all unpassed” includes UNCHECKED; the protected
    // formal history group route remains independently restricted.
    panel->findChild<QPushButton*>("retryFailed")->click();
    CHECK(wait() && !record.failed); // debug command transport succeeded, not signoff.
    CHECK(read(sim+"/debug")=="tc_a 11 67\ntc_a 22 67\ntc_b 11 67\ntc_b 22 67\n");
    CHECK(read(sim+"/log/regress_summary.log")==summary);
    CHECK(record.regression.passed==0&&record.regression.unchecked==2&&record.regression.failed==2);
    for (const auto& pair:order) {
        const auto tag=pair.first+"_"+pair.second;
        const auto dir=record.regression.debugDirs.value(pair);
        CHECK(read(sim+"/log/sim_"+tag+".log")==originalLogs[pair]);
        const auto raw=sim+"/log/"+dir+"/sim_"+tag+".log";
        CHECK(dir.startsWith("replay-")&&read(raw).contains("PASS"));
        const auto observed=svut::audit::read_file(raw.toStdString());
        svut::judge::Context local;local.qualification="LIMITED";
        const auto result=svut::judge::evaluate(observed,local);
        CHECK(result.audit=="COMPLETE"&&result.status()=="UNCHECKED"&&!result.formal_pass());
        CHECK(read(sim+"/wave/"+dir+"/wave_"+tag+".usdb")=="wave\n");
    }
    CHECK(results->topLevelItemCount()==4 && results->topLevelItem(0)->text(2)=="FAIL");
    results->setCurrentItem(results->topLevelItem(0));
    const auto shots=qEnvironmentVariable("SVUT_G3_SHOTS");
    if (!shots.isEmpty()) {
        QTest::qWait(60);
        CHECK(panel->grab().save(shots+"/replay.png"));
    }
    // The last batch item was tc_b/22. Debugging the selected FAIL must
    // pick tc_a/11 from the original results, even after editing the count.
    const auto previous=record.regression.debugDirs.value({"tc_a","11"});
    panel->findChild<QLineEdit*>("count")->setText("999");
    panel->findChild<QPushButton*>("debugSelected")->click();
    CHECK(wait() && !record.failed);
    CHECK(read(sim+"/debug")=="tc_a 11 67\ntc_a 22 67\ntc_b 11 67\ntc_b 22 67\ntc_a 11 67\n");
    CHECK(record.regression.passed==0&&record.regression.failed==2&&record.regression.unchecked==2);
    CHECK(record.regression.debugDirs.value({"tc_a","11"})!=previous);
    CHECK(read(sim+"/log/"+previous+"/sim_tc_a_11.log").contains("PASS"));
    CHECK(read(sim+"/log/sim_tc_a_11.log").contains("FAIL"));
    CHECK(read(sim+"/log/regress_summary.log")==summary);
    return true;
}

bool diagnosis(const QString& root) {
    CHECK(QDir(root).mkpath("sim/log") && QDir(root).mkpath("tb"));
    QFile source(root+"/tb/check.sv"),log(root+"/sim/log/sim_tc_a_103.log");
    CHECK(source.open(QIODevice::WriteOnly) && log.open(QIODevice::WriteOnly));
    source.write("module check;\nendmodule\n");
    source.close();
    log.write("[SCB MISMATCH][ch=inc] RM txn_id=7\n[DIFF] dout | EXP: 42 | ACT: 41\n"
              "Error: ../tb/check.sv:2 mismatch\nError: ../tb/check.sv:3 invalid\n"
              "Error: ../tb/missing.sv:1 missing\n");
    log.close();
    RunRecord record;
    record.regression.requested=true;
    record.parse("tc_a SEED=101 : PASS");
    record.parse("tc_a SEED=103 : FAIL");
    record.parse("tc_a SEED=105 : TIMEOUT");
    CHECK(record.regression.unpassed()==2);
    Diagnostics view(root,record);
    view.restoreSelection(true);
    auto results=view.findChild<QTreeWidget*>("results");
    auto issues=view.findChild<QTreeWidget*>("diagnostics");
    CHECK(!view.findChild<QPushButton*>("source") && !view.findChild<QPushButton*>("sampledTrace") &&
          !view.findChild<QPushButton*>("copyRunSeed"));
    CHECK(results->topLevelItem(0)->isHidden() && view.seed()=="103");
    CHECK(issues->topLevelItemCount()==4);
    issues->setCurrentItem(issues->topLevelItem(1));
    view.rememberSelection();
    Diagnostics reopened(root,record);
    reopened.restoreSelection(true);
    const auto context=reopened.failureContext();
    for (auto part:{"tc_a","SEED=103","inc  #7","dout","42","41","check.sv:2"})
        CHECK(context.contains(part));
    CHECK(!context.contains("+0") && !context.contains("实际失败拍"));
    results->setCurrentItem(results->topLevelItem(2));
    CHECK(issues->topLevelItemCount()==0);
    CHECK(view.failureContext().contains("诊断未采集") && !view.failureContext().contains("#7"));
    return true;
}

bool issueReplay(const QString& root) {
    // D02. The same pair has independent original, replay and loose evidence.
    auto save=[&](const QString& relative,const QByteArray& data) {
        QFile file(root+"/sim/"+relative);
        return QDir().mkpath(QFileInfo(file).path()) && file.open(QIODevice::WriteOnly) &&
               file.write(data)==data.size();
    };
    const QByteArray skip="[SVUT_ISSUE_V1] KIND=SKIP CH=ADD TXN=17 CYCLE=42 FIELD=carry_o EXP=1 ACT=0";
    const QByteArray extra="[SVUT_ISSUE_V1] KIND=EXTRA CH=- TXN=- CYCLE=91 FIELD=- EXP=- ACT=Xz";
    const QByteArray legacy="[SCB MISMATCH][ch=other] RM txn_id=8\nTrigger Input Snapshot : { lhs=99 }\n"
                            "[DIFF] result_o | EXP: 20 | ACT: 30\n";
    const auto original=legacy+skip+"\nError: ../tb/check.sv:1 other port\n";
    const QString name="sim_tc_hist_007.log";
    CHECK(save("log/run-proof/"+name,original));
    CHECK(save("log/replay-proof/"+name,extra+"\n"));
    CHECK(save("wave/replay-proof/wave_tc_hist_007.usdb","replay wave"));
    CHECK(save("log/sim_tc_hist_008.log",skip+"\n")); // must never substitute for missing proof
    CHECK(save("log/run-proof/sim_tc_hist_009.log",extra+"\n"+skip+"\n"));
    CHECK(save("log/run-proof/sim_tc_hist_010.log",skip+"\n")); // PASS with stale evidence
    CHECK(save("log/run-proof/sim_tc_hist_011.log",skip+" trailing data\n"));
    CHECK(save("log/run-proof/sim_tc_hist_012.log",QByteArray(8192,' ')+skip+"\n"));
    RunRecord record;
    record.evidenceDir="run-proof";
    record.regression.requested=true;
    record.regression.debugDirs.insert({"tc_hist","007"},"replay-proof");
    record.logDigests.insert("run-proof/"+name,QCryptographicHash::hash(original,QCryptographicHash::Sha256));
    for (auto seed:QStringList{"007","008","009","010","011","012"})
        record.parse("tc_hist SEED="+seed+" : "+(seed=="010"?"PASS":"FAIL"));
    Diagnostics view(root,record,true);
    view.allowReplay(true);
    auto results=view.findChild<QTreeWidget*>("results");
    auto issues=view.findChild<QTreeWidget*>("diagnostics");
    auto evidence=view.findChild<QPlainTextEdit*>("evidence");
    auto compare=view.findChild<QPushButton*>("replayLog");
    CHECK(results && issues && evidence && compare);
    results->setCurrentItem(results->topLevelItem(0));
    CHECK(issues->topLevelItemCount()==3 && issues->currentItem()==issues->topLevelItem(1));
    CHECK(evidence->toPlainText().toUtf8()==original && evidence->textCursor().blockNumber()==3);
    const auto context=view.failureContext();
    for (auto part:QStringList{"SEED=007","原始日志 run-proof/"+name,"周期 42","carry_o","漏检","波形未找到"})
        CHECK(context.contains(part));
    CHECK(!context.contains("result_o") && !context.contains("lhs") && !context.contains("replay-proof"));
    issues->setCurrentItem(issues->topLevelItem(0));
    CHECK(view.failureContext().contains("lhs=99") && !view.failureContext().contains("周期 42"));
    issues->setCurrentItem(issues->topLevelItem(2));
    CHECK(view.failureContext().contains("check.sv") && !view.failureContext().contains("carry_o"));
    compare->click();
    const auto replay=view.failureContext();
    CHECK(replay.contains("SEED=007") && replay.contains("周期 91") && replay.contains("多余输出"));
    CHECK(replay.contains("wave/replay-proof/wave_tc_hist_007.usdb") && !replay.contains("#17"));
    CHECK(evidence->toPlainText()==QString::fromUtf8(extra)+"\n" && !replay.contains("carry_o"));
    view.rememberSelection();
    Diagnostics reopened(root,record);
    reopened.restoreSelection(false);
    CHECK(reopened.failureContext()==replay);
    compare->click();
    CHECK(view.failureContext()==context);
    results->setCurrentItem(results->topLevelItem(1));
    CHECK(view.selectedLogPath().isEmpty() && issues->topLevelItemCount()==0);
    CHECK(view.failureContext().contains("缺失") && !view.failureContext().contains("#17"));
    results->setCurrentItem(results->topLevelItem(2));
    CHECK(view.failureContext().contains("冲突") && !view.failureContext().contains("carry_o"));
    issues->setCurrentItem(issues->topLevelItem(1));
    CHECK(view.failureContext().contains("周期 42") && !view.failureContext().contains("周期 91"));
    view.rememberSelection();
    Diagnostics conflict(root,record,true);
    conflict.restoreSelection(false);
    CHECK(conflict.failureContext()==view.failureContext());
    results->setCurrentItem(results->topLevelItem(3));
    CHECK(issues->topLevelItemCount()==0 && view.failureContext().isEmpty());
    CHECK(evidence->toPlainText().isEmpty() && evidence->extraSelections().isEmpty());
    results->setCurrentItem(results->topLevelItem(4));
    CHECK(issues->topLevelItemCount()==0 && view.failureContext().contains("格式无效"));
    results->setCurrentItem(results->topLevelItem(5));
    CHECK(issues->topLevelItemCount()==0 && view.failureContext().contains("超限"));
    CHECK(save("log/run-proof/"+name,extra+"\n"));
    results->setCurrentItem(results->topLevelItem(0));
    CHECK(issues->topLevelItemCount()==0 && view.failureContext().contains("指纹冲突"));
    CHECK(!view.failureContext().contains("周期 91"));
    qInfo()<<"D02 original/replay, restore, digest, waveform, conflicts and PASS isolation passed";
    return true;
}

bool overflow(const QString& root) {
    RunRecord record;
    record.regression.requested=true;
    RunRequest frozen;
    frozen.requireAudit=false;
    frozen.runId="11111111-1111-1111-1111-111111111111";
    frozen.kind=RunKind::Regression;
    frozen.target="regress";
    for (int i=1;i<=2000;++i) frozen.pairs<<RunPair{"tc_a",QString::number(i)};
    frozen.pairs<<RunPair{"tc_b","02001"};
    record.regression.requestedPairs=frozen.pairs;
    record.ledger.begin(std::move(frozen));
    record.ledger.beginSegment(true);
    for (int i=1;i<=2000;++i) record.parse(QString("tc_a SEED=%1 : PASS").arg(i));
    record.parse("tc_b SEED=02001 : ERROR");
    record.parse("tc_b SEED=02001 : ERROR");
    record.parse("tc_b;touch SEED=3 : FAIL");
    record.parse("tc_b SEED=4$ : FAIL");
    record.parse("tc_b SEED=99999 : FAIL");
    record.finishSummary(ProcessDisposition::Nonzero,"回归终止",1);
    CHECK(record.ledger.summary().counts.tasks==2001 && record.ledger.summary().counts.passed==2000);
    CHECK(record.limited && record.regression.outcomes.size()==2000);
    CHECK(record.regression.unpassed()==1 && record.regression.laterFailures.size()==1);
    CHECK(record.regression.retries.size()==1 && record.regression.retries.first().second=="02001");
    Diagnostics view(root,record);
    view.restoreSelection(true);
    CHECK(view.testcase()=="tc_b" && view.seed()=="02001" && view.hasSelection());
    return true;
}
}

int main(int argc,char** argv) {
    QApplication app(argc,argv);
    QTemporaryDir tmp;
    if (app.arguments().contains("--diagnosis"))
        return tmp.isValid() && diagnosis(tmp.path()) && issueReplay(tmp.path()) && overflow(tmp.path())?0:1;
    if (!tmp.isValid() || !overflow(tmp.path()) || !QDir(tmp.path()).mkdir("sim")) return 1;
    QFile file(tmp.filePath("sim/Makefile"));
    if (!file.open(QIODevice::WriteOnly)) return 1;
    file.write(R"make(regress:
	@mkdir -p log wave
	@echo original >log/sim_tc_a_11.log
	@echo original >wave/wave_tc_a_11.usdb
	@echo '回归开始 TASKS=7'
	@echo 'tc_b SEED=11 : PASS'
	@echo 'tc_old SEED=55 : ERROR'
	@echo 'tc_a SEED=11 : FAIL'
	@echo 'tc_b SEED=22 : ERROR'
	@echo 'tc_a SEED=33 : TIMEOUT'
	@echo 'tc_b SEED=44 : UNCHECKED'
	@echo 'tc_a SEED=11 : FAIL'
	@exit 1
all:
	@echo '$(MODE) $(TC) $(SEED) $(TXN_NUM)' >>runs
	@if test -f block; then sleep 10; fi
	@test "$(WAVE)$(COV)" = 10
	@mkdir -p "$(LOG_DIR)" "$(WAVE_DIR)"
	@echo debug >$(LOG_DIR)/sim_$(TC)_$(SEED).log
	@echo debug >$(WAVE_DIR)/wave_$(TC)_$(SEED).usdb
	@if test "$(SEED)" = 11; then exit 1; fi
	@if test "$(SEED)" = 33; then echo 'tc_a SEED=33 : TIMEOUT'; fi
gui:
	@echo "$(WAVE_DIR)" >opened
)make");
    file.close();
    auto record=std::make_shared<RunRecord>();
    bool ok=false;
    QTimer::singleShot(0,[&]{
        auto panel=qobject_cast<QDialog*>(app.activeModalWidget());
        if (!panel) { app.exit(1); return; }
        ok=exercise(panel,tmp.filePath("sim"),*record);
        panel->done(0);
    });
    QJsonObject meta{{"builtin_cases",QJsonArray{"tc_a"}}};
    QJsonObject gui{{"cases",QJsonArray{QJsonObject{{"name","b"}}}}};
    simulate(nullptr,tmp.path(),{{"sync_meta",meta},{"gui",gui}},true,record);
    if (!ok || argc!=2) return 1;
    const auto project=tmp.filePath("generated");
    QProcess generator;
    generator.start(app.applicationDirPath()+"/svut",{"-f",app.arguments()[1],"-o",project});
    if (!generator.waitForFinished(10000) || generator.exitCode()!=0) return 1;
    QFile mock(tmp.filePath("uvs"));
    if (!mock.open(QIODevice::WriteOnly)) return 1;
    mock.write(R"sh(#!/bin/sh
set -eu
mkdir -p design.db cov/uvs.cdb
cat >uvsim <<'SIM'
#!/bin/sh
set -eu
wave=
while test $# -gt 0; do
    case "$1" in
        -logfile) shift; log=$1 ;;
        -fixed_seed) shift; seed=$1 ;;
        +TC=*) tc=${1#*=} ;;
        +TXN_NUM=*) count=${1#*=} ;;
        +usdbfile=*) wave=${1#*=} ;;
    esac
    shift
done
result=PASS
if test -n "$wave"; then
    echo wave >"$wave"
    echo "$tc $seed $count" >>debug
else
    case "$tc/$seed" in tc_a/11|tc_b/22) result=FAIL ;; esac
fi
printf '%s\n' '[SVUT_FIELD_V1] CH=default FIELD=y REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0' '[SVUT_FIELDS_END_V1] COUNT=1' "[TB_TOP] SIMULATION $result | DUT: demo | TIME: 100" >"$log"
SIM
chmod +x uvsim
)sh");
    mock.close();
    if (!mock.setPermissions(QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner)) return 1;
    qputenv("PATH",tmp.path().toUtf8()+":"+qgetenv("PATH"));
    record=std::make_shared<RunRecord>();
    ok=false;
    QTimer::singleShot(0,[&]{
        auto panel=qobject_cast<QDialog*>(app.activeModalWidget());
        if (!panel) { app.exit(1); return; }
        ok=diagonal(panel,project+"/sim",*record);
        if (!ok) qWarning()<<panel->findChild<QPlainTextEdit*>("console")->toPlainText().right(1500);
        panel->done(0);
    });
    simulate(nullptr,project,{{"sync_meta",meta},{"gui",gui}},false,record);
    if (!ok) return 1;
    // Verify generated sim/Makefile gui target: missing wave reminds debug mode,
    // failing uvd propagates non-zero exit + log, and healthy uvd launches detached.
    QFile mockUvd(tmp.filePath("uvd"));
    if (!mockUvd.open(QIODevice::WriteOnly)) return 1;
    mockUvd.write(R"sh(#!/bin/sh
if [ "${MOCK_UVD_FAIL:-0}" = 1 ]; then
    echo "uvd: mock license error" >&2
    exit 2
fi
printf '%s\n' "$*" > uvd_args.txt
sleep 0.2
echo "uvd window ready"
sleep 1
)sh");
    mockUvd.close();
    if (!mockUvd.setPermissions(QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner)) return 1;
    const QString simDir=project+"/sim";
    auto runMakeGui=[&](QStringList args,bool failUvd=false){
        QProcess p;
        p.setWorkingDirectory(simDir);
        p.setProcessChannelMode(QProcess::MergedChannels);
        auto env=QProcessEnvironment::systemEnvironment();
        if (failUvd) env.insert("MOCK_UVD_FAIL","1");
        else env.remove("MOCK_UVD_FAIL");
        p.setProcessEnvironment(env);
        p.start("make",args);
        p.waitForFinished(10000);
        return std::pair{p.exitCode(),QString::fromUtf8(p.readAllStandardOutput())};
    };
    const auto [missRc,missOut]=runMakeGui({"gui","TC=tc_a","SEED=999999"});
    if (missRc==0 || !missOut.contains("debug")) { qWarning()<<"missing wave check failed:"<<missRc<<missOut; return 1; }
    QDir(simDir).mkpath("wave");
    QFile fakeWave(simDir+"/wave/wave_tc_a_77.usdb");
    if (!fakeWave.open(QIODevice::WriteOnly) || fakeWave.write("usdb")!=4) return 1;
    fakeWave.close();
    const auto [failRc,failOut]=runMakeGui({"gui","TC=tc_a","SEED=77"},true);
    if (failRc!=2 || !failOut.contains("mock license error")) { qWarning()<<"uvd failure propagation failed:"<<failRc<<failOut; return 1; }
    const auto [okRc,okOut]=runMakeGui({"gui","TC=tc_a","SEED=77"},false);
    QFile argsFile(simDir+"/uvd_args.txt");
    const bool launched=okRc==0 && okOut.contains("已启动") &&
        QTest::qWaitFor([&]{return argsFile.exists() && argsFile.size()>0;},2000) &&
        argsFile.open(QIODevice::ReadOnly);
    const auto launchedArgs=launched?QString::fromUtf8(argsFile.readAll()):QString();
    if (!launched || !launchedArgs.contains("-d") || !launchedArgs.contains("wave/wave_tc_a_77.usdb")) {
        qWarning()<<"uvd launch check failed:"<<okRc<<okOut<<launchedArgs;
        return 1;
    }
    return 0;
}
