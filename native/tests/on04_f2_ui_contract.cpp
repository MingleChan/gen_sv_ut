#include "on04_f2_ui_driver.hpp"

using namespace on04_f2;

namespace {
// The expectations come from the frozen F2 specification, not the simulator.
const QString goldenPaste = "1\t1\t2\t3\n1\t4095\t1\t4095\n1\t-4096\t-1\t-4096\n1\t-3\t2\t-1";
const QStringList goldenFields{"in_valid", "a", "b", "result"};

struct Record {
    QString id;
    QString directory;
    QByteArray stdoutBytes;
    QByteArray table;
    QByteArray log;
    QMap<QString, QByteArray> original;
    bool fault;
    bool partial;

    void unchanged() const {
        for (auto item = original.cbegin(); item != original.cend(); ++item)
            ON04_CHECK(read(QDir(directory).filePath(item.key())) == item.value());
    }
};

void enterTable(QDialog& dialog, bool enterRows, bool partial) {
    auto* grid = field<QTableWidget>(dialog, "tableVectors");
    ON04_CHECK(grid->rowCount() == 5 && grid->columnCount() == 5);
    ON04_CHECK(field<QComboBox>(dialog, "tableInputValid")->currentText() == "in_valid");
    ON04_CHECK(field<QComboBox>(dialog, "tableOutputValid")->currentText() == "out_valid");
    ON04_CHECK(field<QSpinBox>(dialog, "tableDelay")->value() == 2);
    if (enterRows) {
        clickCell(grid, 1, column(grid, "in_valid"));
        QApplication::clipboard()->setText(goldenPaste);
        QTest::keyClick(grid, Qt::Key_V, Qt::ControlModifier);
    }
    const auto rows = goldenPaste.split('\n');
    for (int row = 0; row < rows.size(); ++row) {
        const auto expected = rows.at(row).split('\t');
        for (int fieldIndex = 0; fieldIndex < goldenFields.size(); ++fieldIndex)
            ON04_CHECK(grid->item(row + 1, column(grid, goldenFields.at(fieldIndex)))->text() == expected.at(fieldIndex));
    }
    const auto result = column(grid, "result");
    ON04_CHECK(grid->item(0, result)->text() == "0x1fff");
    if (partial) {
        clickCell(grid, 0, result);
        QTest::keyClick(grid, Qt::Key_F2);
        auto* input = qobject_cast<QLineEdit*>(QApplication::focusWidget());
        ON04_CHECK(input && grid->isAncestorOf(input) && isExposed(input));
        QTest::keyClick(input, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClicks(input, "0x0fff");
        QTest::keyClick(input, Qt::Key_Return);
        ON04_CHECK(QTest::qWaitFor([&] { return grid->item(0, result)->text() == "0x0fff"; }, 1500));
    }
}

void verifyReport(const Record& record, const Fixture& fixture) {
    const auto report = json(record.stdoutBytes);
    const auto judge = report["judgment"].toObject();
    const auto audit = report["audit"].toObject();
    const auto compiler = report["backend"].toObject()["compiler"].toObject();
    const auto runtime = report["backend"].toObject()["runtime"].toObject();
    const auto ir = json(read(fixture.ir));
    const auto project = report["project"].toObject();
    const auto mask = record.partial ? QString("0fff") : QString("1fff");
    ON04_CHECK(report["schema"] == "svut.backend.quick.v1" && report["profile"] == "table");
    ON04_CHECK(report["actual_level"] == "L1" && report["compile_exit_code"] == 0);
    ON04_CHECK(report["backend"].toObject()["verified_executable"] == true);
    ON04_CHECK(compiler["version"] == "12.0" && runtime["version"] == "12.0");
    ON04_CHECK(project["id"] == ir["project_id"] && project["ir_sha256"] == sha(read(fixture.ir)));
    ON04_CHECK(project["parameter_set_id"] == ir["dut"].toObject()["parameter_set_id"]);
    ON04_CHECK(judge["qualification"] == "LIMITED" && judge["formal_pass"] == false);
    ON04_CHECK(judge["smoke_pass"] == !record.fault);
    ON04_CHECK(judge["status"] == (record.fault ? "FAIL" : "SMOKE_PASS"));
    ON04_CHECK(judge["execution"] == (record.fault ? "FAILED" : "SUCCESS"));
    ON04_CHECK(judge["audit"] == (record.fault ? "FAIL" : "COMPLETE") && audit["verdict"] == judge["audit"]);
    const auto table = report["table"].toObject();
    ON04_CHECK(table["sha256"] == sha(record.table) && table["latency"] == 2 && table["rows"] == 4);
    ON04_CHECK(table["required_per_field"] == 4 && table["masks"].toObject()["result"] == mask);
    ON04_CHECK(report["log_sha256"] == sha(record.log) && report["log"].toString().toUtf8() == record.log);
    const auto obligations = audit["obligations"].toArray();
    ON04_CHECK(obligations.size() == 1);
    const auto result = obligations.first().toObject();
    ON04_CHECK(result["field"] == "result" && result["required"] == 4 && result["checked"] == 4);
    ON04_CHECK(result["missed"] == 0 && result["unknown"] == 0 && result["diff"] == (record.fault ? 2 : 0));
    ON04_CHECK(result["mask"] == mask);
    const auto first = audit["first_issue"];
    if (record.fault) {
        const auto issue = first.toObject();
        ON04_CHECK(issue["txn"] == "2" && issue["cycle"] == "3" && issue["kind"] == "DIFF");
        ON04_CHECK(issue["field"] == "result" && issue["expected"] == "0fff" && issue["actual"] == "1000");
        ON04_CHECK(record.log.contains("TXN=2 CYCLE=3 FIELD=result EXP=0fff ACT=1000"));
    } else {
        ON04_CHECK(first.isNull());
    }
    const auto sources = report["compiled_sources"].toArray();
    const auto header = std::find_if(sources.cbegin(), sources.cend(), [&](const QJsonValue& source) {
        const auto file = source.toObject();
        return file["path"].toString() == fixture.include && file["sha256"] == sha(read(fixture.include));
    });
    ON04_CHECK(header != sources.cend());
    const auto exported = report["exported_evidence"].toObject();
    ON04_CHECK(exported.contains("simulation.log") && exported.contains("golden-light.sv") && exported.contains("quick.vcd"));
    for (auto item = exported.constBegin(); item != exported.constEnd(); ++item)
        ON04_CHECK(record.original.contains(item.key()) && sha(record.original.value(item.key())) == item.value().toString());
    ON04_CHECK(record.original.value("quick.vcd").contains("$enddefinitions"));
}

Record runTable(Window& window, const Fixture& fixture, Evidence& evidence,
                const QString& name, bool fault, bool enterRows, bool partial = false) {
    const auto before = fixture.records();
    nav(window, Cases);
    click(field<QPushButton>(window, "tableCheckOpen"));
    QPointer<QDialog> dialog = field<QDialog>(window, "tableCheckDialog");
    ON04_CHECK(QTest::qWaitForWindowExposed(dialog));
    enterTable(*dialog, enterRows, partial);
    auto* run = field<QPushButton>(*dialog, "tableRun");
    auto* status = field<QLabel>(*dialog, "tableStatus");
    ON04_CHECK(!run->isEnabled());
    click(field<QPushButton>(*dialog, "tablePreview"));
    ON04_CHECK(run->isEnabled() && status->text().contains("4 笔有效") && fixture.records() == before);
    if (enterRows || partial)
        click(field<QPushButton>(*dialog, "tableSave"));
    const auto saved = read(fixture.table);
    const auto inputs = json(saved);
    ON04_CHECK(inputs["schema"] == "svut.table.v1" && inputs["latency"] == 2);
    const auto rows = inputs["rows"].toArray();
    ON04_CHECK(rows.size() == 4);
    for (int index = 0; index < rows.size(); ++index) {
        const auto expected = goldenPaste.split('\n').at(index).split('\t');
        for (int fieldIndex = 0; fieldIndex < goldenFields.size(); ++fieldIndex)
            ON04_CHECK(rows.at(index).toObject()[goldenFields.at(fieldIndex)] == expected.at(fieldIndex));
    }
    evidence.capture(*dialog, name + "-table-preview");
    evidence.event("preview-and-save-independent-golden-table", {{"case", name}, {"table-sha256", sha(saved)}, {"mask", inputs["masks"].toObject()["result"]}});
    auto* process = dialog->findChild<QProcess*>(QString{}, Qt::FindDirectChildrenOnly);
    ON04_CHECK(process);
    QByteArray stdoutBytes;
    int starts = 0;
    // Peek the very same Qt child whose finished handler builds the result.
    // A second CLI invocation could hide a mismatched run or artifact.
    QObject::connect(process, &QProcess::readyReadStandardOutput, dialog, [&] {
        stdoutBytes = process->peek(process->bytesAvailable());
    });
    QObject::connect(process, &QProcess::started, dialog, [&] { ++starts; });
    click(run);
    const auto completed = QTest::qWaitFor([&] { return starts > 0 && process->state() == QProcess::NotRunning; }, 65000);
    if (!stdoutBytes.isEmpty())
        write(evidence.path(name + "-child.stdout.json"), stdoutBytes);
    evidence.event("observe-table-child", {{"case", name}, {"completed", completed}, {"child-starts", starts},
                   {"exit", process->exitCode()}, {"raw-receipt-bytes", stdoutBytes.size()},
                   {"gui-status", status->text()}, {"mouse-run-enabled", run->isEnabled()}});
    evidence.capture(*dialog, name + "-table-result");
    ON04_CHECK(completed && starts == 1 && process->exitStatus() == QProcess::NormalExit &&
               process->exitCode() == (fault ? 1 : 0));
    ON04_CHECK(run->isEnabled() && status->text().contains("应检 4，已检 4"));
    if (fault) {
        ON04_CHECK(status->text().contains("事务 2 · 拍 3 · result · DIFF"));
        ON04_CHECK(status->text().contains("期望 4095，实测 -4096"));
    } else {
        ON04_CHECK(status->text().contains("表格冒烟通过"));
    }
    QStringList appended;
    const auto archived = QTest::qWaitFor([&] {
        appended = fixture.records();
        for (const auto& id : before)
            appended.removeAll(id);
        return appended.size() == 1;
    }, 3500);
    evidence.event("observe-table-archive", {{"case", name}, {"previous-records", before.size()},
                   {"new-records", appended.size()}, {"archived", archived}});
    ON04_CHECK(archived);
    ON04_CHECK(fixture.records().size() == before.size() + 1);
    Record record{appended.front(), fixture.archive().filePath(appended.front()), stdoutBytes, saved, {}, {}, fault, partial};
    const QDir disk(record.directory);
    ON04_CHECK(!stdoutBytes.isEmpty() && stdoutBytes == read(disk.filePath("result.json")));
    record.log = read(disk.filePath("simulation.log"));
    ON04_CHECK(saved == read(disk.filePath("inputs.json")));
    const auto metadata = json(read(disk.filePath("receipt.json")));
    ON04_CHECK(metadata["schema"] == "svut.studio.table.v1" && metadata["exit_code"] == process->exitCode());
    ON04_CHECK(metadata["result_sha256"] == sha(stdoutBytes) && metadata["table_sha256"] == sha(saved));
    ON04_CHECK(metadata["ir_sha256"] == sha(read(fixture.ir)));
    for (const auto& filename : disk.entryList(QDir::Files)) {
        const auto bytes = read(disk.filePath(filename));
        record.original.insert(filename, bytes);
        write(evidence.path(name + "/" + filename), bytes);
    }
    verifyReport(record, fixture);
    evidence.event("run-visible-real-icarus", {{"case", name}, {"record", record.id}, {"exit", process->exitCode()},
                   {"same-process-stdout-sha256", sha(stdoutBytes)}, {"raw-log-sha256", sha(record.log)},
                   {"gui-status", status->text()}});
    QTest::keyClick(dialog, Qt::Key_Escape);
    ON04_CHECK(QTest::qWaitFor([&] { return dialog.isNull(); }, 4000));
    return record;
}

QComboBox* history(Window& window) {
    nav(window, History);
    auto* selection = field<QComboBox>(window, "on04ResultSelection");
    ON04_CHECK(QTest::qWaitFor([&] { return isExposed(selection); }, 3000));
    return selection;
}

QString hud(Window& window, const char* fieldName) {
    return visibleLabel(window, fieldName);
}

void checkCounts(const QString& text, bool fault) {
    const auto hasCount = [&](const QString& label, int count) {
        const QRegularExpression pattern(label + "\\s*[:：]?\\s*" + QString::number(count) + "(?![0-9])");
        return pattern.match(text).hasMatch();
    };
    ON04_CHECK(hasCount("应检", 4) && hasCount("已检", 4) && hasCount("漏检", 0));
    ON04_CHECK(hasCount("差异", fault ? 2 : 0) && hasCount("未知", 0));
}

QJsonObject snapshot(Window& window) {
    QJsonObject out;
    for (const auto* name : {"Identity", "Execution", "Audit", "Qualification", "Counts",
                             "Unverified", "Next", "Applicability"}) {
        const auto id = QByteArray("on04Result") + name;
        out[name] = visibleLabel(window, id.constData());
    }
    for (const auto* name : {"trustProject", "trustSource", "trustBackend", "trustExecution",
                             "trustAudit", "trustQualification", "trustApplicability"})
        out[name] = hud(window, name);
    return out;
}

void details(Window& window, const Record& record, Evidence& evidence, const QString& name) {
    auto* disclosure = field<QToolButton>(window, "on04ResultDetails");
    auto* original = field<QPlainTextEdit>(window, "on04ResultOriginalJson");
    if (!original->isVisible())
        click(disclosure);
    ON04_CHECK(QTest::qWaitFor([&] { return isExposed(original); }, 3000) && original->isReadOnly());
    const auto visible = original->toPlainText().toUtf8();
    ON04_CHECK(json(visible) == json(record.stdoutBytes));
    write(evidence.path(name + "-gui-original.json"), visible);
    const auto status = visibleLabel(window, "on04ResultEvidenceStatus");
    evidence.event("open-read-only-original-result", {{"case", name}, {"record", record.id},
                   {"matches-same-process", true}, {"evidence", status}});
    evidence.capture(window, name + "-original-detail");
    click(disclosure);
    ON04_CHECK(QTest::qWaitFor([&] { return !original->isVisible(); }, 3000));
}

void checkSummary(Window& window, const Fixture& fixture, const Record& record,
                  Evidence& evidence, const QString& name) {
    auto* selection = history(window);
    ON04_CHECK(QTest::qWaitFor([&] { return selection->findData(record.id) >= 0; }, 6000));
    if (selection->currentData().toString() != record.id)
        selectRecord(selection, record.id);
    ON04_CHECK(QTest::qWaitFor([&] {
        return field<QLabel>(window, "on04ResultIdentity")->text().contains(record.id) &&
            field<QLabel>(window, "trustQualification")->text().contains("LIMITED");
    }, 6000));
    ON04_CHECK(isExposed(field<QWidget>(window, "on04ResultSummary")));
    const auto labels = snapshot(window);
    const auto projectName = QFileInfo(fixture.root).fileName();
    const auto exec = record.fault ? QString("FAILED") : QString("SUCCESS");
    const auto audit = record.fault ? QString("FAIL") : QString("COMPLETE");
    ON04_CHECK(labels["Identity"].toString().contains(record.id) &&
               labels["Identity"].toString().contains(projectName));
    ON04_CHECK(labels["Execution"].toString().contains(exec) && labels["trustExecution"].toString().contains(exec));
    ON04_CHECK(labels["Audit"].toString().contains(audit) && labels["trustAudit"].toString().contains(audit));
    ON04_CHECK(labels["Qualification"].toString().contains("LIMITED") &&
               labels["Qualification"].toString().contains("正式") &&
               labels["trustQualification"].toString().contains("LIMITED"));
    ON04_CHECK(labels["trustBackend"].toString().contains("Icarus", Qt::CaseInsensitive));
    ON04_CHECK(labels["trustProject"].toString().contains(projectName));
    checkCounts(labels["Counts"].toString(), record.fault);
    ON04_CHECK(labels["Unverified"].toString().contains("覆盖") || labels["Unverified"].toString().contains("coverage"));
    if (record.partial) {
        const auto unverified = labels["Unverified"].toString();
        ON04_CHECK(unverified.contains("result") && unverified.contains("12"));
    }
    evidence.event("summary-and-hud-match-original", {{"case", name}, {"record", record.id}, {"labels", labels}});
    evidence.capture(window, name + "-summary");
    details(window, record, evidence, name);
}

void expectReason(Window& window, const QString& reason) {
    if (!QTest::qWaitFor([&] {
        return field<QLabel>(window, "on04ResultApplicability")->text().contains(reason) &&
            field<QLabel>(window, "trustApplicability")->text().contains(reason);
    }, 8500)) {
        qWarning().noquote() << "Summary applicability:" << field<QLabel>(window, "on04ResultApplicability")->text()
                             << "HUD applicability:" << field<QLabel>(window, "trustApplicability")->text();
        qFatal("Expected reason in both visible areas: %s", qPrintable(reason));
    }
}

void externalDrift(Window& window, const Fixture& fixture, const Record& record, Evidence& evidence,
                   const QString& name, const QString& path, const QByteArray& changed, const QString& reason) {
    const auto baseline = read(path);
    const auto recordIds = fixture.records();
    ON04_CHECK(baseline != changed);
    nav(window, Overview);
    write(path, changed);
    evidence.event("change-test-owned-input", {{"case", name}, {"file", QFileInfo(path).fileName()},
                   {"old-sha256", sha(baseline)}, {"changed-sha256", sha(changed)}});
    write(evidence.path(name + "-before.input"), baseline);
    write(evidence.path(name + "-changed.input"), changed);
    auto* selection = history(window);
    refresh(window);
    selectRecord(selection, record.id);
    expectReason(window, reason);
    const auto labels = snapshot(window);
    for (const auto* label : {"Applicability", "trustApplicability"})
        ON04_CHECK(labels[label].toString().contains("过期"));
    ON04_CHECK(labels["Execution"].toString().contains("SUCCESS") &&
               labels["Audit"].toString().contains("COMPLETE") &&
               labels["Qualification"].toString().contains("LIMITED"));
    checkCounts(labels["Counts"].toString(), false);
    evidence.event("stale-original-preserved", {{"case", name}, {"record", record.id}, {"labels", labels}});
    evidence.capture(window, name + "-stale");
    details(window, record, evidence, name);
    nav(window, Overview);
    ON04_CHECK(hud(window, "trustProject").contains(QFileInfo(fixture.root).fileName()) &&
               !hud(window, "trustSource").contains("历史"));
    evidence.capture(window, name + "-back-to-current-project");
    ON04_CHECK(fixture.records() == recordIds);
    record.unchanged();
    write(path, baseline);
    history(window);
    refresh(window);
    ON04_CHECK(QTest::qWaitFor([&] {
        return field<QLabel>(window, "on04ResultApplicability")->text().contains("未发现变化") &&
               field<QLabel>(window, "trustApplicability")->text().contains("未发现变化") &&
               field<QLabel>(window, "on04ResultIdentity")->text().contains(record.id);
    }, 8500));
    // A pending recheck is not proof that restoring the original worked.
    checkCounts(visibleLabel(window, "on04ResultCounts"), false);
    evidence.event("restored-input-verified", {{"case", name}, {"record", record.id},
                   {"labels", snapshot(window)}});
    ON04_CHECK(fixture.records() == recordIds && read(path) == baseline);
}

void badEvidence(Window& window, const Fixture& fixture, const Record& record, Evidence& evidence) {
    const auto recordIds = fixture.records();
    const auto log = QDir(record.directory).filePath("simulation.log");
    auto damaged = record.log;
    ON04_CHECK(damaged.count("CHECKED=4") == 1);
    damaged.replace("CHECKED=4", "CHECKED=0");
    write(log, damaged);
    write(evidence.path("damaged-simulation.log"), damaged);
    refresh(window);
    auto* selection = field<QComboBox>(window, "on04ResultSelection");
    selectRecord(selection, record.id);
    ON04_CHECK(QTest::qWaitFor([&] {
        const auto summary = field<QLabel>(window, "on04ResultApplicability")->text();
        const auto top = field<QLabel>(window, "trustApplicability")->text();
        return (summary.contains("证据") || summary.contains("核验")) &&
               (top.contains("证据") || top.contains("核验")) &&
               (summary.contains("损坏") || summary.contains("不一致") || summary.contains("未核验"));
    }, 8500));
    const auto labels = snapshot(window);
    ON04_CHECK(labels["Identity"].toString().contains(record.id));
    ON04_CHECK(!labels["Qualification"].toString().contains("FULL") &&
               !labels["trustQualification"].toString().contains("FULL"));
    ON04_CHECK(labels["Counts"].toString().contains("未知") || labels["Counts"].toString().contains("未采集"));
    auto* disclosure = field<QToolButton>(window, "on04ResultDetails");
    if (!field<QLabel>(window, "on04ResultEvidenceStatus")->isVisible())
        click(disclosure);
    auto* proof = field<QLabel>(window, "on04ResultEvidenceStatus");
    ON04_CHECK(QTest::qWaitFor([&] {
        return isExposed(proof) && (proof->text().contains("simulation.log") || proof->text().contains("日志")) &&
               field<QLabel>(window, "on04ResultApplicability")->text().contains("未核验") &&
               field<QLabel>(window, "trustApplicability")->text().contains("未核验");
    }, 8500));
    const auto status = visibleLabel(window, "on04ResultEvidenceStatus");
    ON04_CHECK(status.contains("simulation.log") || status.contains("日志"));
    evidence.event("damaged-log-cannot-be-promoted", {{"record", record.id}, {"evidence", status},
                   {"original-log-sha256", sha(record.log)}, {"damaged-log-sha256", sha(damaged)}, {"labels", labels}});
    evidence.capture(window, "damaged-evidence");
    click(disclosure);
    ON04_CHECK(fixture.records() == recordIds && read(log) == damaged);
    ON04_CHECK(read(QDir(record.directory).filePath("result.json")) == record.stdoutBytes);
    write(log, record.log);
    refresh(window);
    record.unchanged();
}
} // namespace

int main(int argc, char** argv) {
    QTemporaryDir temp;
    ON04_CHECK(temp.isValid() && argc == 5);
    initialize(temp);
    QApplication app(argc, argv);
    app.setApplicationName("svut-studio");
    const auto args = app.arguments();
    const auto path = QFileInfo(args[2]).absolutePath() + QDir::listSeparator() +
        QFileInfo(args[3]).absolutePath() + QDir::listSeparator() + qEnvironmentVariable("PATH");
    ON04_CHECK(QFileInfo(args[1]).canonicalFilePath() ==
               QFileInfo(QCoreApplication::applicationDirPath() + "/svut").canonicalFilePath());
    ON04_CHECK(qputenv("PATH", QFile::encodeName(path)));
    Evidence evidence(qEnvironmentVariable("SVUT_ON04_F2_EVIDENCE", QDir::current().filePath("on04-f2-evidence")));
    Fixture good(temp.filePath("normal"), args[4], false);
    Fixture wrap(temp.filePath("wrap"), args[4], true);

    Window window;
    importProject(window, good, evidence, "normal");
    const auto clean = runTable(window, good, evidence, "normal", false, true);
    checkSummary(window, good, clean, evidence, "normal");

    externalDrift(window, good, clean, evidence, "header", good.include, header(true), "头文件");
    auto model = read(good.model);
    const QByteArray modelRegion = "// USER_CODE_BEGIN: rm0";
    ON04_CHECK(model.count(modelRegion) == 1);
    model.replace(modelRegion, modelRegion +
        "\n        exp_txn.result = 13'sd1;\n        exp_txn.check_result = 1'b1;");
    externalDrift(window, good, clean, evidence, "model", good.model, model, "模型");
    auto alternate = json(read(good.table));
    auto rows = alternate["rows"].toArray();
    auto first = rows.first().toObject();
    first["a"] = "2";
    first["result"] = "4";
    rows.replace(0, first);
    alternate["rows"] = rows;
    externalDrift(window, good, clean, evidence, "scenario", good.table, jsonBytes(alternate), "场景");
    auto ir = json(read(good.ir));
    auto sets = ir["parameter_sets"].toArray();
    ON04_CHECK(sets.size() == 1);
    auto set = sets.first().toObject();
    auto values = set["values"].toObject();
    values["REVIEW_TAG"] = "1";
    set["values"] = values;
    sets.replace(0, set);
    ir["parameter_sets"] = sets;
    externalDrift(window, good, clean, evidence, "parameter", good.ir, jsonBytes(ir), "参数");
    badEvidence(window, good, clean, evidence);

    {
        Window fresh;
        importProject(fresh, wrap, evidence, "wraparound");
    }
    switchProject(window, wrap, evidence, "wraparound");
    auto* selection = history(window);
    refresh(window);
    ON04_CHECK(selection->findData(clean.id) < 0 && wrap.records().isEmpty());
    ON04_CHECK(hud(window, "trustProject").contains("wraparound project") &&
               !hud(window, "trustQualification").contains("LIMITED"));
    evidence.capture(window, "switched-project-no-prior-result");
    const auto fault = runTable(window, wrap, evidence, "wraparound", true, true);
    checkSummary(window, wrap, fault, evidence, "wraparound");
    ON04_CHECK(clean.table == fault.table && good.records().size() == 1 && wrap.records().size() == 1);

    switchProject(window, good, evidence, "normal");
    selection = history(window);
    refresh(window);
    ON04_CHECK(selection->findData(clean.id) >= 0 && selection->findData(fault.id) < 0);
    const auto newRecord = runTable(window, good, evidence, "restored", false, false);
    ON04_CHECK(newRecord.id != clean.id && newRecord.table == clean.table && good.records().size() == 2);
    checkSummary(window, good, newRecord, evidence, "restored");
    const auto partial = runTable(window, good, evidence, "partial-mask", false, false, true);
    checkSummary(window, good, partial, evidence, "partial-mask");
    ON04_CHECK(good.records().size() == 3);
    auto* finalSelection = history(window);
    ON04_CHECK(finalSelection->itemData(0).toString() == partial.id);
    selectRecord(finalSelection, clean.id);
    expectReason(window, "场景");
    evidence.capture(window, "reopen-original-after-new-records");
    clean.unchanged();
    newRecord.unchanged();
    fault.unchanged();
    partial.unchanged();
    evidence.event("finished", {{"real-icarus-runs", 4}, {"normal-project-records", good.records().size()},
                   {"fault-project-records", wrap.records().size()}, {"original-records-preserved", true}});
}
