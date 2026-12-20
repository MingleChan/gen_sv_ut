#include "gui/editor.hpp"
#include "gui/quick_values.hpp"
#include "gui/window.hpp"
#include <QtTest>
#include <QtWidgets>
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"quick_config line %d: %s\n",__LINE__,#x);return 1; } } while(false)
using namespace svut::desktop;

int main(int argc,char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid() && argc==3);
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.path()));
    QApplication app(argc,argv);
    const auto root=tmp.filePath("increment");
    CHECK(QProcess::execute(QString::fromLocal8Bit(argv[1]),{"-f",QString::fromLocal8Bit(argv[2]),"-o",root})==0);
    QFile cfg(root+"/ut_gui_config.json");
    const QByteArray draft=R"json({"gui":{"draft":true,"in_cond":"in_valid",
      "instrs":[{"name":"inc","beats":"1","lat":"2","cond":"in_valid"}],
      "stim":[{"sig":"in_valid","typ":"rand","val":""},{"sig":"din","typ":"rand","val":""}],
      "cases":[{"name":"demo","kind":"inc","custom":[{"sig":"din","val":"3"}]}]}})json";
    CHECK(cfg.open(QIODevice::WriteOnly) && cfg.write(draft)==draft.size());
    cfg.close();
    Window w;
    w.resize(800,560);
    w.show();
    w.openProject(root);
    CHECK(QTest::qWaitFor([&]{return !w.loading() && w.project()==root;},10000));
    auto button=[&](const char* id){return w.findChild<QPushButton*>(id);};
    auto table=w.findChild<QTableView*>();
    auto history=w.findChild<QUndoStack*>();
    auto sample=w.findChild<QLineEdit*>("sampling");
    CHECK(table && history && sample);
    auto cell=[&](int row,int col){return table->model()->index(row,col).data().toString();};
    auto pick=[&](const QStringList& names) {
        table->clearSelection();
        for (int row=0;row<table->model()->rowCount();++row)
            if (names.contains(cell(row,0)))
                table->selectionModel()->select(table->model()->index(row,0),QItemSelectionModel::Select|QItemSelectionModel::Rows);
    };

    bool verified=false;
    auto inspect=[&](const std::function<void(QDialog*)>& work, bool accept=true) {
        QTimer::singleShot(0,[&,work,accept]{
            auto d=qobject_cast<QDialog*>(app.activeModalWidget());
            if (!d) return;
            work(d);
            if (accept && verified) {
                if (auto buttons=d->findChild<QDialogButtonBox*>()) {
                    buttons->button(QDialogButtonBox::Ok)->click();
                    if (!d->isVisible()) return;
                }
                verified=false;
            }
            d->reject();
        });
    };
    w.selectPage(Instructions);
    CHECK(button("firstBeatPresets")->isEnabled());
    inspect([&](QDialog* d){
        auto target=d->findChild<QComboBox*>("conditionTarget");
        auto search=d->findChild<QLineEdit*>("conditionSearch");
        auto expr=d->findChild<QLineEdit*>("expression");
        auto zero=d->findChild<QPushButton*>("conditionZero");
        if (!target || !search || !expr || !zero) return;
        search->setText("din");
        expr->clear();
        zero->click();
        verified=target->currentIndex()==1 && expr->text()=="din == 16'd0";
    });
    button("firstBeatPresets")->click();
    CHECK(verified && cell(0,3)=="din == 16'd0" && sample->text()=="in_valid");
    history->undo();
    CHECK(cell(0,3)=="in_valid");

    w.selectPage(Ports);
    pick({"in_valid","din"});
    verified=false;
    inspect([&](QDialog* d){
        auto one=d->findChild<QPushButton*>("samplingGroupOne");
        auto expr=d->findChild<QLineEdit*>("expression");
        if (!one || !expr) return;
        one->click();
        verified=expr->text().contains("in_valid === 1'b1") && expr->text().contains("din == 16'd1") &&
                 expr->text().contains(" || ");
    });
    button("sampleSelection")->click();
    CHECK(verified && w.currentPage()==Ports && sample->text().contains("din == 16'd1"));
    history->undo();
    CHECK(w.currentPage()==Ports && sample->text()=="in_valid");
    w.selectPage(Instructions);
    verified=false;
    inspect([&](QDialog* d){
        auto search=d->findChild<QLineEdit*>("conditionSearch");
        auto expr=d->findChild<QLineEdit*>("expression");
        auto zero=d->findChild<QPushButton*>("conditionZero");
        if (!search || !expr || !zero) return;
        search->setText("no_matching_signal");
        if (zero->isEnabled()) return;
        search->setText("in_valid");
        expr->clear();
        zero->click();
        verified=expr->text()=="in_valid === 1'b0";
    },false);
    button("signals")->click();
    CHECK(verified && sample->text()=="in_valid");

    w.selectPage(Stimulus);
    pick({"in_valid","din"});
    button("stimOne")->click();
    CHECK(cell(0,1)=="fixed" && cell(0,2)=="1'b1" &&
          cell(1,1)=="fixed" && cell(1,2)=="16'd1");
    history->undo();
    CHECK(cell(0,1)=="rand" && cell(0,2).isEmpty() && cell(1,1)=="rand");
    pick({"in_valid"});
    const auto menu=button("stimMore")->menu();
    CHECK(QMetaObject::invokeMethod(menu,"aboutToShow",Qt::DirectConnection));
    bool found=false;
    for (auto action:menu->actions()) if (action->text()=="有效率 90%") {
        action->trigger();
        found=true;
        break;
    }
    CHECK(found && cell(0,1)=="dist" && cell(0,2)=="0:10, 1:90");
    history->undo();
    CHECK(cell(0,1)=="rand");
    pick({"din"});
    verified=false;
    inspect([&](QDialog* d){
        auto kind=d->findChild<QComboBox*>("constraintKind");
        auto value=d->findChild<QLineEdit*>("constraintValue");
        auto preview=d->findChild<QPlainTextEdit*>("constraintPreview");
        auto buttons=d->findChild<QDialogButtonBox*>();
        if (!kind || !value || !preview || !buttons) return;
        auto ok=buttons->button(QDialogButtonBox::Ok);
        kind->setCurrentText("dist");
        value->setText("0:90,1:10");
        if (!ok->isEnabled() || preview->toPlainText()!="din dist { 0 := 90, 1 := 10 };") return;
        value->setText("0:90,1");
        if (ok->isEnabled() || !preview->toPlainText().isEmpty()) return;
        kind->setCurrentText("fixed");
        value->setText("17");
        verified=ok->isEnabled() && preview->toPlainText()=="din == 16'd17;";
    },false);
    button("batch")->click();
    CHECK(verified && cell(1,1)=="rand" && cell(1,2).isEmpty());
    CHECK(!portValue("256",8) && portValue("255",8)==QString("8'd255") &&
          portValue("0",1)==QString("1'b0") && portValue("1",0)==QString("1"));
    CHECK(stimulusPresets(9).last().value=="0, 1, 9'h1ff" && casePresets(2).first().value=="2'd2");

    const QJsonObject dut{{"ports",QJsonArray{
        QJsonObject{{"name","din"},{"text","input logic [15:0] din"},{"direction","input"}},
        QJsonObject{{"name","in_valid"},{"text","input logic in_valid"},{"direction","input"}}}}};
    QJsonObject item{{"name","demo"},{"meta",QJsonObject{{"inherited_values",QJsonObject{{"din","3"}}}}},
        {"custom",QJsonArray{QJsonObject{{"sig","din"},{"val","3"}}}}};
    const auto original=item;
    verified=false;
    inspect([&](QDialog* d){
        auto custom=d->findChild<QPlainTextEdit*>("custom");
        auto overrides=d->findChild<QComboBox*>("overrideSignal");
        auto one=d->findChild<QPushButton*>("overrideOne");
        auto clear=d->findChild<QPushButton*>("overrideClear");
        auto zero=d->findChild<QPushButton*>("overrideZero");
        auto only=d->findChild<QCheckBox*>("overrideConfiguredOnly");
        if (!custom || !overrides || !one || !clear || !zero || !only) return;
        overrides->setCurrentText("din");
        one->click();
        if (custom->toPlainText()!="din = 16'd1") return;
        custom->undo();
        if (custom->toPlainText()!="din = 3") return;
        custom->redo();
        clear->click();
        if (custom->toPlainText()!="din = 3") return;
        only->setChecked(true);
        if (overrides->count()!=1 || overrides->currentText()!="din" || custom->toPlainText()!="din = 3") return;
        only->setChecked(false);
        if (overrides->count()!=2) return;
        overrides->setCurrentText("in_valid");
        zero->click();
        only->setChecked(true);
        if (overrides->count()!=2 || custom->toPlainText()!="din = 3\nin_valid = 1'b0") return;
        clear->click();
        if (!QTest::qWaitFor([&]{return overrides->count()==1;},800) ||
            overrides->itemText(0)!="din" || custom->toPlainText()!="din = 3") return;
        custom->undo();
        verified=QTest::qWaitFor([&]{return overrides->count()==2;},800) &&
                 custom->toPlainText()=="din = 3\nin_valid = 1'b0";
    },false);
    CHECK(!editCase(&w,item,QJsonObject{{"dut",dut}}) && verified && item==original);
    verified=false;
    inspect([&](QDialog* d){
        auto value=d->findChild<QLineEdit*>("overrideValue");
        auto set=d->findChild<QPushButton*>("overrideSet");
        auto error=d->findChild<QLabel*>("overrideError");
        auto custom=d->findChild<QPlainTextEdit*>("custom");
        if (!value || !set || !error || !custom) return;
        value->setText("65536");
        set->click();
        if (!error->isVisible() || custom->toPlainText()!="din = 3") return;
        value->setText("17");
        set->click();
        verified=custom->toPlainText()=="din = 16'd17";
    });
    CHECK(editCase(&w,item,QJsonObject{{"dut",dut}}) && verified &&
          item["custom"].toArray().first().toObject()["val"]=="16'd17");
    return 0;
}
