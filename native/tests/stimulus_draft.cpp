// V2.1/S5: strict Qt regression for the stimulus picker and draft ownership.
// argv: native CLI, public demo_alu.sv, optional PNG evidence directory.
#include "gui/editor.hpp"
#include "gui/pages/stimulus.hpp"
#include "gui/window.hpp"
#include <QtTest>
#include <QtWidgets>
#include <iostream>

using namespace svut::desktop;

#define INPUT(condition) do { if (!(condition)) { qCritical() << "FIXTURE ERROR" << __LINE__ << #condition; return 2; } } while (false)

static bool clicked(QWidget* target, QPoint at) {
    if (!target || !target->isVisible() || !target->isEnabled() || !target->visibleRegion().contains(at)) return false;
    auto* hit=QApplication::widgetAt(target->mapToGlobal(at));
    if (!hit || (target!=hit && !target->isAncestorOf(hit))) return false;
    QTest::mouseClick(target,Qt::LeftButton, Qt::NoModifier,at);
    return true;
}

static bool clicked(QWidget* target) {
    return target && clicked(target,target->rect().center());
}

static QByteArray read(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};
}

static QMap<QString,QByteArray> tree(const QString& path) {
    QDirIterator files(path, QDir::Files|QDir::Hidden|QDir::NoSymLinks,QDirIterator::Subdirectories);
    QMap<QString,QByteArray> result;
    while (files.hasNext()) {
        const auto absolute=files.next();
        result.insert(QDir(path).relativeFilePath(absolute),read(absolute));
    }
    return result;
}

int main(int argc,char** argv) {
    QTemporaryDir tmp;
    INPUT(tmp.isValid());
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("settings")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
    if (qEnvironmentVariable("QT_QPA_PLATFORM")=="offscreen") {
        QFile display(tmp.filePath("screen.json"));
        const auto contents=QByteArrayLiteral(R"json({"screens":[{"name":"Stimulus test","x":0,"y":0,"width":1600,"height":1000,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}],"synchronousWindowSystemEvents":true})json");
        INPUT(display.open(QIODevice::WriteOnly) && display.write(contents)==contents.size());
        display.close();
        qputenv("QT_QPA_PLATFORM","offscreen:configfile="+QFile::encodeName(display.fileName()));
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,tmp.filePath("settings"));
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.filePath("settings"));
    QSettings::setPath(QSettings::IniFormat,QSettings::SystemScope,tmp.filePath("settings-system"));
    QApplication app(argc,argv);
    const auto a=app.arguments();
    INPUT(a.size()==3 || a.size()==4);
    INPUT(QFileInfo(a[1]).isFile() && QFileInfo(a[2]).fileName()=="demo_alu.sv");
    const auto root=tmp.filePath("ALU-stimulus");
    QProcess cli;
    cli.setWorkingDirectory(tmp.path());
    cli.start(QFileInfo(a[1]).absoluteFilePath(),
              {"-f",QFileInfo(a[2]).absoluteFilePath(),"-o",root});
    INPUT(cli.waitForFinished(10000) && cli.exitStatus()==QProcess::NormalExit && cli.exitCode()==0);
    const auto cfg=root+"/ut_gui_config.json";
    {
        QFile f(cfg);
        const QByteArray draft=R"json({"gui":{"draft":true,"in_cond":"valid_i","stim":[
            {"sig":"data_a_i","typ":"inside","val":"[0:15]"},
            {"sig":"valid_i","typ":"dist","val":"0:90, 1:10"}
        ],"instrs":[],"cases":[]}})json";
        INPUT(f.open(QIODevice::WriteOnly) && f.write(draft)==draft.size());
    }
    const auto original=tree(root);
    const auto screenshot=[&](QWidget* w,const char* name){
        if (a.size()!=4) return true;
        return QDir().mkpath(a[3]) && !w->grab().isNull() && w->grab().save(QDir(a[3]).filePath(name));
    };
    int failures=0;
    const auto assertion=[&](bool condition,const char* label) {
        qInfo().noquote()<<(condition?"PASS":"FAIL")<<label;
        failures+=!condition;
    };

    for (const bool valid : {false,true}) {
        Window win;
        win.setGeometry(20,20,1320,780);
        win.show();
        INPUT(QTest::qWaitForWindowExposed(&win,3000));
        win.openProject(root);
        INPUT(QTest::qWaitFor([&]{return !win.loading() && win.project()==root;},10000));
        auto* nav=win.findChild<QListWidget*>("navigation");
        INPUT(nav);
        QListWidgetItem* stim=nullptr;
        for(int i=0;i<nav->count();++i) {
            if (nav->item(i)->data(Qt::UserRole).toInt()==Stimulus) stim=nav->item(i);
        }
        INPUT(stim);
        nav->scrollToItem(stim);
        QCoreApplication::processEvents();
        const auto rect=nav->visualItemRect(stim);
        const QPoint navPoint(rect.center().x(),rect.bottom()-20);
        INPUT(nav->itemAt(navPoint)==stim && clicked(nav->viewport(),navPoint));
        INPUT(win.currentPage()==Stimulus);
        auto* table=win.findChild<QTableView*>("workingTable");
        auto* bucket=win.findChild<QWidget*>("stimQuick");
        auto* panel=dynamic_cast<StimulusPage*>(bucket);
        INPUT(table && panel && table->model()->rowCount()==2);
        auto* combo=panel->findChild<QComboBox*>("stimSignal");
        auto* range=panel->findChild<QPushButton*>("stimRange");
        auto* upper=panel->findChild<QLineEdit*>("stimRangeUpper");
        auto* apply=panel->findChild<QPushButton*>("stimApply");
        auto* problem=panel->findChild<QLabel*>("constraintError");
        INPUT(combo && range && upper && apply && problem);
        const auto indexed=[&](const QString& name) {
            for(int row=0; row<table->model()->rowCount(); ++row) {
                auto index=table->model()->index(row,0);
                if(index.data().toString()==name) return index;
            }
            return QModelIndex{};
        };
        const auto select=[&](const QString& name) {
            const auto index=indexed(name);
            if (!index.isValid()) return false;
            table->scrollTo(index);
            QCoreApplication::processEvents();
            const auto point=table->visualRect(index).center();
            return table->indexAt(point)==index && clicked(table->viewport(),point);
        };
        const auto selected=[&]{
            return table->currentIndex().siblingAtColumn(0).data().toString();
        };
        INPUT(select("data_a_i"));
        INPUT(selected()=="data_a_i" && combo->currentText()=="data_a_i");
        INPUT(!indexed("data_a_i").siblingAtColumn(2).flags().testFlag(Qt::ItemIsEditable));
        const auto originalRows=table->model()->rowCount();
        const auto originalConstraint=indexed("data_a_i").siblingAtColumn(2).data();
        QApplication::clipboard()->setText("overwrite\tinside\t[0:65536]");
        QTest::keyClick(table,Qt::Key_V,Qt::ControlModifier);
        assertion(table->model()->rowCount()==originalRows && indexed("data_a_i").siblingAtColumn(2).data()==originalConstraint,
                  "left table does not accept clipboard mutation");
        if (valid) {
            auto popup=[&]{return combo->view()->isVisible();};
            auto closePopup=[&] {
                if (popup()) QTest::keyClick(combo->view(),Qt::Key_Escape);
                return QTest::qWaitFor([&]{return !popup();},500);
            };
            bool okay=true;
            for (int i=0;i<3;++i) {
                const bool hit=clicked(combo->lineEdit());
                okay &= hit && QTest::qWaitFor(popup,750);
                if (popup()) {
                    QStringList options;
                    for (int j=0;j<combo->view()->model()->rowCount();++j)
                        options<<combo->view()->model()->index(j,0).data().toString();
                    okay &= options.contains("data_a_i") && !options.contains("valid_i") &&
                            !options.contains("clk") && !options.contains("rst_n") && !options.contains("result_o");
                }
                okay &= closePopup();
            }
            assertion(okay,"three mouse text clicks reopen the same eligible-signal popup");
            okay=true;
            for (int i=0;i<3;++i) {
                QStyleOptionComboBox opt;
                opt.initFrom(combo);
                opt.editable=true;
                const auto arrow=combo->style()->subControlRect(QStyle::CC_ComboBox,&opt,QStyle::SC_ComboBoxArrow,combo);
                const bool hit=clicked(combo,arrow.center());
                okay &= hit && QTest::qWaitFor(popup,750);
                okay &= closePopup();
            }
            assertion(okay,"three mouse arrow clicks open and Escape closes");
        }

        INPUT(clicked(range));
        INPUT(clicked(upper));
        QTest::keyClick(upper,Qt::Key_A,Qt::ControlModifier);
        const QString typed=valid?"255":"65536";
        QTest::keyClicks(upper,typed);
        INPUT(upper->text()==typed);
        INPUT(apply->isEnabled()==valid);
        qInfo() << "before row click: text" << upper->text() << "editing"
                << panel->editing() << "apply enabled" << apply->isEnabled()
                << "message" << problem->text();
        assertion(panel->editing(),valid?"valid draft counts as pending":
                                          "invalid user draft also counts as pending");
        INPUT(screenshot(&win, valid?"S5-valid-draft-before.png":"S5-invalid-draft-before.png"));

        // Baseline has no decision popup. Candidates may prompt inline or
        // modally, so explicitly choose to stay when the label appears.
        bool decided=false;
        QTimer guard;
        guard.setInterval(10);
        QObject::connect(&guard,&QTimer::timeout,&win,[&]{
            auto* modal=QApplication::activeModalWidget();
            auto* host=modal?modal:static_cast<QWidget*>(&win);
            for(auto* candidate:host->findChildren<QAbstractButton*>()) {
                if (candidate->text().contains("留在当前项") && clicked(candidate)) {
                    decided=true;
                    guard.stop();
                    return;
                }
            }
        });
        guard.start();
        QTimer rescue;
        rescue.setSingleShot(true);
        QObject::connect(&rescue,&QTimer::timeout,&win,[&]{
            // Ensure an unfamiliar active dialog cannot hang a future run.
            if (auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget())) dialog->reject();
        });
        rescue.start(1000);
        INPUT(select("valid_i"));
        if (!decided) (void)QTest::qWaitFor([&]{return decided;},250);
        guard.stop();
        rescue.stop();
        const auto hit=selected();
        const auto owner=combo->currentText();
        qInfo() << "after row click: decision" << decided << "selected" << hit << "editor owner" << owner
                << "range visible" << upper->isVisible() << "text" << upper->text();
        const auto painted=table->selectionModel()->selectedRows();
        assertion(decided && hit=="data_a_i" && owner=="data_a_i" && painted.size()==1 &&
                  painted.first().data().toString()=="data_a_i" && upper->isVisible() && upper->text()==typed,
                  valid?"valid draft must offer stay and keep selection/edit owner aligned":
                        "invalid draft must offer stay and retain typed input");
        INPUT(screenshot(&win, valid?"S5-valid-draft-after.png":"S5-invalid-draft-after.png"));
        if (decided) {
            INPUT(select("valid_i"));
            auto* applyAndSwitch=panel->findChild<QPushButton*>("stimTransitionApply");
            auto* discardAndSwitch=panel->findChild<QPushButton*>("stimTransitionDiscard");
            INPUT(applyAndSwitch && discardAndSwitch && applyAndSwitch->isVisible());
            assertion(applyAndSwitch->isEnabled()==valid,"invalid range cannot pass the transition guard");
            INPUT(clicked(valid?applyAndSwitch:discardAndSwitch));
            assertion(QTest::qWaitFor([&]{return selected()=="valid_i" && combo->currentText()=="valid_i";},1000),
                      "resolved transition aligns left selection and right owner");
            const auto newValue=indexed("data_a_i").siblingAtColumn(2).data().toString();
            assertion(newValue==(valid?"[0:255]":"[0:15]"),"only explicit application changed the original row");
            if (valid) {
                auto* probability=panel->findChild<QPushButton*>("stimProbability");
                auto* percent=panel->findChild<QLineEdit*>("stimPercentage");
                auto* preview=panel->findChild<QPlainTextEdit*>("constraintPreview");
                INPUT(probability && percent && preview && clicked(probability) && clicked(percent));
                QTest::keyClick(percent,Qt::Key_A,Qt::ControlModifier);
                QTest::keyClicks(percent,"10");
                assertion(preview->toPlainText().contains("0 := 90, 1 := 10"),
                          "one-bit 10 percent maps to 90 / 10 relative weights");
            }
        }
        assertion(tree(root)==original,"cross-row interaction made no project-file writes");
    }
    return failures?1:0;
}
