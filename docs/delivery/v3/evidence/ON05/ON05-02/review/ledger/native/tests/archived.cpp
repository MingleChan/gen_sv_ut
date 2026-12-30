#include "gui/run_summary.hpp"
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QDirIterator>
#include <QDebug>
using namespace svut::desktop;
QByteArray read(const QString &path){
    QFile f(path); if(!f.open(QIODevice::ReadOnly))qFatal("missing input");return f.readAll();
}
int main(int argc,char**argv){
    QCoreApplication app(argc,argv);
    const QString root=app.arguments().at(1);
    QDirIterator files(root,{"history.json"},QDir::Files,QDirIterator::Subdirectories);
    int count=0,missed=0,complete=0,noMarker=0,changedVerdicts=0;
    while(files.hasNext()){
        const auto file=files.next();const auto dir=QFileInfo(file).absolutePath();const auto name=QDir(root).relativeFilePath(dir);
        auto h=QJsonDocument::fromJson(read(file)).object();
        RunRequest r;r.kind=RunKind::Single;r.requireAudit=true;r.auditContext.qualification="LIMITED";
        r.runId=h["runId"].toString();r.testcase=h["testcase"].toString();r.seed=h["seed"].toString();r.transactions=h["transactions"].toString();
        bool cancel=name=="cancel";RunLedger ledger;ledger.begin(r);ledger.beginSegment(true,true);
        const auto bytes=read(dir+"/raw.log");
        bool first=false,seen=false;
        for(auto line:bytes.split('\n')){
            if(cancel&&line.startsWith("[TB_TOP] Runtime override")){++noMarker;continue;}
            ledger.observeLine(QString::fromUtf8(line));
            if(!seen && line.startsWith("[SVUT_EVENT_V2] ")){
                first=ledger.summary().tasks.first().started;
                seen=true;
            }
        }
        ledger.finish(cancel?ProcessDisposition::Stopped:ProcessDisposition::Success,{},1);
        auto const& s=ledger.summary();const auto& j=*s.judgment;auto old=h["judgment"].toObject();
        const bool fields=bytes.contains("CHECKED=50 MISSED=0 UNKNOWN=0 DIFF=0");
        const bool recorded=h["pairs"].toArray().first().toObject()["started"].toBool();
        const bool same=!j.formal_pass()&&!j.smoke_pass()&&j.context.qualification=="LIMITED"&&
             QString::fromStdString(j.audit)==old["audit"].toString()&&QString::fromStdString(j.status())==old["status"].toString()&&
             QString::fromStdString(svut::judge::execution_key(j.context.execution))==old["execution"].toString();
        const bool ok=same&&s.tasks.first().started&&(first||name=="watchdog")&&
             taskStateKey(s.tasks.first().state)==h["pairs"].toArray().first().toObject()["status"].toString();
        qInfo().noquote()<<name<<r.runId<<"recorded-started"<<recorded<<"first-event-started"<<first<<"terminal-started"<<s.tasks.first().started
                         <<taskStateKey(s.tasks.first().state)<<j.audit.c_str()<<j.status().c_str()<<"same-verdict"<<same;
        ++count; complete+=fields;missed+=!ok;changedVerdicts+=!same;
    }
    qInfo()<<"runs"<<count<<"complete50"<<complete<<"failed_checks"<<missed<<"cancel_markers_omitted"<<noMarker<<"changed_verdicts"<<changedVerdicts;
    return count!=21||complete!=13||missed!=0;
}
