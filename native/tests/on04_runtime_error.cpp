#include "on04_f2_ui_driver.hpp"
#include "on04_result_checks.hpp"

#undef ON04_CHECK
#define ON04_CHECK(test) do { if(!(test)) qFatal("ON04 runtime line %d: %s",__LINE__,#test); } while(false)

namespace {
using namespace on04_f2;

// Version probes and Icarus compilation are real. Only the runtime is
// controlled: it exits or stalls before entering the DUT. No markers, field
// totals, verdicts or simulated waveforms are supplied by this fixture.
void install(const QString& tools,const QStringList& args) {
    ON04_CHECK(qputenv("ON04_RUNTIME_CC",QFile::encodeName(QFileInfo(args[2]).canonicalFilePath())));
    ON04_CHECK(qputenv("ON04_RUNTIME_VVP",QFile::encodeName(QFileInfo(args[3]).canonicalFilePath())));
    ON04_CHECK(qputenv("ON04_RUNTIME_TRACE",QFile::encodeName(tools+"/calls.log")));
    write(tools+"/iverilog",R"sh(#!/bin/sh
printf 'iverilog %s\n' "$*" >> "$ON04_RUNTIME_TRACE"
exec "$ON04_RUNTIME_CC" "$@"
)sh");
    write(tools+"/vvp",R"sh(#!/bin/sh
printf 'vvp %s (%s)\n' "$*" "$ON04_RUNTIME_MODE" >> "$ON04_RUNTIME_TRACE"
if [ "$1" = -V ]; then exec "$ON04_RUNTIME_VVP" "$@"; fi
[ "$1" = quick.vvp ] && [ -s "$1" ] || exit 24
echo "controlled runtime $ON04_RUNTIME_MODE before DUT entry"
if [ "$ON04_RUNTIME_MODE" = timeout ]; then exec sleep 35; fi
exit 23
)sh");
    ON04_CHECK(qputenv("PATH",QFile::encodeName(tools)+":"+qgetenv("PATH")));
    for(const auto* tool:{"iverilog","vvp"}){
        const auto path=tools+"/"+tool;
        ON04_CHECK(QFile::setPermissions(path,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        ON04_CHECK(QStandardPaths::findExecutable(tool)==path);
    }
}

void waitPhase(QWidget& panel,const QString& phase) {
    ON04_CHECK(QTest::qWaitFor([&]{return panel.property("blueprintState").toString()==phase;},45000));
}

struct Record {
    QString name,id;
    on04::Json original;
    bool example;
    const on04::Json& backend()const {return example?original.at("backend_result"):original;}
};

Record attempt(QWidget& panel,Window& window,Evidence& evidence,const QString& base,bool example,bool timeout) {
    const auto mode=timeout?"timeout":"exit23";
    ON04_CHECK(qputenv("ON04_RUNTIME_MODE",mode));
    const auto name=QString(example?"example-":"quick-")+mode;
    if(example){
        click(field<QPushButton>(panel,"blueprintPreview"));
        waitPhase(panel,"previewed");
    }
    auto* process=panel.findChild<QProcess*>(QString{},Qt::FindDirectChildrenOnly);
    auto* run=field<QPushButton>(panel,example?"blueprintRun":"backendQuickRun");
    ON04_CHECK(process&&QTest::qWaitFor([&]{return isExposed(run)&&run->isEnabled();},5000));
    QObject observer;
    int starts=0;
    QByteArray output;
    QObject::connect(process,&QProcess::started,&observer,[&]{++starts;});
    QObject::connect(process,&QProcess::readyReadStandardOutput,&observer,[&]{
        output=process->peek(process->bytesAvailable());
    });
    QElapsedTimer elapsed;
    elapsed.start();
    click(run);
    ON04_CHECK(QTest::qWaitFor([&]{return starts==1&&process->state()==QProcess::NotRunning;},45000));
    if(example)waitPhase(panel,"error");
    ON04_CHECK(process->exitStatus()==QProcess::NormalExit&&process->exitCode()==1);
    write(evidence.path(name+"/child.stdout.json"),output);
    auto* shown=field<QPlainTextEdit>(panel,example?"blueprintResult":"backendQuickResult");
    if(!example&&!isExposed(shown))click(field<QToolButton>(panel,"backendQuickDetailsToggle"));
    ON04_CHECK(isExposed(shown)&&shown->isReadOnly()&&json(shown->toPlainText().toUtf8())==json(output));
    Record record{name,{},on04::Json::parse(output.toStdString()),example};
    const auto& backend=record.backend();
    const auto& j=backend.at("judgment");
    const auto& audit=backend.at("audit");
    evidence.event("visible-launch",{{"record",name},{"elapsed-ms",elapsed.elapsed()},
        {"status",visibleLabel(panel,example?"blueprintStatus":"backendQuickStatus")},
        {"tool-exit",backend.at("run_exit_code").get<int>()},{"cli-exit",process->exitCode()},
        {"actual-compile",true},{"controlled-before-dut",true},{"stdout-sha256",sha(output)}});
    evidence.capture(window,name+"-launch");
    ON04_CHECK(backend.at("compile_exit_code")==0&&backend.at("run_exit_code")==int(timeout?-1:23));
    ON04_CHECK(backend.at("backend").at("verified_executable")==true&&backend.at("actual_level").is_null()&&
               backend.at("waveform_observed")==false&&!backend.contains("error"));
    ON04_CHECK(backend.at("log")==std::string("controlled runtime ")+mode+" before DUT entry\n");
    ON04_CHECK(j.at("execution")== (timeout?"TIMEOUT":"FAILED")&&j.at("audit")=="INVALID"&&
               j.at("qualification")=="LIMITED"&&j.at("status")== (timeout?"TIMEOUT":"ERROR")&&
               j.at("formal_pass")==false&&j.at("smoke_pass")==false);
    ON04_CHECK(audit.at("obligations").empty()&&audit.at("fields").empty()&&audit.at("first_issue").is_null());
    if(example){
        ON04_CHECK(record.original.at("source_verified")==true&&record.original.at("status")=="error"&&
                   record.original.at("verification_pass")==false&&record.original.at("formal_signoff")==false);
        const auto report=base+"/"+QString::fromStdString(record.original.at("report"));
        const auto dir=QFileInfo(report).absolutePath();
        ON04_CHECK(json(read(report))==json(output)&&!QFileInfo::exists(dir+"/quick.vcd"));
        write(evidence.path(name+"/result.json"),read(report));
        const auto& exported=backend.at("exported_evidence");
        ON04_CHECK(exported.size()==3);
        for(const auto* file:{"simulation.log","simulation.log.provenance.json","golden-light.sv"}){
            const auto bytes=read(dir+"/"+file);
            ON04_CHECK(exported.at(file)==sha(bytes).toStdString());
            write(evidence.path(name+"/"+file),bytes);
        }
    }
    const auto key=sha(QFileInfo(base+"/project").canonicalFilePath().toUtf8());
    const QDir archive(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/quick-runs/"+key);
    for(const auto& file:archive.entryList({"*.json"},QDir::Files|QDir::NoSymLinks)){
        const auto bytes=read(archive.filePath(file));
        const auto receipt=json(bytes);
        if(receipt["result"].toObject()!=json(output))continue;
        ON04_CHECK(record.id.isEmpty()&&receipt["project"]==key&&receipt["exit_code"]==1);
        record.id=file.chopped(5);
        ON04_CHECK(record.id.endsWith("-"+sha(bytes)));
        write(evidence.path(name+"/receipt.json"),bytes);
    }
    ON04_CHECK(!record.id.isEmpty());
    return record;
}

bool inspect(Window& receiver,QComboBox* choices,const Record& r,Evidence& evidence){
    selectRecord(choices,r.id);
    ON04_CHECK(QTest::qWaitFor([&]{
        return on04::text(receiver,"on04ResultIdentity").contains(r.id)&&
               !on04::text(receiver,"on04ResultApplicability").contains("正在核对");
    },8500));
    const auto& j=r.backend().at("judgment");
    const auto& audit=r.backend().at("audit");
    const bool matches=QTest::qWaitFor([&]{return on04::summary(receiver,j,audit,r.id);},2000);
    QJsonObject labels;
    for(const auto* field:{"on04ResultExecution","on04ResultAudit","on04ResultQualification","on04ResultCounts",
                           "on04ResultUnverified","on04ResultNext","trustExecution","trustAudit","trustQualification"})
        labels[field]=on04::text(receiver,field);
    evidence.event("visible-history",{{"record",r.name},{"id",r.id},{"labels",labels},{"same-record",matches}});
    evidence.capture(receiver,r.name+"-history");
    const auto counts=labels["on04ResultCounts"].toString();
    const auto gaps=labels["on04ResultUnverified"].toString();
    ON04_CHECK(!counts.contains("PASS")&&!counts.contains("通过")&&counts.contains("已检 未知"));
    ON04_CHECK(on04::details(receiver,r.original));
    return matches&&counts.startsWith(QString::fromStdString(j.at("status")))&&
           gaps.contains("原始审计无效")&&gaps.contains("没有可确认的有效比较")&&
           labels["on04ResultQualification"].toString().contains("非正式");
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
    Evidence evidence(qEnvironmentVariable("SVUT_ON04_RUNTIME_EVIDENCE",QDir::current().filePath("on04-runtime-evidence")));
    const auto tools=tmp.filePath("tools"),base=tmp.filePath("runtime error"),project=base+"/project";
    install(tools,args);
    QList<Record> records;
    Window wizard;
    wizard.resize(1510,950);wizard.move(15,15);wizard.show();
    ON04_CHECK(QTest::qWaitForWindowExposed(&wizard));
    click(field<QPushButton>(wizard,"overviewExamples"));
    auto* panel=field<QWidget>(wizard,"blueprintPanel");
    ON04_CHECK(QTest::qWaitFor([&]{return isExposed(panel);},3000));
    selectRecord(field<QComboBox>(*panel,"blueprintChoice"),"alu-pipeline");
    selectRecord(field<QComboBox>(*panel,"blueprintVariant"),"normal");
    f2_gui::text(field<QLineEdit>(*panel,"blueprintDestination"),base);
    click(field<QPushButton>(*panel,"blueprintGenerate"));
    waitPhase(*panel,"generated");
    for(bool timeout:{false,true})records<<attempt(*panel,wizard,evidence,base,true,timeout);
    wizard.hide();

    Window quick;
    f2_gui::openSaved(quick,project,{1510,950});
    nav(quick,Regression);
    click(field<QPushButton>(quick,"backendQuickToggle"));
    auto* local=field<QWidget>(quick,"backendQuickPanel");
    ON04_CHECK(QTest::qWaitFor([&]{return isExposed(local);},3000));
    selectRecord(field<QComboBox>(*local,"backendQuickProfile"),"alu");
    for(bool timeout:{false,true})records<<attempt(*local,quick,evidence,base,false,timeout);
    quick.hide();
    const auto calls=read(tools+"/calls.log");
    write(evidence.path("physical-tools.log"),calls);
    ON04_CHECK(calls.count("iverilog -g2012")==4&&calls.count("vvp quick.vvp (timeout)")==2&&
               calls.count("vvp quick.vvp (exit23)")==2);

    Window receiver;
    f2_gui::openSaved(receiver,project,{1510,950});
    nav(receiver,History);
    auto* choices=field<QComboBox>(receiver,"on04ResultSelection");
    ON04_CHECK(QTest::qWaitFor([&]{return isExposed(choices)&&choices->count()==4;},6000));
    int matched=0;
    for(const auto& record:std::as_const(records))matched+=inspect(receiver,choices,record,evidence);
    evidence.event("finished",{{"matched",matched},{"expected",4},{"new-processes",read(tools+"/calls.log")!=calls}});
    ON04_CHECK(matched==4&&read(tools+"/calls.log")==calls);
}
