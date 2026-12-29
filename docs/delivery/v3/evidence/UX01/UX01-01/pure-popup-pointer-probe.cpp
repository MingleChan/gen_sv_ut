// UX00 baseline inventory observer. Links the actual svut_desktop used by Studio.
// QAction::trigger, invokeMethod, internal page setters and mock responses are NOT used.
#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtWidgets>
#include <QtTest>
#include <cstdio>
using namespace svut::desktop;
#define CHECK(expr) do { if(!(expr)){qCritical()<<"GUI-BASELINE assertion failed, line"<<__LINE__<<#expr;return 1;} }while(false)
static void record(const QStringList &fields) {
    const auto bytes=fields.join('\t').toUtf8();
    std::fwrite(bytes.constData(),1,size_t(bytes.size()),stdout); std::fputc('\n',stdout);std::fflush(stdout);
}
int main(int argc,char **argv) {
    CHECK(argc==3);
    QTemporaryDir temp;
    CHECK(temp.isValid());
    for(auto prefix:{"XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","HOME"}){
        auto dir=temp.filePath(prefix); CHECK(QDir().mkpath(dir)); qputenv(prefix,QFile::encodeName(dir));
    }
    for(auto format:{QSettings::IniFormat,QSettings::NativeFormat}) {
        QSettings::setPath(format,QSettings::UserScope,temp.filePath("prefs/user"));
        QSettings::setPath(format,QSettings::SystemScope,temp.filePath("prefs/system"));
    }
    QApplication app(argc,argv);
    Window w;w.resize(1600,930);w.show();
    CHECK(QTest::qWaitForWindowExposed(&w,5000));
    record({"meta","Qt",qVersion(),"QPA",app.platformName(),"window","1600x930"});
    auto* bar=w.findChild<QMenuBar*>("studioMenu");auto* m=w.findChild<QMenu*>("verifyMenu");
    CHECK(bar && m && bar->isVisible()); CHECK(m->actions().size()==14);
    auto pop=[&]{
        w.activateWindow();
        const auto r=bar->actionGeometry(m->menuAction());
        if(!bar->isVisible()||!r.isValid())return false;
        QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,r.center());
        return QTest::qWaitFor([&]{return m->isVisible();},1800);
    };
    auto row=[&](int i){
        auto* a=m->actions().at(i);
        const auto r=m->actionGeometry(a);
        if(!a->isEnabled()||!a->isVisible()||!r.isValid()||m->actionAt(r.center())!=a)return false;
        const QPoint at=r.center();
        auto* hit=QApplication::widgetAt(m->mapToGlobal(at));
        if(!m->visibleRegion().contains(at)||!hit||(hit!=m&&!m->isAncestorOf(hit))){
            qWarning()<<"mouse route not hit"<<a->text()<<hit;return false;
        }
        QTest::mouseMove(m,at);QTest::qWait(70);
        if(m->activeAction()!=a){qWarning()<<"mouse hover did not select"<<a->text()<<m->activeAction();return false;}
        QTest::mouseClick(m,Qt::LeftButton,Qt::NoModifier,at);QTest::qWait(100);
        return !m->isVisible();
    };
    auto inventory=[&](const QString& state){
        if(!pop())return false;
        for(int i=0;i<m->actions().size();++i){
            auto* a=m->actions().at(i);
            record({"menu-item",state,QString::number(i+1),a->text(),a->objectName().isEmpty()?"(unnamed)":a->objectName(),a->isEnabled()?"enabled":"disabled",a->shortcut().toString()});
        }
        QTest::keyClick(m,Qt::Key_Escape);QTest::qWait(40);return !m->isVisible();
    };
    CHECK(inventory("no-project"));
    auto scenario=[&]{
        bool observed=false;
        if(!pop())return false;
        QTimer closer;closer.setInterval(30);QObject::connect(&closer,&QTimer::timeout,&w,[&]{
            if(auto* d=w.findChild<QDialog*>("scenarioEditorDialog"); d && d->isVisible()) {
                auto* b=d->findChild<QPushButton*>("scenarioClose");
                if(b&&b->isVisible()){closer.stop();observed=true;QTest::mouseClick(b,Qt::LeftButton);}
                else d->reject();
            }
        });
        closer.start();const bool dispatched=row(1);const bool seen=QTest::qWaitFor([&]{return observed;},1000);if(!seen||!dispatched||!observed)qWarning()<<"scenario: menuclosed"<<dispatched<<"dialogclicked"<<observed;return dispatched&&observed;
    };
    CHECK(scenario());record({"menu-mouse-only","no-project","2","scenarioEditorDialog opened and Close clicked"});
    const auto path=temp.filePath("project");
    QProcess fixture;fixture.start(argv[1],{"project-ir","create",argv[2],path});
    CHECK(fixture.waitForFinished(30000)&&fixture.exitStatus()==QProcess::NormalExit&&fixture.exitCode()==0);
    record({"fixture","project-ir create","examples/increment.sv","exit=0","stdout_bytes="+QString::number(fixture.readAllStandardOutput().size())});
    w.openProject(path);
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==path;},20000));
    CHECK(inventory("clean-project-overview"));
    for(int i=0;i<12;++i){
        if(i==1){CHECK(scenario());record({"menu-mouse-only","project","2","scenarioEditorDialog opened and Close clicked"});continue;}
        CHECK(pop());CHECK(row(i));QString observed;
        if(i==0){CHECK(w.currentPage()==Regression);observed="old Regression page";}
        else if(i>=2&&i<=4){
            const QString id=QStringList{"validationToolsPanel","dpiModelPanel","aiAssistPanel"}.at(i-2);
            auto* pane=w.findChild<QWidget*>(id);CHECK(w.currentPage()==Overview&&pane&&pane->isVisible());observed=id;
        }else if(i==5||i==11){
            const QString id=i==5?"parameterSweepDialog":"sequenceShrinkDialog";
            auto* pane=w.findChild<QDialog*>(id);
            CHECK(pane&&pane->isVisible());observed=id;
            QTest::keyClick(pane,Qt::Key_Escape);QTest::qWait(70);
            CHECK(!w.findChild<QDialog*>(id)||!w.findChild<QDialog*>(id)->isVisible());
        }else{
            auto* t=w.findChild<QTabWidget*>("coverageWorkspaceTabs");
            const int expected=QList<int>{2,0,3,4,5}.at(i-6);
            CHECK(t&&t->isVisible()&&t->currentIndex()==expected);
            observed=t->objectName()+"/"+t->tabText(t->currentIndex());
        }
        record({"menu-mouse-only","clean-project",QString::number(i+1),observed});
    }
    const auto selectPort=[&](const QString& name){
        auto* nav=w.findChild<QListWidget*>("navigation");
        auto* table=w.findChild<QTableView*>("workingTable");
        if(!nav||!nav->isVisible()||!table)return false;
        for(int j=0;j<nav->count();++j){const auto* item=nav->item(j);
            if(!item->data(Qt::UserRole).isValid()||item->data(Qt::UserRole).toInt()!=Ports)continue;
            nav->scrollToItem(item);QTest::qWait(25);
            QTest::mouseClick(nav->viewport(),Qt::LeftButton,Qt::NoModifier,nav->visualItemRect(item).center());break;}
        if(w.currentPage()!=Ports||!table->isVisible())return false;
        for(int j=0;j<table->model()->rowCount();++j){
            const auto ix=table->model()->index(j,0);if(ix.data().toString()!=name)continue;
            table->scrollTo(ix);QTest::qWait(25);
            QTest::mouseClick(table->viewport(),Qt::LeftButton,Qt::NoModifier,table->visualRect(ix).center());
            return table->currentIndex().siblingAtColumn(0).data().toString()==name;
        }
        return false;
    };
    CHECK(selectPort("dout"));CHECK(pop());CHECK(!m->actions().at(12)->isEnabled()&&!m->actions().at(13)->isEnabled());
    record({"selection","output:dout","13,14","both disabled"});
    QTest::keyClick(m,Qt::Key_Escape);
    CHECK(selectPort("din"));CHECK(pop());CHECK(row(12));CHECK(w.currentPage()==Instructions);
    auto* sampling=w.findChild<QLineEdit*>("sampling");CHECK(sampling&&sampling->isVisible());
    record({"menu-mouse-only","selected-input:din","13","instruction sampling editor visible"});
    CHECK(selectPort("din"));CHECK(pop());CHECK(row(13));CHECK(w.currentPage()==Stimulus);
    auto* stimulus=w.findChild<QComboBox*>("stimSignal");CHECK(stimulus&&stimulus->isVisible()&&stimulus->currentText()=="din");
    record({"menu-mouse-only","selected-input:din","14","stimulus editor opened with din selected"});
    record({"boundary","navigation and preconditions only","no formula written, run, sign-off, X11 or human trial"});
    return 0;
}
