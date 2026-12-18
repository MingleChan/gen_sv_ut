#include "gui/simulation.hpp"
#include <QtWidgets>
#include <QTest>

namespace {
bool exercise(QDialog* panel,const QString& root) {
    const auto start=panel->findChild<QPushButton*>("start");
    const auto cancel=panel->findChild<QPushButton*>("cancel");
    const auto state=panel->findChild<QLabel*>("runStatus");
    const auto output=panel->findChild<QPlainTextEdit*>("console");
    const auto target=panel->findChild<QComboBox*>("target");
    const auto tc=panel->findChild<QComboBox*>("testcase");
    const auto wait=[&]{return QTest::qWaitFor([&]{return start->isEnabled();},6000);};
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
    target->setCurrentText("sim");
    start->click();
    if (!QTest::qWaitFor([&]{return output->toPlainText().contains("running-child");},5000))
        return false;
    panel->reject();
    if (!panel->isVisible() || !cancel->isEnabled()) return false;
    cancel->click();
    if (!wait() || !state->text().contains("已停止")) return false;
    QTest::qWait(1100);
    return !QFileInfo::exists(root+"/sim/survived") && !QFileInfo::exists(root+"/sim/bad");
}
}

int main(int argc,char** argv) {
    QApplication app(argc,argv);
    QTemporaryDir tmp;
    if (!tmp.isValid() || !QDir(tmp.path()).mkdir("sim")) return 1;
    QFile file(tmp.filePath("sim/Makefile"));
    if (!file.open(QIODevice::WriteOnly)) return 1;
    file.write(R"make(all:
	@test -x "$(SVUT)"
	@echo "$(TC) / $(SEED) / $(TXN_NUM) / 中文"
comp:
	@exit 2
regress:
	@echo "$(REGRESS_JOBS) / $(REGRESS_TCS) / $(REGRESS_SEEDS)"
sim:
	@trap '' TERM; echo running-child; sleep 2; echo alive >survived
)make");
    file.close();
    bool ok=false;
    QTimer::singleShot(0,[&]{
        auto dialog=qobject_cast<QDialog*>(app.activeModalWidget());
        if (!dialog) { app.exit(1); return; }
        ok=exercise(dialog,tmp.path());
        if (!ok) qWarning()<<dialog->findChild<QPlainTextEdit*>()->toPlainText()
                           <<dialog->findChild<QLabel*>("runStatus")->text();
        dialog->done(0);
    });
    QJsonObject run{{"seed","314"},{"txn_num","100"}};
    svut::desktop::simulate(nullptr,tmp.path(),{{"gui",QJsonObject{{"run",run}}}},false);
    return ok?0:1;
}
