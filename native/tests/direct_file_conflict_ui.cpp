// Independent UX02 route migration safety test: actual visible zone menu,
// real text editing, external file change during modal editor, actual save.
// Do not invoke Window::editProjectFileDirect or QAction::trigger.
#include "gui/window.hpp"
#include "ux02_visible_routes.hpp"
#include <QtWidgets>
#include <QTest>
#include <QTemporaryDir>

using namespace svut::desktop;
namespace {
#define CHECK(x) do { if (!(x)) { qCritical()<<"direct_file_conflict_ui line"<<__LINE__<<#x; return false; } } while(0)
QByteArray read(const QString& name) {
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly)) qFatal("fixture unreadable");
    return file.readAll();
}
void externalWrite(const QString& name,const QByteArray& bytes) {
    QSaveFile file(name);
    if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())
        qFatal("fixture external edit failed");
}
bool exercise(const QString& cli,const QString& rtl,const QString& root,const char* actionId,const QString& relative,bool conflict) {
    QProcess gen;gen.start(cli,{"project-ir","create",rtl,root});
    CHECK(gen.waitForStarted(5000)&&gen.waitForFinished(15000)&&gen.exitCode()==0&&gen.exitStatus()==QProcess::NormalExit);
    Window w;w.resize(1280,1000);w.move(50,30);w.show();CHECK(QTest::qWaitForWindowExposed(&w));
    w.activateWindow();CHECK(QTest::qWaitForWindowActive(&w));
    w.openProject(root);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==root;},12000));
    const QString path=root+"/"+relative;
    const QByteArray before=read(path),external=before+"\n# outside change must survive\n";
    QTimer dialogWatch;dialogWatch.setInterval(20);
    QElapsedTimer clock;clock.start();
    bool editorOpened=false,typed=false,warningSeen=false,retained=false,cancelled=false;
    QObject::connect(&dialogWatch,&QTimer::timeout,&w,[&]{
        if(clock.elapsed()>18000) {dialogWatch.stop();qFatal("direct file editor test timed out");}
        auto modal=QApplication::activeModalWidget();
        if(!modal)return;
        if(auto* warning=qobject_cast<QMessageBox*>(modal);warning && typed && !warningSeen && conflict) {
            if(!warning->text().contains("源文件已变化"))qFatal("unexpected conflict warning");
            warningSeen=true;
            auto* ok=warning->button(QMessageBox::Ok);
            if(!ux02_routes::mouse(ok))qFatal("conflict warning not visibly dismissible");
            return;
        }
        if(auto* warning=qobject_cast<QMessageBox*>(modal);warning && warningSeen && retained){
            auto* discard=warning->button(QMessageBox::Discard);
            if(!discard||!ux02_routes::mouse(discard))qFatal("discard confirmation not reachable");
            cancelled=true;dialogWatch.stop();return;
        }
        if(modal->objectName()!="directFileEditorDialog")return;
        auto editor=modal->findChild<QPlainTextEdit*>("directFileEditor");
        auto box=modal->findChild<QDialogButtonBox*>();
        if(!editor||!box||!QTest::qWaitForWindowExposed(modal))qFatal("missing actual direct editor");
        if(!editorOpened) {
            editorOpened=true;
            // Disable this watcher while nested Save opens a modal warning.
            dialogWatch.stop();
            if(!ux02_routes::mouse(editor))qFatal("editor is not interactable");
            QTest::keyClick(editor,Qt::Key_End,Qt::ControlModifier);
            QTest::keyClick(editor,Qt::Key_Return);
            QTest::keyClicks(editor,"# direct draft marker");
            typed=editor->toPlainText().contains("# direct draft marker")&&editor->document()->isModified();
            if(!typed)qFatal("actual keyboard editing did not modify text");
            if(conflict)externalWrite(path,external);
            // A separate single-shot timer can dismiss the nested warning.
            // Do not acknowledge other warnings or substitute a save API.
            QTimer::singleShot(100,&w,[&]{
                if(auto warning=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());warning&&conflict&&!warningSeen){
                    if(!warning->text().contains("源文件已变化"))qFatal("unexpected modal after save");
                    warningSeen=true;
                    if(!ux02_routes::mouse(warning->button(QMessageBox::Ok)))qFatal("visible conflict dismiss failed");
                }
            });
            if(!ux02_routes::mouse(box->button(QDialogButtonBox::Save)))qFatal("actual save not reachable");
            if(conflict && warningSeen) {
                retained=modal->isVisible()&&editor->toPlainText().contains("# direct draft marker")&&editor->document()->isModified();
                if(!retained)qFatal("conflict destroyed user's editor input");
                if(read(path)!=external)qFatal("external file overwritten despite warning");
                QTimer::singleShot(100,&w,[&]{
                    auto* warning=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                    if(!warning||!warning->button(QMessageBox::Discard)||!ux02_routes::mouse(warning->button(QMessageBox::Discard)))qFatal("cancel/discard confirmation not clickable");
                    cancelled=true;
                });
                if(!ux02_routes::mouse(box->button(QDialogButtonBox::Cancel)))qFatal("editor not dismissible after conflict");
            }
        }
    });
    dialogWatch.start();
    const bool routed=ux02_routes::action(w,Overview,actionId);
    dialogWatch.stop();
    const auto now=read(path);
    qInfo()<<actionId<<"externalConflict"<<conflict<<"actualRoute"<<routed<<"editorOpened"<<editorOpened
           <<"typed"<<typed<<"warningSeen"<<warningSeen<<"retainedDraft"<<retained<<"cancelled"<<cancelled
           <<"externalPreserved"<<(now==external)<<"localMarkerSaved"<<now.contains("# direct draft marker");
    CHECK(routed&&editorOpened&&typed);
    if(conflict) CHECK(warningSeen&&retained&&cancelled&&now==external&&!now.contains("# direct draft marker"));
    else CHECK(!warningSeen&&now.contains("# direct draft marker")&&now.startsWith(before));
    return true;
}
}
int main(int argc,char** argv) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QTemporaryDir tmp;
    if(!tmp.isValid()||argc!=3)return 2;
    for(const auto key:{"HOME","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","XDG_RUNTIME_DIR"}){
        const auto p=tmp.filePath(key);if(!QDir().mkpath(p))return 2;
        QFile::setPermissions(p,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner);
        qputenv(key,QFile::encodeName(p));
    }
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.filePath("prefs"));
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,tmp.filePath("prefs"));
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
        const QString p=tmp.filePath("screen.json");
        externalWrite(p,R"({"synchronousWindowSystemEvents":false,"windowFrameMargins":true,"screens":[{"name":"UX02","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"dpr":1}]})");
        qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(p));
    }
    QApplication app(argc,argv);
    const QString cli=QFileInfo(QString::fromLocal8Bit(argv[1])).absoluteFilePath(),rtl=QFileInfo(QString::fromLocal8Bit(argv[2])).absoluteFilePath();
    bool pass=true;
    for(const auto& [id,path]: {std::pair{"quickEditMakefile","sim/Makefile"},std::pair{"quickEditRtlf","rtl/rtl.f"}})
        for(bool conflict:{true,false})pass=exercise(cli,rtl,tmp.filePath(QString(id)+(conflict?"-conflict":"-clean")),id,path,conflict)&&pass;
    return pass?0:1;
}
