// ON04: observe the real Editor -> CLI invocation and inspect the exact bytes
// again after the dialog and its temporary input directory have gone away.
#include "gui/table_check.hpp"
#include "gui/table_receipt.hpp"
#include "sim/audit.hpp"
#include <QtTest>
#include <QtWidgets>

#define CHECK(test) do { if(!(test)) qFatal("ON04 receipt line %d: %s",__LINE__,#test); } while(false)

using namespace svut::desktop;
namespace {
QByteArray readFile(const QString& path) {
    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly));
    const auto bytes=f.readAll();
    CHECK(f.error()==QFile::NoError);
    return bytes;
}
void writeFile(const QString& path,const QByteArray& bytes) {
    QSaveFile f(path);
    CHECK(f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size()&&f.commit());
}
QByteArray digest(const QByteArray& bytes) {
    return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex();
}
void click(QWidget *widget) {
    CHECK(widget&&widget->isVisible()&&widget->isEnabled());
    const auto point=widget->rect().center();
    CHECK(widget->visibleRegion().contains(point)&&QApplication::widgetAt(widget->mapToGlobal(point))==widget);
    QTest::mouseClick(widget,Qt::LeftButton,Qt::NoModifier,point);
}
QString createProject(const QString& base,const QStringList& args,bool fault=false) {
    CHECK(QDir().mkpath(base+"/rtl"));
    const auto root=base+"/project";
    for(const auto& name:{"/top.f","/rtl/inputs.f"})
        writeFile(base+name,readFile(args[4]+name));
    writeFile(base+"/rtl/limits.svh","// reviewed F2 header\n");
    auto rtl=readFile(args[4]+"/rtl/sat_add13.sv");
    if(fault)rtl.replace("sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum","sum");
    writeFile(base+"/rtl/sat_add13.sv","`include \"limits.svh\"\n"+rtl);
    QProcess p;
    p.start(args[1],{"project-ir","create",base+"/top.f",root,"-m","sat_add13",
                     "--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low"});
    CHECK(p.waitForFinished(30000));
    if(p.exitCode()!=0)qCritical()<<p.readAllStandardError();
    CHECK(p.exitStatus()==QProcess::NormalExit&&p.exitCode()==0);
    return root;
}
enum class Case { Normal, Partial, MissingTools, Fault };
QByteArray run(const QString& root,Case variant=Case::Normal) {
    QWidget owner;
    QStringList recorded;
    showTableCheck(&owner,root,[&](const QString& id){recorded<<id;});
    QPointer<QDialog> dialog=owner.findChild<QDialog*>("tableCheckDialog");
    CHECK(dialog&&QTest::qWaitForWindowExposed(dialog));
    auto* grid=dialog->findChild<QTableWidget*>("tableVectors");
    auto* process=dialog->findChild<QProcess*>(QString{},Qt::FindDirectChildrenOnly);
    auto* status=dialog->findChild<QLabel*>("tableStatus");
    auto* start=dialog->findChild<QPushButton*>("tableRun");
    CHECK(grid&&process&&status&&start);
    QTest::mouseClick(grid->viewport(),Qt::LeftButton,{},grid->visualItemRect(grid->item(1,0)).center());
    QApplication::clipboard()->setText("1\t1\t2\t3\n1\t4095\t1\t4095\n1\t-4096\t-1\t-4096\n1\t-3\t2\t-1");
    QTest::keyClick(grid,Qt::Key_V,Qt::ControlModifier);
    if(variant==Case::Partial||variant==Case::MissingTools){
        QTest::mouseClick(grid->viewport(),Qt::LeftButton,{},grid->visualItemRect(grid->item(0,4)).center());
        QTest::keyClick(grid,Qt::Key_F2);
        auto* edit=qobject_cast<QLineEdit*>(QApplication::focusWidget());
        CHECK(edit&&grid->isAncestorOf(edit));
        QTest::keyClick(edit,Qt::Key_A,Qt::ControlModifier);
        const auto mask=variant==Case::Partial?"0x0ffc":"0x1fff";
        QTest::keyClicks(edit,mask);
        QTest::keyClick(edit,Qt::Key_Return);
        // Qt queues the delegate commit. Let it close before clicking Save.
        CHECK(QTest::qWaitFor([&]{return QApplication::focusWidget()==grid&&grid->item(0,4)->text()==mask;}));
    }
    click(dialog->findChild<QPushButton*>("tableSave"));
    QByteArray raw;
    QObject::connect(process,&QProcess::readyReadStandardOutput,dialog,[&]{
        raw=process->peek(process->bytesAvailable());
    });
    click(start);
    CHECK(QTest::qWaitFor([&]{return process->state()==QProcess::NotRunning;},60000));
    qInfo().noquote()<<status->text();
    CHECK(recorded.size()==1&&tableReceiptIds(root,1)==recorded);
    const auto stored=readTableReceipt(root,recorded[0]);
    if(!stored.current())qCritical().noquote()<<stored.problem<<stored.staleReasons;
    CHECK(stored.current()&&stored.verified());
    CHECK(!raw.isEmpty()&&readFile(stored.path)==raw);
    if(variant==Case::MissingTools){
        CHECK(process->exitCode()==1&&status->text().contains("工具未就绪"));
        CHECK(stored.execution=="NOT_STARTED"&&stored.audit=="UNVERIFIED"&&stored.qualification=="UNSUPPORTED");
        CHECK(stored.status=="UNCHECKED"&&stored.checked==-1&&stored.required==-1&&stored.missed==-1);
        CHECK(stored.wavePath.isEmpty()&&stored.uncheckedFields.join("").contains("result"));
    }else{
        CHECK(stored.qualification=="LIMITED"&&stored.required==4&&stored.checked==4&&stored.missed==0);
        CHECK(!stored.wavePath.isEmpty()&&status->text().contains("应检 4，已检 4"));
        CHECK(stored.result.at("judgment").at("formal_pass")==false);
        if(variant==Case::Fault){
            CHECK(process->exitCode()==1&&stored.status=="FAIL"&&stored.audit=="FAIL"&&stored.different==2);
            CHECK(stored.firstIssue.contains("事务 2 · 拍 3 · result · DIFF")&&stored.firstIssue.contains("期望 4095，实测 -4096"));
        }else{
            CHECK(process->exitCode()==0&&status->text().contains("表格冒烟通过")&&stored.status=="SMOKE_PASS");
            CHECK(stored.audit=="COMPLETE"&&stored.execution=="SUCCESS"&&stored.different==0&&stored.unknown==0);
            if(variant==Case::Partial){
                CHECK(stored.uncheckedFields==QStringList({"result[12]","result[1:0]"}));
                for(const auto& field:stored.uncheckedFields)CHECK(status->text().contains(field));
            }else CHECK(stored.uncheckedFields.isEmpty());
        }
    }
    QTest::keyClick(dialog,Qt::Key_Escape);
    CHECK(QTest::qWaitFor([&]{return dialog.isNull();}));
    return raw;
}
}

int main(int argc,char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid()&&argc==5);
    for(const auto* variable:{"HOME","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME"})
        qputenv(variable,QFile::encodeName(tmp.filePath(variable)));
    QApplication app(argc,argv);
    QStandardPaths::setTestModeEnabled(true);
    const auto args=app.arguments();
    auto path=QFileInfo(args[2]).absolutePath()+QDir::listSeparator()+
        QFileInfo(args[3]).absolutePath()+QDir::listSeparator()+qEnvironmentVariable("PATH");
    qputenv("PATH",QFile::encodeName(path));
    const auto base=tmp.filePath("F2 evidence");
    const auto root=createProject(base,args);
    const auto raw=run(root);
    const auto key=digest(QFileInfo(root).canonicalFilePath().toUtf8());
    const QDir store(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/table-runs/"+key);
    const auto entries=store.entryList({"table-*"},QDir::Dirs|QDir::NoDotAndDotDot);
    qInfo()<<"persistent table records after dialog close"<<entries.size();
    CHECK(entries.size()==1);
    const auto dir=store.filePath(entries[0]);
    CHECK(readFile(dir+"/result.json")==raw);
    CHECK(readFile(dir+"/inputs.json")==readFile(root+"/svut.table.json"));
    CHECK(readFile(dir+"/simulation.log")==QJsonDocument::fromJson(raw).object()["log"].toString().toUtf8());
    const auto id=entries.first();
    CHECK(tableReceiptIds(root)==entries&&tableReceiptIds(root,0).isEmpty());
    CHECK(!readTableReceipt(root,"../"+id).verified());
    CHECK(id.endsWith(digest(readFile(dir+"/receipt.json"))));
    const auto initial=readTableReceipt(root,id);
    CHECK(initial.current()&&initial.verified()&&initial.path==dir+"/result.json");
    CHECK(initial.parentId.isEmpty()&&initial.seed=="1");
    CHECK(initial.result.at("table").at("seed")=="1"&&initial.result.at("table").at("seed_observed")==true);
    CHECK(readFile(dir+"/simulation.log").contains("[SVUT_TABLE_V1] SEED=1 RUN=table-"));
    CHECK(initial.result.at("audit").at("event_evidence").at("complete")==true);
    CHECK(initial.result.at("table").at("sha256")==digest(readFile(dir+"/inputs.json")).toStdString());
    const auto drift=[&](const QString& file,const QString& expected,const QByteArray& changed){
        const auto bytes=readFile(file);
        CHECK(changed!=bytes&&initial.observedPaths.contains(file));
        writeFile(file,changed);
        const auto stale=readTableReceipt(root,id);
        qInfo().noquote()<<"input change"<<expected<<stale.staleReasons;
        CHECK(stale.verified()&&!stale.current()&&stale.staleReasons.join("").contains(expected));
        CHECK(stale.status=="SMOKE_PASS"&&stale.result==initial.result&&readFile(stale.path)==raw);
        writeFile(file,bytes);
        CHECK(readTableReceipt(root,id).current());
    };
    const auto header=base+"/rtl/limits.svh",model=root+"/tb/env/dut_rm.sv";
    const auto rtl=base+"/rtl/sat_add13.sv",table=root+"/svut.table.json",ir=root+"/svut.project.json";
    drift(header,"头文件",readFile(header)+"// changed\n");
    drift(model,"模型",readFile(model)+"// changed\n");
    drift(rtl,"RTL",readFile(rtl)+"// changed\n");
    drift(table,"场景",readFile(table).replace("4095","4094"));
    auto irDoc=nlohmann::json::parse(readFile(ir).toStdString());
    irDoc["parameter_sets"][0]["values"]["TEST_ONLY"]=12;
    drift(ir,"参数",QByteArray::fromStdString(irDoc.dump()));
    for(const auto* name:{"simulation.log","simulation.log.provenance.json","quick.vcd",
                          "golden-light.sv","inputs.json","project.json","result.json","receipt.json"}){
        const auto file=dir+"/"+name;
        auto bytes=readFile(file);
        CHECK(!bytes.isEmpty());
        auto changed=bytes;
        changed[0]=char(changed.at(0)^1);
        writeFile(file,changed);
        const auto damaged=readTableReceipt(root,id);
        qInfo().noquote()<<"changed one byte"<<name<<damaged.problem;
        CHECK(!damaged.verified()&&!damaged.current()&&damaged.problem.contains(name));
        CHECK(damaged.status.isEmpty()&&damaged.required==-1&&damaged.wavePath.isEmpty());
        CHECK(tableReceiptIds(root).first()==id&&readFile(file)==changed);
        writeFile(file,bytes);
        CHECK(readTableReceipt(root,id).current());
    }
    run(root);
    CHECK(tableReceiptIds(root).size()==2&&tableReceiptIds(root).last()==id);
    run(root,Case::Partial);
    CHECK(tableReceiptIds(root).size()==3&&!readTableReceipt(root,id).current());
    const auto other=createProject(tmp.filePath("wrap"),args,true);
    CHECK(tableReceiptIds(other).isEmpty()&&!readTableReceipt(other,id).verified());
    run(other,Case::Fault);
    CHECK(tableReceiptIds(other).size()==1);
    CHECK(QDir().mkpath(tmp.filePath("empty")));
    qputenv("PATH",QFile::encodeName(tmp.filePath("empty")));
    run(root,Case::MissingTools);
    CHECK(tableReceiptIds(root).size()==4&&tableReceiptIds(root).last()==id);
    CHECK(readFile(dir+"/result.json")==raw&&readTableReceipt(root,id).current());

    // Even an internally rehashed copy is no authority to promote LIMITED
    // or to replace physical field counts. Use only isolated test files.
    for(const bool promote:{true,false}){
        TableRecording claimed(root,readFile(ir).toStdString(),readFile(dir+"/inputs.json"));
        for(const auto* name:{"simulation.log","simulation.log.provenance.json","quick.vcd","golden-light.sv"})
            CHECK(QFile::copy(dir+"/"+name,claimed.evidencePath()+"/"+name));
        auto altered=initial.result;
        if(promote){
            auto& j=altered["judgment"];
            j["qualification"]="FULL";j["formal_pass"]=true;j["smoke_pass"]=false;j["status"]="PASS";
        }else altered["audit"]["obligations"][0]["checked"]=0;
        const auto refused=claimed.finish(QByteArray::fromStdString(altered.dump()),0);
        CHECK(!refused.verified()&&!refused.problem.isEmpty()&&refused.status.isEmpty()&&refused.checked==-1);
    }
    CHECK(readFile(dir+"/result.json")==raw&&readTableReceipt(root,id).current());
    // The former producer had neither a seed nor E03. Explicitly strip
    // those additions in a compatibility fixture and rebind its raw digests.
    {
        TableRecording old(root,readFile(ir).toStdString(),readFile(dir+"/inputs.json"));
        for(const auto* name:{"quick.vcd","golden-light.sv"})
            CHECK(QFile::copy(dir+"/"+name,old.evidencePath()+"/"+name));
        auto before=initial.result;
        before.at("table").erase("seed");
        before.at("table").erase("seed_observed");
        before.erase("event_identity");
        QByteArray bytes;
        for(const auto& line:readFile(dir+"/simulation.log").split('\n'))
            if(!line.isEmpty()&&!line.startsWith("[SVUT_TABLE")&&!line.startsWith("[SVUT_EVENT"))
                bytes+=line+'\n';
        svut::audit::Reader reader;
        reader.feed(bytes.toStdString());
        before["audit"]=svut::audit::as_json(reader.finish());
        before["log"]=bytes.toStdString();
        before["provenance"]["log_sha256"]=before["log_sha256"]=
            before["exported_evidence"]["simulation.log"]=digest(bytes).toStdString();
        const auto sidecar=QByteArray::fromStdString(before["provenance"].dump(2)+"\n");
        before["exported_evidence"]["simulation.log.provenance.json"]=digest(sidecar).toStdString();
        writeFile(old.evidencePath()+"/simulation.log",bytes);
        writeFile(old.evidencePath()+"/simulation.log.provenance.json",sidecar);
        const auto unseeded=old.finish(QByteArray::fromStdString(before.dump()),0);
        CHECK(unseeded.verified()&&unseeded.seed.isEmpty()&&unseeded.status=="SMOKE_PASS");
    }
    qInfo()<<"ON04 exact bytes, drift, damage, rerun, partial masks, failure and missing tools verified";
}
