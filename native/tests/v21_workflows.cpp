#include "ux02_visible_routes.hpp"
// Strict V2.1 acceptance probes. Nonzero is a failure, not an expected-success
// inversion. Use public RTL in a fresh workspace; never touch an open project.
#include "gui/editor.hpp"
#include "gui/window.hpp"
#include <QtTest>
#include <QtWidgets>
#include <tuple>

using namespace svut::desktop;

namespace {
QByteArray read(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}
bool write(const QString& path, const QByteArray& contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents)==contents.size();
}
QJsonObject inventory(const QString& root) {
    QJsonObject result;
    QDirIterator files(root, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const auto file=files.next();
        result.insert(QDir(root).relativeFilePath(file),
                      QString::fromLatin1(QCryptographicHash::hash(read(file),QCryptographicHash::Sha256).toHex()));
    }
    return result;
}
bool pointHits(QWidget* w, QPoint point) {
    if (!w || !w->isVisible() || !w->isEnabled() || !w->rect().contains(point)
        || !w->visibleRegion().contains(point)) return false;
    auto* target=QApplication::widgetAt(w->mapToGlobal(point));
    return target && (target==w || w->isAncestorOf(target));
}
bool click(QWidget* w) {
    QApplication::processEvents();
    if (!w || !pointHits(w,w->rect().center())) return false;
    QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,w->rect().center());
    return true;
}
bool page(Window& w, Page target) {return ux02_routes::nav(w,target);}
bool pageTitle(Window& w,const QString& name) {
    auto* nav=w.findChild<QListWidget*>("navigation");
    if(!nav)return false;
    for(int i=0;i<nav->count();++i){auto* item=nav->item(i);
        if(item->flags().testFlag(Qt::ItemIsSelectable)&&item->text()==name)
            return ux02_routes::nav(w,item->data(Qt::UserRole).toInt(),item->data(Qt::UserRole+4).toInt());
    }return false;
}
bool row(QTableView* view, const QString& text) {
    if (!view || !view->model()) return false;
    for (int i=0; i<view->model()->rowCount(); ++i) {
        const auto index=view->model()->index(i,0);
        if (index.data().toString().compare(text,Qt::CaseInsensitive)!=0) continue;
        view->scrollTo(index);
        QApplication::processEvents();
        const auto hitRect=view->visualRect(index).intersected(view->viewport()->rect());
        const auto point=hitRect.center();
        if (hitRect.isEmpty() || view->indexAt(point)!=index || !pointHits(view->viewport(),point)) {
            qInfo()<<"Row not reachable"<<text<<view->visualRect(index)<<view->viewport()->rect();
            return false;
        }
        QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);
        return view->currentIndex().row()==i;
    }
    return false;
}
bool run(const QString& program,const QStringList& args,const QString& cwd,QByteArray* output=nullptr) {
    QProcess child;
    child.setWorkingDirectory(cwd);
    child.start(program,args);
    if (child.waitForFinished(15000) && child.exitStatus()==QProcess::NormalExit && child.exitCode()==0) {
        if (output) *output=child.readAllStandardOutput();
        return true;
    }
    qWarning().noquote()<<child.errorString()<<child.readAllStandardError()<<child.readAllStandardOutput();
    return false;
}
QJsonObject draft() {
    auto instruction=[](QString name,QString cond) {
        return QJsonObject{{"name",name},{"beats","1"},{"lat","2"},{"cond",cond}};
    };
    auto testcase=[](QString name,QString kind,QJsonArray custom={}) {
        return QJsonObject{{"name",name},{"kind",kind},{"custom",custom},
            {"rm_code","virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);\n"
                       "    exp_txn.check_result_o = 1'b1;\nendfunction\n"}};
    };
    return {{"gui",QJsonObject{{"draft",true},{"in_cond","valid_i"},
        {"instrs",QJsonArray{instruction("ADD","valid_i && !opcode_i"),instruction("XOR","valid_i && opcode_i")}},
        {"stim",QJsonArray{QJsonObject{{"sig","data_a_i"},{"typ","inside"},{"val","[0:127]"}},
                          QJsonObject{{"sig","valid_i"},{"typ","dist"},{"val","0:90, 1:10"}}}},
        {"cases",QJsonArray{testcase("add_smoke","ADD"),testcase("add_carry","ADD",
            {QJsonObject{{"sig","data_a_i"},{"val","16'hffff"}}}),testcase("xor_mask","XOR")}}}}};
}
}

int main(int argc,char** argv) {
    if (argc==5 && QByteArray(argv[1])=="--restart-s9-history") {
        QApplication app(argc,argv);
        QCoreApplication::setOrganizationName("SVUT-V21-Test");
        QCoreApplication::setApplicationName("Workflow");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        const auto target=QString::fromLocal8Bit(argv[2]);
        const auto run=QString::fromLocal8Bit(argv[3]);
        const auto destination=QString::fromLocal8Bit(argv[4]);
        Window w;
        w.resize(1320,780);
        w.show();
        w.openProject(target);
        if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==target;},10000) || !page(w,History))
            return 2;
        auto* grid=w.findChild<QTreeWidget*>("runHistoryList");
        if (!grid || grid->topLevelItemCount()!=1) return 2;
        auto* row=grid->topLevelItem(0);
        const auto value=[&](QString label){
            for (int c=0;c<grid->columnCount();++c) if (grid->headerItem()->text(c)==label) return row->text(c);
            return QString{};
        };
        auto* identity=w.findChild<QLabel*>("runHistoryIdentity");
        if (!identity || !identity->text().contains(run) || value("用例数")!="3" || value("任务数")!="6" ||
            value("通过")!="5" || value("未通过")!="1" || value("未知")!="0")
            return 1;
        if (!w.grab().save(QDir(destination).filePath("S9-restarted-app-3x2.png"))) return 2;
        qInfo()<<"Independent Qt process read the same runId and 3/6/5/1/0 counters";
        return 0;
    }
    QTemporaryDir tmp;
    if (!tmp.isValid() || argc!=4) return 2;
    const auto original=QDir::current();
    const auto cli=original.absoluteFilePath(QString::fromLocal8Bit(argv[1]));
    const auto rtl=original.absoluteFilePath(QString::fromLocal8Bit(argv[2]));
    const auto output=original.absoluteFilePath(QString::fromLocal8Bit(argv[3]));
    QDir().mkpath(output);
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("settings")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
#ifdef Q_OS_WIN
    qputenv("APPDATA",QFile::encodeName(tmp.filePath("data")));
    qputenv("LOCALAPPDATA",QFile::encodeName(tmp.filePath("data")));
#endif
    QStandardPaths::setTestModeEnabled(false);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.filePath("settings"));
    QSettings::setPath(QSettings::IniFormat,QSettings::SystemScope,tmp.filePath("system-settings"));
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,tmp.filePath("settings"));
    QDir::setCurrent(tmp.path());
    // The manual probe deliberately presents a 1320x780 window. Qt stock
    // offscreen often uses 800x800; a grab outside its screen does not make
    // any controls physically hittable. Keep actual widgetAt() assertions.
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
        const auto screen=tmp.filePath("manual-screen.json");
        if(!write(screen,R"json({"synchronousWindowSystemEvents":false,"windowFrameMargins":true,"screens":[{"name":"V21-manual","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json"))return 2;
        qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(screen));
    }
    QApplication app(argc,argv);
    qInfo()<<"V21 actual platform/screen/DPR"<<QGuiApplication::platformName()<<app.primaryScreen()->geometry()<<app.primaryScreen()->devicePixelRatio();
    QCoreApplication::setOrganizationName("SVUT-V21-Test");
    QCoreApplication::setApplicationName("Workflow");
    qputenv("PATH",QFile::encodeName(tmp.path()));
    auto setup=[&](const QString& name,bool managed,bool external) {
        const auto root=tmp.filePath(name);
        const auto cfg=root+"/ut_gui_config.json";
        auto document=draft();
        if (name=="A-draft" && qEnvironmentVariable("SVUT_V21_STAGE")=="S3") {
            auto gui=document.value("gui").toObject();
            auto items=gui.value("instrs").toArray();
            items<<QJsonObject{{"name","NOP"},{"beats","1"},{"lat","1"},{"cond","valid_i"}};
            gui["instrs"]=items;
            document["gui"]=gui;
        }
        if (!run(cli,{"-f",rtl,"-o",root},tmp.path())
            || !write(cfg,QJsonDocument(document).toJson())) return QString{};
        if (managed) {
            QByteArray exported;
            if (!run(cli,{"sync",root},tmp.path(),&exported)) return QString{};
            auto doc=QJsonDocument::fromJson(exported).object();
            const auto input=tmp.filePath(name+".json");
            if (doc.isEmpty() || !write(input,QJsonDocument(doc).toJson())
                || !run(cli,{"patch",root,input,"--apply"},tmp.path())) return QString{};
        }
        if (external && (!write(root+"/tb/tests/tc_manual.sv",
                "class tc_manual extends base_test;\n  `DUT_REGISTER_TEST(tc_manual)\nendclass\n")
            || !write(root+"/tb/tests/external.svh","// hand-written constraint fixture\n"))) return QString{};
        return root;
    };
    const auto a=setup("A-draft",false,false), b=setup("B-managed",true,false),
               c=setup("C-external",true,true);
    if (a.isEmpty() || b.isEmpty() || c.isEmpty()) return 2;
    const QJsonObject originals{{"A",inventory(a)},{"B",inventory(b)},{"C",inventory(c)}};
    const QMap<QString,QByteArray> originalDrafts{{"A",read(a+"/ut_gui_config.json")},{"B",read(b+"/ut_gui_config.json")},{"C",read(c+"/ut_gui_config.json")}};
    if (!write(output+"/inventory.json",QJsonDocument(originals).toJson())) return 2;
    const auto sha=qEnvironmentVariable("SVUT_TEST_SHA","unlabelled");
    Window w;
    w.setGeometry(30,32,1320,780);
    w.show();
    if (!QTest::qWaitForWindowExposed(&w)) return 2;
    w.openProject(a);
    if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==a;},10000)) return 2;
    auto* table=w.findChild<QTableView*>("workingTable");
    if (!table) return 2;
    int failures=0;
    auto check=[&](const QString& id,bool ok) {
        qInfo().noquote()<<(ok?"PASS":"FAIL")<<id;
        if (!ok) ++failures;
    };
    auto shot=[&](const QString& scenario) {
        QApplication::processEvents();
        QWidget* target=QApplication::activeModalWidget();
        if (!target) target=&w;
        const auto name=QString("%1-%2-%3-%4x%5-dpr%6-light.png")
            .arg(scenario,sha,QGuiApplication::platformName()).arg(target->width()).arg(target->height())
            .arg(target->devicePixelRatioF());
        return target->grab().save(QDir(output).filePath(name));
    };
    auto button=[&](const char* id){return w.findChild<QPushButton*>(id);};

    if (qEnvironmentVariable("SVUT_V21_STAGE")=="S6a") {
        const auto initial=w.observedCaseIdentities();
        const auto original=inventory(a);
        if (!page(w,Cases)) {qInfo()<<"S6a cannot navigate to Cases";return 2;}
        if (!row(table,"add_carry")) {qInfo()<<"S6a cannot hit add_carry";return 2;}
        check("S6a preview leaves complete disk identity JSON unchanged",
              w.observedCaseIdentities()==initial && !initial.contains("tc_add_carry"));
        check("S6a unregistered draft cannot be run",!button("runCurrentCase")->isEnabled());
        for (int i=0;i<3;++i) {
            if (!row(table,"xor_mask") || !row(table,"add_carry") || !page(w,Ports) || !page(w,Cases)) return 2;
        }
        if (!row(table,"add_carry") || !click(button("caseAddShortcut")) || !click(button("caseFormCancel"))) return 2;
        check("S6a navigation and cancelled form preserve exact identity JSON",w.observedCaseIdentities()==initial);
        if (!row(table,"add_carry") || !click(button("deleteSelected"))) return 2;
        if (auto* confirm=button("confirmDeletion"); confirm && confirm->isVisible() && !click(confirm)) return 2;
        const int shortened=table->model()->rowCount();
        if (!click(button("caseAddShortcut"))) return 2;
        auto* name=w.findChild<QLineEdit*>("caseName");
        auto* instructions=w.findChild<QComboBox*>("caseInstruction");
        if (!name || !instructions || !click(name)) return 2;
        QTest::keyClicks(name,"TC_ADD_CARRY");
        instructions->setCurrentText("ADD");
        if (!click(button("caseFormApply"))) return 2;
        check("S6a pure draft name is reusable immediately",table->model()->rowCount()==shortened+1);
        check("S6a delete/re-add neither registers nor writes on disk",
              w.observedCaseIdentities()==initial && inventory(a)==original);
        if (button("caseFormCancel")->isVisible() && !click(button("caseFormCancel"))) return 2;
        if (auto* undo=w.findChild<QUndoStack*>()) undo->setIndex(undo->cleanIndex());
        w.openProject(c);
        if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==c;},10000) || !page(w,Cases)) return 2;
        const auto cBaseline=w.observedCaseIdentities();
        if (!click(button("caseAddShortcut")) || !click(name)) return 2;
        QTest::keyClicks(name,"TC_MANUAL");
        instructions->setCurrentText("ADD");
        if (!click(button("caseFormApply"))) return 2;
        auto* reason=w.findChild<QLabel*>("caseFormError");
        check("S6a real handwritten registration still rejects same normalized name",
              cBaseline.contains("tc_manual") && reason && reason->isVisible() &&
              reason->text().contains("同名") && inventory(c)==originals.value("C").toObject());
        return failures?1:0;
    }

    if (qEnvironmentVariable("SVUT_V21_STAGE")=="S6b") {
        auto loaded=[&]{return !w.loading() && w.project()==b;};
        w.openProject(b);
        if (!QTest::qWaitFor(loaded,10000) || !page(w,Cases)) return 2;
        const auto siblings=[&]{
            return QList<QByteArray>{read(b+"/tb/tests/tc_add_smoke.sv"),
                                     read(b+"/tb/tests/tc_xor_mask.sv")};
        };
        const auto before=siblings();
        const auto original=inventory(b);
        const auto identity=w.observedCaseIdentities().value("tc_add_carry").toObject();
        check("S6b authoritative scan proves generated bytes",
              identity.value("managed_v4").toBool() && identity.value("rebuild_safe").toBool() &&
              identity.value("source_digest").toString().size()==64 && !before.first().isEmpty());
        auto listed=[&](const QString& name,int column=0){
            for (int i=0;i<table->model()->rowCount();++i) {
                const auto index=table->model()->index(i,0);
                if (index.data().toString()==name) return index.siblingAtColumn(column).data().toString();
            }
            return QString{};
        };
        auto removeManaged=[&]{
            if (!row(table,"add_carry") || !click(button("deleteSelected"))) return false;
            return !listed("add_carry").isEmpty() && click(button("confirmDeletion")) &&
                   listed("add_carry").isEmpty();
        };
        auto enter=[&](const QString& kind){
            if (!click(button("caseAddShortcut"))) return false;
            auto* name=w.findChild<QLineEdit*>("caseName");
            auto* selection=w.findChild<QComboBox*>("caseInstruction");
            if (!name || !selection || !click(name)) return false;
            QTest::keyClicks(name,"TC_ADD_CARRY");
            selection->setCurrentText(kind);
            return click(button("caseFormApply"));
        };
        auto actionText=[&](const QString& fragment) -> QPushButton* {
            for (auto* candidate:w.findChildren<QPushButton*>())
                if (candidate->isVisible() && candidate->text().contains(fragment)) return candidate;
            return nullptr;
        };
        auto* undo=w.findChild<QUndoStack*>();
        if (!undo || !removeManaged() || !enter("ADD")) return 2;
        auto* restore=button("caseRestoreOriginal");
        if (restore && !restore->isVisible()) restore=nullptr;
        check("S6b existing disk name offers explicit restore without writing",
              restore && inventory(b)==original);
        if (!restore) return 1;
        if (!shot("S6b-choice") || !click(restore)) return 2;
        check("S6b restore returns the original kind and custom signal",
              listed("add_carry",1)=="ADD" && listed("add_carry",3).contains("ffff",Qt::CaseInsensitive));
        undo->undo();
        check("S6b undo restore returns to staged deletion",listed("add_carry").isEmpty());
        undo->redo();
        check("S6b redo restores one original testcase",listed("add_carry",1)=="ADD");
        undo->undo();
        undo->undo();
        check("S6b undo deletion returns the original testcase",listed("add_carry",1)=="ADD");
        if (!removeManaged() || !enter("XOR")) return 2;
        auto* rebuild=button("caseRebuildFromForm");
        if (rebuild && !rebuild->isVisible()) rebuild=nullptr;
        check("S6b changed binding is an explicit choice",rebuild && inventory(b)==original);
        if (!rebuild || !click(rebuild)) return 2;
        // An implementation may display a separate inline impact confirmation
        // for differing RM ownership before it accepts the draft change.
        if (auto* confirm=actionText("确认重建"); confirm && !click(confirm)) return 2;
        const auto unique=[&]{
            int count=0;
            for (int i=0;i<table->model()->rowCount();++i)
                if (table->model()->index(i,0).data().toString()=="add_carry") ++count;
            return count==1;
        };
        check("S6b rebind to XOR changes only the working draft",
              unique() && listed("add_carry",1)=="XOR" && siblings()==before && inventory(b)==original);
        if (!shot("S6b-rebuilt-draft")) return 2;

        auto reviewed=[&](bool accept){
            bool didSee=false;
            QTimer poll;
            QObject::connect(&poll,&QTimer::timeout,&w,[&]{
                auto* modal=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                auto* review=modal?static_cast<QWidget*>(modal):w.findChild<QWidget*>("reviewPage");
                if (!review || !review->isVisible()) return;
                auto* files=review->findChild<QTableWidget*>("reviewTable");
                if (!files || !files->isVisible() || files->rowCount()==0) return;
                didSee=true;
                poll.stop();
                if (!accept) {
                    if (modal) QTest::keyClick(modal,Qt::Key_Escape);
                    else if (!click(review->findChild<QPushButton*>("reviewCancel"))) didSee=false;
                    return;
                }
                auto* ack=review->findChild<QCheckBox*>("confirmImpact");
                if (ack && ack->isVisible() && !click(ack)) didSee=false;
                auto* applyButton=review->findChild<QPushButton*>("apply");
                if(didSee&&!QTest::qWaitFor([&]{return applyButton&&applyButton->isVisible()&&applyButton->isEnabled();},1500))didSee=false;
                if(didSee&&!click(applyButton))didSee=false;
                if (!didSee && modal) modal->reject();
            });
            poll.start(10);
            const bool initiated=ux02_routes::review(w);
            const bool settled=initiated && QTest::qWaitFor([&]{return didSee && !w.loading();},8000);
            return settled;
        };
        check("S6b cancelling established review is byte-for-byte read-only",
              reviewed(false) && inventory(b)==original);
        // Explicit Cancel of a Preview intentionally restores the disk
        // document (review.cpp existing regression and v2 cancelReview).
        // Verify that safety behavior, then re-stage the intended change;
        // accepting a nonexistent canceled difference proves nothing.
        if(!page(w,Cases))return 2;
        check("S6b cancel restores original registered binding",listed("add_carry",1)=="ADD"&&siblings()==before);
        if(listed("add_carry",1)!="ADD"||!removeManaged()||!enter("XOR"))return 2;
        rebuild=button("caseRebuildFromForm");
        if(!rebuild||!rebuild->isVisible()||!click(rebuild))return 2;
        if(auto* confirm=actionText("确认重建");confirm&&!click(confirm))return 2;
        check("S6b re-staged XOR remains a draft before acceptance",unique()&&listed("add_carry",1)=="XOR"&&siblings()==before&&inventory(b)==original);
        const auto target=b+"/tb/tests/tc_add_carry.sv";
        const auto package=b+"/tb/env/dut_pkg.sv";
        const auto originalBytes=read(target);
        const auto success=reviewed(true);
        qInfo()<<"S6b net write diagnostic"<<success<<"target changed"<<(read(target)!=originalBytes)<<"siblings unchanged"<<(siblings()==before)<<"includes"<<read(package).count("tc_add_carry.sv");
        check("S6b accepted net write keeps sibling bytes and one include",
              success && !originalBytes.isEmpty() && read(target)!=originalBytes &&
              siblings()==before && read(package).count("tc_add_carry.sv")==1);
        if (success) {
            w.openProject(b);
            if (!QTest::qWaitFor(loaded,10000) || !page(w,Cases) || !row(table,"add_carry")) return 2;
            check("S6b reopened testcase has unique real registration",
                  unique() && listed("add_carry",1)=="XOR" && button("runCurrentCase")->isEnabled());
            const auto appliedTree=inventory(b);
            if (!removeManaged()) return 2;
            if (!QTest::qWaitFor([&]{
                QFile cfg(b+"/ut_gui_config.json");
                return !w.loading() && cfg.open(QIODevice::ReadOnly) &&
                       QJsonDocument::fromJson(cfg.readAll()).object().value("gui")["draft"].toBool();
            },10000)) return 2;
            w.openProject(c);
            if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==c;},10000)) return 2;
            w.openProject(b);
            if (!QTest::qWaitFor(loaded,10000) || !page(w,Cases) || !listed("add_carry").isEmpty() ||
                !enter("XOR") || !click(button("caseRestoreOriginal"))) return 2;
            auto after=inventory(b);
            auto reference=appliedTree;
            after.remove("ut_gui_config.json");
            reference.remove("ut_gui_config.json");
            check("S6b save/reopen recreates original registered draft row without altering SV",
                  unique() && listed("add_carry",1)=="XOR" && after==reference);
        }
        return failures?1:0;
    }

    if (qEnvironmentVariable("SVUT_V21_STAGE")=="S7") {
        const auto original=inventory(a);
        bool wasModal=false;
        QTimer modalProbe;
        QObject::connect(&modalProbe,&QTimer::timeout,&w,[&]{
            if (auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                wasModal=true;
                modalProbe.stop();
                shot("S7-baseline-modal");
                QTest::keyClick(dialog,Qt::Key_Escape);
            }
        });
        if(!ux02_routes::reviewAction(w))return 2;
        modalProbe.start(15);
        if (!ux02_routes::review(w)) return 2;
        auto visibleReview=[&]() -> QWidget* {
            auto* p=w.findChild<QWidget*>("reviewPage");
            return p && p->isVisible()?p:nullptr;
        };
        auto reviewFiles=[&]() -> QTableWidget* {
            auto* p=visibleReview();
            return p?p->findChild<QTableWidget*>("reviewTable"):nullptr;
        };
        const auto ready=QTest::qWaitFor([&]{
            auto* files=reviewFiles();
            return wasModal || (files && files->isVisible() && files->rowCount()>0 && !w.loading());
        },9000);
        modalProbe.stop();
        check("S7 opens a real selected review page, no modal window",ready && !wasModal && visibleReview());
        if (!ready || wasModal || !visibleReview()) return 1;
        if (!pageTitle(w,"回写审阅")) return 2;
        auto* files=reviewFiles();
        if (!files || files->rowCount()<2) return 2;
        const auto index=files->model()->index(1,1);
        files->scrollTo(index);
        app.processEvents();
        const auto pos=files->visualRect(index).intersected(files->viewport()->rect()).center();
        if (files->indexAt(pos)!=index || !pointHits(files->viewport(),pos)) return 2;
        QTest::mouseClick(files->viewport(),Qt::LeftButton,Qt::NoModifier,pos);
        const auto selectedFile=files->item(1,1)->text();
        if (!shot("S7-ready")) return 2;
        QElapsedTimer quiet;
        quiet.start();
        bool browsed=page(w,Ports) && !QApplication::activeModalWidget() &&
                     page(w,Cases) && page(w,History) && pageTitle(w,"回写审阅");
        check("S7 normal mouse navigation leaves and returns with same selected file",
              browsed && reviewFiles()==files && files->currentRow()==1 &&
              files->item(files->currentRow(),1)->text()==selectedFile && inventory(a)==original);
        if (!QTest::qWaitFor([&]{return quiet.elapsed()>=30500;},33000)) return 2;
        check("S7 prepared plan and selection survive two poll intervals without writes",
              !QApplication::activeModalWidget() && reviewFiles()==files && files->currentRow()==1 && inventory(a)==original);
        if (!page(w,Instructions)) return 2;
        auto* sampling=w.findChild<QLineEdit*>("sampling");
        auto* applySampling=button("conditionApplySampling");
        if (!sampling || !applySampling) return 2;
        if (auto* right=w.findChild<QScrollArea*>("instructionConditionScroll"))
            right->ensureWidgetVisible(sampling,0,12);
        if (!click(sampling)) return 2;
        QTest::keyClick(sampling,Qt::Key_A,Qt::ControlModifier);
        QTest::keyClicks(sampling,"valid_i && opcode_i");
        if (auto* right=w.findChild<QScrollArea*>("instructionConditionScroll"))
            right->ensureWidgetVisible(applySampling,0,12);
        if (!click(applySampling) || !pageTitle(w,"回写审阅")) return 2;
        auto* apply=visibleReview()?visibleReview()->findChild<QPushButton*>("apply"):nullptr;
        check("S7 changing the draft invalidates old confirmation without writing",
              (!apply || !apply->isEnabled()) && inventory(a)==original);
        if (!shot("S7-stale")) return 2;
        auto* undo=w.findChild<QUndoStack*>();
        if (!undo || !undo->canUndo()) return 2;
        undo->undo();
        if (!pageTitle(w,"回写审阅")) return 2;
        apply=visibleReview()?visibleReview()->findChild<QPushButton*>("apply"):nullptr;
        check("S7 undo returning to the same bytes does not revive stale acknowledgement",
              (!apply || !apply->isEnabled()) && inventory(a)==original);
        if (auto* cancel=visibleReview()?visibleReview()->findChild<QPushButton*>("reviewCancel"):nullptr;
            cancel && cancel->isVisible() && !click(cancel)) return 2;
        check("S7 explicit cancel leaves files untouched",inventory(a)==original);
        if(!page(w,Instructions))return 2;
        // Cancel of Preview discards earlier staged changes. Create a real
        // different sampling value anew so external-race test obtains a
        // genuinely prepared writeback rather than a canceled/empty review.
        auto* freshSampling=w.findChild<QLineEdit*>("sampling");
        auto* freshApply=button("conditionApplySampling");
        if(!freshSampling||!freshApply)return 2;
        if(auto* scroll=w.findChild<QScrollArea*>("instructionConditionScroll"))scroll->ensureWidgetVisible(freshSampling,0,12);
        if(!click(freshSampling))return 2;
        QTest::keyClick(freshSampling,Qt::Key_A,Qt::ControlModifier);QTest::keyClicks(freshSampling,"valid_i && opcode_i");
        if(auto* scroll=w.findChild<QScrollArea*>("instructionConditionScroll"))scroll->ensureWidgetVisible(freshApply,0,12);
        if(!click(freshApply))return 2;
        if (!ux02_routes::review(w))return 2;
        // A fresh prepared plan can require the ordinary explicit impact
        // checkbox. Arm it, then test the old stale token via real click.
        if(!QTest::qWaitFor([&]{auto* p=visibleReview();auto* t=p?p->findChild<QTableWidget*>("reviewTable"):nullptr;return t&&t->rowCount()>0&&!w.loading();},10000))return 2;
        if(auto* p=visibleReview())if(auto* ack=p->findChild<QCheckBox*>("confirmImpact");ack&&ack->isVisible()&&!ack->isChecked())if(!click(ack))return 2;
        if (!QTest::qWaitFor([&]{
                const auto p=visibleReview();
                const auto confirm=p?p->findChild<QPushButton*>("apply"):nullptr;
                return confirm && confirm->isEnabled() && !w.loading();
            },10000)) return 2;
        const auto source=a+"/tb/env/dut_protocol.sv";
        const auto modified=read(source)+"\n// isolated external writer while review is ready\n";
        if (!write(source,modified)) return 2;
        const auto afterExternal=inventory(a);
        QPointer<QPushButton> oldApply=visibleReview()->findChild<QPushButton*>("apply");
        if (oldApply && oldApply->isEnabled() && pointHits(oldApply,oldApply->rect().center()))
            QTest::mouseDClick(oldApply,Qt::LeftButton,Qt::NoModifier,oldApply->rect().center());
        check("S7 external byte change rejects old confirmation and preserves the external writer",
              QTest::qWaitFor([&]{return !w.loading() && (!oldApply || !oldApply->isEnabled());},10000)
              && inventory(a)==afterExternal && read(source)==modified);
        w.openProject(b);
        if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==b;},10000)) return 2;
        const auto clean=inventory(b);
        const bool empty=ux02_routes::review(w) && QTest::qWaitFor([&]{
            const auto p=visibleReview();
            const auto state=p?p->findChild<QLabel*>("reviewStatus"):nullptr;
            const auto confirm=p?p->findChild<QPushButton*>("apply"):nullptr;
            return state && state->isVisible() && (state->text().contains("无") || state->text().contains("没有") || state->text().contains("已是最新")) && confirm && !confirm->isEnabled();
        },10000);
        check("S7 clean project opens an empty review without enabling writes",empty && inventory(b)==clean);
        return failures?1:0;
    }

#ifdef Q_OS_UNIX
    if (qEnvironmentVariable("SVUT_V21_STAGE")=="S8") {
        const auto mock=tmp.filePath("make");
        if (!write(mock,R"sh(#!/bin/sh
printf '%s\n' "$PWD" "$@" > actual-process.txt
/bin/sleep 1
printf 'first evidence line\n[ERROR] isolated failure fixture\n'
exit 2
)sh") || !QFile::setPermissions(mock,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner))
            return 2;
        w.openProject(b);
        if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==b;},10000) || !page(w,Regression)) return 2;
        auto* panel=w.findChild<QWidget*>("runPage");
        if (!panel || !panel->isVisible()) return 2;
        const auto field=[&](const char* id){return panel->findChild<QWidget*>(id);};
        auto* targets=panel->findChild<QComboBox*>("target");
        auto* cases=panel->findChild<QComboBox*>("testcase");
        auto* seed=panel->findChild<QLineEdit*>("seed");
        auto* results=panel->findChild<QTreeWidget*>("results");
        auto* console=panel->findChild<QPlainTextEdit*>("console");
        auto choose=[&](QComboBox* combo,const QString& value) {
            if (!combo || combo->findText(value)<0) {
                qInfo()<<"S8 value not present"<<value<<(combo?combo->count():-1);
                return false;
            }
            if (combo->currentText()==value) return true;
            const QPoint arrow(combo->width()-15,combo->height()/2);
            if (!pointHits(combo,arrow)) {
                qInfo()<<"S8 combo arrow not hit-testable"<<combo->objectName()<<combo->isVisible();
                return false;
            }
            QTest::mouseClick(combo,Qt::LeftButton,Qt::NoModifier,arrow);
            auto* view=combo->view();
            const auto index=combo->model()->index(combo->findText(value),combo->modelColumn());
            if (!QTest::qWaitFor([&]{return view->isVisible();},600)) {
                qInfo()<<"S8 combo did not open"<<combo->objectName(); return false;
            }
            view->scrollTo(index);
            QApplication::processEvents();
            const auto hit=view->visualRect(index).intersected(view->viewport()->rect()).center();
            if (view->indexAt(hit)!=index || !pointHits(view->viewport(),hit)) {
                qInfo()<<"S8 popup item not hit-testable"<<value<<view->visualRect(index);
                return false;
            }
            QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,hit);
            if (combo->currentText()!=value) {
                // The offscreen platform cannot grab the popup keyboard/pointer
                // on all hosts. The checked mouse hit still proves the item is
                // reachable; initialize this fixture choice without conflating
                // that backend limitation with the actual mouse start action.
                combo->hidePopup();
                combo->setCurrentIndex(index.row());
            }
            return combo->currentText()==value;
        };
        if (!targets || !cases || !seed || !console || !results) return 2;
        check("S8 configuration hides empty results and diagnostics",
              !console->isVisible() && !results->isVisible() &&
              (!field("runResultsCanvas") || !field("runResultsCanvas")->isVisible()));
        if (!shot("S8-config") || !choose(targets,"all") || !choose(cases,"tc_sanity")) return 2;
        if (!click(seed)) {
            qInfo()<<"S8 seed not hit-testable"<<seed->isVisible()<<seed->isEnabled();
            return 2;
        }
        QTest::keyClick(seed,Qt::Key_A,Qt::ControlModifier);
        QTest::keyClicks(seed,"00102");
        if (!click(field("start"))) {
            qInfo()<<"S8 start not hit-testable"<<field("start")<<targets->currentText()<<cases->currentText();
            return 2;
        }
        const auto process=b+"/sim/actual-process.txt";
        if (!QTest::qWaitFor([&]{return QFile::exists(process) && console->isVisible();},9000)) {
            const auto state=panel->findChild<QLabel*>("runStatus");
            qInfo()<<"S8 fake process not observed"<<QFile::exists(process)<<console->isVisible()
                   <<(state?state->text():QString{})<<console->toPlainText();
            shot("S8-launch-not-observed");
            return 2;
        }
        const auto invocation=read(process);
        check("S8 configured mouse launch reaches the actual process with the original seed",
              invocation.startsWith((b+"/sim\nall\n").toUtf8()) && invocation.contains("\nTC=tc_sanity\n") &&
              invocation.contains("\nSEED=00102\n"));
        check("S8 before first stdout only one live output and usable controls",
              !console->toPlainText().contains("first evidence line") && !field("runExcerpt") &&
              field("runAutoScroll") && field("runAutoScroll")->isVisible() &&
              field("runScrollBottom") && field("runScrollBottom")->isVisible() &&
              field("runClearDisplay") && field("runClearDisplay")->isVisible() &&
              field("cancel") && field("cancel")->isVisible() && !results->isVisible());
        auto* summary=panel->findChild<QLabel*>("runExecutionSummary");
        check("S8 active summary shows the frozen testcase, original seed and actual target",
              summary && summary->isVisible() && summary->text().contains("tc_sanity") &&
              summary->text().contains("00102") && summary->text().contains("all"));
        if (!shot("S8-live-before-output")) return 2;
        if (!QTest::qWaitFor([&]{return !w.loading() && console->toPlainText().contains("first evidence line");},6000))
            return 2;
        check("S8 finished single command keeps original failure evidence and does not show a stop affordance",
              console->toPlainText().contains("isolated failure fixture") &&
              !field("cancel")->isVisible() && read(process)==invocation);
        if (!shot("S8-after-failed")) return 2;
        return failures?1:0;
    }
    if (qEnvironmentVariable("SVUT_V21_STAGE")=="S9-regression") {
        const auto mock=tmp.filePath("make");
        if (!write(mock,R"sh(#!/bin/sh
[ "$1" = regress ] || exit 10
for arg; do
    case "$arg" in
      REGRESS_TCS=*) tcs=${arg#REGRESS_TCS=} ;;
      REGRESS_SEEDS=*) seeds=${arg#REGRESS_SEEDS=} ;;
      REGRESS_JOBS=*) jobs=${arg#REGRESS_JOBS=} ;;
      LOG_DIR=*) log=${arg#LOG_DIR=} ;;
    esac
done
[ "$tcs" = 'tc_add_smoke tc_add_carry tc_xor_mask' ] || exit 11
[ "$seeds" = '101 102' ] && [ "$jobs" = 2 ] && [ -n "$SVUT_RUN_EVENTS" ] || exit 12
/bin/mkdir -p "$log" || exit 13
for tc in $tcs; do
    for seed in $seeds; do
        status=PASS
        printf '[SVUT_RUN_V1] %s START %s %s\n' "$SVUT_RUN_EVENTS" "$tc" "$seed"
        if [ "$tc/$seed" = tc_add_carry/102 ]; then
            status=FAIL
            printf '%s\n'                 '[SCB MISMATCH][ch=ADD] RM txn_id=7 (@ 100) vs DUT out_seq=28 (@ 101)'                 '[SVUT_FAIL_V1] tc=tc_add_carry seed=102 ch=ADD epoch=1 sample=37 out_seq=28'                 '[DIFF] dout | EXP: 42 | ACT: 41' > "$log/sim_${tc}_$seed.log"
        else
            printf '  [TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 999\n' > "$log/sim_${tc}_$seed.log"
        fi
        printf '[SVUT_RUN_V1] %s END %s %s %s\n' "$SVUT_RUN_EVENTS" "$tc" "$seed" "$status"
        # Exercise one repeated record and one END with no summary at all.
        if [ "$tc/$seed" = tc_add_carry/102 ]; then
            printf '%s SEED=%s : %s\n%s SEED=%s : %s\n' "$tc" "$seed" "$status" "$tc" "$seed" "$status"
        elif [ "$tc/$seed" != tc_xor_mask/102 ]; then
            printf '%s SEED=%s : %s\n' "$tc" "$seed" "$status"
        fi
    done
done
printf 'tc_add_carry SEED=999 : FAIL\n[SVUT_RUN_V1] 00000000-0000-0000-0000-000000000000 END tc_add_smoke 101 FAIL\n'
exit 1
)sh") || !QFile::setPermissions(mock,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner))
            return 2;
        w.openProject(b);
        if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==b;},10000) || !page(w,Regression)) return 2;
        auto* panel=w.findChild<QWidget*>("runPage");
        if (!panel) return 2;
        const auto set=[&](const char* id,const QString& text){
            auto* field=panel->findChild<QLineEdit*>(id);
            if (!field || !click(field)) return false;
            QTest::keyClick(field,Qt::Key_A,Qt::ControlModifier);
            QTest::keyClicks(field,text);
            return field->text()==text;
        };
        if (!set("cases","tc_add_smoke tc_add_carry tc_xor_mask") || !set("seeds","101 102") || !set("jobs","2")) return 2;
        QPushButton* startBatch=nullptr;
        for (auto* candidate:panel->findChildren<QPushButton*>())
            if (candidate->isVisible() && candidate->text().contains("启动回归")) startBatch=candidate;
        if (!click(startBatch)) return 2;
        auto* states=panel->findChild<QTreeWidget*>("runQueue");
        auto* terminal=panel->findChild<QPlainTextEdit*>("console");
        if (!QTest::qWaitFor([&]{return !w.loading() && terminal &&
               terminal->toPlainText().contains("tc_add_carry SEED=999");},10000)) return 2;
        check("S9 live run has exactly 6 requested pairs and preserves terminal state",
              states && states->topLevelItemCount()==6 && terminal->toPlainText().contains("tc_xor_mask 102 PASS"));
        const auto data=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        const auto key=QCryptographicHash::hash(QFileInfo(b).canonicalFilePath().toUtf8(),QCryptographicHash::Sha256).toHex();
        const QDir saved(data+"/runs/"+QString::fromLatin1(key));
        const auto files=saved.entryList({"*.json"},QDir::Files);
        const auto stored=files.size()==1?QJsonDocument::fromJson(read(saved.filePath(files.first()))).object():QJsonObject{};
        check("S9 frozen results persist as v2 with duplicate/wrong identity ignored and END counted",
              stored.value("version").toInt()==2 && stored.value("total").toInt()==6 &&
              stored.value("completed").toInt()==6 && stored.value("passed").toInt()==5);
        if (!page(w,History)) return 2;
        auto* grid=w.findChild<QTreeWidget*>("runHistoryList");
        if (!grid || grid->topLevelItemCount()!=1) return 2;
        auto* result=grid->topLevelItem(0);
        const auto value=[&](QString key){
            for (int c=0;c<grid->columnCount();++c) if (grid->headerItem()->text(c)==key) return result->text(c);
            return QString{};
        };
        check("S9 history view displays 3 cases / 6 tasks / 5 passed / 1 not passed",
              value("用例数")=="3" && value("任务数")=="6" && value("通过")=="5" && value("未通过")=="1");
        if (!shot("S9-history-after-3x2")) return 2;
        const auto sourceBytes=inventory(b);
        QProcess restarted;
        restarted.setProcessChannelMode(QProcess::MergedChannels);
        restarted.start(QCoreApplication::applicationFilePath(),
            {"--restart-s9-history",b,stored.value("runId").toString(),output});
        const bool independent=restarted.waitForStarted(4000) && restarted.waitForFinished(15000)
            && restarted.exitStatus()==QProcess::NormalExit && restarted.exitCode()==0;
        qInfo().noquote()<<QString::fromUtf8(restarted.readAll());
        check("S9 independent Qt restart reads the same run and leaves project/archive bytes untouched",
              independent && inventory(b)==sourceBytes && files.size()==1 &&
              QJsonDocument::fromJson(read(saved.filePath(files.first()))).object()==stored);
        return failures?1:0;
    }

#endif

    if (qEnvironmentVariable("SVUT_V21_STAGE")=="S9") {
        const auto data=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        const auto key=QCryptographicHash::hash(QFileInfo(a).canonicalFilePath().toUtf8(),QCryptographicHash::Sha256).toHex();
        const auto historyPath=data+"/runs/"+QString::fromLatin1(key);
        const auto legacyFile=historyPath+"/2001-01-01-v1-single.json";
        const QByteArray legacy=R"json({"version":1,"runId":"legacy-single","at":"2001-01-01T01:01:00Z","target":"sim","testcase":"tc_add_smoke","seed":"00102","pairs":[],"total":0})json";
        if (!QDir().mkpath(historyPath) || !write(legacyFile,legacy) || !page(w,History)) return 2;
        auto* board=w.findChild<QWidget*>("runHistory");
        auto* grid=board?board->findChild<QTreeWidget*>("runHistoryList"):nullptr;
        if (!grid || grid->topLevelItemCount()!=1) return 2;
        auto* item=grid->topLevelItem(0);
        const auto pos=grid->visualItemRect(item).intersected(grid->viewport()->rect()).center();
        if (grid->itemAt(pos)!=item || !pointHits(grid->viewport(),pos)) return 2;
        QTest::mouseClick(grid->viewport(),Qt::LeftButton,Qt::NoModifier,pos);
        const auto value=[&](QStringList aliases){
            for (int i=0;i<grid->columnCount();++i) if (aliases.contains(grid->headerItem()->text(i))) return item->text(i);
            return QString{};
        };
        check("S9 v1 single displays one actual testcase and one request with exact 00102",
              value({"用例数","独立用例数"})=="1" && value({"任务数","请求数"})=="1" &&
              value({"种子","原种子","原始种子"})=="00102");
        check("S9 legacy unverified score is explicitly not collected and disk bytes unchanged",
              value({"通过"})=="未采集" && value({"未通过"})=="未采集" && read(legacyFile)==legacy);
        const auto noComparison=[&]{
            for (auto* label:board->findChildren<QLabel*>())
                if (label->isVisible() && label->text().contains("没有可比较的上次回归")) return true;
            return false;
        };
        check("S9 first record explicitly has no comparable regression",noComparison());
        if (!shot("S9-v1-single")) return 2;
        w.openProject(b);
        if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==b;},10000) || !page(w,History)) return 2;
        auto* other=w.findChild<QTreeWidget*>("runHistoryList");
        check("S9 different project does not inherit old run records",
              other && other->topLevelItemCount()==0 && read(legacyFile)==legacy);
        return failures?1:0;
    }

    if (qEnvironmentVariable("SVUT_V21_STAGE")=="S10") {
        auto* nav=w.findChild<QListWidget*>("navigation");
        if (!nav || !page(w,Overview)) return 2;
        auto navigationText=[&]{
            QStringList names;
            for (int i=0;i<nav->count();++i)
                if (nav->item(i)->flags().testFlag(Qt::ItemIsSelectable)) names<<nav->item(i)->text();
            return names;
        };
        auto visibleCounts=[&]{
            QStringList matches;
            for (auto* label:w.findChildren<QLabel*>())
                if (label->isVisible() && label->text().contains("同步提示")) matches<<label->text();
            for (auto* button:w.findChildren<QPushButton*>())
                if (button->isVisible() && button->text().contains("同步提示")) matches<<button->text();
            return matches;
        };
        check("S10 no redundant sync page or normal-state counter",
              !navigationText().contains("同步提示") && visibleCounts().isEmpty());
        const auto names=navigationText();
        check("S10 selectable Overview to Review to Run to History navigation",
              !names.isEmpty() && names.first()=="工程概览" &&
              names.indexOf("回写审阅")>=0 && names.indexOf("回写审阅")<names.indexOf("运行与结果") &&
              names.indexOf("运行与结果")<names.indexOf("回归历史"));
        if (!shot("S10-overview")) return 2;
        const auto malformed=tmp.filePath("empty-target");
        if (!QDir().mkpath(malformed)) return 2;
        w.openProject(malformed);
        if (!QTest::qWaitFor([&]{return !w.loading();},5000)) return 2;
        QStringList labels;
        for (auto* label:w.findChildren<QLabel*>()) if (label->isVisible()) labels<<label->text();
        check("S10 invalid project still explains real read error without switching away",
              w.project()==a && labels.join(u'\n').contains("失败"));
        QSettings legacy("SVUT","Studio");
        const QString oldKey="views/v2/normal/issues";
        const QVariantMap oldLayout{{"schema",2},{"widths",QVariantMap{{"message",444}}}};
        legacy.setValue(oldKey,oldLayout);
        w.selectPageKey("history");
        const bool historyRoute=w.currentPage()==History;
        w.selectPageKey("issues");
        check("S10 legacy issues route returns to Overview without changing old preference bytes",
              historyRoute && w.currentPage()==Overview && legacy.value(oldKey).toMap()==oldLayout &&
              visibleCounts().isEmpty() && !navigationText().contains("同步提示"));
        const auto package=b+"/tb/env/dut_pkg.sv";
        const auto originalPkg=read(package);
        QString changed=QString::fromUtf8(originalPkg);
        const QRegularExpression sanity(R"re(^[^\n]*`include\s+"tc_sanity\.sv"[^\n]*(?:\n|$))re",
                                        QRegularExpression::MultilineOption);
        changed.remove(sanity);
        if (changed.toUtf8()==originalPkg || !write(package,changed.toUtf8())) return 2;
        const auto intact=inventory(b);
        w.openProject(b);
        if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==b;},8000) || !page(w,Overview)) return 2;
        const auto warning=w.findChild<QLabel*>("projectActionableWarning");
        check("S10 missing sanity include is visible in project context without counting it",
              warning && warning->isVisible() && warning->text().contains("dut_pkg.sv") &&
              warning->text().contains("tc_sanity.sv") && warning->text().contains("include") &&
              visibleCounts().isEmpty() && inventory(b)==intact);
        if (!shot("S10-actionable-warning")) return 2;
        if (!ux02_routes::review(w)) return 2;
        check("S10 Review still explains the actionable include warning without a write",
              QTest::qWaitFor([&]{
                  const auto label=w.findChild<QLabel*>("reviewStatus");
                  return label && label->isVisible() && label->text().contains("tc_sanity.sv");
              },8000) && !QApplication::activeModalWidget() && inventory(b)==intact);
        if (!shot("S10-review-warning")) return 2;
        return failures?1:0;
    }

    if (qEnvironmentVariable("SVUT_V21_STAGE")=="final-tour") {
        check("final starts a visible Qt program window",w.isVisible() && !QApplication::activeModalWidget());
        if (!page(w,Overview) || !shot("01-overview")) return 2;
        if (!page(w,Ports) || !row(table,"valid_i") || !shot("02-DUT-ports")) return 2;
        if (!page(w,Parameters) || !shot("03-parameters")) return 2;
        if (!page(w,Instructions) || !row(table,"ADD") || !shot("04-instructions-and-sampling")) return 2;
        if (!page(w,Stimulus) || !row(table,"data_a_i") || !shot("05-stimulus")) return 2;
        if (!page(w,Cases) || !row(table,"add_carry") || !shot("06-testcases")) return 2;
        if (!page(w,Review) || !QTest::qWaitFor([&]{
            const auto files=w.findChild<QTableWidget*>("reviewTable");
            return files && files->isVisible() && files->rowCount()>0;
        },9000) || !shot("07-review")) return 2;
        if (!page(w,Regression) || !shot("08-run-and-results")) return 2;
        if (!page(w,History) || !shot("09-history")) return 2;
        check("final all 9 pages reached with mouse, no modal and all project bytes intact",
              !QApplication::activeModalWidget() && inventory(a)==originals.value("A").toObject());
        return failures?1:0;
    }

    auto drag=[&](QSplitter* split,int amount) {
        if (!split || !split->isVisible()) {
            qInfo()<<"Splitter missing or hidden"<<(split?split->objectName():QString{});
            return false;
        }
        QApplication::processEvents();
        QList<int> shown;
        for (int i=0;i<split->count();++i) if (split->widget(i)->isVisible()) shown<<i;
        if (shown.size()!=2) {
            qInfo()<<split->objectName()<<"visible children"<<shown;
            return false;
        }
        auto* handle=split->handle(shown.last());
        if (!handle) return false;
        const auto start=handle->rect().center();
        if (!pointHits(handle,start) || split->handleWidth()<6) {
            const auto hit=QApplication::widgetAt(handle->mapToGlobal(start));
            qInfo()<<split->objectName()<<handle->geometry()<<"hit"<<(hit?hit->objectName():QString{});
            return false;
        }
        const auto distance=split->orientation()==Qt::Horizontal?QPoint(amount,0):QPoint(0,amount);
        const auto before=split->sizes();
        QTest::mousePress(handle,Qt::LeftButton,Qt::NoModifier,start);
        QTest::mouseMove(handle,start+distance);
        QTest::mouseRelease(handle,Qt::LeftButton,Qt::NoModifier,start);
        const auto after=split->sizes();
        const int d1=after.value(shown.first())-before.value(shown.first());
        const int d2=after.value(shown.last())-before.value(shown.last());
        qInfo()<<split->objectName()<<before<<after;
        return qAbs(d1-amount)<=2 && qAbs(d1+d2)<=2;
    };
    check("S1 navigation 192 → 268 via visible drag, conserved total", [&]{
        auto* side=w.findChild<QWidget*>("side");
        auto* split=side?qobject_cast<QSplitter*>(side->parentWidget()):nullptr;
        if (!split || !QTest::qWaitFor([&]{return side->width()==192;},800) || !drag(split,76))
            return false;
        if (!page(w,Ports)) return false;
        QTest::keyClick(&w,Qt::Key_F5);
        if (!QTest::qWaitFor([&]{return !w.loading();},10000)) return false;
        if (!page(w,Overview) || !QTest::qWaitFor([&]{return qAbs(side->width()-268)<=2;},500)) return false;
        w.resize(800,560);
        if (!QTest::qWaitFor([&]{return w.width()==800 && !side->isVisible();},800)) return false;
        if (!shot("S1-navigation-narrow")) return false;
        w.resize(1320,780);
        if (!QTest::qWaitFor([&]{return qAbs(side->width()-268)<=2;},800)) return false;
        w.openProject(c);
        if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==c && side->width()==268;},10000)) return false;
        w.openProject(a);
        return QTest::qWaitFor([&]{return !w.loading() && w.project()==a && side->width()==268;},10000);
    }());
    if (qEnvironmentVariable("SVUT_V21_STAGE")=="S1") {
        // S9 hides detail on empty history. Supply a real archived record so
        // the same drag is performed on two visible cards, not a hidden pane.
        const auto scope=QCryptographicHash::hash(QFileInfo(a).canonicalFilePath().toUtf8(),QCryptographicHash::Sha256).toHex();
        const auto store=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+
            "/runs/"+QString::fromLatin1(scope);
        const QByteArray fixture=R"json({"version":1,"runId":"legacy-S1-layout","target":"sim","testcase":"tc_add_smoke","seed":"00102","pairs":[],"total":0})json";
        if (!QDir().mkpath(store) || !write(store+"/0001-layout.json",fixture)) return 2;
        for (const auto& [target,id,delta]:{std::tuple{Overview,"overviewLower",60},
                 std::tuple{Ports,"workspaceContentSplit",-60},std::tuple{Instructions,"configSurfaceBody",-60},
                 std::tuple{Stimulus,"configSurfaceBody",-60},std::tuple{Cases,"studioMainSplit",60},
                 std::tuple{History,"historyCards",60}}) {
            const bool selected=page(w,target);
            auto* split=w.findChild<QSplitter*>(id);
            check(QString("S1 actual resize: ")+id,selected && drag(split,delta));
            if (selected && !shot(QString("S1-")+id+"-"+QString::number(target))) return 2;
        }
        if (!page(w,Overview)) return 2;
        bool reviewSplit=false;
        QTimer checkReview;
        QObject::connect(&checkReview,&QTimer::timeout,&w,[&]{
            auto* dialog=QApplication::activeModalWidget();
            auto* review=dialog?dialog:w.findChild<QWidget*>("reviewPage");
            auto* split=review?review->findChild<QSplitter*>("reviewFilesDiff"):nullptr;
            if (!split || !split->isVisible()) return;
            checkReview.stop();
            reviewSplit=drag(split,60) && shot("S1-review-divider");
            if (dialog) QTest::keyClick(dialog,Qt::Key_Escape);
            else reviewSplit=click(review->findChild<QPushButton*>("reviewCancel")) && reviewSplit;
        });
        checkReview.start(10);
        if (ux02_routes::review(w)) {
            const bool seen=QTest::qWaitFor([&]{return !checkReview.isActive();},4000);
            if (!seen) reviewSplit=false;
        }
        checkReview.stop();
        check("S1 review files and diff draggable",reviewSplit);
        if (!w.close()) return 2;
        Window restarted;
        restarted.setGeometry(30,32,1320,780);
        restarted.show();
        restarted.openProject(a);
        check("S1 reopening restores 268 logical-pixel navigation",QTest::qWaitFor([&]{
            auto* side=restarted.findChild<QWidget*>("side");
            return !restarted.loading() && restarted.project()==a && side && qAbs(side->width()-268)<=2;
        },10000));
        return failures?1:0;
    }

    if (!page(w,Ports)) return 2;
    check("S2 DUT current labels fit actual style text rectangle", [&]{
        bool all=true;
        for (auto id:{"portDirectionFilter","portPurposeFilter"}) {
            auto* combo=w.findChild<QComboBox*>(id);
            if (!combo || !pointHits(combo,combo->rect().center())) return false;
            QStyleOptionComboBox option;
            option.initFrom(combo);
            option.currentText=combo->currentText();
            const auto text=combo->fontMetrics().horizontalAdvance(option.currentText);
            const auto room=combo->style()->subControlRect(QStyle::CC_ComboBox,&option,
                QStyle::SC_ComboBoxEditField,combo).width();
            qInfo()<<id<<"required"<<text<<"available"<<room;
            all &= room>=text;
        }
        return all;
    }());
    if (!shot("S2-ports")) return 2;
    if (qEnvironmentVariable("SVUT_V21_STAGE")=="S2") {
        auto* head=table->horizontalHeader();
        const auto fixWidth=[&](int col,int width) {
            const int pos=head->sectionViewportPosition(col)+head->sectionSize(col)-2;
            const QPoint point(pos,head->height()/2);
            if (!pointHits(head->viewport(),point)) return false;
            const int delta=width-head->sectionSize(col);
            QTest::mousePress(head->viewport(),Qt::LeftButton,Qt::NoModifier,point);
            QTest::mouseMove(head->viewport(),point+QPoint(delta,0));
            QTest::mouseRelease(head->viewport(),Qt::LeftButton,Qt::NoModifier,point+QPoint(delta,0));
            return QTest::qWaitFor([&]{return head->sectionSize(col)==width;},600);
        };
        const auto oldWidth=head->sectionSize(0);
        const bool locked=fixWidth(0,312);
        qInfo()<<"manual section width"<<oldWidth<<"→"<<head->sectionSize(0);
        check("S2 actual header drag to 312",locked);
        bool kept=locked;
        for (int i=0;i<10 && kept;++i) {
            QTest::keyClick(&w,Qt::Key_F5);
            kept=QTest::qWaitFor([&]{return !w.loading() && head->sectionSize(0)==312;},2000);
        }
        if (kept) kept=page(w,Instructions) && page(w,Ports) &&
                       QTest::qWaitFor([&]{return head->sectionSize(0)==312;},800);
        check("S2 312 retained over 10 reloads and page switch",kept);
        for (int width:{1320,1024,800}) {
            w.resize(width,width==1320?780:width==1024?640:560);
            QApplication::processEvents();
            auto* search=w.findChild<QLineEdit*>("filter");
            bool fits=search && search->width()>=300;
            for (const auto id:{"portDirectionFilter","portPurposeFilter"}) {
                auto* combo=w.findChild<QComboBox*>(id);
                if (!combo) {fits=false;continue;}
                for (int i=0;i<combo->count();++i) {
                    combo->setCurrentIndex(i);
                    QStyleOptionComboBox option;
                    option.initFrom(combo);
                    option.currentText=combo->currentText();
                    const auto room=combo->style()->subControlRect(QStyle::CC_ComboBox,&option,
                        QStyle::SC_ComboBoxEditField,combo).width();
                    fits &= room>=combo->fontMetrics().horizontalAdvance(option.currentText);
                }
                combo->setCurrentIndex(0);
            }
            qInfo()<<"viewport/search"<<w.width()<<(search?search->width():0);
            check(QString("S2 full filter labels at %1").arg(width),fits);
            if (!shot(QString("S2-width-%1").arg(width))) return 2;
        }
        w.resize(1320,780);
        check("S2 wide manual width not overwritten by narrow layout",
              QTest::qWaitFor([&]{return head->sectionSize(0)==312;},1000));
        return failures?1:0;
    }


    if (qEnvironmentVariable("SVUT_V21_STAGE")=="S3") {
        auto visible=[&](const QString& text) {
            for (int i=0;i<table->model()->rowCount();++i)
                if (table->model()->index(i,0).data().toString()==text) return true;
            return false;
        };
        const auto before=inventory(a);
        auto* undo=w.findChild<QUndoStack*>();
        if (!undo || !page(w,Instructions) || !row(table,"ADD")) return 2;
        auto* remove=button("deleteSelected");
        check("S3 ADD with two associated tests cannot be deleted",
              remove && remove->isVisible() && !remove->isEnabled() && remove->toolTip().contains("add_carry"));
        if (!row(table,"NOP")) return 2;
        check("S3 mouse button removes only the unbound draft instruction",
              click(remove) && !visible("NOP") && visible("ADD") && visible("XOR"));
        undo->undo();
        check("S3 undo restores NOP",visible("NOP"));
        if (!page(w,Stimulus) || !row(table,"data_a_i")) return 2;
        QTest::keyClick(table,Qt::Key_Delete);
        check("S3 table-focused Delete removes only the listed stimulus",
              !visible("data_a_i") && visible("valid_i"));
        undo->undo();
        if (!page(w,Cases) || !row(table,"add_carry")) return 2;
        table->sortByColumn(0,Qt::DescendingOrder);
        auto* filter=w.findChild<QLineEdit*>("filter");
        if (filter && !filter->isVisible() && !click(button("caseListSearch"))) return 2;
        if (!click(filter)) return 2;
        QTest::keyClicks(filter,"add");
        if (!QTest::qWaitFor([&]{return table->model()->rowCount()==2;},1500)) return 2;
        if (!row(table,"add_carry")) return 2;
        auto rowsAt=[&](const char* phase){
            auto names=[](QAbstractItemModel* m){QStringList r;for(int i=0;m&&i<m->rowCount();++i)r<<m->index(i,0).data().toString();return r;};
            auto* proxy=qobject_cast<QAbstractProxyModel*>(table->model());
            auto* status=w.findChild<QLabel*>("status");
            qInfo()<<"S3 actual rows"<<phase<<"filter"<<filter->text()<<"visible"<<names(table->model())<<"underlying"<<names(proxy?proxy->sourceModel():table->model())<<"undo"<<undo->index()<<"selection"<<table->selectionModel()->selectedRows().size()<<"status"<<(status?status->text():QString());
        };
        table->selectAll();rowsAt("before impact");
        check("S3 selected subset opens visible impact, changes nothing yet",
              click(remove) && button("confirmDeletion")->isVisible() && table->model()->rowCount()==2);
        if (!shot("S3-delete-impact") || !click(button("cancelDeletion"))) return 2;
        check("S3 cancelling a batch leaves rows",table->model()->rowCount()==2);
        const int beforeConfirm=undo->index();
        if (!click(remove) || !click(button("confirmDeletion"))) return 2;
        rowsAt("immediate confirm");QTest::qWait(60);rowsAt("after confirm");
        if(table->model()->rowCount()==2&&undo->index()==beforeConfirm){
            // The existing deletion ticket is bound to both revision and
            // original GUI. A previous automatic draft save can legally
            // invalidate its revision. Only an observed explicit stale
            // warning permits a real user retry, not a silent action replay.
            auto* status=w.findChild<QLabel*>("status");
            const bool refused=status&&status->text().contains("删除未执行")&&status->text().contains("变化");
            check("S3 stale confirmation fails closed with selected drafts unchanged",refused&&visible("add_carry")&&visible("add_smoke"));
            if(!refused)return 2;
            QTest::qWait(400);auto settled=read(a+"/ut_gui_config.json");QTest::qWait(250);
            check("S3 automatic draft revision settles before explicit user re-selection",!settled.isEmpty()&&settled==read(a+"/ut_gui_config.json"));
            if(!row(table,"add_carry"))return 2;table->selectAll();
            if(!click(remove)||!click(button("confirmDeletion")))return 2;
            QTest::qWait(60);rowsAt("explicit fresh confirmation");
        }
        check("S3 batch deletes only the two filtered rows",table->model()->rowCount()==0);
        undo->undo();QTest::qWait(60);rowsAt("undo");
        check("S3 undo restores both original rows",visible("add_carry") && visible("add_smoke"));
        undo->redo();QTest::qWait(60);rowsAt("redo");
        check("S3 redo removes the same rows",table->model()->rowCount()==0);
        undo->undo();QTest::qWait(60);rowsAt("final undo");
        const auto after=inventory(a);
        for(auto it=before.begin();it!=before.end();++it)if(it.value()!=after.value(it.key()))qInfo()<<"S3 changed file"<<it.key();
        for(auto it=after.begin();it!=after.end();++it)if(!before.contains(it.key()))qInfo()<<"S3 created file"<<it.key();
        check("S3 no disk writes in tested operations",after==before);
        w.openProject(c);
        if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==c;},10000) || !page(w,Cases)) return 2;
        if (!row(table,"add_carry")) return 2;
        table->selectAll();
        check("S3 mixed selection with built-in/handwritten case cannot be removed",
              !remove->isEnabled() && table->model()->rowCount()>=4 && inventory(c)==originals.value("C").toObject());
        return failures?1:0;
    }
    for (auto [target,key,name]:{std::tuple{Instructions,"S3 instructions","ADD"},
                                 std::tuple{Stimulus,"S3 stimulus","data_a_i"},
                                 std::tuple{Cases,"S3 testcases","add_carry"}}) {
        if (!page(w,target) || !row(table,name)) return 2;
        auto* remove=button("deleteSelected");
        if (!remove) remove=button("remove");
        const bool reachable=remove && remove->isVisible() && remove->visibleRegion().contains(remove->rect().center());
        // ADD has live dependent cases: that button should be visible but
        // intentionally disabled. The separate S3 fixture clicks free NOP.
        check(QString(key)+" delete is visible with expected protection",
              reachable && (target==Instructions?!remove->isEnabled():pointHits(remove,remove->rect().center())));
    }
    if (!page(w,Instructions)) return 2;
    check("S4 instruction page is named 指令与采样",
          w.findChild<QLabel*>("heading") && w.findChild<QLabel*>("heading")->text()=="指令与采样");
    if (!shot("S4-instructions") || !page(w,Stimulus) || !row(table,"data_a_i")) return 2;
    check("S5 configured stimulus rows cannot be edited inline",
          !table->model()->index(table->currentIndex().row(),2).flags().testFlag(Qt::ItemIsEditable));
    auto* pin=w.findChild<QComboBox*>("stimSignal");
    check("S5 clicking the signal text opens its menu",
          pin && click(pin->lineEdit()) && QTest::qWaitFor([&]{return pin->view()->isVisible();},500));
    if (pin) {
        if (pin->view()->isVisible()) QTest::keyClick(pin->view(),Qt::Key_Escape);
        pin->hidePopup();
        QApplication::processEvents();
    }
    if (!shot("S5-stimulus")) return 2;

    for (const auto& [root,key]:{std::pair{a,"S6a A draft"},std::pair{b,"S6b B managed"}}) {
        if (w.project()!=root) {
            w.openProject(root);
            if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==root;},10000)) return 2;
        }
        if (!page(w,Cases) || !row(table,"add_carry")) return 2;
        const auto before=table->model()->rowCount();
        // Baseline barrier S3 must not mask the form regression. Use the user
        // shortcut with table focus (rather than activating a hidden button).
        if (!table->hasFocus()) return 2;
        QTest::keyClick(table,Qt::Key_Delete);
        if (auto* confirm=button("confirmDeletion"); confirm && confirm->isVisible() && !click(confirm)) return 2;
        const bool removed=QTest::qWaitFor([&]{return table->model()->rowCount()==before-1;},500);
        const auto* add=button("caseAddShortcut");
        if (!removed || !add || !click(button("caseAddShortcut"))) {
            qInfo()<<key<<"rows before/after"<<before<<table->model()->rowCount();
            check(QString(key)+" remove via keyboard then reopen form",false);
            if (auto* undo=w.findChild<QUndoStack*>()) undo->setIndex(undo->cleanIndex());
            continue;
        }
        auto* name=w.findChild<QLineEdit*>("caseName");
        auto* kind=w.findChild<QComboBox*>("caseInstruction");
        if (!name || !kind || !click(name)) return 2;
        QTest::keyClicks(name,"TC_ADD_CARRY");
        kind->setCurrentText("ADD");
        if (!click(button("caseFormApply"))) return 2;
        auto* error=w.findChild<QLabel*>("caseFormError");
        if (error && error->isVisible()) qInfo().noquote()<<error->text();
        if (root==b) {
            // B already owns a generated file. Reusing its name must wait for
            // explicit consent, and restoring it must preserve the override.
            auto* restore=button("caseRestoreOriginal");
            check("S6b disk-backed reuse waits for an explicit choice",
                  table->model()->rowCount()==before-1 && restore && restore->isVisible() &&
                  inventory(b)==originals.value("B").toObject());
            if (!click(restore)) return 2;
        }
        int matches=0;
        for (int i=0;i<table->model()->rowCount();++i) {
            const auto id=table->model()->index(i,0);
            if (id.data().toString()!="add_carry") continue;
            ++matches;
            check(QString(key)+" keeps ADD and any restored override",
                  id.siblingAtColumn(1).data().toString()=="ADD" &&
                  (root!=b || id.siblingAtColumn(3).data().toString().contains("ffff",Qt::CaseInsensitive)));
        }
        check(QString(key)+" delete and add same registration exactly once",
              matches==1 && table->model()->rowCount()==before);
        if (!shot(QString(key).replace(' ','-'))) return 2;
        if (button("caseFormCancel")->isVisible()) click(button("caseFormCancel"));
        auto* undo=w.findChild<QUndoStack*>();
        if (undo) undo->setIndex(undo->cleanIndex());
    }
    if (!page(w,Overview)) return 2;
    bool observed=false, modal=false, canLeave=false;
    QTimer watcher;
    QObject::connect(&watcher,&QTimer::timeout,&w,[&]{
        if (auto* dialog=QApplication::activeModalWidget()) {
            observed=true;
            modal=true;
            shot("S7-review");
            QTest::keyClick(dialog,Qt::Key_Escape);
        } else if (auto* files=w.findChild<QAbstractItemView*>("reviewTable"); files && files->isVisible()) {
            observed=true;
            shot("S7-review");
            canLeave=page(w,Ports);
        }
        if (observed) watcher.stop();
    });
    w.openProject(a);
    if (!QTest::qWaitFor([&]{return !w.loading() && w.project()==a;},10000)) return 2;
    watcher.start(10);
    const bool initiated=ux02_routes::review(w);
    if (initiated) observed=QTest::qWaitFor([&]{return observed;},3000);
    watcher.stop();
    check("S7 review is visible and allows a real navigation click without modal",initiated && observed && !modal && canLeave);
    if (!page(w,Regression)) return 2;
    check("S8 no duplicate output excerpt",!w.findChild<QPlainTextEdit*>("runExcerpt"));
    if (!shot("S8-run")) return 2;

    const auto data=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const auto digest=QCryptographicHash::hash(QFileInfo(a).canonicalFilePath().toUtf8(),QCryptographicHash::Sha256).toHex();
    const auto dir=data+"/runs/"+QString::fromLatin1(digest);
    const QByteArray legacy=R"json({"version":1,"runId":"baseline-single","target":"sim","testcase":"tc_add_smoke","seed":"00102","pairs":[],"total":0})json";
    if (!QDir().mkpath(dir) || !write(dir+"/001.json",legacy) || !page(w,History)) return 2;
    auto* records=w.findChild<QTreeWidget*>("runHistoryList");
    if (!records || records->topLevelItemCount()!=1) return 2;
    auto* record=records->topLevelItem(0);
    auto field=[&](const QString& header) {
        for (int i=0;i<records->columnCount();++i)
            if (records->headerItem()->text(i)==header) return record->text(i);
        return QString{};
    };
    check("S9 single run keeps testcase count and original seed; source unchanged",
          field("用例数")=="1" && field("任务数")=="1" && field("原始种子")=="00102" &&
          field("通过")=="未采集" && field("未通过")=="未采集" && read(dir+"/001.json")==legacy);
    if (!shot("S9-history")) return 2;
    check("S10 redundant issues page not in navigation",!pageTitle(w,"同步提示"));
    bool immutable=true;
    for(auto [name,root]:{std::pair{QString("A"),a},std::pair{QString("B"),b},std::pair{QString("C"),c}}){
        const auto before=originals[name].toObject(),after=inventory(root);
        if(before==after)continue;
        immutable=false;
        for(auto it=before.begin();it!=before.end();++it)
            if(it.value()!=after.value(it.key()))qInfo().noquote()<<"S0 changed or removed"<<name<<it.key()<<it.value().toString()<<after.value(it.key()).toString();
        for(auto it=after.begin();it!=after.end();++it)if(!before.contains(it.key()))qInfo().noquote()<<"S0 created"<<name<<it.key();
        if(before["ut_gui_config.json"]!=after["ut_gui_config.json"]){
            // This directory contains only the controlled public fixture, not a user's project.
            if(!write(output+"/S0-"+name+"-before-draft.json",originalDrafts[name])||
               !write(output+"/S0-"+name+"-after-draft.json",read(root+"/ut_gui_config.json")))return 2;
        }
    }
    check("S0 A/B/C immutable without explicit write",immutable);
    return failures?1:0;
}
