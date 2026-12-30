#pragma once
// Included next to the table UI driver. Exercise drift in live evidence and
// independently check archived relationships without launching a new run.
namespace {
using J=nlohmann::json;
int resultBits(const QByteArray& bytes) {
    for (const auto& port:json(bytes)["ports"].toArray())
        if(port.toObject()["name"]=="result")
            return port.toObject()["width"].toObject()["bits"].toInt();
    qFatal("missing result in project port inventory");
}

void mixedRevision(Session& s,const QString& cli,const QString& alternate) {
    auto& f=s.fixture;
    const auto before=f.records();
    const auto statePath=f.root+"/.ut-state.json";
    const auto prior=read(statePath);
    const auto changed=QByteArray(s.fixed).replace("[12:0] result","[13:0] result")
        .replace("result <= saturated;","result <= {1'b0, saturated};");
    ON04_CHECK(changed!=s.fixed&&resultBits(s.originalIr)==13);
    write(s.rtl,changed);
    QProcess reimport;
    reimport.start(cli,{"project-ir","create",f.source,alternate,"-m","sat_add13",
               "--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low"});
    ON04_CHECK(reimport.waitForStarted(5000)&&reimport.waitForFinished(20000)&&reimport.exitCode()==0);
    const auto larger=read(alternate+"/svut.project.json");
    const auto state=read(alternate+"/.ut-state.json");
    ON04_CHECK(resultBits(larger)==14&&state!=prior&&read(f.ir)==s.originalIr);
    write(s.evidence.path("changed-interface.sv"),changed);
    write(s.evidence.path("changed-project.json"),larger);
    write(s.evidence.path("changed-state.json"),state);
    // Even if the convenience state already describes the new interface,
    // rerun eligibility belongs to the recorded 13-bit declaration.
    write(statePath,state);
    write(s.rtl,changed+"\n// refresh after reimport\n");
    ON04_CHECK(QTest::qWaitFor([&]{
        return !s.current->isEnabled()&&!s.exact->isEnabled()&&s.status->text().contains("接口")&&isExposed(s.review);
    },6000));
    ON04_CHECK(!QTest::qWaitFor([&]{return s.current->isEnabled()||s.exact->isEnabled();},650));
    ON04_CHECK(s.status->text().contains("接口")&&isExposed(s.review)&&s.process->state()==QProcess::NotRunning);
    ON04_CHECK(f.records()==before);
    s.evidence.event("mixed-generation",{{"recorded",13},{"new",14},{"state",sha(state)},
        {"held",s.parent},{"reason",s.status->text()},{"records",before.size()}});
    s.evidence.capture(s.dialog,"mixed-generation");
    write(statePath,prior);
    write(s.rtl,s.fault);
    s.waitReady(true);
    s.checkParent();
}

void checkLiveParent(Window& window,const Fixture& fixture,const QString& original,const QString& latest,Evidence& evidence) {
    auto* selection=field<QComboBox>(window,"on04ResultSelection");
    auto* counts=field<QLabel>(window,"on04ResultCounts");
    auto* parent=field<QPushButton>(window,"on05TableParentRecord");
    auto* label=field<QLabel>(window,"on04ResultApplicability");
    const auto path=fixture.archive().filePath(original+"/simulation.log");
    const auto prior=read(path);
    ON04_CHECK(isExposed(parent)&&parent->isEnabled()&&selection->currentData()==latest);
    write(path,prior+"\nchanged test fixture\n");
    ON04_CHECK(QTest::qWaitFor([&]{
        return isExposed(label)&&label->text().contains("未核验")&&!counts->text().contains("SMOKE_PASS")&&
               !parent->isVisible()&&selection->currentData()==latest;
    },7000));
    evidence.capture(window,"changed-parent");
    auto* disclosure=field<QToolButton>(window,"on04ResultDetails");
    auto* raw=field<QPlainTextEdit>(window,"on04ResultOriginalJson");
    click(disclosure);
    ON04_CHECK(QTest::qWaitFor([&]{return isExposed(raw)&&!raw->toPlainText().isEmpty();},3000));
    const auto resultPath=fixture.archive().filePath(latest+"/result.json");
    const auto child=read(resultPath);
    ON04_CHECK(raw->isReadOnly()&&json(raw->toPlainText().toUtf8())==json(child));
    ON04_CHECK(!parent->isVisible()&&counts->text().contains("待核对")&&
               !field<QPushButton>(window,"on05TableFirst")->isVisible());
    write(evidence.path("child-with-changed-parent.json"),raw->toPlainText().toUtf8());
    evidence.capture(window,"changed-parent-original");
    // Even a whitespace-only change invalidates the original digest. Never
    // keep the previously opened JSON on screen once the recheck fails.
    write(resultPath,child+" ");
    ON04_CHECK(QTest::qWaitFor([&]{
        return isExposed(raw)&&raw->toPlainText().isEmpty()&&raw->placeholderText().contains("未采集")&&
               label->text().contains("未核验")&&!parent->isVisible()&&selection->currentData()==latest;
    },7000));
    evidence.event("child-also-changed",{{"id",latest},{"changed",sha(read(resultPath))},{"reason",label->text()}});
    evidence.capture(window,"both-changed");
    write(resultPath,child);
    ON04_CHECK(QTest::qWaitFor([&]{
        return !raw->toPlainText().isEmpty()&&label->text().contains("未核验")&&!parent->isVisible();
    },7000));
    ON04_CHECK(json(raw->toPlainText().toUtf8())==json(child));
    click(disclosure);
    evidence.event("parent-changed",{{"reason",label->text()},{"original",sha(prior)},{"changed",sha(read(path))},
        {"child",latest},{"parent",original},{"child-original",sha(child)},{"counts",counts->text()}});
    write(path,prior);
    ON04_CHECK(QTest::qWaitFor([&]{return selection->currentData()==latest&&counts->text().contains("SMOKE_PASS")&&
        isExposed(parent)&&parent->isEnabled()&&parent->toolTip()==original;},7000));
    evidence.capture(window,"restored-parent");
    evidence.event("parent-restored",{{"restored",sha(read(path))},{"child",latest},{"parent",original}});
}

TableReceipt fileReceipt(const QString& root,const QString& sample,const QString& parent={},const J& relation=nullptr) {
    const auto ir=read(sample+"/project.json"),table=read(sample+"/inputs.json");
    const auto result=read(sample+"/result.json");
    const auto exit=json(read(sample+"/receipt.json"))["exit_code"].toInt();
    TableRecording archive(root,ir.toStdString(),table,parent);
    for(const auto* name:{"simulation.log","simulation.log.provenance.json","quick.vcd","golden-light.sv"})
        ON04_CHECK(QFile::copy(sample+"/"+name,archive.evidencePath()+"/"+name));
    return archive.finish(result,exit,relation);
}

void checkRelations(const QTemporaryDir& temp,Evidence& evidence) {
    // This separate store contains only copies of real runs from this
    // test. It measures receipt validation, never simulation success.
    const auto root=temp.filePath("relations"),other=temp.filePath("other");
    ON04_CHECK(QDir().mkpath(root)&&QDir().mkpath(other));
    const auto failed=fileReceipt(root,evidence.path("parent"));
    const auto foreign=fileReceipt(other,evidence.path("parent"));
    const auto passed=fileReceipt(root,evidence.path("warm"));
    ON04_CHECK(failed.verified()&&failed.status=="FAIL"&&foreign.verified()&&passed.verified()&&passed.status=="SMOKE_PASS");
    const auto relation=[&](const QString& sample){
        return J::parse(read(evidence.path(sample+"/receipt.json")).toStdString()).at("retest");
    };
    const auto exact=relation("replay"),fixed=relation("warm");
    const auto second=fileReceipt(root,evidence.path("replay"),failed.id,exact);
    const auto third=fileReceipt(root,evidence.path("warm"),second.id,fixed);
    TableInputs inputs;
    ON04_CHECK(second.verified()&&second.parentId==failed.id&&third.verified()&&third.parentId==second.id);
    ON04_CHECK(inspectTableReceipt(root,third.id,inputs).parentId==second.id&&inputs.retestDepth==2);
    const auto legacy=fileReceipt(root,evidence.path("warm"),failed.id);
    ON04_CHECK(legacy.verified()&&legacy.parentId.isEmpty()&&!legacy.summary.contains("父失败"));
    evidence.event("archive-only",{{"depth",inputs.retestDepth},{"legacy",legacy.verified()},{"legacy-link",legacy.parentId}});
    const auto reject=[&](const QString& name,const QString& parent,const J& desc,const QString& data="warm"){
        const auto child=fileReceipt(root,evidence.path(data),parent,desc);
        evidence.event("relation-rejected",{{"case",name},{"parent",parent},{"id",child.id},{"reason",child.problem}});
        ON04_CHECK(!child.verified()&&child.parentId.isEmpty()&&child.status.isEmpty()&&child.checked==-1&&
                   child.problem.contains("未核验"));
    };
    reject("different-project",foreign.id,fixed);
    reject("not-failed",passed.id,fixed);
    reject("changed-exact",failed.id,exact);
    reject("same-run",failed.id,exact,"parent");
    auto wrong=fixed;
    wrong["changes"][0]["to"]=std::string(64,'0');
    reject("wrong-difference",failed.id,wrong);
    wrong=fixed;wrong["base_ir_sha256"]=std::string(64,'0');
    reject("wrong-base",failed.id,wrong);
}
} // namespace
