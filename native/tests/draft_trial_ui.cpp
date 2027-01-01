#include "gui/diagnostics.hpp"
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/run_history.hpp"
#include "core/workbench.hpp"
#include "core/sv_text.hpp"
#include <QTest>

using namespace svut::desktop;
#define CHECK(x) do { if (!(x)) { qCritical()<<__LINE__<<#x; return 1; } } while(false)

static QMap<QString,QByteArray> snapshot(const QString& root) {
    QMap<QString,QByteArray> files;
    QDirIterator it(root,QDir::Files|QDir::Hidden,QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile f(it.next());
        if (!f.open(QIODevice::ReadOnly)) qFatal("unreadable fixture");
        files.insert(f.fileName(),f.readAll());
    }
    return files;
}

int main(int argc,char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    QApplication app(argc,argv);
    const auto root=tmp.filePath("official project");
    CHECK(argc==3 && QProcess::execute(app.arguments()[1],{"-f",app.arguments()[2],"-o",root})==0);
    QFile make(tmp.filePath("make"));
    CHECK(make.open(QIODevice::WriteOnly));
    make.write(R"sh(#!/bin/sh
case " $* " in *" -n "*) exit 1;; esac
grep 'return .*mon_cb.valid_i' ../tb/env/dut_protocol.sv || exit 85
printf '%s' "$*" > trial-only
for arg do
    case "$arg" in LOG_DIR=*) log=$(printf '%s' "$arg" | cut -d= -f2-);; esac
done
case "$log" in log/run-*) mkdir -p "$log" || exit 86;; *) exit 87;; esac
case " $* " in
    *" SEED=808 "*) printf '%s\n' '[SVUT_FIELD_V1] CH=default FIELD=y REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0' '[SVUT_FIELDS_END_V1] COUNT=1' '[TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 103' | tee "$log/sim_tc_sanity_808.log"; exit 0;;
esac
echo '[TB_TOP] SIMULATION FAIL  |  DUT: demo_alu  |  TIME: 100'
exit 1
)sh");
    make.close();
    CHECK(make.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
    qputenv("PATH",QFile::encodeName(tmp.path())+":"+qgetenv("PATH"));
    const auto path=svut::sv::path_from_utf8(root.toStdString());
    auto initial=QJsonDocument::fromJson(QByteArray::fromStdString(svut::edit_project(path,{}).document)).object();
    const auto stimuli=[](QString value) {
        return QJsonArray{QJsonObject{{"sig","data_a_i"},{"typ","fixed"},{"val",value}}};
    };
    auto baseline=initial.value("gui").toObject();
    baseline["stim"]=stimuli("11");
    initial["gui"]=baseline;
    svut::EditRequest setup;
    setup.action=svut::EditAction::patch;
    setup.write=true;
    setup.document=QJsonDocument(initial).toJson().toStdString();
    svut::edit_project(path,setup);
    const auto before=snapshot(root);
    const auto raw=svut::edit_project(path,{});
    auto document=QJsonDocument::fromJson(QByteArray::fromStdString(raw.document)).object();
    auto gui=document["gui"].toObject();
    gui["in_cond"]="valid_i";
    gui["stim"]=stimuli("22");
    gui["run"]=QJsonObject{{"case","tc_sanity"},{"seed","807"},{"txn_num","9"}};
    document["gui"]=gui;
    auto prev=std::make_shared<RunRecord>();
    prev->runId="previous-100";
    prev->seed="513";
    prev->diskStimulus=stimuli("33");
    prev->sampledCondition="opcode_i";
    prev->state="old result";
    bool opened=false;
    QWidget owner;
    auto official=createRunPage(&owner,root,prev,[&]{return RunSnapshot{document,true,false};},
        [&](Jump j){opened=j.target==Jump::TrialRun;},{});
    official->resize(1280,800);
    owner.resize(1280,800);
    owner.show();
    QTest::qWait(40);
    auto button=official->findChild<QPushButton*>("draftTrial");
    CHECK(button && button->isVisible() && button->isEnabled());
    button->click();
    CHECK(opened);
    QString copy;
    bool ok=false;
    auto inspect=[&]()->int {
        auto dialog=qobject_cast<QDialog*>(app.activeModalWidget());
        CHECK(dialog && dialog->objectName()=="draftTrialDialog");
        auto close=dialog->findChild<QPushButton*>("trialClose");
        CHECK(close && QTest::qWaitFor([&]{return close->isEnabled();},8000));
        auto source=dialog->findChild<QLabel*>("trialSource");
        CHECK(source);
        qInfo()<<source->text();
        CHECK(source->text().contains("valid_i") && source->text().contains("513") && source->text().contains("opcode_i") && source->text().contains("原接受条件 默认条件"));
        auto page=dialog->findChild<QWidget*>("runPage");
        CHECK(page && !page->findChild<QPushButton*>("draftTrial")->isVisible());
        copy=page->property("trialRoot").toString();
        CHECK(!copy.isEmpty() && !copy.startsWith(root) && QDir(copy).exists());
        CHECK(page->findChild<QLineEdit*>("seed")->text()=="807");
        CHECK(QTest::qWaitFor([&]{return page->isVisible() && page->height()>240;},2000));
        auto compare=dialog->findChild<QPushButton*>("trialCompare");
        CHECK(compare && compare->isVisible());
        QTest::mouseClick(compare,Qt::LeftButton);
        auto values=dialog->findChild<QTreeWidget*>("trialValues");
        CHECK(values && values->isVisible());
        const auto match=values->findItems("data_a_i",Qt::MatchExactly);
        CHECK(match.size()==1 && match[0]->text(1)=="fixed  22" &&
              match[0]->text(2)=="fixed  11" && match[0]->text(3)=="fixed  33");
        qInfo()<<"I06 trialValues: draft 22, official 11, previous 33";
        QTest::qWait(70);
        const auto shot=qEnvironmentVariable("SVUT_TRIAL_SHOT");
        if (!shot.isEmpty()) CHECK(dialog->grab().save(shot));
        auto start=page->findChild<QPushButton*>("start");
        CHECK(start && start->isEnabled() && start->isVisible());
        start->click();
        CHECK(!close->isEnabled());
        dialog->reject();
        CHECK(dialog->isVisible());
        CHECK(QTest::qWaitFor([&]{return close->isEnabled();},10000));
        qInfo()<<page->findChild<QLabel*>("runStatus")->text();
        QFile marker(copy+"/sim/trial-only");
        CHECK(marker.open(QIODevice::ReadOnly));
        const auto args=marker.readAll();
        CHECK(args.contains("TC=tc_sanity") && args.contains("SEED=807") && args.contains("TXN_NUM=9"));
        marker.close();
        const auto status=page->findChild<QLabel*>("runStatus");
        CHECK(status && status->text().contains("执行失败"));
        page->findChild<QLineEdit*>("seed")->setText("808");
        start->click();
        CHECK(!close->isEnabled() && QTest::qWaitFor([&]{return close->isEnabled();},10000));
        CHECK(marker.open(QIODevice::ReadOnly) && marker.readAll().contains("SEED=808"));
        qInfo()<<"I06 isolated retry"<<status->text();
        // The retry completed and produced a PASS marker, but the fixture
        // has no independently verified backend qualification.
        const auto logs=QDir(copy+"/sim/log").entryList({"run-*"},QDir::Dirs);
        int matching=0;
        for(const auto& dir:logs) {
            QFile raw(copy+"/sim/log/"+dir+"/sim_tc_sanity_808.log");
            if(raw.open(QIODevice::ReadOnly)&&raw.readAll().contains("SIMULATION PASS"))++matching;
        }
        CHECK(matching==1);
        CHECK(status->text().simplified()=="执行完成 未确认仿真通过");
        qInfo()<<"I06 successful retry in copy, unauthorised PASS remains unconfirmed";
        CHECK(readRunHistory(copy).entries.isEmpty());
        CHECK(snapshot(root)==before);
        return 0;
    };
    QTimer::singleShot(0,[&]{
        ok=inspect()==0;
        if (auto dialog=qobject_cast<QDialog*>(app.activeModalWidget())) dialog->reject();
    });
    const auto message=showDraftTrial(&owner,root,document,prev.get());
    CHECK(ok && message.contains("已清理") && !QFileInfo::exists(copy));
    CHECK(prev->seed=="513" && prev->state=="old result" && readRunHistory(root).entries.isEmpty());
    const auto revision=document.value("_revision");
    document["_revision"]="obsolete";
    QTimer::singleShot(0,[&]{
        auto dialog=qobject_cast<QDialog*>(app.activeModalWidget());
        auto close=dialog->findChild<QPushButton*>("trialClose");
        ok=QTest::qWaitFor([&]{return close->isEnabled();},8000) && !dialog->findChild<QWidget*>("runPage");
        dialog->reject();
    });
    CHECK(showDraftTrial(&owner,root,document,prev.get()).contains("失败"));
    CHECK(ok && snapshot(root)==before);
    document["_revision"]=revision;
    svut::EditRequest draft;
    draft.action=svut::EditAction::draft;
    draft.write=true;
    draft.document=QJsonDocument(document).toJson().toStdString();
    svut::edit_project(svut::sv::path_from_utf8(root.toStdString()),draft);
    Window window;
    window.resize(1280,800);
    window.show();
    window.openProject(root);
    CHECK(QTest::qWaitFor([&]{return !window.loading() && window.project()==root;},7000));
    window.selectPage(Regression);
    QTest::qWait(80);
    const auto saved=snapshot(root);
    auto trial=window.findChild<QPushButton*>("draftTrial");
    CHECK(trial && trial->isEnabled() && trial->isVisible());
    ok=false;
    QTimer::singleShot(0,[&]{
        auto dialog=qobject_cast<QDialog*>(app.activeModalWidget());
        if (!dialog) return;
        auto close=dialog->findChild<QPushButton*>("trialClose");
        if (close && QTest::qWaitFor([&]{return close->isEnabled();},8000)) {
            auto page=dialog->findChild<QWidget*>("runPage");
            ok=page && page->isVisible() && page->findChild<QLineEdit*>("seed")->text()=="807";
            if (!ok) qWarning()<<dialog->findChild<QLabel*>("trialSource")->text();
        }
        dialog->reject();
    });
    QTest::mouseClick(trial,Qt::LeftButton);
    CHECK(ok && !window.loading() && window.currentPage()==Regression && snapshot(root)==saved);
    qInfo()<<"I06 Studio saved-draft entry and return PASS";
    qInfo()<<"I06 isolated trial, launch failure, stale input and cleanup PASS";
}
