#include "on01_review_path.hpp"
#include "ux02_visible_routes.hpp"
#include "gui/window.hpp"
#include "core/sv_text.hpp"
#include "core/workbench.hpp"
#include <QtWidgets>
#include <QTest>

namespace {
QMap<QString,QPair<QByteArray,QDateTime>> snapshot(const QString& root) {
    QMap<QString,QPair<QByteArray,QDateTime>> found;
    QDirIterator files(root,QDir::Files|QDir::Hidden,QDirIterator::Subdirectories);
    while (files.hasNext()) {
        QFile f(files.next());
        if (!f.open(QIODevice::ReadOnly)) qFatal("cannot read test fixture");
        const auto name=QDir(root).relativeFilePath(f.fileName());
        found[name]={f.readAll(),QFileInfo(f).lastModified()};
    }
    return found;
}
}

#define CHECK(c) do { if (!(c)) { qCritical()<<__LINE__<<#c; return 1; } } while(false)

int main(int argc,char** argv) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    QTemporaryDir tmp;
    CHECK(tmp.isValid() && argc==2);
    const auto source=tmp.filePath("简易 DUT.sv");
    const auto root=tmp.filePath("ut 例子");
    CHECK(QFile::copy(argv[1],source));
    svut::desktop::Window window;
    window.show();
    auto find=[&](QString title)->QAction* {
        for (const char* name:{"fileMenu","projectMenu","editMenu"}) {
            auto menu=window.findChild<QMenu*>(name);
            if (menu) for (auto action:menu->actions()) if (action->text().contains(title)) return action;
        }
        return nullptr;
    };
    CHECK(find("新建") && find("搜索") && !find("Makefile") && !find("rtl/rtl.f"));
    CHECK(!window.findChild<QPushButton*>("projectTools"));
    auto* quickRtlf=window.findChild<QAction*>("quickEditRtlf");
    auto* quickMake=window.findChild<QAction*>("quickEditMakefile");
    CHECK(quickRtlf && quickMake && !quickRtlf->isEnabled() && !quickMake->isEnabled());
    // Drive the real file chooser and the production generation command.
    QTimer timer;
    int step=0;
    bool legacySetupVerified=false;
    QObject::connect(&timer,&QTimer::timeout,&window,[&]{
        const QSignalBlocker suppressReentry(&timer);
        auto modal=app.activeModalWidget();
        if (!modal) return;
        if (!step) {
            auto chooser=qobject_cast<QFileDialog*>(modal);
            if (!chooser) return;
            ++step;
            if(!ux03_routes::chooseImportFile(chooser,source)){chooser->reject();return;}
        } else if (step==1 && modal->objectName()=="newProjectSetup") {
            auto sourceEdit=modal->findChild<QLineEdit*>("newProjectSource");
            auto module=modal->findChild<QLineEdit*>("newProjectModule");
            auto path=modal->findChild<QLineEdit*>("newProjectPath");
            auto clock=modal->findChild<QLineEdit*>("newProjectClock");
            auto reset=modal->findChild<QLineEdit*>("newProjectReset");
            auto canonical=modal->findChild<QCheckBox*>("newProjectCanonical");
            auto edge=modal->findChild<QComboBox*>("newProjectEdge");
            auto polarity=modal->findChild<QComboBox*>("newProjectPolarity");
            auto buttons=modal->findChild<QDialogButtonBox*>();
            // This test specifically exercises the unchanged V4 legacy grouping
            // upgrade and review behavior below. Canonical is deliberately
            // the new default; explicitly select the supported legacy option.
            if (!sourceEdit || !module || !path || !clock || !reset || !canonical ||
                !edge || !polarity || !buttons || !buttons->button(QDialogButtonBox::Ok) ||
                !sourceEdit->isReadOnly() ||
                QFileInfo(sourceEdit->text()).canonicalFilePath()!=QFileInfo(source).canonicalFilePath() ||
                !canonical->isChecked() || !canonical->isEnabled()) {
                qWarning()<<"Generation dialog is missing named controls or default IR option";
                modal->close();
                return;
            }
            if(!ux03_routes::openAdvanced(modal)){qWarning()<<"Advanced import format not reachable";modal->close();return;}
            const auto checkPoint=QPoint(8,canonical->height()/2);
            if(!ux02_routes::hit(canonical,checkPoint)){qWarning()<<"Legacy format checkbox not physically reachable";modal->close();return;}
            QTest::mouseClick(canonical,Qt::LeftButton,Qt::NoModifier,checkPoint);
            legacySetupVerified=!canonical->isChecked() && !clock->isEnabled() &&
                !reset->isEnabled() && !edge->isEnabled() && !polarity->isEnabled();
            if (!legacySetupVerified) {
                qWarning()<<"Explicit legacy selection did not disable canonical-only settings";
                modal->close();
                return;
            }
            ++step;
            if(!ux03_routes::enterText(path,root)||!on01_routes::inspect(modal,true)||!ux02_routes::mouse(buttons->button(QDialogButtonBox::Ok)))modal->close();
        } else if (auto warning=qobject_cast<QMessageBox*>(modal)) {
            qWarning()<<warning->text();
            warning->reject();
        }
    });
    QTimer::singleShot(10000,&timer,[&]{
        if (timer.isActive()) {
            qWarning()<<"Generation failed at step"<<step;
            if (auto modal=app.activeModalWidget()) modal->close();
        }
    });
    timer.start(40);
    CHECK(ux03_routes::openImport(window));
    timer.stop();
    CHECK(step==2 && legacySetupVerified && QTest::qWaitFor([&]{return !window.loading();},10000));
    CHECK(window.project()==root && QFileInfo::exists(root+"/.ut-state.json"));
    CHECK(!QFileInfo::exists(root+"/svut.project.json")); // V4 grouping fixture, not canonical IR.
    auto grouping=window.findChild<QAction*>("previewInstructionGrouping");
    CHECK(grouping);
    {
        // Real menu path; first verify existing untouched legacy projects
        // receive a blocker, not a hidden attempt to add a v5 configuration.
        const auto before=snapshot(root);
        grouping->trigger();
        QPointer dialog=window.findChild<QDialog*>("groupingReview");
        CHECK(dialog && dialog->isVisible() && !dialog->isModal());
        CHECK(QTest::qWaitFor([&]{return dialog && dialog->property("reviewReady").toBool();},10000));
        auto status=dialog->findChild<QLabel*>("groupingReviewStatus");
        auto summary=dialog->findChild<QPlainTextEdit*>("groupingReviewSummary");
        CHECK(status && status->text().contains("阻断") && summary && summary->isReadOnly());
        CHECK(summary->toPlainText().contains("No recognized generated testcase"));
        auto openDiff=dialog->findChild<QPushButton*>("groupingReviewToggle");
        CHECK(summary->isVisible() && openDiff && !openDiff->isEnabled());
        if (const auto path=qEnvironmentVariable("SVUT_GROUP_BLOCKED_SCREENSHOT");!path.isEmpty()) {
            app.processEvents();
            CHECK(dialog->grab().save(path));
        }
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Close)->click();
        CHECK(QTest::qWaitFor([&]{return dialog.isNull();},5000));
        CHECK(snapshot(root)==before);
    }
    {
        const auto project=svut::sv::path_from_utf8(root.toUtf8().toStdString());
        const auto data=svut::edit_project(project,{});
        auto document=QJsonDocument::fromJson(QByteArray::fromStdString(data.document)).object();
        auto gui=document["gui"].toObject();
        gui["instrs"]=QJsonArray{QJsonObject{{"name","INC"},{"beats","1"},{"lat","0"},{"cond",""}}};
        gui["cases"]=QJsonArray{QJsonObject{{"name","smoke"},{"kind","INC"},{"custom",QJsonArray{}},{"rm_code",""}}};
        document["gui"]=gui;
        svut::EditRequest request;
        request.action=svut::EditAction::patch;
        request.document=QJsonDocument(document).toJson().toStdString();
        request.write=true;
        svut::edit_project(project,request);
        window.openProject(root);
        CHECK(QTest::qWaitFor([&]{return !window.loading();},10000));

        const auto before=snapshot(root);
        grouping->trigger();
        QPointer dialog=window.findChild<QDialog*>("groupingReview");
        CHECK(dialog && QTest::qWaitFor([&]{return dialog && dialog->property("reviewReady").toBool();},10000));
        auto status=dialog->findChild<QLabel*>("groupingReviewStatus");
        auto summary=dialog->findChild<QPlainTextEdit*>("groupingReviewSummary");
        auto tables=dialog->findChildren<QTableWidget*>();
        QTableWidget *files=nullptr, *groups=nullptr;
        for (auto t:tables) {
            if (t->property("groupingReviewFiles").toBool()) files=t;
            if (t->accessibleName()=="按指令分组") groups=t;
        }
        auto diff=dialog->findChild<QPlainTextEdit*>("groupingReviewDiff");
        auto openDiff=dialog->findChild<QPushButton*>("groupingReviewToggle");
        CHECK(status && status->text().contains("1 个用例") && summary && summary->isReadOnly());
        CHECK(summary->toPlainText().contains("审阅摘要 SHA-256"));
        CHECK(files && files->rowCount()==4 && diff && diff->isReadOnly() && openDiff && openDiff->isEnabled());
        CHECK(groups && groups->isVisible() && groups->rowCount()==1 && groups->item(0,1)->text()=="tc_smoke.sv");
        CHECK(groups->item(0,2)->text().startsWith("tc_i_") && groups->item(0,3)->text().startsWith("rm_i_"));
        CHECK(groups->editTriggers()==QAbstractItemView::NoEditTriggers);
        if (const auto path=qEnvironmentVariable("SVUT_GROUP_OVERVIEW_SCREENSHOT");!path.isEmpty()) {
            app.processEvents();
            CHECK(dialog->grab().save(path));
        }
        openDiff->click();
        CHECK(diff->isVisible() && !groups->isVisible());
        bool sawGroup=false;
        for (int i=0;i<files->rowCount();++i) {
            if (!files->item(i,1)->text().contains("tb/tests/tc_i_")) continue;
            files->setCurrentCell(i,1);
            const auto text=diff->toPlainText();
            sawGroup=text.contains("SVUT-INSTRUCTION-GROUP") && text.contains("DUT_REGISTER_TEST(tc_smoke)");
        }
        CHECK(sawGroup);
        auto buttons=dialog->findChild<QDialogButtonBox*>();
        CHECK(buttons && buttons->buttons().size()==1 && buttons->button(QDialogButtonBox::Close));
        if (const auto path=qEnvironmentVariable("SVUT_GROUP_REVIEW_SCREENSHOT");!path.isEmpty()) {
            app.processEvents();
            CHECK(dialog->grab().save(path));
        }
        buttons->button(QDialogButtonBox::Close)->click();
        CHECK(QTest::qWaitFor([&]{return dialog.isNull();},5000));
        CHECK(snapshot(root)==before);
    }
    {
        // Actual P32 branch: two recognized generated cases differ in RM behavior.
        auto project=svut::sv::path_from_utf8(root.toUtf8().toStdString());
        auto document=QJsonDocument::fromJson(QByteArray::fromStdString(svut::edit_project(project,{}).document)).object();
        auto gui=document.value("gui").toObject();
        auto cases=gui.value("cases").toArray();
        cases.append(QJsonObject{{"name","carry"},{"kind","INC"},{"custom",QJsonArray{}},{"rm_code",
            "virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);\n"
            "    exp_txn = init_exp_from_in(in_txn);\n    exp_txn.check_dout = 1'b1;\nendfunction\n"}});
        gui["cases"]=cases;
        document["gui"]=gui;
        svut::EditRequest request;
        request.action=svut::EditAction::patch;
        request.document=QJsonDocument(document).toJson().toStdString();
        request.write=true;
        svut::edit_project(project,request);
        window.openProject(root);
        CHECK(QTest::qWaitFor([&]{return !window.loading();},10000));
        const auto before=snapshot(root);
        grouping->trigger();
        QPointer dialog=window.findChild<QDialog*>("groupingReview");
        CHECK(dialog && QTest::qWaitFor([&]{return dialog && dialog->property("reviewReady").toBool();},10000));
        auto summary=dialog->findChild<QPlainTextEdit*>("groupingReviewSummary");
        CHECK(summary && summary->isVisible() && summary->toPlainText().contains("legacy RM definitions differ"));
        QTableWidget* blocked=nullptr;
        for (auto table:dialog->findChildren<QTableWidget*>())
            if (table->accessibleName()=="需要人工核对的来源") blocked=table;
        CHECK(blocked && blocked->isVisible() && blocked->rowCount()==2);
        QStringList sources;
        for (int i=0;i<blocked->rowCount();++i) sources<<blocked->item(i,0)->text();
        CHECK(sources.contains("tb/tests/tc_smoke.sv") && sources.contains("tb/tests/tc_carry.sv"));
        auto openDiff=dialog->findChild<QPushButton*>("groupingReviewToggle");
        CHECK(openDiff && !openDiff->isEnabled());
        if (const auto path=qEnvironmentVariable("SVUT_GROUP_RM_CONFLICT_SCREENSHOT");!path.isEmpty()) {
            app.processEvents();
            CHECK(dialog->grab().save(path));
        }
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Close)->click();
        CHECK(QTest::qWaitFor([&]{return dialog.isNull();},5000));
        CHECK(snapshot(root)==before);
    }
    find("复制工程路径")->trigger();
    CHECK(QApplication::clipboard()->text()==root);
    find("复制生成命令")->trigger();
    CHECK(QApplication::clipboard()->text().contains("increment"));
    bool found=false;
    QTimer::singleShot(0,[&]{
        auto dialog=qobject_cast<QDialog*>(app.activeModalWidget());
        if (!dialog) return;
        auto query=dialog->findChild<QLineEdit*>();
        auto hits=dialog->findChild<QListWidget*>();
        query->setText("module increment");
        QTest::keyClick(query,Qt::Key_Return);
        found=QTest::qWaitFor([&]{return hits->count()>0;},5000);
        dialog->reject();
    });
    find("搜索")->trigger();
    CHECK(found);
    CHECK(quickRtlf->isEnabled() && quickMake->isEnabled());
    auto editThroughZone=[&](const char* id,const QString& text){
        bool saved=false;QTimer probe;probe.setInterval(20);QElapsedTimer elapsed;elapsed.start();
        QObject::connect(&probe,&QTimer::timeout,&window,[&]{
            auto* dialog=qobject_cast<QDialog*>(app.activeModalWidget());
            if(elapsed.elapsed()>5000){probe.stop();if(dialog)QTest::keyClick(dialog,Qt::Key_Escape);return;}
            if(!dialog||dialog->objectName()!="directFileEditorDialog")return;
            auto* editor=dialog->findChild<QPlainTextEdit*>();auto* box=dialog->findChild<QDialogButtonBox*>();
            if(!editor||!box||!QTest::qWaitForWindowExposed(dialog))return;
            probe.stop();
            if(!ux02_routes::mouse(editor))qFatal("direct editor not reachable through real tool route");
            QTest::keyClick(editor,Qt::Key_End,Qt::ControlModifier);
            QTest::keyClick(editor,Qt::Key_Return);QTest::keyClicks(editor,text);
            if(!editor->toPlainText().contains(text)||!ux02_routes::mouse(box->button(QDialogButtonBox::Save)))
                qFatal("direct editor input/save did not use visible controls");
            saved=true;
        });
        probe.start();const bool routed=ux02_routes::action(window,svut::desktop::Overview,id);
        probe.stop();return routed&&saved;
    };
    CHECK(editThroughZone("quickEditMakefile","# edited from studio"));
    QFile file(root+"/sim/Makefile");
    CHECK(file.open(QIODevice::ReadOnly) && file.readAll().contains("# edited from studio"));
    CHECK(editThroughZone("quickEditRtlf","# rtlf direct save"));
    QFile rtlf(root+"/rtl/rtl.f");
    CHECK(rtlf.open(QIODevice::ReadOnly) && rtlf.readAll().contains("# rtlf direct save"));
    CHECK(window.close());
    return 0;
}
