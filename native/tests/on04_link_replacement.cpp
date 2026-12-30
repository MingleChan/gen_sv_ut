#include "on04_f2_ui_driver.hpp"
#include "on04_result_checks.hpp"

#undef ON04_CHECK
#define ON04_CHECK(test) do { if(!(test)) qFatal("ON04 link line %d: %s",__LINE__,#test); } while(false)

namespace {
using namespace on04_f2;

struct Run {
    QString id;
    on04::Json original;
};

Run run(QWidget& panel,const QDir& history,bool success,Evidence& evidence) {
    auto* process=panel.findChild<QProcess*>(QString{},Qt::FindDirectChildrenOnly);
    auto* button=field<QPushButton>(panel,"backendQuickRun");
    ON04_CHECK(process&&QTest::qWaitFor([&]{return isExposed(button)&&button->isEnabled();},5000));
    QObject observer;
    QByteArray raw;
    QObject::connect(process,&QProcess::readyReadStandardOutput,&observer,[&]{
        raw=process->peek(process->bytesAvailable());
    });
    click(button);
    ON04_CHECK(QTest::qWaitFor([&]{return process->state()==QProcess::NotRunning&&!raw.isEmpty();},40000));
    const auto result=on04::Json::parse(raw.toStdString());
    const auto& j=result.at("judgment");
    ON04_CHECK(process->exitStatus()==QProcess::NormalExit&&process->exitCode()==int(!success));
    ON04_CHECK(j.at("formal_pass")==false&&j.at("smoke_pass")==success&&
               j.at("execution")== (success?"SUCCESS":"NOT_STARTED"));
    const auto files=history.entryList({"quick-*.json"},QDir::Files|QDir::NoSymLinks,QDir::Name|QDir::Reversed);
    ON04_CHECK(files.size()==(success?1:2));
    const auto receipt=read(history.filePath(files.first()));
    const auto id=files.first().chopped(5);
    ON04_CHECK(id.endsWith(sha(receipt))&&json(receipt)["result"].toObject()==json(raw));
    write(evidence.path(success?"prior-success.json":"latest-error.json"),receipt);
    evidence.event("visible-quick-launch",{{"id",id},{"status",visibleLabel(panel,"backendQuickStatus")},
                   {"exit",process->exitCode()},{"child-sha256",sha(raw)}});
    return {id,result};
}
}

int main(int argc,char** argv) {
    QTemporaryDir tmp;
    ON04_CHECK(tmp.isValid()&&argc==4);
    initialize(tmp);
    QApplication app(argc,argv);
    app.setApplicationName("svut-studio");
    const auto args=app.arguments();
    ON04_CHECK(QFileInfo(args[1]).canonicalFilePath()==QFileInfo(app.applicationDirPath()+"/svut").canonicalFilePath());
    Evidence evidence(qEnvironmentVariable("SVUT_ON04_LINK_EVIDENCE",QDir::current().filePath("on04-link-evidence")));
    const auto base=tmp.filePath("link-check"),project=base+"/project";
    QProcess fixture;
    fixture.start(args[1],{"blueprint","generate","alu-pipeline",base,"--variant","normal"});
    ON04_CHECK(fixture.waitForFinished(30000)&&fixture.exitCode()==0);
    const QDir history(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+
                       "/quick-runs/"+sha(QFileInfo(project).canonicalFilePath().toUtf8()));
    const auto path=QFileInfo(args[2]).absolutePath()+":"+QFileInfo(args[3]).absolutePath()+":"+qEnvironmentVariable("PATH");
    ON04_CHECK(qputenv("PATH",QFile::encodeName(path)));
    Window sender;
    f2_gui::openSaved(sender,project,{1510,950});
    nav(sender,Regression);
    click(field<QPushButton>(sender,"backendQuickToggle"));
    auto* panel=field<QWidget>(sender,"backendQuickPanel");
    ON04_CHECK(QTest::qWaitFor([&]{return isExposed(panel);},3000));
    selectRecord(field<QComboBox>(*panel,"backendQuickProfile"),"alu");
    const auto prior=run(*panel,history,true,evidence);
    ON04_CHECK(QDir().mkpath(tmp.filePath("empty"))&&qputenv("PATH",QFile::encodeName(tmp.filePath("empty"))));
    const auto latest=run(*panel,history,false,evidence);
    ON04_CHECK(qputenv("PATH",QFile::encodeName(path)));
    sender.hide();

    // A link to identical bytes must neither be read as the original file
    // nor disappear, leaving an older successful record selected by default.
    const auto file=history.filePath(latest.id+".json"),moved=file+".moved";
    ON04_CHECK(QFile::rename(file,moved)&&QFile::link(moved,file)&&QFileInfo(file).isSymLink());
    Window receiver;
    f2_gui::openSaved(receiver,project,{1510,950});
    nav(receiver,History);
    auto* choices=field<QComboBox>(receiver,"on04ResultSelection");
    ON04_CHECK(QTest::qWaitFor([&]{
        return isExposed(choices)&&choices->count()>0&&
               on04::text(receiver,"on04ResultIdentity").contains(choices->currentData().toString())&&
               !on04::text(receiver,"on04ResultApplicability").contains("正在核对");
    },6000));
    evidence.capture(receiver,"replaced-latest");
    evidence.event("link-instead-of-newest",{{"count",choices->count()},{"selected",choices->currentData().toString()},
        {"newest",latest.id},{"prior",prior.id},{"execution",on04::text(receiver,"trustExecution")},
        {"summary",on04::text(receiver,"on04ResultCounts")},{"applicability",on04::text(receiver,"on04ResultApplicability")}});
    ON04_CHECK(choices->count()==2&&choices->currentData()==latest.id);
    ON04_CHECK(on04::text(receiver,"trustExecution").contains("未知")&&
               on04::text(receiver,"on04ResultApplicability").contains("未核验")&&
               !on04::text(receiver,"on04ResultCounts").contains("PASS"));
    auto* details=field<QToolButton>(receiver,"on04ResultDetails");
    click(details);
    ON04_CHECK(field<QPlainTextEdit>(receiver,"on04ResultOriginalJson")->toPlainText().isEmpty());
    click(details);

    selectRecord(choices,prior.id);
    ON04_CHECK(QTest::qWaitFor([&]{return on04::summary(receiver,prior.original.at("judgment"),prior.original.at("audit"),prior.id);},6000));
    ON04_CHECK(on04::details(receiver,prior.original));
    ON04_CHECK(QFile::rename(file,file+".link")&&QFile::rename(moved,file));
    selectRecord(choices,latest.id);
    ON04_CHECK(QTest::qWaitFor([&]{return on04::summary(receiver,latest.original.at("judgment"),latest.original.at("audit"),latest.id);},6000));
    ON04_CHECK(on04::details(receiver,latest.original));
    evidence.capture(receiver,"restored-latest");
    evidence.event("restored",{{"selected",choices->currentData().toString()},
                   {"execution",on04::text(receiver,"trustExecution")},{"originals-match",true}});
}
