#include "gui/simulation.hpp"
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/studio.hpp"
#include <QtWidgets>
#include <QTest>

namespace {
bool checkNotice(const QString& root,bool draft,bool dirty,bool stale) {
    const QJsonObject gui{{"draft",draft},{"in_cond","in_valid"},{"instrs",QJsonArray{}},
                          {"cases",QJsonArray{}},{"stim",QJsonArray{}}};
    const QJsonObject meta{{"proto_snapshot",QJsonObject{{"in_cond",draft?"":"in_valid"},{"instrs",QJsonArray{}}}},
                           {"stim_snapshot",QJsonArray{}},{"cases_snapshot",QJsonArray{}}};
    bool ok=false;
    QTimer::singleShot(0,[&]{
        auto panel=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!panel) return;
        auto ack=panel->findChild<QCheckBox*>("ackDisk");
        auto start=panel->findChild<QPushButton*>("start");
        auto target=panel->findChild<QComboBox*>("target");
        auto mode=panel->findChild<QComboBox*>("mode");
        const bool pending=draft || dirty || stale;
        auto verify=[&](QString rule){
            QString text;
            for (auto label:panel->findChildren<QLabel*>())
                if (label->isVisible()) text+=label->text();
            return text.contains("磁盘 SV") && text.contains("运行时判定") &&
                   text.contains(rule) && !text.contains("已复用") &&
                   text.contains("已保存草稿")==draft && text.contains("采样")==draft &&
                   text.contains("未保存的编辑")==dirty && text.contains("外部变化")==stale &&
                   text.contains("已同步")==!pending && ack->isVisible()==pending &&
                   !ack->isChecked() && start->isEnabled()==!pending;
        };
        ok=verify("本次会话");
        target->setCurrentText("sim");
        ok=ok && verify("本次会话");
        mode->setCurrentText("fast");
        ok=ok && verify("快速缓存");
        mode->setCurrentText("debug");
        ok=ok && verify("重新编译");
        mode->setCurrentText("coverage");
        ok=ok && verify("重新编译");
        target->setCurrentText("regress");
        ok=ok && verify("make regress");
        if (pending) {
            ack->click();
            ok=ok && start->isEnabled();
            ack->click();
            ok=ok && !start->isEnabled();
        }
        panel->reject();
    });
    svut::desktop::simulate(nullptr,root,{{"gui",gui},{"sync_meta",meta}},dirty,{},stale);
    if (!ok) qWarning()<<"run notice failed"<<draft<<dirty<<stale;
    return ok;
}

bool exercise(QDialog* panel,const QString& root) {
    const auto start=panel->findChild<QPushButton*>("start");
    const auto cancel=panel->findChild<QPushButton*>("cancel");
    const auto state=panel->findChild<QLabel*>("runStatus");
    const auto output=panel->findChild<QPlainTextEdit*>("console");
    const auto target=panel->findChild<QComboBox*>("target");
    const auto tc=panel->findChild<QComboBox*>("testcase");
    const auto wait=[&]{return QTest::qWaitFor([&]{return start->isEnabled();},6000);};
    auto ack=panel->findChild<QCheckBox*>("ackDisk");
    if (!ack->isVisible() || start->isEnabled()) return false;
    ack->click();
    tc->setCurrentText("bad;touch bad");
    start->click();
    if (!state->text().contains("TC") || !start->isEnabled()) return false;
    tc->setCurrentText("tc_unit");
    start->click();
    if (!wait() || !output->toPlainText().contains("tc_unit / 314 / 100 / 中文") ||
        !state->text().contains("完成")) return false;
    target->setCurrentText("comp");
    start->click();
    if (!wait() || !state->text().contains("失败")) return false;
    target->setCurrentText("regress");
    panel->findChild<QSpinBox*>("jobs")->setValue(3);
    panel->findChild<QLineEdit*>("cases")->setText("tc_a tc_b");
    panel->findChild<QLineEdit*>("seeds")->setText("11 22");
    start->click();
    if (!wait() || !output->toPlainText().contains("3 / tc_a tc_b / 11 22")) return false;
    panel->findChild<QPushButton*>("copyCommand")->click();
    if (!QApplication::clipboard()->text().contains("REGRESS_TCS=\"tc_a tc_b\"")) return false;
    auto results=panel->findChild<QTreeWidget*>("results");
    auto diag=panel->findChild<QTreeWidget*>("diagnostics");
    auto log=panel->findChild<QPlainTextEdit*>("evidence");
    if (results->topLevelItemCount()!=4 || results->topLevelItem(1)->text(2)!="FAIL") return false;
    results->setCurrentItem(results->topLevelItem(1));
    if (diag->topLevelItemCount()!=2 || diag->currentItem()!=diag->topLevelItem(0) ||
        diag->currentItem()->text(0)!="ALU  #7" || diag->currentItem()->text(1)!="dout" ||
        diag->currentItem()->text(2)!="42" || diag->currentItem()->text(3)!="41" ||
        !diag->currentItem()->text(4).contains("din=41") || !log->isVisible() ||
        log->textCursor().blockNumber()!=2) return false;
    const auto shots=qEnvironmentVariable("SVUT_G3_SHOTS");
    if (!shots.isEmpty()) {
        QTest::qWait(60);
        panel->grab().save(shots+"/regression.png");
        QListWidget nav;
        svut::desktop::styleStudio(panel,&nav,true,14);
        QTest::qWait(60);
        panel->grab().save(shots+"/dark.png");
        panel->resize(800,560);
        QTest::qWait(60);
        panel->grab().save(shots+"/small.png");
    }
    diag->setCurrentItem(diag->topLevelItem(1));
    bool located=false;
    QTimer::singleShot(10,panel,[&]{
        auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog || dialog==panel) return;
        auto view=dialog->findChild<QPlainTextEdit*>("sourceView");
        located=view && view->isReadOnly() && view->textCursor().blockNumber()==1;
        dialog->reject();
    });
    panel->findChild<QPushButton*>("source")->click();
    if (!located) return false;
    auto filter=panel->findChild<QCheckBox*>("onlyDiff");
    filter->click();
    if (!diag->topLevelItem(1)->isHidden()) return false;
    results->setCurrentItem(results->topLevelItem(2));
    if (!log->toPlainText().contains("未找到") || diag->topLevelItemCount()) return false;
    panel->findChild<QPushButton*>("live")->click();
    if (!output->isVisible()) return false;
    target->setCurrentText("report");
    QElapsedTimer elapsed;
    elapsed.start();
    start->click();
    if (!wait() || output->blockCount()>5000 || !output->toPlainText().contains("end-of-log") ||
        diag->topLevelItemCount()!=1 || results->topLevelItemCount()!=0) return false;
    qInfo()<<"30000 lines, elapsed ms"<<elapsed.elapsed()<<"blocks"<<output->blockCount();
    target->setCurrentText("gui");
    start->click();
    if (!QTest::qWaitFor([&]{return output->toPlainText().contains("running-child");},5000))
        return false;
    panel->reject();
    if (!panel->isVisible() || !cancel->isEnabled()) return false;
    cancel->click();
    panel->reject();
    if (!panel->isVisible() || start->isEnabled()) return false;
    if (!wait() || !state->text().contains("已停止")) return false;
    QTest::qWait(1100);
    return !QFileInfo::exists(root+"/sim/survived") && !QFileInfo::exists(root+"/sim/bad");
}
}

int main(int argc,char** argv) {
    QApplication app(argc,argv);
    QTemporaryDir tmp;
    if (!tmp.isValid() || !QDir(tmp.path()).mkdir("sim")) return 1;
    for (bool draft:{false,true})
        for (bool dirty:{false,true})
            for (bool stale:{false,true})
                if (!checkNotice(tmp.path(),draft,dirty,stale)) return 1;
    if (!QDir(tmp.path()).mkpath("tb/env")) return 1;
    QFile source(tmp.filePath("tb/env/dut_rm.sv"));
    if (!source.open(QIODevice::WriteOnly)) return 1;
    source.write("class dut_rm;\n    logic expected;\nendclass\n");
    source.close();
    QFile file(tmp.filePath("sim/Makefile"));
    if (!file.open(QIODevice::WriteOnly)) return 1;
    file.write(R"make(all:
	@test -x "$(SVUT)"
	@echo "$(TC) / $(SEED) / $(TXN_NUM) / 中文"
comp:
	@exit 2
regress:
	@echo "$(REGRESS_JOBS) / $(REGRESS_TCS) / $(REGRESS_SEEDS)"
	@mkdir -p log
	@printf '%s\n' '  [SCB MISMATCH][ch=ALU] RM txn_id=7 (@ 42)' \
	'  Trigger Input Snapshot : { din=41 }' \
	'  [DIFF] dout | EXP: 42 | ACT: 41' \
	'Warning: ../tb/env/dut_rm.sv:2 check signal' >log/sim_tc_a_22.log
	@echo '  DUT: increment | UVS 回归开始 (WAVE=0, COV=1, JOBS=3, TASKS=4)'
	@echo '  tc_a         SEED=11      : PASS'
	@printf '  tc_a         SE'; sleep 0.06; echo 'ED=22      : FAIL'
	@echo '  tc_b         SEED=11      : ERROR'
	@echo '  tc_b         SEED=22      : UNCHECKED'
	@exit 1
report:
	@awk 'BEGIN {for(i=0;i<30000;i++) print "output",i}'
	@printf 'Warning: truncated log test\nend-of-log'
gui:
	@trap '' TERM; echo running-child; sleep 2; echo alive >survived
)make");
    file.close();
    bool ok=false;
    QTimer::singleShot(0,[&]{
        auto dialog=qobject_cast<QDialog*>(app.activeModalWidget());
        if (!dialog) { app.exit(1); return; }
        ok=exercise(dialog,tmp.path());
        if (!ok) qWarning()<<dialog->findChild<QPlainTextEdit*>("console")->toPlainText().right(500)
                           <<dialog->findChild<QLabel*>("runStatus")->text();
        dialog->done(0);
    });
    QJsonObject run{{"seed","314"},{"txn_num","100"}};
    svut::desktop::simulate(nullptr,tmp.path(),{{"gui",QJsonObject{{"run",run}}}},true);
    if (!ok || argc<2) return ok?0:1;
    const auto a=tmp.filePath("first"), b=tmp.filePath("second");
    for (const auto& root:{a,b}) {
        if (QProcess::execute(app.applicationDirPath()+"/gen_sv_ut",{"-f",app.arguments()[1],"-o",root})) return 1;
    }
    QFile script(a+"/sim/Makefile");
    if (!script.open(QIODevice::WriteOnly)) return 1;
    script.write("all:\n\t@echo 'active-run'; sleep 0.2\n\t@echo '  tc_sanity SEED=11 : FAIL'\n");
    script.close();
    svut::desktop::Window window;
    window.show();
    auto open=[&](QString root){
        window.openProject(root);
        return QTest::qWaitFor([&]{return !window.loading();},5000) && window.project()==root;
    };
    if (!open(a)) return 1;
    auto openPanel=window.findChild<QPushButton*>("simulate");
    ok=false;
    QTimer::singleShot(10,&window,[&]{
        auto panel=qobject_cast<QDialog*>(app.activeModalWidget());
        if (!panel) return;
        auto launch=panel->findChild<QPushButton*>("start");
        launch->click();
        window.openProject(b);
        const bool guarded=!window.close() && window.project()==a && !launch->isEnabled();
        if (QTest::qWaitFor([&]{return launch->isEnabled();},5000)) {
            auto results=panel->findChild<QTreeWidget*>("results");
            ok=guarded && results->topLevelItemCount()==1 &&
                panel->findChild<QLabel*>("runStatus")->text().contains("未通过");
            if (ok) {
                results->setCurrentItem(results->topLevelItem(0));
                panel->findChild<QPushButton*>("runCase")->click();
            }
        }
        if (panel->isVisible()) panel->done(0);
    });
    openPanel->click();
    if (!ok || window.currentPage()!=svut::desktop::Cases ||
        window.findChild<QTableView*>()->currentIndex().data().toString()!="tc_sanity") return 1;
    for (int expected:{1,0}) {
        if (!expected && !open(b)) return 1;
        ok=false;
        QTimer::singleShot(10,&window,[&]{
            auto panel=qobject_cast<QDialog*>(app.activeModalWidget());
            if (!panel) return;
            ok=panel->findChild<QTreeWidget*>("results")->topLevelItemCount()==expected &&
               panel->findChild<QPlainTextEdit*>("console")->toPlainText().contains("active-run")==bool(expected);
            panel->reject();
        });
        openPanel->click();
        if (!ok) return 1;
    }
    return 0;
}
