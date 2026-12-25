#include "gui/case_form.hpp"
#include "core/workbench.hpp"
#include "gui/window.hpp"
#include "gui/studio.hpp"
#include "gui/editor.hpp"
#include <QtTest>
#include <QtWidgets>

#define CHECK(x) do { if(!(x)){qCritical() << __LINE__ << #x; return 1;} } while(false)
using namespace svut::desktop;

int main(int argc,char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid() && argc==3);
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.path()));
    QApplication app(argc,argv);
    const auto root=tmp.filePath("v4 testcase and RM");
    CHECK(QProcess::execute(QString::fromLocal8Bit(argv[1]),{"-f",QString::fromLocal8Bit(argv[2]),"-o",root})==0);

    const QByteArray draft=R"json({"gui":{"draft":true,"in_cond":"in_valid",
      "instrs":[{"name":"inc","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_01","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_02","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_03","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_04","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_05","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_06","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_07","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_08","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_09","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_10","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_11","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_12","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_13","beats":"1","lat":"2","cond":"in_valid"},
{"name":"inc_14","beats":"1","lat":"2","cond":"in_valid"}],
      "stim":[{"sig":"din","typ":"inside","val":"[0:55]"}],
      "cases":[{"name":"demo","kind":"inc","custom":[{"sig":"din","val":"3"}],
      "rm_code":"virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);\n\texp_txn.check_dout = 1'b1;\nendfunction"}]}})json";
    const auto config=root+"/ut_gui_config.json";
    QFile cfg(config);
    CHECK(cfg.open(QIODevice::WriteOnly) && cfg.write(draft)==draft.size());
    cfg.close();
    Window w;
    w.resize(1320,780);
    w.show();
    w.openProject(root);
    CHECK(QTest::qWaitFor([&]{return !w.loading() && w.project()==root;},10000));
    const auto mainTable=w.findChild<QTableView*>();
    const auto filter=w.findChild<QLineEdit*>("filter");
    const auto button=[&](const char* id){return w.findChild<QPushButton*>(id);};
    auto name=w.findChild<QLineEdit*>("caseName");
    auto kind=w.findChild<QComboBox*>("caseInstruction");
    auto pin=w.findChild<QComboBox*>("caseOverrideSignal");
    auto value=w.findChild<QLineEdit*>("caseOverrideValue");
    auto error=w.findChild<QLabel*>("caseFormError");
    auto origin=w.findChild<QLabel*>("caseRmSource");
    auto code=w.findChild<QPlainTextEdit*>("caseCode");
    auto form=w.findChild<QWidget*>("caseForm");
    CHECK(mainTable && filter && name && kind && pin && value && error && origin && code && form);
    const auto output=qEnvironmentVariable("SVUT_CASE_SCREENSHOTS");
    auto capture=[&](const QString& basename){
        if(output.isEmpty()) return true;
        QDir().mkpath(output);
        app.processEvents();
        return w.grab().save(QDir(output).filePath(basename+".png"));
    };
    w.selectPage(Cases);
    CHECK(mainTable->model()->rowCount()==2);
    const auto caseList=w.findChild<QWidget*>("caseListFrame");
    const auto caseCard=w.findChild<QWidget*>("caseRightCard");
    CHECK(caseList && caseCard && caseList->isVisible() && caseCard->isVisible());
    CHECK(QTest::qWaitFor([&]{return button("caseAddShortcut")->isVisible();},1000));
    QTest::mouseClick(button("caseAddShortcut"),Qt::LeftButton);
    CHECK(form->isVisible() && !QApplication::activeModalWidget());
    CHECK(button("caseAddSignal")->isVisible());
    CHECK(capture("v2-new-test-case"));
    name->setText("tc_sanity");
    kind->setCurrentText("inc");
    button("caseFormApply")->click();
    CHECK(error->text().contains("保留") && mainTable->model()->rowCount()==2);
    name->setText("TC_DEMO");
    button("caseFormApply")->click();
    CHECK(error->text().contains("同名") && mainTable->model()->rowCount()==2);
    name->setText("tc_cancelled");
    button("caseFormCancel")->click();
    CHECK(!form->isVisible() && mainTable->model()->rowCount()==2);

    filter->setText("demo");
    CHECK(QTest::qWaitFor([&]{return mainTable->model()->rowCount()==1;},2000));
    mainTable->selectRow(0);
    CHECK(code->isReadOnly() && !code->acceptDrops() && code->toPlainText().contains("\texp_txn.check_dout"));
    CHECK(button("caseTabValues")->isVisible() && button("caseTabPreview")->property("activeTab").toBool());
    button("caseTabValues")->click();
    app.processEvents();
    CHECK(form->isVisible() && button("caseTabValues")->isVisible() && button("caseTabPreview")->isVisible() &&
          button("caseTabValues")->property("activeTab").toBool() && !button("caseTabPreview")->property("activeTab").toBool());
    CHECK(!name->isVisible() && !kind->isVisible());
    CHECK(!button("caseFormApply")->isVisible() && !button("caseFormCancel")->isVisible());
    auto overrideVal=w.findChild<QLineEdit*>("caseOverrideValue");
    CHECK(overrideVal);
    overrideVal->setText("5");
    app.processEvents();
    CHECK(button("caseFormApply")->isVisible() && button("caseFormCancel")->isVisible());
    button("caseFormCancel")->click();
    app.processEvents();
    CHECK(form->isVisible() && !button("caseFormApply")->isVisible() && !button("caseFormCancel")->isVisible());
    // Issue 1 & 2: Applying edits on 自定义信号 must stay on the same tab (never jump to 参考模型),
    // keep case controls unblocked when clean, and allow deleting added custom signals.
    auto overridesTable=w.findChild<QTableWidget*>("caseLocalOverrides");
    CHECK(overridesTable);
    const int initialSignalRows=overridesTable->rowCount();
    pin->setCurrentText("in_valid");
    value->setText("1");
    button("caseOverrideSet")->click();
    app.processEvents();
    CHECK(overridesTable->rowCount()==initialSignalRows+1);
    CHECK(button("caseFormApply")->isVisible() && button("caseFormCancel")->isVisible());
    button("caseFormApply")->click();
    app.processEvents();
    CHECK(form->isVisible() && button("caseTabValues")->property("activeTab").toBool() &&
          !button("caseTabPreview")->property("activeTab").toBool());
    CHECK(!button("caseFormApply")->isVisible() && !button("caseFormCancel")->isVisible());
    CHECK(button("add")->isEnabled());
    CHECK(mainTable->model()->index(0,3).data().toString().contains("in_valid = 1'b1"));
    // Delete the added non-stim custom signal via inline 删除 button and apply (still staying on tab).
    QPushButton* deleteInValid=nullptr;
    for (auto* b:overridesTable->findChildren<QPushButton*>("caseInlineDelete")) {
        if (b->accessibleName().startsWith("in_valid ")) { deleteInValid=b; break; }
    }
    CHECK(deleteInValid && deleteInValid->isEnabled());
    deleteInValid->click();
    app.processEvents();
    CHECK(overridesTable->rowCount()==initialSignalRows);
    CHECK(button("caseFormApply")->isVisible());
    button("caseFormApply")->click();
    app.processEvents();
    CHECK(form->isVisible() && button("caseTabValues")->property("activeTab").toBool());
    CHECK(!mainTable->model()->index(0,3).data().toString().contains("in_valid"));
    // Delete stim-backed custom signal (din) via restore/delete button and verify it reverts to 继承, then re-set to 3.
    pin->setCurrentText("din");
    CHECK(button("caseOverrideRestore")->text()=="删除信号");
    button("caseOverrideRestore")->click();
    app.processEvents();
    button("caseFormApply")->click();
    app.processEvents();
    CHECK(form->isVisible() && !mainTable->model()->index(0,3).data().toString().contains("din ="));
    pin->setCurrentText("din");
    value->setText("3");
    button("caseOverrideSet")->click();
    button("caseFormApply")->click();
    app.processEvents();
    CHECK(form->isVisible() && mainTable->model()->index(0,3).data().toString().contains("din = 16'd3"));
    CHECK(capture("v2-case-custom-persistent-tabs"));
    button("caseTabPreview")->click();
    app.processEvents();
    CHECK(!form->isVisible() && button("caseTabValues")->isVisible() && button("caseTabPreview")->isVisible() &&
          !button("caseTabValues")->property("activeTab").toBool() && button("caseTabPreview")->property("activeTab").toBool());
    CHECK(capture("v2-case-rm-read-only"));
    const auto exact=code->toPlainText();
    const auto tab=code->tabStopDistance();
    code->selectAll();
    QApplication::clipboard()->setText("cannot-write");
    code->paste();
    CHECK(code->toPlainText()==exact && !origin->text().isEmpty());

    const auto mouse=[&](QWidget* target) {
        app.processEvents();
        if (!target || !target->isVisible() || !target->isEnabled()) return false;
        const auto point=target->rect().center();
        const auto global=target->mapToGlobal(point);
        auto* hit=QApplication::widgetAt(global);
        // The default stock Qt offscreen canvas may stop at x=800. Hit-test
        // against the real window's descendants in its off-canvas region;
        // the full-canvas capture run uses QApplication's global check.
        if (!hit && QGuiApplication::platformName()=="offscreen" && !w.screen()->geometry().contains(global))
            hit=w.childAt(w.mapFromGlobal(global));
        if (!target->visibleRegion().contains(point) || !hit ||
            (hit!=target && !target->isAncestorOf(hit))) return false;
        QTest::mouseClick(target,Qt::LeftButton,Qt::NoModifier,point);
        return true;
    };
    CHECK(mouse(button("caseRmJump")));
    CHECK(w.currentPage()==Instructions && !code->isReadOnly() && code->toPlainText()==exact &&
          code->tabStopDistance()==tab);
    CHECK(mainTable->model()->columnCount()==5);
    CHECK(!button("instructionRmPreview"));
    app.processEvents();
    for (const auto id:{"instructionRmApply","instructionRmDiscard"}) {
        const auto control=button(id);
        CHECK(control && control->isVisible() && control->visibleRegion().contains(control->rect()));
    }
    CHECK(capture("v2-instruction-rm-editor"));
    auto cursor=code->textCursor();
    cursor.movePosition(QTextCursor::End);
    code->setTextCursor(cursor);
    code->insertPlainText("\n// draft only");
    CHECK(button("instructionRmApply")->isEnabled());
    const auto tableGeometry=[&]{return QRect(mainTable->mapTo(&w,QPoint()),mainTable->size());};
    const auto notMoved=[](QRect a,QRect b){
        return qAbs(a.x()-b.x())<=2 && qAbs(a.y()-b.y())<=2 &&
            qAbs(a.width()-b.width())<=2 && qAbs(a.height()-b.height())<=2;
    };
    for (const auto size:{QSize(1320,780),QSize(800,560)}) {
        w.resize(size);
        app.processEvents();
        CHECK(mainTable->horizontalHeader()->visualIndex(4)==0);
        mainTable->selectionModel()->select(mainTable->model()->index(1,0),
            QItemSelectionModel::Select|QItemSelectionModel::Rows);
        mainTable->verticalScrollBar()->setValue(qMin(4,mainTable->verticalScrollBar()->maximum()));
        const auto geometry=tableGeometry();
        const auto originalRow=mainTable->currentIndex().siblingAtColumn(0).data().toString();
        const auto selected=mainTable->selectionModel()->selectedRows();
        const auto scroll=mainTable->verticalScrollBar()->value();
        // Small windows may reserve a scroll bar on the right, never remount or
        // resize the left list itself when switching the active work panel.
        for (int i=0;i<20;++i) {
            CHECK(mouse(button("instructionConditionsMode")));
            CHECK(notMoved(tableGeometry(),geometry) && !code->isVisible());
            CHECK(mouse(button("instructionRmMode")));
            if (!notMoved(tableGeometry(),geometry) || !code->isVisible() || code->isReadOnly()) qInfo()<<"mode check"<<size<<i<<geometry<<tableGeometry()<<code->isVisible()<<code->isReadOnly();
            CHECK(notMoved(tableGeometry(),geometry) && code->isVisible() && !code->isReadOnly());
            CHECK(mainTable->currentIndex().siblingAtColumn(0).data().toString()==originalRow);
            CHECK(mainTable->selectionModel()->selectedRows()==selected && mainTable->verticalScrollBar()->value()==scroll);
            CHECK(code->toPlainText()==exact+"\n// draft only");
        }
        CHECK(selected.size()==2 && scroll>0);
        CHECK(capture(QString("v2.1-instruction-rm-fixed-list-%1").arg(size.width())));
        qInfo()<<"S4 toggles"<<size<<"list"<<geometry<<"selection"<<selected.size()<<"scroll"<<scroll<<"20 passed";
    }
    w.resize(1320,780);
    app.processEvents();
    QTest::keyClick(code,Qt::Key_Z,Qt::ControlModifier);
    CHECK(code->toPlainText()==exact && !button("instructionRmApply")->isEnabled());
    code->insertPlainText("\n// draft only");
    CHECK(mouse(button("instructionRmApply")));
    CHECK(mouse(button("returnToCase")));
    CHECK(w.currentPage()==Cases && filter->text()=="demo" && mainTable->model()->rowCount()==1 &&
          mainTable->currentIndex().data().toString()=="demo" && code->isReadOnly() &&
          code->toPlainText()==exact+"\n// draft only");

    filter->clear();
    CHECK(QTest::qWaitFor([&]{return mainTable->model()->rowCount()==2;},2000));
    button("add")->click();
    name->setText("  TC_CARRY  ");
    kind->setCurrentText("inc");
    pin->setCurrentText("din");
    value->setText("65536");
    button("caseOverrideSet")->click();
    CHECK(error->text().contains("位宽"));
    value->setText("17");
    button("caseOverrideSet")->click();
    button("caseFormApply")->click();
    CHECK(!form->isVisible() && mainTable->model()->rowCount()==3);
    CHECK(mainTable->model()->index(2,0).data().toString()=="carry");
    CHECK(mainTable->model()->index(2,3).data().toString().contains("16'd17"));
    CHECK(mainTable->currentIndex().data().toString()=="carry");
    CHECK(mouse(button("caseRmJump")));
    CHECK(w.currentPage()==Instructions && code->isReadOnly() &&
          !button("instructionRmApply")->isEnabled());
    CHECK(w.findChild<QLabel*>("caseRmHint")->text().contains("多个模型定义"));

    w.selectPage(Cases);
    const auto carry=mainTable->model()->match(mainTable->model()->index(0,0),Qt::DisplayRole,"carry",1,Qt::MatchExactly);
    CHECK(carry.size()==1);
    mainTable->selectRow(carry.first().row());
    CHECK(mouse(button("deleteSelected")) && mainTable->model()->rowCount()==2);
    w.selectPage(Instructions);
    CHECK(mouse(button("returnToCase")));
    CHECK(w.currentPage()==Cases && !mainTable->currentIndex().isValid() && !mainTable->selectionModel()->hasSelection());

    CHECK(cfg.open(QIODevice::ReadOnly) && QJsonDocument::fromJson(cfg.readAll()).object().value("gui")["draft"].toBool());
    cfg.close();

    QJsonObject parent{{"origin","external"},{"inherited_values",QJsonObject{{"din","3"}}},
        {"parent_sources",QJsonObject{{"din",QJsonObject{{"class","parent_tc"}}}}}};
    QJsonObject item{{"name","tc_child"},{"kind","inc"},{"meta",parent},
        {"custom",QJsonArray{QJsonObject{{"sig","din"},{"val","9"}}}}};
    QJsonObject dut{{"ports",QJsonArray{
        QJsonObject{{"name","din"},{"direction","input"},{"text","input logic [15:0] din"}}}}};
    CaseForm isolated;
    QJsonObject restored;
    isolated.apply=[&](const auto& result){restored=result;};
    isolated.begin(item,QJsonObject{{"dut",dut}},false);
    isolated.findChild<QComboBox*>("caseOverrideSignal")->setCurrentText("din");
    isolated.findChild<QPushButton*>("caseOverrideRestore")->click();
    isolated.findChild<QPushButton*>("caseFormApply")->click();
    CHECK(restored["custom"].toArray().first().toObject()["val"]=="3");

    const auto checkedRoot=tmp.filePath("checked regression rows");
    CHECK(QProcess::execute(QString::fromLocal8Bit(argv[1]),{"-f",QString::fromLocal8Bit(argv[2]),"-o",checkedRoot})==0);
    QFile extra(checkedRoot+"/tb/tests/tc_manual.sv");
    const QByteArray manual="class tc_manual extends base_test;\n"
                            "  `DUT_REGISTER_TEST(tc_manual)\nendclass\n";
    CHECK(extra.open(QIODevice::WriteOnly) && extra.write(manual)==manual.size());
    extra.close();
    Window checked;
    checked.resize(1240,760);
    checked.show();
    checked.openProject(checkedRoot);
    CHECK(QTest::qWaitFor([&]{return !checked.loading() && checked.project()==checkedRoot;},10000));
    checked.selectPage(Cases);
    auto checkedTable=checked.findChild<QTableView*>();
    auto checkedFilter=checked.findChild<QLineEdit*>("filter");
    auto hidden=checked.findChild<QPushButton*>("clearHiddenCases");
    auto reg=checked.findChild<QPushButton*>("runSelectedCases");
    CHECK(checkedTable && checkedFilter && hidden && reg && checkedTable->model()->rowCount()==2);
    auto mouseCheck=[&](int row) {
        const auto index=checkedTable->model()->index(row,4);
        if(!index.isValid() || !index.flags().testFlag(Qt::ItemIsUserCheckable)) return false;
        checkedTable->scrollTo(index);
        app.processEvents();
        QStyleOptionViewItem option;
        option.initFrom(checkedTable);
        option.rect=checkedTable->visualRect(index);
        option.features|=QStyleOptionViewItem::HasCheckIndicator;
        const auto point=checkedTable->style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator,&option,checkedTable).center();
        if(!checkedTable->viewport()->rect().contains(point)) return false;
        QTest::mouseClick(checkedTable->viewport(),Qt::LeftButton,Qt::NoModifier,point);
        return index.data(Qt::CheckStateRole).toInt()==Qt::Checked;
    };
    CHECK(mouseCheck(0) && mouseCheck(1) && reg->text().contains("(2)"));
    CHECK(checked.findChild<QWidget*>("caseBatchSettings")->isVisible() &&
          checked.findChild<QPushButton*>("caseBatchOptions")->isEnabled());
    checkedFilter->setText("manual");
    CHECK(QTest::qWaitFor([&]{return checkedTable->model()->rowCount()==1;},2000));
    CHECK(hidden->text().contains("(1)"));
    CHECK(QTest::qWaitFor([&]{return hidden->isVisible();},1000));
    CHECK(!reg->isEnabled());
    CHECK(!checked.findChild<QPushButton*>("caseBatchOptions")->isEnabled());
    checked.selectPage(Instructions);
    checked.selectPage(Cases);
    checkedFilter->setText("manual");
    CHECK(QTest::qWaitFor([&]{return checkedTable->model()->rowCount()==1;},2000));
    CHECK(QTest::qWaitFor([&]{return hidden->isVisible();},1000));
    CHECK(checkedTable->model()->index(0,4).data(Qt::CheckStateRole).toInt()==Qt::Checked);
    hidden->click();
    CHECK(QTest::qWaitFor([&]{return !hidden->isVisible();},1000) && reg->text().contains("(1)"));
    checkedFilter->clear();
    CHECK(QTest::qWaitFor([&]{return checkedTable->model()->rowCount()==2;},2000));
    CHECK(checkedTable->model()->rowCount()==2 &&
          checkedTable->model()->index(0,4).data(Qt::CheckStateRole).toInt()==Qt::Unchecked &&
          checkedTable->model()->index(1,4).data(Qt::CheckStateRole).toInt()==Qt::Checked);
    CHECK(mouseCheck(0));
    checked.findChild<QPushButton*>("caseBatchOptions")->click();
    auto configured=checked.findChild<QLineEdit*>("cases");
    auto target=checked.findChild<QComboBox*>("target");
    CHECK(checked.currentPage()==Regression && configured && target &&
          target->currentText()=="regress" && configured->text().contains("tc_sanity") &&
          configured->text().contains("tc_manual") && !checked.loading());
    // The active handwritten registration must not open either reuse
    // action when the form is otherwise valid.
    auto protectedDocument=QJsonDocument::fromJson(QByteArray::fromStdString(
        svut::edit_project(checkedRoot.toStdString(),{}).document)).object();
    auto protectedGui=protectedDocument.value("gui").toObject();
    protectedGui["instrs"]=QJsonArray{QJsonObject{{"name","inc"},{"beats","1"},{"lat","2"},{"cond","in_valid"}}};
    protectedDocument["gui"]=protectedGui;
    svut::EditRequest createInstruction;
    createInstruction.action=svut::EditAction::patch;
    createInstruction.document=QJsonDocument(protectedDocument).toJson().toStdString();
    createInstruction.write=true;
    svut::edit_project(checkedRoot.toStdString(),createInstruction);
    Window protectedWindow;
    protectedWindow.resize(1320,780);
    protectedWindow.show();
    protectedWindow.openProject(checkedRoot);
    CHECK(QTest::qWaitFor([&]{return !protectedWindow.loading() && protectedWindow.project()==checkedRoot;},10000));
    protectedWindow.selectPage(Cases);
    const auto indexBefore=protectedWindow.observedCaseIdentities();
    CHECK(!indexBefore.value("tc_manual").toObject().isEmpty());
    auto protectedButton=[&](const char* id){return protectedWindow.findChild<QPushButton*>(id);};
    QTest::mouseClick(protectedButton("caseAddShortcut"),Qt::LeftButton);
    protectedWindow.findChild<QLineEdit*>("caseName")->setText("TC_MANUAL");
    auto protectedKind=protectedWindow.findChild<QComboBox*>("caseInstruction");
    protectedKind->setCurrentText("inc");
    CHECK(protectedKind->currentText()=="inc");
    QTest::mouseClick(protectedButton("caseFormApply"),Qt::LeftButton);
    CHECK(!protectedButton("caseRebuildFromForm")->isVisible() && !protectedButton("caseRestoreOriginal")->isVisible());
    CHECK(!protectedWindow.findChild<QLabel*>("caseFormError")->text().isEmpty());
    QTest::mouseClick(protectedButton("caseFormCancel"),Qt::LeftButton);
    CHECK(protectedWindow.observedCaseIdentities()==indexBefore);
    // Full-cell click on Cases col 4 must toggle the regression checkbox, and
    // clicking caseTabPreview must cleanly restore the read-only RM preview.
    auto* pTable=protectedWindow.findChild<QTableView*>();
    CHECK(pTable && pTable->model()->rowCount()>0);
    const auto pIdx=pTable->model()->index(0,4);
    const auto pRect=pTable->visualRect(pIdx);
    const auto pOff=QPoint(pRect.right()-4,pRect.center().y());
    const int beforeToggle=pIdx.data(Qt::CheckStateRole).toInt();
    QTest::mouseClick(pTable->viewport(),Qt::LeftButton,Qt::NoModifier,pOff);
    CHECK(pIdx.data(Qt::CheckStateRole).toInt()!=beforeToggle);
    QTest::mouseClick(pTable->viewport(),Qt::LeftButton,Qt::NoModifier,pRect.center());
    CHECK(pIdx.data(Qt::CheckStateRole).toInt()==beforeToggle);
    return 0;
}
