// ON03 independent actual local GUI regression and policy contract.
// The smoke/fault logs are retained actual Icarus physical output. The
// stock Make/native regression and controlled transport exercise the
// product; no commercial tool or site authorization is impersonated.
#include "ux03_visible_paths.hpp"
#include "on04_result_checks.hpp"
#include "ux04_keyboard_driver.hpp"
#include "ux03_acceptance_fixture.hpp"
#include "sim/regression_policy.hpp"
#include <QtTest>
#include <QtWidgets>
using namespace svut::desktop;
using namespace ux03_fixture;
#define CHECK(x) do{if(!(x))qFatal("ON03 independent line %d: %s",__LINE__,#x);}while(false)
namespace {
void log(QString phase,QJsonObject o={}){o["phase"]=phase;qInfo().noquote()<<QJsonDocument(o).toJson(QJsonDocument::Compact);}
void capture(QWidget* w,const QString& name){
    const auto dir=qEnvironmentVariable("SVUT_ON03_QA_SHOTS");if(dir.isEmpty())return;
    CHECK(QDir().mkpath(dir)&&w->grab().save(QDir(dir).filePath(name+".png")));
    log("actual-screenshot",{{"id",name}});
}
QString digest(const QByteArray& b){return QString::fromLatin1(QCryptographicHash::hash(b,QCryptographicHash::Sha256).toHex());}
void retain(const QString& name,const QByteArray& b){
    const auto dir=qEnvironmentVariable("SVUT_ON03_QA_SHOTS");if(dir.isEmpty())return;
    CHECK(!b.isEmpty());write(QDir(dir).filePath(name),b);log("actual-raw-sha256",{{"id",name},{"sha256",digest(b)}});
}
template<class T>T* find(QWidget& owner,const char* id){auto* item=owner.findChild<T*>(id);CHECK(item);return item;}
void click(QWidget* widget){CHECK(ux02_routes::mouse(widget));}
void input(QLineEdit* field,const QString& value){CHECK(ux03_routes::enterText(field,value));}
void choose(QComboBox* combo,const QString& key,bool byData){
    const auto index=byData?combo->findData(key):combo->findText(key);CHECK(index>=0&&combo->isEnabled());
    if(combo->currentIndex()==index)return;
    click(combo);auto* view=combo->view();CHECK(QTest::qWaitFor([&]{return view&&view->isVisible();},2000));
    const auto model=combo->model()->index(index,combo->modelColumn(),combo->rootModelIndex());CHECK(model.isValid());
    view->scrollTo(model);QTest::qWait(QApplication::doubleClickInterval()+40);
    const auto center=view->visualRect(model).center();CHECK(view->indexAt(center)==model&&ux02_routes::hit(view->viewport(),center));
    QTest::mouseMove(view->viewport(),center);
    QTest::mouseClick(view->viewport(),Qt::LeftButton,{},center);
    CHECK(QTest::qWaitFor([&]{return !view->isVisible()&&combo->currentIndex()==index;},2000));
}
QByteArray realCommand(const QString& cli,const QStringList& args,const QString& cwd,int expected,const QProcessEnvironment& env=QProcessEnvironment::systemEnvironment()){
    QProcess p;p.setWorkingDirectory(cwd);p.setProcessEnvironment(env);p.start(cli,args);
    CHECK(p.waitForFinished(60000)&&p.exitStatus()==QProcess::NormalExit);
    const auto out=p.readAllStandardOutput(),err=p.readAllStandardError();
    if(p.exitCode()!=expected)qWarning().noquote()<<"actual command"<<args<<"exit"<<p.exitCode()<<"expected"<<expected<<out.left(800)<<err.left(800);
    CHECK(p.exitCode()==expected);return out;
}
struct Fixture{
    QString base,project,missing,trace,cli,iv,vvp,rawDir,originalPath,make;
    QMap<QString,QString> status{{"0009","SMOKE_PASS"},{"0010","FAIL"},{"0011","UNCHECKED"},{"0012","ERROR"},{"0013","TIMEOUT"},{"0014","UNCHECKED"},{"0015","SMOKE_PASS"},{"0016","UNCHECKED"},{"0017","SMOKE_PASS"}};
    Fixture(QString b,QString c,QString rtl,QString i,QString v):base(b),project(b+"/canonical"),missing(b+"/no-uvs"),trace(b+"/actual-launches"),cli(c),iv(i),vvp(v),rawDir(b+"/raw"),originalPath(QString::fromLocal8Bit(qgetenv("PATH"))){
        CHECK(QDir().mkpath(base+"/bin")&&QDir().mkpath(rawDir));
        make=QStandardPaths::findExecutable("make");CHECK(!make.isEmpty()&&QFileInfo(iv).isExecutable()&&QFileInfo(vvp).isExecutable());
        const auto input=read(rtl);write(base+"/normal.sv",input);
        auto changed=input;CHECK(changed.contains("result_o} <= value_q;"));changed.replace("result_o} <= value_q;","result_o} <= value_q ^ 1;");
        write(base+"/fault.sv",changed);
        for(const auto& [source,root]:QList<QPair<QString,QString>>{{base+"/normal.sv",project},{base+"/fault.sv",base+"/fault-project"},{base+"/normal.sv",missing}})
            command(cli,{"project-ir","create",source,root,"-m","demo_alu","-P","W=13"});
        // Real DUT output from independent backend, not synthesized PASS.
        for(const auto& [seed,root]:QList<QPair<QString,QString>>{{"0009",project},{"0010",base+"/fault-project"}}){
            const auto actual=realCommand(cli,{"backend","quick",root,"--profile","alu","--iverilog",iv,"--vvp",vvp},base,seed=="0009"?0:1);
            const auto data=Json::parse(actual.toStdString());const auto& j=data.at("judgment");
            CHECK(j.at("status")==status[seed].toStdString()&&j.at("qualification")=="LIMITED"&&j.at("formal_pass")==false);
            CHECK(data.at("actual_level")=="L1"&&data.at("backend").at("verified_executable")==true);
            const auto bytes=QByteArray::fromStdString(data.at("log").get<std::string>());
            CHECK(digest(bytes)==QString::fromStdString(data.at("log_sha256").get<std::string>()));
            write(rawDir+"/"+seed+".log",bytes);retain("physical-"+seed+".log",bytes);retain("physical-"+seed+".json",actual);
            log("real-input-physical",{{"seed",seed},{"actual-status",status[seed]},{"qualification","LIMITED"},{"sha256",digest(bytes)}});
        }
        // Controlled negative input classes are explicitly not DUT executions.
        // Even a complete raw audit cannot give formal PASS without a
        // protected authorized commercial site, which this host lacks.
        write(rawDir+"/0011.log","[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0\n"
            "[SVUT_FIELDS_END_V1] COUNT=1\n[TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 100\n");
        auto smoke=read(rawDir+"/0009.log");CHECK(smoke.indexOf('\n')>=0);write(rawDir+"/0012.log",smoke.mid(smoke.indexOf('\n')+1));
        write(rawDir+"/0013.log","[TB_TOP][WATCHDOG] DRAIN TIMEOUT\n[TB_TOP] SIMULATION FAIL (WATCHDOG TIMEOUT)\n");
        write(rawDir+"/0014.log","[TB_TOP] SIMULATION PASS (BYPASS_SCB UNCHECKED)\n");
        auto disjoint=smoke;CHECK(disjoint.count("[SVUT_BACKEND_END_V1]")==1);
        disjoint.replace("[SVUT_BACKEND_END_V1]","[SVUT_FIELD_V1] CH=STATUS FIELD=status_o REQUIRED=3 CHECKED=3 MISSED=0 UNKNOWN=0 DIFF=0\n"
            "[SVUT_FIELDS_END_V1] COUNT=1\n[SVUT_BACKEND_END_V1]");
        write(rawDir+"/0015.log",disjoint);
        write(rawDir+"/0016.log","[SVUT_FIELD_V1] CH=ADD FIELD=carry_o REQUIRED=3 CHECKED=2 MISSED=1 UNKNOWN=0 DIFF=0\n"
            "[SVUT_FIELDS_END_V1] COUNT=1\n[TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 100\n");
        auto masked=smoke;CHECK(masked.count("MASK=1fff")==1);
        masked.replace("MASK=1fff","MASK=0fff");write(rawDir+"/0017.log",masked);
        for(const auto& seed:QStringList({"0011","0012","0013","0014","0015","0016","0017"})){
            const auto bytes=read(rawDir+"/"+seed+".log");retain("controlled-"+seed+".log",bytes);
            log("controlled-input-negative",{{"seed",seed},{"expected-class",status[seed]},{"sha256",digest(bytes)},{"not-physical",true}});
        }
        // Real stock Make comp/regress/sim recipes. Only the commercial
        // executable is a conspicuously labelled controlled log transport.
        executable(base+"/adapter",R"sh(#!/bin/sh
set -eu
log= seed= tc= txn= next=
for arg do
 if [ "$next" = log ];then log=$arg;next=;continue;fi
 if [ "$next" = seed ];then seed=$arg;next=;continue;fi
 case "$arg" in -logfile) next=log;; -fixed_seed) next=seed;; +TC=*) tc=${arg#*=};; +TXN_NUM=*) txn=${arg#*=};; esac
done
[ -n "$log" ] && [ -n "$seed" ] && [ "$tc" = tc_sanity ]
case "$PWD" in "$F3_PROJECT/sim") [ "$txn" = 137 ];; *) [ "$txn" = 100 ];; esac
printf 'sim\t%s\t%s\t%s\t%s\t%s\n' "$tc" "$seed" "${SVUT_REGRESS_POLICY-unset}" "${SVUT_SMOKE-unset}" "$PWD" >> "$F3_TRACE"
mkdir -p "$(dirname "$log")"
cp "$F3_RAW/$seed.log" "$log"
sleep .35
cat "$log"
[ "$seed" != 0010 ]
)sh");
        executable(base+"/bin/uvs",R"sh(#!/bin/sh
set -eu
case "${1-}" in -version|--version|-V|-v) printf '%s\n' 'UVS F3 CONTROLLED TEST TRANSPORT (NOT COMMERCIAL)'; exit 0;; esac
printf 'compile\t%s\n' "$PWD" >> "$F3_TRACE"
cp "$F3_ADAPTER" uvsim
chmod 700 uvsim
)sh");
        // Use the exact CLI already built alongside the application.
        CHECK(QFile::link(cli,base+"/bin/svut"));
        qputenv("F3_PROJECT",QFile::encodeName(project));qputenv("F3_TRACE",QFile::encodeName(trace));qputenv("F3_RAW",QFile::encodeName(rawDir));
        qputenv("F3_ADAPTER",QFile::encodeName(base+"/adapter"));
        qputenv("PATH",QFile::encodeName(base+"/bin")+":"+originalPath.toLocal8Bit());
        CHECK(QStandardPaths::findExecutable("uvs")==base+"/bin/uvs");
        // Poison ambient flags deliberately; no inherit-to-pass loophole.
        qputenv("SVUT_QUALIFICATION","FULL");qputenv("SVUT_SMOKE","1");qputenv("SVUT_REGRESS_POLICY","allow-smoke");
    }
    QList<QList<QByteArray>> launches()const{
        QList<QList<QByteArray>> out;if(!QFileInfo::exists(trace))return out;
        for(auto line:read(trace).split('\n'))if(line.startsWith("sim\t")){auto fields=line.split('\t');CHECK(fields.size()==6);out<<fields;}
        return out;
    }
    void checkLaunches(qsizetype before,const QStringList& seeds,const QString& policy,bool draft=false)const{
        const auto all=launches();CHECK(all.size()==before+seeds.size());QSet<QString> exact;
        for(qsizetype n=before;n<all.size();++n){const auto& f=all[n];const auto seed=QString::fromLatin1(f[2]);CHECK(!exact.contains(seed));exact.insert(seed);
            CHECK(f[1]=="tc_sanity"&&f[3]==policy.toLatin1()&&f[4]=="0");
            CHECK(draft?!f[5].startsWith(QFile::encodeName(project+"/sim")):f[5]==QFile::encodeName(project+"/sim"));
        }
        CHECK(exact==QSet<QString>(seeds.begin(),seeds.end()));
        CHECK(qgetenv("SVUT_SMOKE")=="1"&&qgetenv("SVUT_REGRESS_POLICY")=="allow-smoke");
    }
};
QMap<QString,int> counts(const Fixture& f,const QStringList& seeds){
    QMap<QString,int> out{{"PASS",0},{"SMOKE_PASS",0},{"UNCHECKED",0},{"FAIL",0},{"ERROR",0},{"TIMEOUT",0}};
    for(const auto& seed:seeds){CHECK(f.status.contains(seed));++out[f.status.value(seed)];}return out;
}
QJsonObject jsonCounts(const QMap<QString,int>& n){QJsonObject j;for(auto it=n.begin();it!=n.end();++it)j[it.key()]=it.value();return j;}
QMap<QString,QString> reportRows(const QByteArray& raw){
    QMap<QString,QString> out;
    const QRegularExpression row(R"re(data-judgment="([^"]*)"[^>]*>\s*<td><a href="[^"]*">([^<]*)</a>\s*(?:</td>\s*)?<td>([^<]*))re");
    auto m=row.globalMatch(QString::fromUtf8(raw));
    while(m.hasNext()){
        auto match=m.next();auto value=match.captured(1);
        for(const auto& [x,y]:QList<QPair<QString,QString>>{{"&quot;","\""},{"&#x27;","'"},{"&lt;","<"},{"&gt;",">"},{"&amp;","&"}})value.replace(x,y);
        const auto data=Json::parse(value.toStdString());CHECK(data.at("formal_pass")==false);
        auto seed=match.captured(3).trimmed();CHECK(!out.contains(seed));out[seed]=QString::fromStdString(data.at("status").get<std::string>());
    }
    return out;
}
void policyReceipt(const QString& dir,const QString& name,const QString& id,const QString& policy,
                   bool accepted,const QMap<QString,int>& counts){
    const auto data=read(dir+"/regress_policy.json");
    const auto receipt=Json::parse(data.toStdString());
    CHECK(receipt.at("schema")=="svut.regression.policy.v1"&&receipt.at("run_id")==id.toStdString());
    CHECK(receipt.at("policy")==policy.toStdString()&&receipt.at("accepted")==accepted);
    int total=0;
    for(auto it=counts.cbegin();it!=counts.cend();++it){
        CHECK(receipt.at("counts").at(it.key().toStdString())==it.value());
        total+=it.value();
    }
    CHECK(receipt.at("counts").at("TOTAL")==total);
    retain(name+"-policy.json",data);
}
void rawDirectory(const Fixture& f,const QString& dir,const QStringList& seeds,const QString& name,bool report){
    const auto bins=counts(f,seeds);const auto footer=QString("Total=%1, PASS=%2, SMOKE_PASS=%3, UNCHECKED=%4, FAIL=%5, ERROR=%6, TIMEOUT=%7")
        .arg(seeds.size()).arg(bins["PASS"]).arg(bins["SMOKE_PASS"]).arg(bins["UNCHECKED"]).arg(bins["FAIL"]).arg(bins["ERROR"]).arg(bins["TIMEOUT"]);
    const auto summary=read(dir+"/regress_summary.log");if(!summary.contains(footer.toUtf8()))qWarning().noquote()<<summary;
    CHECK(summary.contains(footer.toUtf8()));retain(name+"-summary.log",summary);
    for(const auto& seed:seeds){
        const auto raw=read(dir+"/sim_tc_sanity_"+seed+".log"),proof=read(dir+"/judgment_tc_sanity_"+seed+".json");
        const auto j=Json::parse(proof.toStdString());const auto& actual=j.at("original_result");
        CHECK(raw==read(f.rawDir+"/"+seed+".log")&&j.at("raw_sha256")==digest(raw).toStdString()&&j.at("seed")==seed.toStdString());
        CHECK(actual.at("status")==f.status[seed].toStdString()&&actual.at("formal_pass")==false);
        if(seed=="0009")CHECK(actual.at("smoke_pass")==true&&actual.at("qualification")=="LIMITED");
        retain(name+"-"+seed+"-raw.log",raw);retain(name+"-"+seed+"-proof.json",proof);
    }
    if(report){
        const auto bytes=read(dir+"/report.html");const auto actual=reportRows(bytes);QMap<QString,QString> expected;
        for(const auto& seed:seeds)expected[seed]=f.status[seed];
        if(actual!=expected)qWarning().noquote()<<"actual report rows"<<actual<<"expected"<<expected;
        CHECK(actual==expected);retain(name+"-report.html",bytes);
    }
}
void history(Window& w,const RunHistoryEntry& e,const Fixture& f){
    CHECK(ux02_routes::nav(w,History));
    auto* rows=find<QTreeWidget>(w,"runHistoryList");
    auto all=readRunHistory(f.project);QTreeWidgetItem* want=nullptr;
    for(int i=0;i<rows->topLevelItemCount();++i){auto* r=rows->topLevelItem(i);const auto idx=r->data(0,Qt::UserRole).toInt();
        if(idx>=0&&idx<all.entries.size()&&all.entries[idx].summary.request.runId==e.summary.request.runId){want=r;break;}}
    CHECK(want);rows->scrollToItem(want);QTest::qWait(40);
    const auto rect=rows->visualItemRect(want);CHECK(rect.isValid()&&rows->itemAt(rect.center())==want&&ux02_routes::hit(rows->viewport(),rect.center()));
    QTest::mouseClick(rows->viewport(),Qt::LeftButton,{},rect.center());
    auto* label=find<QLabel>(w,"runHistoryIdentity");auto* tasks=find<QTreeWidget>(w,"runHistoryTasks");
    CHECK(QTest::qWaitFor([&]{return label->text().startsWith(e.summary.request.runId)&&tasks->topLevelItemCount()==e.summary.tasks.size();},5000));
    const QMap<QString,QString> historyLabels{{"SMOKE_PASS","冒烟通过（非正式）"},{"FAIL","失败"},{"UNCHECKED","未校验"},{"ERROR","执行异常"},{"TIMEOUT","超时"}};
    QMap<QString,QTreeWidgetItem*> actual;
    for(int i=0;i<tasks->topLevelItemCount();++i){auto* row=tasks->topLevelItem(i);CHECK(row->text(0)=="tc_sanity"&&!actual.contains(row->text(1)));actual[row->text(1)]=row;}
    if(e.exitCode==0)CHECK(want->text(2).contains("原记录：冒烟策略满足")&&want->text(2).contains("非正式")&&want->text(2).contains("待核验"));
    auto* selected=find<QLabel>(w,"runHistoryTaskIdentity");
    for(const auto& task:e.summary.tasks){
        const auto expected=f.status[task.pair.second],original=historyLabels.value(expected);CHECK(!original.isEmpty()&&actual.contains(task.pair.second));
        auto* row=actual[task.pair.second];CHECK(row->text(2).contains(original));
        if(expected=="SMOKE_PASS")CHECK(row->text(2).contains("原判")&&row->text(2).contains("当前"));
        tasks->scrollToItem(row,QAbstractItemView::EnsureVisible);QTest::qWait(40);
        // The timeline itself scrolls on short screens. Expose a real row
        // through each containing viewport before hit-testing its center.
        for(auto* parent=tasks->parentWidget();parent;parent=parent->parentWidget()){
            if(auto* scroll=qobject_cast<QScrollArea*>(parent)){
                const auto r=tasks->visualItemRect(row).intersected(tasks->viewport()->rect());
                const auto p=tasks->viewport()->mapTo(scroll->widget(),r.center());
                scroll->ensureVisible(p.x(),p.y(),0,r.height()/2+3);
            }
        }
        QTest::qWait(30);
        const auto hit=tasks->visualItemRect(row).intersected(tasks->viewport()->visibleRegion().boundingRect());
        if(!hit.isValid()||!ux02_routes::hit(tasks->viewport(),hit.center())){
            qWarning()<<"not exposed"<<task.pair<<hit<<tasks->visualItemRect(row)<<tasks->viewport()->visibleRegion();
            capture(&w,"inaccessible-task-"+task.pair.second);
        }
        CHECK(hit.isValid()&&tasks->itemAt(hit.center())==row&&ux02_routes::hit(tasks->viewport(),hit.center()));
        QTest::mouseClick(tasks->viewport(),Qt::LeftButton,{},hit.center());
        CHECK(QTest::qWaitFor([&]{const auto text=selected->text();return tasks->currentItem()==row&&selected->isVisible()&&!selected->visibleRegion().isEmpty()&&
            text.contains("原始种子 "+task.pair.second)&&text.contains("历史原判："+original)&&text.contains("当前核验："+expected)&&text.contains("资格 ");},5000));
        CHECK(row->text(2).contains("原判 "+original)&&row->text(2).contains("当前 "+expected));
        const auto text=selected->text();if(expected=="SMOKE_PASS")CHECK(text.contains("资格 LIMITED"));
        std::istringstream raw(read(f.rawDir+"/"+task.pair.second+".log").toStdString());
        const auto observed=svut::audit::as_json(svut::audit::read(raw));
        auto effective=revalidateHistoryTask(f.project,e,task.pair);
        CHECK(effective&&effective->status()==expected.toStdString());
        const auto judge=Json::parse(effective->json());
        const auto shown=QTest::qWaitFor([&]{return on04::summary(w,judge,observed,task.pair.second);},6000);
        on04::report(w);CHECK(shown);
        CHECK(on04::text(w,"on04ResultQualification").contains("声明"));
        CHECK(on04::text(w,"on04ResultQualification").contains("实测"));
        if(task.pair.second=="0011")CHECK(on04::text(w,"on04ResultUnverified").contains("carry_o"));
        if(task.pair.second=="0015")CHECK(on04::text(w,"on04ResultCounts").contains("已检 27"));
        if(task.pair.second=="0017"){
            CHECK(on04::text(w,"on04ResultUnverified").contains("result_o[12]"));
            CHECK(task.recordedJudgment&&on04::details(w,*task.recordedJudgment));
        }
        if(task.pair.second=="0016"){
            CHECK(on04::text(w,"on04ResultCounts").contains("漏检 1"));
            CHECK(on04::text(w,"on04ResultUnverified").contains("carry_o"));
        }
        log("ON04-same-receipt",{{"run",e.summary.request.runId},{"seed",task.pair.second},
            {"summary",on04::text(w,"on04ResultCounts")},{"current",expected},{"unverified",on04::text(w,"on04ResultUnverified")}});
        log("actual-ui-history-selected",{{"run",e.summary.request.runId},{"seed",task.pair.second},{"original",original},{"current",expected},{"actual-label",text}});
    }
    capture(&w,"ON03-history-"+e.summary.request.runId.left(8));
    if(e.exitCode==0){
        // The only accepted local aggregate is the explicit smoke-only
        // run. Tamper its selected raw in this test-owned project, confirm
        // the old current proof is revoked, then restore the exact bytes.
        CHECK(e.summary.tasks.size()==1&&e.summary.tasks.first().pair.second=="0009");
        const auto pair=e.summary.tasks.first().pair;
        const auto source=historyEventLogPath(f.project,e,pair),record=historyRecordPath(f.project,e.summary.request.runId);
        CHECK(!source.isEmpty()&&!record.isEmpty());
        const auto original=read(source),receipt=read(record);const auto children=f.launches().size(),rowsBefore=readRunHistory(f.project).entries.size();
        write(source,original+"\n// independent selected-raw tamper\n");
        auto* evidence=find<QLabel>(w,"runHistoryEvidenceStatus");
        CHECK(QTest::qWaitFor([&]{const auto text=selected->text();return text.contains("历史原判：冒烟通过（非正式）")&&
            !text.contains("当前核验：SMOKE_PASS")&&evidence->text().contains("原始日志缺失或已变化");},5000));
        CHECK(read(record)==receipt&&f.launches().size()==children&&readRunHistory(f.project).entries.size()==rowsBefore);
        CHECK(QTest::qWaitFor([&]{return on04::text(w,"on04ResultApplicability").contains("未核验")&&
            !on04::text(w,"on04ResultAudit").contains("COMPLETE")&&
            !on04::text(w,"trustAudit").contains("COMPLETE");},5000));
        capture(&w,"ON03-smoke-history-tampered");
        write(source,original);
        CHECK(QTest::qWaitFor([&]{return selected->text().contains("当前核验：SMOKE_PASS")&&selected->text().contains("资格 LIMITED")&&
            evidence->text().contains("原日志已核对");},5000));
        CHECK(read(source)==original&&read(record)==receipt&&f.launches().size()==children&&readRunHistory(f.project).entries.size()==rowsBefore);
        capture(&w,"ON03-smoke-history-exact-restored");
        // An unchanged log is insufficient when its actual judgment or
        // parent manifest has been replaced. Do not manually refresh.
        const auto dir=QFileInfo(source).absolutePath();
        for(const auto& group:QStringList{"judgment_"+pair.first+"_"+pair.second+".json","triage_run.json"}){
            const auto path=dir+"/"+group;
            const auto before=read(path);CHECK(before.size()>10);
            auto broken=before;broken[0]='!';
            write(path,broken);
            CHECK(QTest::qWaitFor([&]{
                return on04::text(w,"on04ResultApplicability").contains("未核验")&&
                    on04::text(w,"trustApplicability").contains("未核验")&&
                    on04::text(w,"trustAudit").contains("UNVERIFIED")&&
                    on04::text(w,"on04ResultCounts").contains("已检 未知");
            },5000));
            CHECK(read(source)==original&&read(record)==receipt&&read(path)==broken);
            capture(&w,"ON04-damaged-"+group);
            write(path,before);
            CHECK(QTest::qWaitFor([&]{
                return on04::text(w,"trustAudit").contains("COMPLETE")&&
                       on04::text(w,"on04ResultCounts").contains("已检 24")&&
                       selected->text().contains("当前核验：SMOKE_PASS");
            },5000));
            CHECK(read(source)==original&&read(record)==receipt&&f.launches().size()==children&&read(path)==before);
            log("ON04-isolated-proof-tamper-and-restore",{{"changed",group},{"sha256",digest(before)},
                {"broken-sha256",digest(broken)},{"raw-log-identical",true},{"no-rerun",true}});
        }
        log("actual-smoke-history-tamper-restore",{{"run",e.summary.request.runId},{"sha256",digest(original)},
            {"old-current-proof-revoked",true},{"same-raw-restored",true},{"original-record-preserved",true},{"zero-launch",true}});
    }
}
QWidget* batch(Window& w,const QStringList& seeds){
    CHECK(ux02_routes::nav(w,Regression));auto* page=find<QWidget>(w,"runPage");CHECK(ux03_routes::runMode(page,"regress")&&!w.loading());
    input(find<QLineEdit>(*page,"cases"),"tc_sanity");input(find<QLineEdit>(*page,"seeds"),seeds.join(" "));
    input(find<QLineEdit>(*page,"jobs"),"1");
    for(auto* opt:page->findChildren<QCheckBox*>())if(opt->isVisible()&&(opt->text()=="波形"||opt->text()=="覆盖率")&&opt->isChecked())click(opt);
    input(find<QLineEdit>(*page,"regressionCount"),"137");
    return page;
}
void policyShortcut(Window& w,QWidget* page){
    click(find<QPushButton>(*page,"backendQuickToggle"));
    auto* quick=find<QWidget>(*page,"backendQuickPanel");
    CHECK(quick->isVisible());
    ux04_keys::palette(w,"回归策略","run.policy");
    auto* choice=find<QComboBox>(*page,"regressionPolicy");
    CHECK(QTest::qWaitFor([&]{return !quick->isVisible()&&choice->hasFocus()&&
        ux02_routes::hit(choice,choice->rect().center());},3000));
    CHECK(choice->currentData().toString()=="strict"&&!w.loading());
}
RunHistoryEntry actualRun(Window& w,Fixture& f,const QString& name,const QStringList& seeds,const QString& policy,bool accepted,bool doubleClick=false){
    const auto beforeRows=readRunHistory(f.project).entries.size(),before=f.launches().size();
    if(name=="default-strict-poisoned-env"){
        CHECK(ux02_routes::nav(w,Regression));auto* p=find<QWidget>(w,"runPage");
        for(const auto& mode:QStringList({"all","comp"})){
            CHECK(ux03_routes::runMode(p,mode)&&!w.loading());
            CHECK(!find<QComboBox>(*p,"regressionPolicy")->isVisible()&&!find<QLabel>(*p,"regressionPolicyNote")->isVisible());
        }
        CHECK(f.launches().size()==before&&readRunHistory(f.project).entries.size()==beforeRows);
        auto* policyChoice=find<QComboBox>(*p,"regressionPolicy");
        auto* summary=find<QLabel>(*p,"runExecutionSummary");
        CHECK(ux03_routes::runMode(p,"regress"));
        choose(policyChoice,"allow-smoke",true);
        CHECK(summary->isVisible()&&summary->text().contains("本次策略：允许冒烟（非正式）"));
        CHECK(ux03_routes::runMode(p,"all")&&ux03_routes::runMode(p,"regress"));
        CHECK(policyChoice->currentData().toString()=="strict"&&summary->text().contains("本次策略：严格"));
        choose(policyChoice,"allow-smoke",true);
        policyShortcut(w,p);
        CHECK(ux03_routes::runMode(p,"comp")&&ux02_routes::action(w,-1,"regressionPolicyRouteAction"));
        CHECK(QTest::qWaitFor([&]{return policyChoice->hasFocus()&&ux02_routes::hit(policyChoice,policyChoice->rect().center());},2000));
        CHECK(policyChoice->currentData().toString()=="strict"&&!w.loading());
        log("actual-regression-navigation",{{"mode-reset",true},{"quick-reset",true},{"palette",true},{"menu",true}});
        CHECK(f.launches().size()==before&&readRunHistory(f.project).entries.size()==beforeRows);
        log("actual-policy-task-visibility",{{"single-hidden",true},{"compile-hidden",true},{"zero-launch",true}});
    }
    auto* page=batch(w,seeds);auto* start=find<QPushButton>(*page,"start");auto* choice=find<QComboBox>(*page,"regressionPolicy");
    CHECK(choice->isVisible()&&choice->isEnabled()&&choice->currentData().toString()=="strict");
    choose(choice,policy,true);CHECK(choice->currentData().toString()==policy);
    auto* note=find<QLabel>(*page,"regressionPolicyNote");CHECK(note->isVisible()&&note->text().contains(policy=="strict"?"严格":"冒烟"));
    capture(&w,"ON03-policy-"+name);
    CHECK(f.launches().size()==before&&readRunHistory(f.project).entries.size()==beforeRows);
    const auto where=start->mapToGlobal(start->rect().center());click(start);
    if(doubleClick){
        // Actual rapid second pointer event to the original launch location.
        // Any changed visible target must not accidentally create another run.
        if(auto* hit=QApplication::widgetAt(where);hit&&hit->isVisible()){
            const auto local=hit->mapFromGlobal(where);
            QPointer<QWidget> same(hit);QTest::mouseDClick(hit,Qt::LeftButton,{},local);
            if(same&&same->isVisible())QTest::mouseRelease(same,Qt::LeftButton,{},local);
        }
    }
    auto* active=find<QLabel>(*page,"runExecutionSummary");const auto frozen=policy=="strict"?QString("本次策略：严格"):QString("本次策略：允许冒烟（非正式）");
    CHECK(QTest::qWaitFor([&]{return w.loading()&&!choice->isVisible()&&!note->isVisible()&&active->isVisible()&&!active->visibleRegion().isEmpty()&&active->text().contains(frozen);},3000));
    CHECK(choice->currentData().toString()=="strict");
    log("actual-frozen-active-policy",{{"id",name},{"active",active->text()},{"next-strict",true},{"selector-hidden",true}});
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&readRunHistory(f.project).entries.size()==beforeRows+1;},30000));
    f.checkLaunches(before,seeds,policy);
    const auto entry=readRunHistory(f.project).entries.first();const auto& sum=entry.summary;const auto bins=counts(f,seeds);
    CHECK(sum.request.transactions=="137");
    CHECK(sum.request.kind==RunKind::Regression&&sum.request.regressionPolicy&&
        QString::fromUtf8(svut::sim::regression_policy_key(*sum.request.regressionPolicy).data())==policy);
    // Exact machine-readable bucket separation; aggregate acceptance does
    // not imply PASS or qualify each physical comparison.
    // The original archived buckets must match live observations, but a
    // writable history declaration cannot grant a current verified result.
    CHECK(sum.historical&&sum.recordedCounts&&!sum.regressionAccepted());
    const auto& original=*sum.recordedCounts;
    CHECK(original.collected&&original.tasks==seeds.size()&&original.completed==seeds.size()&&original.passed==0&&
        original.smokePassed==bins["SMOKE_PASS"]&&original.unchecked==bins["UNCHECKED"]&&original.failed==bins["FAIL"]&&
        original.errored==bins["ERROR"]&&original.timedOut==bins["TIMEOUT"]&&original.unpassed==seeds.size());
    // GNU Make may return 2 for the CLI's nonzero exit; compare the actual
    // historical process disposition without asserting identical wrapper RC.
    CHECK((accepted?entry.exitCode==0:entry.exitCode>0)&&sum.process==(accepted?ProcessDisposition::Success:ProcessDisposition::Nonzero));
    CHECK(svut::sim::regression_policy_accepts(*sum.request.regressionPolicy,original.tasks,original.passed,original.smokePassed)==accepted);
    for(const auto& task:sum.tasks){
        const auto expected=f.status[task.pair.second];
        CHECK(task.pair.first=="tc_sanity"&&task.recordedState&&taskStateKey(*task.recordedState)==expected&&
            task.recordedJudgment&&task.recordedJudgment->at("status")==expected.toStdString()&&task.judgment&&!task.judgment->formal_pass());
        if(expected=="SMOKE_PASS")CHECK(task.state==TaskState::Unchecked&&!task.judgment->smoke_pass());
        const auto path=historyEventLogPath(f.project,entry,task.pair);CHECK(!path.isEmpty()&&read(path)==read(f.rawDir+"/"+task.pair.second+".log"));
        // Explicit read-only independent verification of exact immutable
        // raw evidence must recover the original local classification.
        const auto effective=revalidateHistoryTask(f.project,entry,task.pair);
        CHECK(effective&&effective->status()==expected.toStdString()&&!effective->formal_pass()&&
            effective->smoke_pass()==(expected=="SMOKE_PASS"));
        log("actual-history-raw-revalidated",{{"id",name},{"seed",task.pair.second},{"original",expected},{"effective",QString::fromStdString(effective->status())},{"formal",false}});
    }
    CHECK(choice->currentData().toString()=="strict");
    auto* finished=find<QLabel>(*page,"runFinishedTotals");
    if(!finished->isVisible())for(auto* b:page->findChildren<QPushButton*>())if(b->isVisible()&&b->isEnabled()&&b->text()=="查看回归结果"){click(b);break;}
    CHECK(QTest::qWaitFor([&]{return finished->isVisible()&&!finished->visibleRegion().isEmpty();},3000));
    for(const auto& [key,caption]:QList<QPair<QString,QString>>{{"PASS","正式通过"},{"SMOKE_PASS","冒烟通过"},{"UNCHECKED","未检查"},{"FAIL","失败"},{"ERROR","错误"},{"TIMEOUT","超时"}})
        CHECK(finished->text().contains(caption+" "+QString::number(bins[key])));
    const auto text=find<QLabel>(*page,"runStatus")->text();CHECK(!text.isEmpty()&&!text.contains("正式通过全部"));
    log("actual-gui-regression",{{"id",name},{"run",sum.request.runId},{"policy",policy},{"aggregate-accepted",accepted},{"exit",entry.exitCode},
        {"buckets",jsonCounts(bins)},{"transactions",sum.request.transactions},{"status",text},{"one-history-record",true},{"exact-child-launches",seeds.size()},{"next-strict",true},{"formal",false}});
    capture(&w,"ON03-result-"+name);
    const auto dir=f.project+"/sim/log/"+entry.proof.directory;
    rawDirectory(f,dir,seeds,name,false);
    policyReceipt(dir,name,sum.request.runId,policy,accepted,bins);
    // Use the genuine GUI report route, not a CLI-only export assertion.
    CHECK(ux03_routes::runMode(page,"report")&&!w.loading());
    click(start);CHECK(QTest::qWaitFor([&]{return !w.loading()&&QFileInfo::exists(dir+"/report.html");},12000));
    CHECK(f.launches().size()==before+seeds.size());
    rawDirectory(f,dir,seeds,name+"-gui-export",true);
    history(w,entry,f);
    return entry;
}
void cliParity(const Fixture& f,const QString& name,const QStringList& seeds,const QString& policy,int code){
    const auto dir=f.base+"/parity-"+name;const auto before=f.launches().size();
    auto env=QProcessEnvironment::systemEnvironment();const auto id=QUuid::createUuid().toString(QUuid::WithoutBraces);
    env.insert("SVUT_EVENT_RUN",id);env.insert("SVUT_RUN_EVENTS",id);
    const auto out=realCommand(f.cli,{"uvs","regress",f.make,dir,"demo_alu","1","tc_sanity",seeds.join(" "),"0","0","137","TEST_FAIL","--policy",policy},f.project+"/sim",code,env);
    f.checkLaunches(before,seeds,policy);retain("cli-"+name+".stdout",out);
    realCommand(f.cli,{"uvs","report",dir},f.project+"/sim",0,env);
    rawDirectory(f,dir,seeds,"cli-"+name,true);
    policyReceipt(dir,"cli-"+name,id,policy,code==0,counts(f,seeds));
    log("actual-cli-parity",{{"id",name},{"run",id},{"policy",policy},{"exit",code},{"buckets",jsonCounts(counts(f,seeds))},{"same-seeds",true},{"formal",false}});
}
void draftIsolation(Window& w,Fixture& f){
    // Genuine designer-side staged stimulus, not programmatic IR changes.
    CHECK(ux02_routes::nav(w,Ports));auto* ports=find<QTableView>(w,"workingTable");int row=-1;
    for(int i=0;i<ports->model()->rowCount();++i)if(ports->model()->index(i,0).data().toString()=="data_a_i")row=i;
    CHECK(row>=0);const auto index=ports->model()->index(row,0);ports->scrollTo(index);QTest::qWait(40);
    const auto point=ports->visualRect(index).center();CHECK(ports->indexAt(point)==index&&ux02_routes::hit(ports->viewport(),point));
    QTest::mouseClick(ports->viewport(),Qt::LeftButton,{},point);click(find<QPushButton>(w,"portStimulus"));
    CHECK(w.currentPage()==Stimulus);auto* pane=find<QWidget>(w,"stimQuick");
    CHECK(find<QComboBox>(*pane,"stimSignal")->currentText()=="data_a_i");click(find<QPushButton>(*pane,"stimOne"));
    input(find<QLineEdit>(*pane,"constraintValue"),"11");
    auto* apply=find<QPushButton>(*pane,"stimApply");CHECK(QTest::qWaitFor([&]{return apply->isEnabled();},2000));click(apply);
    auto* undo=w.findChild<QUndoStack*>();CHECK(undo&&!undo->isClean());
    QTest::qWait(280);CHECK(ux02_routes::nav(w,Regression));auto* trial=find<QPushButton>(w,"draftTrial");
    CHECK(trial->isVisible()&&trial->isEnabled());
    const auto before=fingerprint(f.project);const auto oldRows=readRunHistory(f.project).entries.size(),beforeLaunch=f.launches().size();
    QString copy;bool completed=false;QTimer watcher;watcher.setInterval(25);QElapsedTimer wait;wait.start();
    QObject::connect(&watcher,&QTimer::timeout,&w,[&]{
        auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if(wait.elapsed()>40000){watcher.stop();qWarning()<<"Actual draft creation timed out";if(dialog)dialog->close();return;}
        if(!dialog||dialog->objectName()!="draftTrialDialog")return;
        auto* close=dialog->findChild<QPushButton*>("trialClose");
        auto* page=dialog->findChild<QWidget*>("runPage");
        if(!close||!close->isEnabled()||!page)return;
        watcher.stop();copy=page->property("trialRoot").toString();
        CHECK(!copy.isEmpty()&&!copy.startsWith(f.project)&&QDir(copy).exists());
        CHECK(find<QLabel>(*dialog,"trialSource")->text().contains("草稿"));
        CHECK(ux03_routes::runMode(page,"all"));choose(find<QComboBox>(*page,"testcase"),"tc_sanity",false);
        input(find<QLineEdit>(*page,"seed"),"0009");input(find<QLineEdit>(*page,"count"),"100");
        for(auto* option:page->findChildren<QCheckBox*>())if(option->isVisible()&&(option->text()=="波形"||option->text()=="覆盖率")&&option->isChecked())click(option);
        auto* start=find<QPushButton>(*page,"start");CHECK(start->isVisible()&&start->isEnabled());
        capture(dialog,"ON03-draft-isolated-before");click(start);
        CHECK(QTest::qWaitFor([&]{return close->isEnabled()&&f.launches().size()==beforeLaunch+1;},30000));
        f.checkLaunches(beforeLaunch,{"0009"},"strict",true);
        const auto last=f.launches().last();CHECK(last[1]=="tc_sanity"&&last[2]=="0009"&&last[5]==QFile::encodeName(copy+"/sim"));
        CHECK(readRunHistory(copy).entries.isEmpty()&&readRunHistory(f.project).entries.size()==oldRows&&fingerprint(f.project)==before);
        capture(dialog,"ON03-draft-isolated-after");completed=true;click(close);
    });
    watcher.start();click(trial);watcher.stop();
    CHECK(completed&&!QFileInfo::exists(copy)&&readRunHistory(f.project).entries.size()==oldRows&&fingerprint(f.project)==before);
    log("actual-draft-isolation",{{"one-copy-execution",true},{"official-bytes-and-history-preserved",true},{"copy-cleaned",true},{"no-formal-history",true}});
}
void missingTool(Fixture& f){
    qputenv("PATH",f.originalPath.toLocal8Bit());CHECK(QStandardPaths::findExecutable("uvs").isEmpty());
    Window w;w.resize(1600,900);w.show();CHECK(QTest::qWaitForWindowExposed(&w,3000));w.openProject(f.missing);
    CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==f.missing;},15000));
    auto* page=batch(w,{"0009"});auto* start=find<QPushButton>(*page,"start");auto* policy=find<QComboBox>(*page,"regressionPolicy");
    CHECK(policy->isVisible()&&policy->currentData().toString()=="strict");
    const auto before=f.launches().size(),rows=readRunHistory(f.missing).entries.size();
    if(start->isEnabled())click(start);else{
        const auto p=start->rect().center();CHECK(start->isVisible()&&ux02_routes::hit(start,p));QTest::mouseClick(start,Qt::LeftButton,{},p);
    }
    CHECK(QTest::qWaitFor([&]{return !w.loading();},30000));QTest::qWait(250);
    CHECK(f.launches().size()==before);
    const auto after=readRunHistory(f.missing);CHECK(after.entries.size()<=rows+1);
    if(after.entries.size()==rows+1){
        const auto& sum=after.entries.first().summary;
        CHECK(sum.process!=ProcessDisposition::Success&&!sum.regressionAccepted()&&sum.counts.passed==0&&sum.counts.smokePassed==0);
    }
    QString reason=find<QLabel>(*page,"runStatus")->text()+"\n"+start->toolTip();
    for(auto* l:page->findChildren<QLabel*>())if(l->isVisible())reason+="\n"+l->text();
    for(auto* text:page->findChildren<QPlainTextEdit*>())if(text->isVisible())reason+="\n"+text->toPlainText();
    const auto missingUvs=[](const QString& message){
        return QRegularExpression("\\buvs\\b",QRegularExpression::CaseInsensitiveOption).match(message).hasMatch()&&
            (message.contains("未找到")||message.contains("找不到")||message.contains("不存在")||message.contains("not found",Qt::CaseInsensitive)||
             message.contains("No such file or directory",Qt::CaseInsensitive)||message.contains("缺少")||message.contains("无法启动")||message.contains("无法执行"));
    };
    QString concrete,reasonSurface;
    // Actual diagnostic message is a visible, unobstructed tree-cell in
    // the current run's result card. Full off-viewport console contents or
    // a generic backend string elsewhere do not prove an actionable hint.
    auto* issues=find<QTreeWidget>(*page,"diagnostics");
    if(issues->isVisible())for(int i=0;i<issues->topLevelItemCount();++i){
        auto* row=issues->topLevelItem(i);const auto rowRect=issues->visualItemRect(row);
        for(int col=0;col<issues->columnCount();++col)if(!issues->isColumnHidden(col)&&missingUvs(row->text(col))){
            const auto x=issues->header()->sectionViewportPosition(col);
            const auto needed=issues->fontMetrics().horizontalAdvance(row->text(col))+10;
            const QRect glyphs(x,rowRect.top(),needed,rowRect.height());
            if(needed<=issues->header()->sectionSize(col)&&issues->viewport()->visibleRegion().contains(glyphs)&&
                issues->itemAt(glyphs.center())==row&&ux02_routes::hit(issues->viewport(),glyphs.center())){
                concrete=row->text(col);reasonSurface="visible-diagnostics-cell";
            }
        }
    }
    if(concrete.isEmpty())for(auto* label:page->findChildren<QLabel*>())if(label->isVisible()&&missingUvs(label->text())&&
            label->visibleRegion().boundingRect().contains(label->contentsRect())&&
            (label->wordWrap()?label->heightForWidth(label->width())<=label->height()+2:label->fontMetrics().horizontalAdvance(label->text())<=label->width())){
        concrete=label->text();reasonSurface="visible-explicit-label";break;
    }
    if(!concrete.isEmpty()){
        auto* hud=find<QWidget>(w,"trustHud");
        CHECK(QTest::qWaitFor([&]{return find<QLabel>(*hud,"trustExecution")->text().contains("NOT_STARTED")&&
            find<QLabel>(*hud,"trustAudit")->text().contains("UNVERIFIED")&&
            !find<QLabel>(*hud,"trustQualification")->text().contains("FULL");},5000));
    }
    const bool actionable=!concrete.isEmpty();
    if(!actionable){
        // Preserve the real red before asserting. Hidden terminal contents
        // may help diagnose the UI, but cannot satisfy a visible-path test.
        log("actual-missing-commercial-red",{{"visible-reason",reason},{"status",find<QLabel>(*page,"runStatus")->text()},
             {"history-added",after.entries.size()-rows},{"actual-adapter-executions",f.launches().size()-before}});
        for(auto* l:page->findChildren<QLabel*>())if(!l->text().trimmed().isEmpty())qWarning().noquote()<<"ON03 label"<<l->objectName()<<l->isVisible()<<l->text().left(500);
        for(auto* t:page->findChildren<QPlainTextEdit*>())if(!t->toPlainText().trimmed().isEmpty())qWarning().noquote()<<"ON03 plain"<<t->objectName()<<t->isVisible()<<t->toPlainText().left(1600);
        for(auto* t:page->findChildren<QTextEdit*>())if(!t->toPlainText().trimmed().isEmpty())qWarning().noquote()<<"ON03 rich"<<t->objectName()<<t->isVisible()<<t->toPlainText().left(1600);
        capture(&w,"ON03-missing-commercial-red");
    }
    CHECK(actionable);
    capture(&w,"ON03-missing-commercial-tool");
    log("actual-no-commercial-backend",{{"zero-controlled-adapter-launch",true},{"zero-accepted-history",true},{"actual-reason",concrete},
        {"visible-reason-source",reasonSurface},{"not-started-hud",true}});
    qputenv("PATH",QFile::encodeName(f.base+"/bin")+":"+f.originalPath.toLocal8Bit());
}
void launchOfficial(Window& w,Fixture& f){
    CHECK(QTest::qWaitForWindowExposed(&w,3000));w.openProject(f.project);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==f.project;},15000));
    const QStringList smoke={"0009"},mixed={"0009","0010","0011","0012","0013","0014"};
    actualRun(w,f,"default-strict-poisoned-env",smoke,"strict",false,true);cliParity(f,"strict",smoke,"strict",1);
    actualRun(w,f,"explicit-allow-smoke-once",smoke,"allow-smoke",true);cliParity(f,"allow",smoke,"allow-smoke",0);
    actualRun(w,f,"next-default-strict",smoke,"strict",false);
    actualRun(w,f,"disjoint-and-missed",{"0015","0016","0017"},"strict",false);
    actualRun(w,f,"negative-strict",mixed,"strict",false);
    actualRun(w,f,"negative-allow-still-rejected",mixed,"allow-smoke",false);cliParity(f,"negative-allow",mixed,"allow-smoke",1);
}
}
int main(int argc,char** argv){
#ifndef Q_OS_UNIX
    return 77;
#else
    QTemporaryDir t;CHECK(t.isValid()&&(argc==5||argc==6));
    for(auto name:{"HOME","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","XDG_RUNTIME_DIR"}){
        const auto d=t.filePath(name);CHECK(QDir().mkpath(d)&&QFile::setPermissions(d,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));qputenv(name,QFile::encodeName(d));
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,t.filePath("prefs"));
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
        const auto display=t.filePath("screen.json");write(display,R"json({"synchronousWindowSystemEvents":true,"windowFrameMargins":false,"screens":[{"name":"ON03","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json");
        qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(display));
    }
    QApplication app(argc,argv);const auto args=app.arguments();
    for(auto key:{"SVUT_QUALIFICATION","SVUT_SMOKE","SVUT_REGRESS_POLICY","SVUT_EVENT_RUN","SVUT_RUN_EVENTS","SVUT_STALE_REASON","MAKEFLAGS","MFLAGS","GNUMAKEFLAGS","MAKEFILES","MAKEOVERRIDES","SKIP_COMP"})qunsetenv(key);
    Fixture f(t.filePath("F3"),args[1],args[2],args[3],args[4]);
    const auto diagnostic=argc==6?args[5]:QString{};CHECK(diagnostic.isEmpty()||QStringList({"policy","draft","missing"}).contains(diagnostic));
    if(!diagnostic.isEmpty())log("diagnostic-only",{{"branch",diagnostic},{"not-accepted",true}});
    if(diagnostic!="missing"){
        Window w;w.resize(1600,900);w.show();
        if(diagnostic!="draft")launchOfficial(w,f);else{
            CHECK(QTest::qWaitForWindowExposed(&w,3000));w.openProject(f.project);CHECK(QTest::qWaitFor([&]{return !w.loading()&&w.project()==f.project;},15000));
            actualRun(w,f,"draft-parent",{"0009"},"strict",false);
        }
        if(diagnostic!="policy")draftIsolation(w,f);
    }
    if(diagnostic.isEmpty()||diagnostic=="missing")missingTool(f);
    if(QFileInfo::exists(f.trace))retain("actual-adapter-launches.log",read(f.trace));
    log("scope",{{"actual-physical-icarus-inputs",true},{"actual-stock-make-and-cli",true},{"controlled-negative-inputs",true},
        {"commercial-qualified",false},{"authorized-site-full-mixed","BLOCKED: no real protected authorized commercial qualification"}});
    return diagnostic.isEmpty()?0:77;
#endif
}
