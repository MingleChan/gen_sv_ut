#include "on04_f2_ui_driver.hpp"
#include "on04_result_checks.hpp"

#undef ON04_CHECK
#define ON04_CHECK(expression) \
    do { if (!(expression)) qFatal("ON04 table tool error line %d: %s", __LINE__, #expression); } while (false)

namespace {
using namespace on04_f2;

const QString golden = "1\t1\t2\t3\n1\t4095\t1\t4095\n1\t-4096\t-1\t-4096\n1\t-3\t2\t-1";

// Every probe, compilation and simulation is executed by the provided
// tool. The test owns the wrappers, so removal cannot touch system tools.
void tracedTool(const QString& path, const QString& executable, const QByteArray& name, const QByteArray& variable) {
    const auto actual = QFileInfo(executable).canonicalFilePath();
    ON04_CHECK(!actual.isEmpty() && QFileInfo(actual).isExecutable());
    ON04_CHECK(qputenv(variable, QFile::encodeName(actual)));
    write(path, "#!/bin/sh\n"
          "printf '%s %s\\n' '" + name + "' \"$*\" >> \"$ON04_TABLE_ERROR_CALLS\"\n"
          "exec \"$" + variable + "\" \"$@\"\n");
    ON04_CHECK(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
}

void isolatePath(const QString& toolDir) {
    QStringList isolated{toolDir};
    const auto paths = qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
    for (const auto& entry : paths)
        if (!QFileInfo(entry + "/iverilog").isExecutable() && !QFileInfo(entry + "/vvp").isExecutable())
            isolated.append(entry);
    ON04_CHECK(qputenv("PATH", QFile::encodeName(isolated.join(QDir::listSeparator()))));
    ON04_CHECK(!QFileInfo::exists(QCoreApplication::applicationDirPath() + "/iverilog"));
    ON04_CHECK(!QFileInfo::exists(QCoreApplication::applicationDirPath() + "/vvp"));
    ON04_CHECK(QStandardPaths::findExecutable("iverilog") == toolDir + "/iverilog");
    ON04_CHECK(QStandardPaths::findExecutable("vvp") == toolDir + "/vvp");
}

struct Receipt {
    QString id;
    QByteArray raw;
    QJsonObject result;
    QMap<QString, QByteArray> files;
};

Receipt captureRun(QDialog& dialog, const Fixture& fixture, Evidence& evidence, bool missing) {
    const auto name = missing ? QString("missing") : QString("success");
    const auto previous = fixture.records();
    auto* process = dialog.findChild<QProcess*>(QString{}, Qt::FindDirectChildrenOnly);
    auto* run = field<QPushButton>(dialog, "tableRun");
    ON04_CHECK(process && process->state() == QProcess::NotRunning && run->isEnabled());
    QObject observation;
    Receipt receipt;
    int started = 0;
    QObject::connect(process, &QProcess::started, &observation, [&] { ++started; });
    QObject::connect(process, &QProcess::readyReadStandardOutput, &observation, [&] {
        receipt.raw = process->peek(process->bytesAvailable());
    });
    click(run);
    ON04_CHECK(QTest::qWaitFor([&] {
        return started > 0 && process->state() == QProcess::NotRunning;
    }, 45000));
    const auto editorStatus = visibleLabel(dialog, "tableStatus");
    write(evidence.path(name + "-child.stdout.json"), receipt.raw);
    evidence.capture(dialog, name + "-table");
    evidence.event("actual-table-invocation", {{"stage", name}, {"starts", started}, {"exit", process->exitCode()},
                   {"table-status", editorStatus}, {"stdout-sha256", sha(receipt.raw)}});
    ON04_CHECK(started == 1 && process->exitStatus() == QProcess::NormalExit && process->exitCode() == int(missing));
    const QStringList command = process->arguments();
    ON04_CHECK(command.first() == "backend" && command.at(1) == "quick" &&
               command.at(2) == fixture.root && command.contains("--table"));
    receipt.result = json(receipt.raw);
    const auto judgment = receipt.result["judgment"].toObject();
    const auto audit = receipt.result["audit"].toObject();
    const auto tool = receipt.result["backend"].toObject();
    ON04_CHECK(receipt.result["schema"] == "svut.backend.quick.v1" && receipt.result["profile"] == "table");
    ON04_CHECK(tool["name"] == "icarus" && judgment["formal_pass"] == false && judgment["smoke_pass"] == !missing);
    ON04_CHECK(judgment["audit"] == audit["verdict"]);
    if (missing) {
        ON04_CHECK(editorStatus.contains("工具未就绪") && editorStatus.contains("尚未启动 DUT") &&
                   !editorStatus.contains("冒烟通过") && !run->isEnabled());
        ON04_CHECK(isExposed(field<QWidget>(dialog, "tableCheckToolsPane")));
        ON04_CHECK(judgment["execution"] == "NOT_STARTED" && judgment["audit"] == "UNVERIFIED" &&
                   judgment["qualification"] == "UNSUPPORTED" && judgment["status"] == "UNCHECKED");
        ON04_CHECK(receipt.result["actual_level"].isNull() && tool["verified_executable"] == false);
        ON04_CHECK(receipt.result["error"].toString().contains("iverilog") && receipt.result["log"] == "");
        ON04_CHECK(audit["fields"].toArray().isEmpty() && audit["obligations"].toArray().isEmpty() &&
                   audit["first_issue"].isNull() && !receipt.result.contains("exported_evidence") &&
                   !receipt.result.contains("run_exit_code"));
    } else {
        ON04_CHECK(editorStatus.contains("表格冒烟通过") && editorStatus.contains("应检 4，已检 4"));
        ON04_CHECK(judgment["execution"] == "SUCCESS" && judgment["audit"] == "COMPLETE" &&
                   judgment["qualification"] == "LIMITED" && judgment["status"] == "SMOKE_PASS");
        ON04_CHECK(receipt.result["actual_level"] == "L1" && tool["verified_executable"] == true);
        const auto checked = audit["obligations"].toArray();
        ON04_CHECK(checked.size() == 1);
        const auto result = checked.first().toObject();
        ON04_CHECK(result["field"] == "result" && result["required"] == 4 && result["checked"] == 4 &&
                   result["missed"] == 0 && result["unknown"] == 0 && result["diff"] == 0);
        ON04_CHECK(receipt.result["log"].toString().contains("FIELD=result REQUIRED=4 CHECKED=4 MISSED=0 UNKNOWN=0 DIFF=0"));
    }

    auto added = fixture.records();
    for (const auto& id : previous)
        added.removeAll(id);
    ON04_CHECK(added.size() == 1 && fixture.records().size() == previous.size() + 1);
    receipt.id = added.first();
    const QDir origin(fixture.archive().filePath(receipt.id));
    for (const auto& item : origin.entryList(QDir::Files | QDir::NoSymLinks)) {
        const auto bytes = read(origin.filePath(item));
        receipt.files.insert(item, bytes);
        write(evidence.path(name + "/" + item), bytes);
    }
    ON04_CHECK(receipt.files["result.json"] == receipt.raw && receipt.files["inputs.json"] == read(fixture.table));
    const auto manifest = json(receipt.files["receipt.json"]);
    ON04_CHECK(manifest["schema"] == "svut.studio.table.v1" && manifest["exit_code"] == int(missing) &&
               manifest["result_sha256"] == sha(receipt.raw) && manifest["table_sha256"] == sha(read(fixture.table)) &&
               receipt.id.endsWith("-" + sha(receipt.files["receipt.json"])));
    if (missing) {
        for (const auto* item : {"simulation.log", "simulation.log.provenance.json", "golden-light.sv", "quick.vcd"})
            ON04_CHECK(!receipt.files.contains(item));
    } else {
        const auto files = receipt.result["exported_evidence"].toObject();
        for (auto item = files.constBegin(); item != files.constEnd(); ++item)
            ON04_CHECK(receipt.files.contains(item.key()) && sha(receipt.files[item.key()]) == item.value().toString());
        ON04_CHECK(receipt.files["simulation.log"] == receipt.result["log"].toString().toUtf8());
        ON04_CHECK(receipt.files["quick.vcd"].contains("$enddefinitions"));
    }
    return receipt;
}

void checkUnchanged(const Fixture& fixture, const Receipt& receipt) {
    const QDir origin(fixture.archive().filePath(receipt.id));
    for (auto file = receipt.files.cbegin(); file != receipt.files.cend(); ++file)
        ON04_CHECK(read(origin.filePath(file.key())) == file.value());
}

void checkSelection(Window& receiver, const Receipt& record, bool missing,
                    Evidence& evidence, const QString& name) {
    const auto original = on04::Json::parse(record.raw.toStdString());
    const auto matches = QTest::qWaitFor([&] {
        return on04::summary(receiver, original.at("judgment"), original.at("audit"), record.id);
    }, 8500);
    on04::report(receiver);
    ON04_CHECK(matches);
    QJsonObject labels;
    for (const auto* label : {"on04ResultIdentity", "on04ResultExecution", "on04ResultAudit",
                              "on04ResultQualification", "on04ResultCounts", "on04ResultApplicability",
                              "on04ResultUnverified", "on04ResultNext",
                              "trustSource", "trustBackend", "trustExecution", "trustAudit",
                              "trustQualification", "trustApplicability"})
        labels[label] = visibleLabel(receiver, label);
    const auto count = labels["on04ResultCounts"].toString();
    ON04_CHECK(labels["trustSource"].toString().contains("历史"));
    if (missing) {
        ON04_CHECK(count.startsWith("UNCHECKED") && !count.contains("PASS") && !count.contains("通过") &&
                   count.contains("应检 未知") && count.contains("已检 未知") && count.contains("漏检 未知"));
        ON04_CHECK(labels["trustBackend"].toString().contains("未启动") &&
                   labels["on04ResultUnverified"].toString().contains("result"));
    } else {
        ON04_CHECK(count.startsWith("SMOKE_PASS") && count.contains("应检 4") &&
                   count.contains("已检 4") && count.contains("漏检 0"));
        for (const auto* label : {"on04ResultApplicability", "trustApplicability"})
            ON04_CHECK(labels[label].toString().contains("后端工具已变化或缺失"));
    }
    evidence.event("selected-summary", {{"stage", name}, {"id", record.id}, {"labels", labels}});
    evidence.capture(receiver, name + "-summary");
    auto* more = field<QToolButton>(receiver, "on04ResultDetails");
    auto* originalJson = field<QPlainTextEdit>(receiver, "on04ResultOriginalJson");
    ON04_CHECK(!originalJson->isVisible());
    click(more);
    ON04_CHECK(QTest::qWaitFor([&] { return isExposed(originalJson); }, 3500) && originalJson->isReadOnly());
    const auto displayed = originalJson->toPlainText().toUtf8();
    ON04_CHECK(json(displayed) == record.result);
    write(evidence.path(name + "-gui-original.json"), displayed);
    evidence.capture(receiver, name + "-details");
    click(more);
    ON04_CHECK(!originalJson->isVisible());
}
} // namespace

int main(int argc, char** argv) {
    QTemporaryDir temp;
    ON04_CHECK(temp.isValid() && argc == 5);
    initialize(temp);
    QApplication app(argc, argv);
    app.setApplicationName("svut-studio");
    const auto args = app.arguments();
    ON04_CHECK(QFileInfo(args[1]).isExecutable() && QFileInfo(args[1]).canonicalFilePath() ==
               QFileInfo(QCoreApplication::applicationDirPath() + "/svut").canonicalFilePath());
    Evidence evidence(qEnvironmentVariable("SVUT_ON04_TABLE_ERROR_EVIDENCE",
                                           QDir::current().filePath("on04-table-error-evidence")));
    const auto toolDir = temp.filePath("isolated-tools");
    const auto compiler = toolDir + "/iverilog";
    const auto runtime = toolDir + "/vvp";
    const auto calls = temp.filePath("calls.log");
    ON04_CHECK(qputenv("ON04_TABLE_ERROR_CALLS", QFile::encodeName(calls)));
    tracedTool(compiler, args[2], "iverilog", "ON04_TABLE_ERROR_COMPILER");
    tracedTool(runtime, args[3], "vvp", "ON04_TABLE_ERROR_RUNTIME");
    isolatePath(toolDir);

    Fixture fixture(temp.filePath("F2 tool removal"), args[4], false);
    Window window;
    importProject(window, fixture, evidence, "F2");
    nav(window, Cases);
    click(field<QPushButton>(window, "tableCheckOpen"));
    QPointer<QDialog> dialog = field<QDialog>(window, "tableCheckDialog");
    ON04_CHECK(QTest::qWaitForWindowExposed(dialog));
    auto* grid = field<QTableWidget>(*dialog, "tableVectors");
    clickCell(grid, 1, column(grid, "in_valid"));
    QApplication::clipboard()->setText(golden);
    QTest::keyClick(grid, Qt::Key_V, Qt::ControlModifier);
    ON04_CHECK(grid->item(2, column(grid, "result"))->text() == "4095" &&
               grid->item(3, column(grid, "result"))->text() == "-4096");
    auto* preview = field<QPushButton>(*dialog, "tablePreview");
    click(preview);
    click(field<QPushButton>(*dialog, "tableSave"));
    ON04_CHECK(read(fixture.table).contains("0x1fff") && fixture.records().isEmpty());
    const auto successful = captureRun(*dialog, fixture, evidence, false);
    const auto firstTools = read(calls);
    ON04_CHECK(firstTools.count("iverilog -V") == 1 && firstTools.count("vvp -V") == 1 &&
               firstTools.count("iverilog -g2012") == 1 && firstTools.count("vvp quick.vvp") == 1);
    const auto used = successful.result["backend"].toObject();
    ON04_CHECK(used["compiler"].toObject()["path"] == compiler && used["compiler"].toObject()["sha256"] == sha(read(compiler)) &&
               used["compiler"].toObject()["version"] == "12.0");
    ON04_CHECK(used["runtime"].toObject()["path"] == runtime && used["runtime"].toObject()["sha256"] == sha(read(runtime)) &&
               used["runtime"].toObject()["version"] == "12.0");

    click(preview);
    ON04_CHECK(visibleLabel(*dialog, "tableStatus").contains("预览就绪") &&
               field<QPushButton>(*dialog, "tableRun")->isEnabled() && read(calls) == firstTools);
    evidence.capture(*dialog, "second-preview-before-tool-removal");
    ON04_CHECK(QFile::rename(compiler, compiler + ".removed") && QStandardPaths::findExecutable("iverilog").isEmpty() &&
               QStandardPaths::findExecutable("vvp") == runtime);
    evidence.event("remove-compiler-after-table-preview", {{"compiler-still-available", false}, {"runtime-still-available", true}});
    const auto missing = captureRun(*dialog, fixture, evidence, true);
    ON04_CHECK(read(calls) == firstTools && successful.id != missing.id);
    ON04_CHECK(successful.files["inputs.json"] == missing.files["inputs.json"] &&
               successful.files["project.json"] == missing.files["project.json"]);
    write(evidence.path("physical-tool-calls.log"), firstTools);
    evidence.event("no-physical-launch-for-missing-tool", {{"new-tool-invocations", 0}, {"saved-records", fixture.records().size()}});
    QTest::keyClick(dialog, Qt::Key_Escape);
    ON04_CHECK(QTest::qWaitFor([&] { return dialog.isNull(); }, 3500));
    window.hide();

    Window receiver;
    f2_gui::openSaved(receiver, fixture.root, {1510, 950});
    nav(receiver, History);
    auto* choices = field<QComboBox>(receiver, "on04ResultSelection");
    ON04_CHECK(QTest::qWaitFor([&] {
        return isExposed(choices) && choices->count() == 2 && choices->currentData() == missing.id;
    }, 8500));
    ON04_CHECK(choices->itemData(0) == missing.id && choices->itemData(1) == successful.id);
    checkSelection(receiver, missing, true, evidence, "latest-not-started");
    selectRecord(choices, successful.id);
    checkSelection(receiver, successful, false, evidence, "original-success");
    selectRecord(choices, missing.id);
    ON04_CHECK(QFile::rename(compiler + ".removed", compiler) && QStandardPaths::findExecutable("iverilog") == compiler);
    refresh(receiver);
    ON04_CHECK(choices->currentData() == missing.id);
    checkSelection(receiver, missing, true, evidence, "not-started-after-tool-return");
    ON04_CHECK(fixture.records().size() == 2 && read(calls) == firstTools);
    checkUnchanged(fixture, successful);
    checkUnchanged(fixture, missing);
    evidence.event("finished", {{"records", 2}, {"physical-simulations", 1}, {"original-results-preserved", true}});
}
