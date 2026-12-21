#include "gui/editor.hpp"
#include "core/condition_config.hpp"
#include "core/workbench.hpp"
#include "gui/stimulus_values.hpp"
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
    // Reuse the same names across projects and change only the parameter.
    // Width caches must follow the DUT snapshot, including unresolved bounds.
    {
        SignalWidths widths;
        QJsonObject dut{{"ports",QJsonArray{
            QJsonObject{{"name","bus"},{"text","input logic [W-1:0] bus"}},
            QJsonObject{{"name","valid"},{"text","input logic valid"}},
            QJsonObject{{"name","bus"},{"text","input logic bus"}}}}};
        for (const int bits:{0,16,8}) {
            if (bits) dut["params"]=QJsonArray{QJsonObject{{"name","W"},{"text",QString("parameter W = %1").arg(bits)}}};
            widths.reset(dut);
            CHECK(widths.width("bus")==bits && widths.width("bus")==signalWidth(dut,"bus"));
            CHECK(widths.width("valid")==1 && widths.width("missing")==0);
        }
        widths.reset({});
        CHECK(widths.width("bus")==0);
    }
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
    auto table=w.findChild<QTableView*>("grid");
    if (!table) table=w.findChild<QTableView*>();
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
    CHECK(portNames(QJsonObject{{"ports",QJsonArray{
        QJsonObject{{"name","ready_i"},{"direction","input"}},
        QJsonObject{{"name","clk"},{"direction","input"}},
        QJsonObject{{"name","out_valid"},{"direction","output"}},
        QJsonObject{{"name","vld2_i"},{"direction","input"}},
        QJsonObject{{"name","invalid_i"},{"direction","input"}},
        QJsonObject{{"name","vldReadyFlag"},{"direction","input"}},
        QJsonObject{{"name","in_VLD0"},{"direction","inout"}},
        QJsonObject{{"name","valid_i"},{"direction","input"}}}}},true)
        == QStringList({"vld2_i","vldReadyFlag","valid_i","ready_i","invalid_i"}));

    using namespace svut::conditions;
    const std::set<std::string> names{"in_valid","din"};
    CHECK(toSampling("beat.din[2] && in_valid === 1'b1",names)=="din[2] && in_valid === 1'b1");
    for (std::string_view expression:{"beat.beat_valid","vif.mon_cb.din","din()","din /*comment*/",
                                      "din++","din || )in_valid","din === 1'b2", "din == foo"})
        CHECK(!toSampling(expression,names));
    CHECK(toSampling("din inside {[0:31],16'hff}",names).has_value());
    const std::vector<Source> source{{"inc","in_valid"},{"skip"," "},{"same","beat.in_valid"},{"din","beat.din[2]"}};
    const auto combined=preview(source,names,"din[3]",false,Merge::both);
    CHECK(combined.empty==1 && combined.duplicates==1 && combined.ready &&
          combined.value=="(din[3]) && ((in_valid) || (din[2]))");
    CHECK(!preview(source,names,"din[3]",false,Merge::preserve).ready);
    CHECK(preview({{"unsafe","beat.beat_valid"}},names,"",true,Merge::replace).invalid=="unsafe");

    w.resize(1180,810);
    w.selectPage(Instructions);
    auto expression=w.findChild<QLineEdit*>("expression");
    auto candidates=w.findChild<QTableView*>("conditionPins");
    auto search=w.findChild<QLineEdit*>("conditionSearch");
    CHECK(expression && candidates && search && search->isVisible());
    CHECK(candidates->model()->index(0,0).data().toString()=="in_valid");
    CHECK(!candidates->model()->setData(candidates->model()->index(0,0),"illegal"));
    CHECK(!(candidates->model()->flags(candidates->model()->index(0,0))&Qt::ItemIsEditable));
    expression->setFocus();expression->selectAll();
    search->setText("din");
    const auto pinIndex=candidates->model()->index(0,0);
    CHECK(pinIndex.isValid() && pinIndex.data().toString()=="din");
    CHECK(QMetaObject::invokeMethod(candidates,"doubleClicked",Qt::DirectConnection,Q_ARG(QModelIndex,pinIndex.siblingAtColumn(1))));
    CHECK(expression->text()=="in_valid");
    CHECK(QMetaObject::invokeMethod(candidates,"doubleClicked",Qt::DirectConnection,Q_ARG(QModelIndex,pinIndex)));
    CHECK(expression->text()=="din" && cell(0,3)=="in_valid");
    expression->selectAll();button("conditionZero")->click();
    CHECK(expression->text()=="din == 16'd0" && sample->text()=="in_valid");
    button("conditionApply")->click();
    CHECK(cell(0,3)=="din == 16'd0" && sample->text()=="in_valid" && !app.activeModalWidget());
    history->undo();CHECK(cell(0,3)=="in_valid");

    w.selectPage(Ports);
    pick({"in_valid","din"});
    button("sampleSelection")->click();
    CHECK(w.currentPage()==Instructions && !app.activeModalWidget());
    button("samplingGroupOne")->click();
    auto mode=w.findChild<QComboBox*>("conditionMergeMode");
    auto generated=w.findChild<QPlainTextEdit*>("conditionGenerated");
    CHECK(mode && generated && !button("conditionApplyGeneration")->isEnabled());
    mode->setCurrentIndex(1);
    CHECK(generated->toPlainText().contains("in_valid === 1'b1") &&
          generated->toPlainText().contains("din == 16'd1"));
    button("conditionApplyGeneration")->click();
    CHECK(sample->text().contains("din == 16'd1") && cell(0,3)=="in_valid");
    history->undo();CHECK(sample->text()=="in_valid");
    search->setText("no_matching_signal");
    CHECK(!button("conditionZero")->isEnabled());

    w.selectPage(Stimulus);
    const auto select=[&](const QString& name){
        for(int row=0;row<table->model()->rowCount();++row) if (cell(row,0)==name) table->selectRow(row);
    };
    select("in_valid");
    auto previewWidget=w.findChild<QPlainTextEdit*>("constraintPreview");
    auto signal=w.findChild<QComboBox*>("stimSignal");
    CHECK(previewWidget && signal && signal->currentText()=="in_valid");
    button("stimOne")->click();
    CHECK(previewWidget->toPlainText()=="in_valid == 1'b1;" && cell(0,1)=="rand");
    button("stimApply")->click();
    CHECK(cell(0,1)=="fixed" && cell(0,2)=="1'b1");
    history->undo(); CHECK(cell(0,1)=="rand");
    button("stimProbability")->click();
    auto pct=w.findChild<QLineEdit*>("stimPercentage");
    CHECK(pct && pct->isVisible());
    pct->setText("101");
    CHECK(!button("stimApply")->isEnabled());
    pct->setText("90");
    CHECK(previewWidget->toPlainText()=="in_valid dist { 0 := 10, 1 := 90 };");
    button("stimApply")->click();
    CHECK(cell(0,1)=="dist" && cell(0,2)=="0:10, 1:90");
    history->undo();CHECK(cell(0,1)=="rand");
    select("din");
    CHECK(!button("stimProbability")->isEnabled());
    CHECK(signal->findText("in_valid")==-1);
    button("stimRange")->click();
    auto lower=w.findChild<QLineEdit*>("stimRangeLower");
    auto upper=w.findChild<QLineEdit*>("stimRangeUpper");
    CHECK(lower && upper && lower->isVisible());
    lower->setText("0");upper->setText("65536");
    CHECK(!button("stimApply")->isEnabled());
    upper->setText("127");
    CHECK(previewWidget->toPlainText()=="din inside {[0:127]};");
    button("stimApply")->click();
    CHECK(cell(1,1)=="inside" && cell(1,2)=="[0:127]");
    button("stimRange")->click();
    lower->setText("128");upper->setText("255");
    w.findChild<QComboBox*>("stimWriteMode")->setCurrentIndex(1);
    CHECK(previewWidget->toPlainText()=="din inside {[0:255]};");
    button("stimCancel")->click();
    CHECK(cell(1,2)=="[0:127]");
    history->undo();CHECK(cell(1,1)=="rand");
    CHECK(!portValue("256",8) && portValue("255",8)==QString("8'd255") &&
          portValue("0",1)==QString("1'b0") && portValue("1",0)==QString("1"));
    CHECK(stimulusPresets(9).last().value=="0, 1, 9'h1ff" && casePresets(2).first().value=="2'd2");
    CHECK(stimulus::range(8,"128","255","([0:127])")=="[0:255]");
    CHECK(stimulus::range(64,"0","18446744073709551615")=="[0:18446744073709551615]");
    CHECK(stimulus::weights(8,"255:7","([1:4]:2)")=="[1:4]:2, 255:7");
    bool overlap=false;
    try {(void)stimulus::weights(8,"4:7","([1:4]:2)");} catch (const std::exception&) {overlap=true;}
    CHECK(overlap && stimulus::probability(100).value=="1'b1");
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
    // Validate the actual workbench write path, not only the render helper.
    const auto protectedRoot=tmp.filePath("protected-stimulus");
    CHECK(QProcess::execute(QString::fromLocal8Bit(argv[1]),{"-f",QString::fromLocal8Bit(argv[2]),"-o",protectedRoot})==0);
    const auto txn=protectedRoot+"/tb/env/dut_txn.sv";
    const auto read=[&](const QString& path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return QByteArray{};
        return file.readAll();
    };
    auto before=read(txn);
    CHECK(before.contains("constraint c_user_custom {"));
    before.replace("constraint c_user_custom {","constraint c_user_custom {\n        din == 7; // preserve handwritten text");
    QFile sourceFile(txn);
    CHECK(sourceFile.open(QIODevice::WriteOnly|QIODevice::Truncate) && sourceFile.write(before)==before.size());
    sourceFile.close();
    const auto path=std::filesystem::path(protectedRoot.toStdString());
    const auto load=[&] {
        return QJsonDocument::fromJson(QByteArray::fromStdString(svut::edit_project(path,{}).document)).object();
    };
    auto existing=load();
    CHECK(existing.value("sync_meta")["stim_external"].toArray().contains("din"));
    auto gui=existing["gui"].toObject();
    auto savedRows=gui["stim"].toArray();
    savedRows.append(QJsonObject{{"sig","in_valid"},{"typ","dist"},{"val","0:10, 1:90"}});
    gui["stim"]=savedRows;existing["gui"]=gui;
    svut::EditRequest guarded;
    guarded.action=svut::EditAction::patch;
    guarded.keep_external_stimulus=true;
    guarded.write=true;
    guarded.document=QJsonDocument(existing).toJson(QJsonDocument::Compact).toStdString();
    CHECK(!svut::edit_project(path,guarded).changes.empty());
    const auto written=read(txn);
    CHECK(written.contains("        din == 7; // preserve handwritten text") &&
          written.contains("in_valid dist { 0 := 10, 1 := 90 };"));
    existing=load();
    guarded.document=QJsonDocument(existing).toJson(QJsonDocument::Compact).toStdString();
    CHECK(svut::edit_project(path,guarded).changes.empty() && read(txn)==written);
    gui=existing["gui"].toObject();savedRows=gui["stim"].toArray();
    for (qsizetype j=0;j<savedRows.size();++j) if (savedRows.at(j)["sig"]=="din") {
        auto changed=savedRows.at(j).toObject();changed["val"]="8";savedRows[j]=changed;
    }
    gui["stim"]=savedRows;existing["gui"]=gui;
    guarded.document=QJsonDocument(existing).toJson(QJsonDocument::Compact).toStdString();
    bool blocked=false;
    try {(void)svut::edit_project(path,guarded);} catch (const std::exception&) {blocked=true;}
    CHECK(blocked && read(txn)==written);
    return 0;
}
