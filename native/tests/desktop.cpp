#include "ux03_visible_paths.hpp"
#include "ux02_visible_routes.hpp"
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtWidgets>
#include <QTest>
#include <QAbstractItemModelTester>

#define CHECK(condition) do { if (!(condition)) { qCritical() << __LINE__ << #condition; return 1; } } while(false)
// Same workload and timing boundaries as bench_desktop.py.
int benchmark(const QString& root) {
    svut::desktop::Window window;
    window.show();
    window.openProject(root);
    CHECK(QTest::qWaitFor([&]{return !window.loading();},30000));
    auto table=window.findChild<QTableView*>();
    auto model=table->model();
    window.selectPage(svut::desktop::Ports);
    QApplication::processEvents();
    CHECK(window.currentPage()==svut::desktop::Ports && window.isVisible() && table->isVisible() && window.windowHandle()->isExposed());
    auto filter=window.findChild<QLineEdit*>("filter");
    const int count=model->rowCount();
    CHECK(count>=100 && model->index(0,0).data().toString()=="data_0");
    CHECK(model->index(count-1,0).data().toString()=="data_"+QString::number(count-1));
    auto measure=[](const char* name,auto fn) {
        QList<double> ms;
        for (int i=0;i<21;++i) {
            QElapsedTimer clock;
            clock.start();
            fn(i);
            QApplication::processEvents();
            QApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);
            ms<<clock.nsecsElapsed()/1e6;
        }
        std::sort(ms.begin(),ms.end());
        qInfo()<<"Qt"<<name<<ms[10]<<ms[19];
    };
    measure("filter",[&](int i){filter->setText("data_"+QString::number(i%10));});
    CHECK(model->rowCount()==1);
    QElapsedTimer activation;
    activation.start();
    window.selectPage(svut::desktop::Stimulus);
    QApplication::processEvents();
    qInfo()<<"Qt stimulus page"<<activation.elapsed();
    CHECK(window.currentPage()==svut::desktop::Stimulus && table->isVisible() && model->rowCount()==count);
    table->selectRow(0);
    auto* constraint=window.findChild<QLineEdit*>("constraintValue");
    auto* apply=window.findChild<QPushButton*>("stimApply");
    CHECK(constraint && apply && constraint->isVisible());
    measure("edit",[&](int i){
        constraint->setFocus();
        constraint->selectAll();
        QTest::keyClicks(constraint,QString::number(i+1));
        if (apply->isEnabled()) apply->click();
    });
    const auto result=model->index(0,2).data().toString();
    CHECK(result=="21" || result.endsWith("'d21"));
    CHECK(ux02_routes::reviewAction(window)&&ux02_routes::reviewAction(window)->isEnabled());
    return 0;
}


int rmIdentity(const QString& root) {
    QFile file(root+"/tb/tests/tc_inc_demo.sv");
    CHECK(file.open(QIODevice::WriteOnly));
    file.write(R"sv(// GUI-GENERATED-TESTCASE (ut_gui)
class inc_demo_dut_rm_comb extends dut_rm_comb;
    virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);
        exp_txn.dout = in_txn.din + 1'b1;
    endfunction
endclass
class tc_inc_demo extends base_test;
    `DUT_REGISTER_TEST(tc_inc_demo)
    virtual function void build();
        inc_demo_dut_rm_comb model;
        model = new("demo");
        env.add_rm(model, '{"inc"});
    endfunction
endclass
)sv");
    file.close();
    svut::desktop::Window window;
    window.show();
    window.openProject(root);
    CHECK(QTest::qWaitFor([&]{return !window.loading();},5000) && window.project()==root);
    window.selectPage(svut::desktop::Cases);
    auto table=window.findChild<QTableView*>();
    auto details=window.findChild<QPlainTextEdit*>("rowDetails");
    CHECK(table->model()->rowCount()==2);
    table->selectRow(1);
    const auto managed=details->toPlainText();
    for (auto value:{"tc_inc_demo","dut_rm_comb","inc_demo_dut_rm_comb","tb/tests/tc_inc_demo.sv","tb/env/dut_rm.sv"})
        CHECK(managed.contains(value));
    table->selectRow(0);
    const auto builtin=details->toPlainText();
    CHECK(builtin.contains("tc_sanity") && !builtin.contains("inc_demo"));
    CHECK(builtin.contains("RM 实现类\ndut_rm_comb") && builtin.contains("计算方法继承自\ndut_rm_base"));
    table->selectRow(1);
    CHECK(details->toPlainText()==managed);
    window.findChild<QAction*>("copyConfig")->trigger();
    CHECK(!QApplication::clipboard()->text().contains("_case_identities"));
    CHECK(table->model()->setData(table->model()->index(1,0),"unsynced"));
    CHECK(details->toPlainText().contains("未识别") && !details->toPlainText().contains("inc_demo"));
    window.findChild<QUndoStack*>()->undo();
    CHECK(details->toPlainText()==managed && !QFile::exists(root+"/ut_gui_config.json"));
    return 0;
}

int main(int argc,char** argv) {
    QApplication app(argc,argv);
    const auto args=app.arguments();
    if (args.size()==3 && args.at(1)=="--bench") return benchmark(args.at(2));
    const bool checkIdentity=args.size()==4 && args.at(3)=="--rm-identity";
    CHECK(args.size()==3 || checkIdentity);
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const auto root=tmp.filePath("工程 demo");
    CHECK(QProcess::execute(args[1],{"-f",args[2],"-o",root})==0);
    if (checkIdentity) return rmIdentity(root);
    svut::desktop::Window window;
    window.show();
    auto nav=window.findChild<QListWidget*>();
    auto table=window.findChild<QTableView*>();
    auto filter=window.findChild<QLineEdit*>("filter");
    auto status=window.findChild<QLabel*>("status");
    auto details=window.findChild<QPlainTextEdit*>("rowDetails");
    auto model=table->model();
    QAbstractItemModelTester tester(model,QAbstractItemModelTester::FailureReportingMode::Fatal);
    auto wait=[&]{ return QTest::qWaitFor([&]{return !window.loading();},10000); };
    CHECK(nav->count()==14 && model->rowCount()==0);
    CHECK(window.currentPage()==svut::desktop::Overview);
    window.openProject(root);
    CHECK(wait() && window.project()==root);
    CHECK(!QFile::exists(root+"/ut_gui_config.json"));
    CHECK(window.currentPage()==svut::desktop::Overview);
    window.selectPage(svut::desktop::Ports);
    CHECK(model->rowCount()==5 && model->columnCount()==5);
    CHECK(!model->flags(model->index(0,0)).testFlag(Qt::ItemIsEditable));
    QTest::qWait(120);
    const auto shot=qEnvironmentVariable("SVUT_SCREENSHOT");
    if (!shot.isEmpty()) CHECK(window.grab().save(shot));
    QTest::keyClicks(filter,"DIN");
    CHECK(model->rowCount()==1 && details->toPlainText().contains("din"));
    filter->setText("no-match");
    CHECK(model->rowCount()==0 && !details->toPlainText().contains("din"));
    const auto clearQuery=filter->actions().constFirst();
    CHECK(clearQuery->isVisible() && clearQuery->isEnabled() && !clearQuery->icon().isNull());
    clearQuery->trigger();
    CHECK(filter->text().isEmpty() && clearQuery->isVisible() && !clearQuery->isEnabled() && model->rowCount()==5);
    table->selectRow(2);
    details->selectAll();
    table->selectRow(3);
    CHECK(details->toPlainText().endsWith("din") && !details->textCursor().hasSelection());
    CHECK(!details->document()->isUndoAvailable());
    table->sortByColumn(0,Qt::DescendingOrder);
    CHECK(model->index(0,0).data().toString()=="rst_n");
    window.resize(800,560);
    app.processEvents();
    const QStringList order{"工程概览","DUT 端口","参数","回写审阅","指令与采样","随机激励","测试用例","运行与结果","回归历史","覆盖与波形"};
    const QStringList groups{"工程","工程","工程","工程","用例与检查","用例与检查","用例与检查","运行","结果","结果"};
    auto heading=window.findChild<QLabel*>("heading");
    CHECK(!nav->isVisible());
    window.activateWindow();
    CHECK(QTest::qWaitForWindowActive(&window));
    QTest::keyClick(&window,Qt::Key_B,Qt::ControlModifier);
    CHECK(QTest::qWaitFor([&]{return nav->isVisible();}));
    const auto overview=ux02_routes::leaf(nav,svut::desktop::Overview);CHECK(overview);
    nav->setFocus();QTest::keyClick(nav,Qt::Key_Home);
    for (int i=0;i<order.size();++i) {
        if (i) QTest::keyClick(nav,Qt::Key_Down);
        app.processEvents();
        CHECK(nav->currentItem()->flags().testFlag(Qt::ItemIsSelectable));
        if(nav->currentItem()->text()!=order[i])qInfo()<<"UX02 navigation key order"<<i<<"expected"<<order[i]<<"actual"<<nav->currentItem()->text()<<"row"<<nav->currentRow()<<"heading"<<heading->text();
        CHECK(nav->currentItem()->text()==order[i]);
        CHECK(heading->text()==order[i] || (i==9&&window.currentPage()==svut::desktop::Regression));
        CHECK(nav->currentItem()->data(Qt::AccessibleDescriptionRole).toString().startsWith(groups[i]));
        CHECK(nav->viewport()->rect().contains(nav->visualItemRect(nav->currentItem())));
        if (i==6) CHECK(model->index(0,0).data().toString()=="tc_sanity");
    }
    nav->setFocus();QTest::keyClick(nav,Qt::Key_B,Qt::ControlModifier);
    CHECK(QTest::qWaitFor([&]{return !nav->isVisible();}));
    QTest::keyClick(&window,Qt::Key_B,Qt::ControlModifier);
    CHECK(QTest::qWaitFor([&]{return nav->isVisible();}));
    CHECK(window.currentPage()==svut::desktop::Regression && nav->currentItem()->data(Qt::UserRole+4).toInt()==5);
    CHECK(nav->viewport()->rect().contains(nav->visualItemRect(nav->currentItem())));
    QTest::keyClick(&window,Qt::Key_F,Qt::ControlModifier);
    CHECK(window.currentPage()==svut::desktop::Regression && !filter->hasFocus());
    CHECK(ux02_routes::nav(window,svut::desktop::Ports));
    QTest::keyClick(&window,Qt::Key_F,Qt::ControlModifier);
    CHECK(filter->hasFocus() && window.currentPage()==svut::desktop::Ports);
    nav->setFocus();QTest::keyClick(nav,Qt::Key_Home);app.processEvents();
    CHECK(nav->verticalScrollBar()->value()==0 && window.currentPage()==svut::desktop::Overview);
    QListWidgetItem* section=nullptr;for(int i=0;i<nav->count();++i)if(nav->item(i)->text()=="用例与检查"&&!nav->item(i)->flags().testFlag(Qt::ItemIsSelectable))section=nav->item(i);
    CHECK(section);
    nav->scrollToItem(section);app.processEvents();QTest::mouseClick(nav->viewport(),Qt::LeftButton,{},nav->visualItemRect(section).center());
    CHECK(window.currentPage()==svut::desktop::Overview);
    CHECK(ux02_routes::nav(window,svut::desktop::Instructions));
    nav->setFocus();QTest::keyClick(nav,Qt::Key_Up);
    CHECK(window.currentPage()==svut::desktop::Review);
    CHECK(ux02_routes::nav(window,svut::desktop::Parameters));
    CHECK(model->index(0,0).data().toString()=="W");
    window.openProject(tmp.filePath("missing"));
    CHECK(wait() && window.project()==root && status->text().contains("失败"));
    CHECK(model->index(0,0).data().toString()=="W");
    QFile cfg(root+"/ut_gui_config.json");
    CHECK(cfg.open(QIODevice::WriteOnly));
    cfg.write(R"({"gui":{"draft":true,"instrs":[{"name":"add"}],"cases":[{"name":"sample","kind":"add"}],
                  "stim":[{"sig":"din","typ":"fixed","val":"1"}],"run":{"seed":"42"}}})");
    cfg.close();
    window.openProject(root);
    CHECK(wait() && status->text().contains("待回写"));
    window.selectPage(svut::desktop::Instructions);
    CHECK(model->index(0,0).data().toString()=="add");
    window.selectPage(svut::desktop::Stimulus);
    CHECK(model->index(0,2).data().toString()=="1");
    window.selectPage(svut::desktop::Cases);
    CHECK(model->rowCount()==2);
    window.selectPage(svut::desktop::Regression);
    CHECK(model->index(0,1).data().toString()=="42");
    CHECK(!window.grab().isNull());
    auto button=[&](const char* name){ return window.findChild<QPushButton*>(name); };
    auto content=[](const QString& file){
        QFile f(file);
        if (!f.open(QIODevice::ReadOnly)) return QByteArray();
        return f.readAll();
    };
    auto history=window.findChild<QUndoStack*>();
    auto sample=window.findChild<QLineEdit*>("sampling");
    const auto proto=root+"/tb/env/dut_protocol.sv";
    const auto original=content(proto);
    {
        auto editor=window.findChild<QAction*>("scenarioEditor");
        CHECK(editor&&history&&ux02_routes::nav(window,svut::desktop::Stimulus)&&editor->isEnabled());
        const int index=history->index();
        const auto config=content(root+"/ut_gui_config.json");
        bool opened=false;
        QTimer closeEditor;
        QObject::connect(&closeEditor,&QTimer::timeout,&window,[&]{
            if (auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                opened=dialog->parentWidget()==&window && dialog->objectName()=="scenarioEditorDialog";
                if(opened){auto* close=dialog->findChild<QPushButton*>("scenarioClose");
                    if(close&&close->isVisible()&&close->isEnabled())QTest::mouseClick(close,Qt::LeftButton);
                }
            }
        });
        closeEditor.start(50);
        CHECK(ux02_routes::action(window,-1,"scenarioEditor"));
        closeEditor.stop();
        CHECK(opened && window.currentPage()==svut::desktop::Stimulus && window.project()==root);
        CHECK(history->index()==index && config==content(root+"/ut_gui_config.json") && content(proto)==original);
        qInfo()<<"S08 actual scenario owner-zone menu, draft, page and undo isolation PASS";
    }
    CHECK(ux02_routes::nav(window,svut::desktop::Regression,3));
    window.resize(1180,810);
    app.processEvents();
    CHECK(window.findChild<QLabel*>("version")->text().contains("待回写"));
    CHECK(window.findChild<QMenu*>("projectMenu")->actions().size()>=8);
    const auto height=table->verticalHeader()->defaultSectionSize();
    button("density")->click();
    CHECK(table->verticalHeader()->defaultSectionSize()!=height);
    button("density")->click();
    auto side=window.findChild<QFrame*>("inspector");
    const auto runSurface=window.findChild<QWidget*>("runPage");
    CHECK(side && !side->isVisible() && runSurface && runSurface->isVisible());
    window.selectPage(svut::desktop::Ports);
    CHECK(side->isVisible());
    button("toggleInfo")->click();
    CHECK(!side->isVisible());
    button("toggleInfo")->click();
    auto version=window.findChild<QLabel*>("version");
    const int currentPage=nav->currentRow();
    for (int i=0;i<3;++i) {
        button("theme")->click();
        app.processEvents();
        CHECK(nav->currentRow()==currentPage && version->text().contains("待回写"));
        const auto pixels=version->grab().toImage();
        const bool dark=pixels.pixelColor(0,0).lightness()<128;
        CHECK(version->palette().color(QPalette::WindowText)==QColor(dark?"#FBBF24":"#B45309"));
    }
    window.selectPage(svut::desktop::Instructions);
    auto wave=window.findChild<QWidget*>("timingView");
    auto timingToggle=button("configAuxAction");
    CHECK(timingToggle && timingToggle->isVisible() && wave && !wave->isVisible());
    QTest::mouseClick(timingToggle,Qt::LeftButton);
    CHECK(wave->isVisible());
    CHECK(model->setData(model->index(0,1),"2"));
    CHECK(model->setData(model->index(0,2),"1 3 5"));
    QTest::keyClick(wave,Qt::Key_Right);
    CHECK(wave->accessibleDescription().contains("1 3 5") && !wave->grab().isNull());
    CHECK(wave->accessibleDescription().contains("尾拍") &&
          wave->accessibleDescription().contains("计划输出 #0"));
    QTest::keyClick(wave,Qt::Key_End);
    CHECK(wave->accessibleDescription().contains("T5") &&
          wave->accessibleDescription().contains("计划输出 #2"));
    QTest::mouseClick(timingToggle,Qt::LeftButton);
    CHECK(!wave->isVisible());
    history->undo();
    history->undo();
    CHECK(model->setData(model->index(0,3),"beat.din[2]"));
    CHECK(wave->accessibleDescription().contains("自定义首拍"));
    table->selectRow(0);
    button("merge")->click();
    window.findChild<QComboBox*>("conditionMergeMode")->setCurrentIndex(1);
    CHECK(button("conditionApplyGeneration")->isEnabled());
    button("conditionApplyGeneration")->click();
    CHECK(sample->text()=="din[2]");
    history->undo();
    history->undo();
    CHECK(history->isClean());
    // The old test directly clicked the hidden Ports batch implementation.
    // Exercise the actual single-signal user route before exercising the
    // batch modal through its visible owner-zone menu on the same signal.
    // The earlier medium-width geometry test may intentionally resize the
    // window beyond the default 800px QPA screen. Here put a real user
    // viewport entirely on the actual screen before hit-testing inputs.
    const auto actualScreen=window.screen()->availableGeometry();
    const auto originalTestSize=window.size();const auto originalTestPos=window.pos();
    const bool compactActual=!actualScreen.contains(window.frameGeometry());
    if(compactActual){
        window.resize(qMin(window.width(),actualScreen.width()-16),qMin(window.height(),actualScreen.height()-44));
        window.move(actualScreen.topLeft()+QPoint(4,4));
        CHECK(QTest::qWaitFor([&]{return actualScreen.contains(window.frameGeometry());},2000));
    }
    CHECK(ux02_routes::nav(window,svut::desktop::Ports));
    CHECK(ux03_routes::enterText(filter,"din"));
    auto selectDin=[&]{
        for(int row=0;row<model->rowCount();++row){
            const auto ix=model->index(row,0);
            if(ix.data().toString()!="din")continue;
            table->scrollTo(ix,QAbstractItemView::EnsureVisible);QTest::qWait(30);
            // The actual form apply can leave the shared page scrolled to
            // the editor. Reveal the row through the real ancestor scroll
            // area before returning to the table; never select a hidden row.
            for(auto* parent=table->parentWidget();parent;parent=parent->parentWidget()){
                if(auto* scroll=qobject_cast<QScrollArea*>(parent);scroll&&scroll->widget()){
                    const auto target=table->viewport()->mapTo(scroll->widget(),table->visualRect(ix).center());
                    scroll->ensureVisible(target.x(),target.y(),8,8);QTest::qWait(20);
                }
            }
            const auto point=table->visualRect(ix).center();
            if(table->indexAt(point)!=ix||!ux02_routes::hit(table->viewport(),point)){
                qWarning()<<"actual din row not hit"<<window.currentPage()<<table->isVisible()<<point
                    <<table->viewport()->visibleRegion()<<table->viewport()->mapToGlobal(point);
                return false;
            }
            QTest::mouseClick(table->viewport(),Qt::LeftButton,{},point);
            return table->currentIndex().siblingAtColumn(0).data().toString()=="din"&&table->selectionModel()->selectedRows().size()==1;
        }
        return false;
    };
    CHECK(selectDin()&&ux02_routes::mouse(button("portStimulus")));
    CHECK(QTest::qWaitFor([&]{return window.currentPage()==svut::desktop::Stimulus&&
        window.findChild<QWidget*>("stimQuick")->isVisible();},3000));
    CHECK(selectDin());
    auto* editor=window.findChild<QWidget*>("stimQuick");
    auto* singleKind=editor->findChild<QComboBox*>("constraintKind");
    auto* singleValue=editor->findChild<QLineEdit*>("constraintValue");
    auto* singleApply=editor->findChild<QPushButton*>("stimApply");
    auto* singleSignal=editor->findChild<QComboBox*>("stimSignal");
    const auto priorValue=model->index(0,2).data().toString();
    const int batchBaseline=history->index();
    CHECK(singleSignal&&singleSignal->currentText()=="din"&&singleKind&&singleKind->isVisible()&&singleKind->currentText()=="fixed");
    CHECK(singleValue&&singleApply&&ux03_routes::enterText(singleValue,"0x29"));
    CHECK(ux02_routes::mouse(singleApply));
    CHECK(model->index(0,2).data().toString()=="'h29"&&history->index()==batchBaseline+1);
    CHECK(selectDin());QTest::keyClick(table,Qt::Key_Z,Qt::ControlModifier);
    CHECK(QTest::qWaitFor([&]{return history->index()==batchBaseline&&model->index(0,2).data().toString()==priorValue;},3000));
    qInfo()<<"DUT single signal visible route, typed literal and single keyboard undo PASS";

    CHECK(selectDin());
    bool openedBatch=false,submittedBatch=false;QString batchPreview,batchProblem;
    QTimer batchDriver;batchDriver.setInterval(20);
    QObject::connect(&batchDriver,&QTimer::timeout,&window,[&]{
        auto* dialog=qobject_cast<QDialog*>(app.activeModalWidget());
        if(!dialog)return;
        auto* kind=dialog->findChild<QComboBox*>("constraintKind");
        auto* value=dialog->findChild<QLineEdit*>("constraintValue");
        auto* buttons=dialog->findChild<QDialogButtonBox*>();
        if(!kind||!value||!buttons)return;
        openedBatch=true;batchDriver.stop();
        if(!QTest::qWaitForWindowExposed(dialog)||!kind->isVisible()||kind->currentText()!="fixed"||
           !ux03_routes::enterText(value,"0x2a")){
            batchProblem="Batch input or fixed type not physically reachable";dialog->reject();return;
        }
        auto* preview=dialog->findChild<QPlainTextEdit*>("constraintPreview");
        if(preview)batchPreview=preview->toPlainText();
        auto* ok=buttons->button(QDialogButtonBox::Ok);
        if(!ok||!ok->isEnabled()||!ux02_routes::mouse(ok)){batchProblem="Batch submit unavailable";dialog->reject();return;}
        submittedBatch=true;
    });
    batchDriver.start();
    CHECK(ux02_routes::action(window,-1,"inputDriveAction"));
    batchDriver.stop();
    qInfo()<<"actual Stimulus owner-zone batch modal"<<openedBatch<<submittedBatch<<"preview"<<batchPreview<<"problem"<<batchProblem
        <<"status"<<status->text()<<"page"<<window.currentPage()<<"data"<<model->index(0,2).data();
    CHECK(openedBatch&&submittedBatch&&batchProblem.isEmpty()&&batchPreview.contains("'h2a"));
    CHECK(window.currentPage()==svut::desktop::Stimulus && model->index(0,2).data().toString()=="'h2a"&&history->index()==batchBaseline+1);
    CHECK(selectDin());
    auto* constraint=window.findChild<QLineEdit*>("constraintValue");
    CHECK(constraint && constraint->isVisible() && constraint->isEnabled());
    CHECK(!model->setData(model->index(0,2),"bad;"));
    constraint->setFocus();
    constraint->selectAll();
    QTest::keyClicks(constraint,"bad;");
    CHECK(!button("stimApply")->isEnabled() && model->index(0,2).data().toString()=="'h2a");
    CHECK(ux02_routes::review(window));
    CHECK(window.currentPage()==svut::desktop::Review && !app.activeModalWidget());
    auto* jumpInput=button("reviewJumpInput");
    CHECK(jumpInput && jumpInput->isVisible() && jumpInput->isEnabled());
    QTest::mouseClick(jumpInput,Qt::LeftButton);
    CHECK(window.currentPage()==svut::desktop::Stimulus && constraint->text()=="bad;");
    auto* stimulusScroll=window.findChild<QScrollArea*>("configSurface");
    if (stimulusScroll) stimulusScroll->ensureWidgetVisible(button("stimCancel"));
    app.processEvents();
    QTest::mouseClick(button("stimCancel"),Qt::LeftButton);
    CHECK(constraint->text()=="'h2a" && model->index(0,2).data().toString()=="'h2a" && ux02_routes::reviewAction(window)->isEnabled());
    history->undo();
    CHECK(history->isClean() && model->index(0,2).data().toString()=="1");
    // Resume the original unrelated review/layout fixture at its own
    // requested size after the real physically bounded input transaction.
    if(compactActual){window.resize(originalTestSize);window.move(originalTestPos);QApplication::processEvents();}
    table->selectRow(0);
    auto* zero=button("stimZero");
    CHECK(zero && zero->isVisible() && zero->isEnabled());
    if (stimulusScroll) stimulusScroll->ensureWidgetVisible(zero);
    app.processEvents();
    QTest::mouseClick(zero,Qt::LeftButton);
    if (!button("stimApply")->isEnabled())
        qInfo()<<"S5 desktop fixed preset"<<window.findChild<QComboBox*>("stimSignal")->currentText()<<
            window.findChild<QLabel*>("constraintError")->text()<<constraint->text()<<
            window.findChild<QPlainTextEdit*>("constraintPreview")->toPlainText();
    CHECK(button("stimApply")->isEnabled());
    QTest::mouseClick(button("stimApply"),Qt::LeftButton);
    CHECK(model->index(0,2).data().toString()=="16'd0");
    QTest::mouseClick(button("stimRandom"),Qt::LeftButton);
    CHECK(button("stimApply")->isEnabled());
    QTest::mouseClick(button("stimApply"),Qt::LeftButton);
    CHECK(model->index(0,2).data().toString().isEmpty());
    window.selectPage(svut::desktop::Ports);
    history->undo();
    CHECK(window.currentPage()==svut::desktop::Stimulus && model->index(0,2).data().toString()=="16'd0");
    history->redo();
    CHECK(model->index(0,1).data().toString()=="rand" && model->index(0,2).data().toString().isEmpty());
    history->undo();
    history->undo();
    CHECK(history->isClean() && model->index(0,2).data().toString()=="1");
    button("follow")->click();
    CHECK(window.currentPage()==svut::desktop::Ports && table->currentIndex().data().toString()=="din");
    window.selectPage(svut::desktop::Instructions);
    CHECK(model->setData(model->index(0,1),"-1"));
    auto invalidReview=[&] {
        if (!ux02_routes::reviewAction(window)->isEnabled()||!ux02_routes::review(window)) return false;
        if (auto* regen=button("reviewRegenerate"); regen && regen->isVisible() && regen->isEnabled())
            QTest::mouseClick(regen,Qt::LeftButton);
        auto* pane=window.findChild<QWidget*>("reviewPage");
        return pane && pane->isVisible() && !app.activeModalWidget() &&
            pane->findChild<QLabel*>("reviewStatus")->text().contains("校验未通过") &&
            !pane->findChild<QPushButton*>("apply")->isEnabled();
    };
    CHECK(invalidReview());
    window.selectPage(svut::desktop::Instructions);
    history->undo();
    CHECK(ux02_routes::reviewAction(window)->isEnabled() && history->isClean());
    history->redo();
    CHECK(invalidReview());
    window.selectPage(svut::desktop::Instructions);
    history->undo();
    sample->setFocus();
    sample->selectAll();
    QTest::keyClicks(sample,"din[1]");
    CHECK(button("conditionApplySampling")->isEnabled() && !button("conditionApply")->isEnabled());
    button("conditionApplySampling")->click();
    QApplication::clipboard()->setText("sub\t1\t0\tdin[0]\nmul\t1\t1\t!din[0]");
    button("paste")->click();
    CHECK(model->rowCount()==3);
    table->sortByColumn(0,Qt::AscendingOrder);
    table->selectRow(1);
    CHECK(model->index(1,0).data().toString()=="mul");
    button("remove")->click();
    CHECK(model->rowCount()==2 && model->index(1,0).data().toString()=="sub");
    history->undo();
    CHECK(model->rowCount()==3);
    window.selectPage(svut::desktop::Stimulus);
    table->selectRow(0);
    auto* stimulusSignal=window.findChild<QComboBox*>("stimSignal");
    CHECK(stimulusSignal && stimulusSignal->count()==2 && stimulusSignal->findText("din")>=0 &&
          !model->flags(model->index(0,0)).testFlag(Qt::ItemIsEditable));
    if (stimulusScroll) stimulusScroll->ensureWidgetVisible(constraint);
    app.processEvents();
    constraint->setFocus();
    constraint->selectAll();
    QTest::keyClicks(constraint,"3");
    CHECK(button("stimApply")->isEnabled());
    QTest::mouseClick(button("stimApply"),Qt::LeftButton);
    CHECK(model->index(0,2).data().toString()=="16'd3");
    window.selectPage(svut::desktop::Cases);
    CHECK(!model->flags(model->index(0,0)).testFlag(Qt::ItemIsEditable));
    table->selectRow(1);
    CHECK(!model->flags(model->index(1,1)).testFlag(Qt::ItemIsEditable));
    CHECK(button("editCase")->isEnabled());
    button("editCase")->click();
    CHECK(!app.activeModalWidget() && window.findChild<QWidget*>("caseForm")->isVisible());
    window.findChild<QComboBox*>("caseOverrideSignal")->setCurrentText("din");
    window.findChild<QLineEdit*>("caseOverrideValue")->setText("2");
    button("caseOverrideSet")->click();
    button("caseFormApply")->click();
    CHECK(model->index(1,3).data().toString().contains("din = 16'd2"));
    button("caseRmJump")->click();
    CHECK(window.currentPage()==svut::desktop::Instructions);
    auto rm=window.findChild<QPlainTextEdit*>("caseCode");
    CHECK(!rm->isReadOnly());
    button("instructionRmTemplate")->click();
    CHECK(rm->toPlainText().contains("function void calc_expected"));
    rm->setPlainText(rm->toPlainText().replace("endfunction","    exp_txn.dout = in_txn.din;\nendfunction"));
    button("instructionRmApply")->click();
    button("returnToCase")->click();
    CHECK(rm->isReadOnly() && rm->toPlainText().contains("exp_txn.dout"));
    button("copy")->click();
    button("paste")->click();
    CHECK(window.findChild<QWidget*>("caseForm")->isVisible());
    button("caseFormApply")->click();
    CHECK(model->rowCount()==2 && window.findChild<QLabel*>("caseFormError")->text().contains("同名"));
    button("caseFormCancel")->click();
    CHECK(model->rowCount()==2 && ux02_routes::reviewAction(window)->isEnabled());
    CHECK(!button("draft"));
    CHECK(QTest::qWaitFor([&]{
        const auto obj=QJsonDocument::fromJson(content(cfg.fileName())).object().value("gui").toObject();
        return content(proto)==original && obj["draft"].toBool() &&
               QJsonDocument(obj).toJson().contains("exp_txn.dout = in_txn.din;");
    },5000));
    const auto testcase=root+"/tb/tests/tc_sample.sv";
    auto write=[](const QString& path,const QByteArray& bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size();
    };
    auto restore=window.findChild<QAction*>("restore");
    CHECK(restore);
    const auto draft=content(cfg.fileName());
    auto review=[&](bool accept,bool restoring=false,bool race=false) {
        if (restoring) restore->trigger();
        else {
            if(!ux02_routes::review(window))return false;
            if (auto regen=button("reviewRegenerate"); regen && regen->isVisible() && regen->isEnabled())
                QTest::mouseClick(regen,Qt::LeftButton);
        }
        auto* pane=window.findChild<QWidget*>("reviewPage");
        if (!pane || !QTest::qWaitFor([&]{
            auto* files=pane->findChild<QTableWidget*>("reviewTable");
            return pane->isVisible() && files && files->isVisible() && files->rowCount()>=3;
        },10000) || QApplication::activeModalWidget() || window.loading()) return false;
        auto diff=pane->findChild<QPlainTextEdit*>("diff");
        auto list=pane->findChild<QTableWidget*>("reviewTable");
        if (!diff || !diff->toPlainText().contains("tc_sample.sv")) return false;
        const auto index=list->model()->index(1,0);
        list->scrollTo(index);
        QCoreApplication::processEvents();
        const auto point=list->visualRect(index).center();
        if (list->indexAt(point)!=index || !list->viewport()->visibleRegion().contains(point)) return false;
        QTest::mouseClick(list->viewport(),Qt::LeftButton,{},point);
        if (diff->extraSelections().empty() || diff->toPlainText().contains("+++ new/ut_gui_config.json"))
            return false;
        auto click=[&](QWidget* control) {
            if (!control || !control->isEnabled() || !control->isVisible() ||
                !control->visibleRegion().contains(control->rect().center())) return false;
            QTest::mouseClick(control,Qt::LeftButton);
            return true;
        };
        auto* apply=pane->findChild<QPushButton*>("apply");
        if (restoring) {
            auto* confirm=pane->findChild<QCheckBox*>("confirmImpact");
            if (!apply || apply->isEnabled() || !click(confirm) || !apply->isEnabled()) return false;
        }
        const auto shots=qEnvironmentVariable("SVUT_G3_SHOTS");
        if (!shots.isEmpty()) window.grab().save(shots+(restoring?"/restore.png":"/review.png"));
        if (race && !write(proto,original+"// other editor\n")) return false;
        if (!(accept?click(apply):click(pane->findChild<QPushButton*>("reviewCancel")))) return false;
        return wait();
    };
    CHECK(review(true,false,true));
    CHECK(status->text().contains("冲突") && !QFile::exists(testcase) && content(cfg.fileName())==draft);
    CHECK(content(proto)==original+"// other editor\n" && write(proto,original));
    CHECK(review(true));
    const auto patched=content(proto);
    CHECK(review(false,true) && content(proto)==patched);
    CHECK(review(true,true) && content(proto)==original && content(cfg.fileName())==draft);
    CHECK(!QFile::exists(testcase));
    CHECK(review(true,true) && content(proto)==patched);
    const auto generated=content(testcase);
    CHECK(write(testcase,generated+"// concurrent edit\n"));
    restore->trigger();
    CHECK(QTest::qWaitFor([&]{return status->text().contains("Stale");},10000) &&
          content(testcase).endsWith("// concurrent edit\n"));
    CHECK(write(testcase,generated));
    CHECK(content(testcase).contains("exp_txn.dout = in_txn.din;"));
    CHECK(content(proto).contains("vif.mon_cb.din[1]"));
    CHECK(!QJsonDocument::fromJson(content(cfg.fileName())).object().value("gui")["draft"].toBool());
    window.selectPage(svut::desktop::Instructions);
    auto external=[&](char from,char to){
        auto bytes=content(proto);
        bytes.replace(QByteArray("vif.mon_cb.din[")+from+"]",QByteArray("vif.mon_cb.din[")+to+"]");
        QFile file(proto);
        return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size();
    };
    CHECK(external('1','2'));
    CHECK(QTest::qWaitFor([&]{return sample->text()=="din[2]";},5000));
    // Edit latency, preview review, and cancel writeback -> GUI edit must revert back to disk SV.
    CHECK(model->setData(model->index(0,2),"2"));
    CHECK(model->index(0,2).data().toString()=="2");
    CHECK(ux02_routes::review(window));
    auto* reviewPane=window.findChild<QWidget*>("reviewPage");
    CHECK(reviewPane && QTest::qWaitFor([&]{
        auto* files=reviewPane->findChild<QTableWidget*>("reviewTable");
        auto* cancelBtn=reviewPane->findChild<QPushButton*>("reviewCancel");
        return reviewPane->isVisible() && !window.loading() && files && files->rowCount()>=1 &&
               cancelBtn && cancelBtn->isVisible() && cancelBtn->isEnabled();
    },10000));
    QTest::mouseClick(reviewPane->findChild<QPushButton*>("reviewCancel"),Qt::LeftButton);
    CHECK(wait());
    window.selectPage(svut::desktop::Instructions);
    CHECK(model->index(0,2).data().toString()!="2");
    CHECK(!QJsonDocument::fromJson(content(cfg.fileName())).object().value("gui")["draft"].toBool());
    CHECK(model->setData(model->index(0,1),"4"));
    CHECK(external('2','3'));
    CHECK(QTest::qWaitFor([&]{return status->text().contains("磁盘");},5000));
    CHECK(model->index(0,1).data().toString()=="4");
    auto saved=content(cfg.fileName());
    window.findChild<QAction*>("copyConfig")->trigger();
    CHECK(QJsonDocument::fromJson(QApplication::clipboard()->text().toUtf8()).object()
          .value("gui")["instrs"].toArray().at(0)["beats"]=="4");
    const auto beforeClose=content(proto);
    CHECK(window.close() && !window.isVisible());
    CHECK(saved==content(cfg.fileName()) && beforeClose==content(proto));

    return 0;
}
