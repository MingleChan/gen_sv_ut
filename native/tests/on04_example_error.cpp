#include "on04_f2_ui_driver.hpp"
#include "on04_result_checks.hpp"

#undef ON04_CHECK
#define ON04_CHECK(expression) \
    do { if (!(expression)) qFatal("ON04 example line %d: %s", __LINE__, #expression); } while (false)

namespace {
using namespace on04_f2;

// The wrappers record invocations and then execute the supplied real tools.
// Nothing in the wrappers manufactures a version string, report or DUT result.
class LocalTools {
public:
    LocalTools(const QString& directory, const QString& compiler, const QString& runtime)
        : compilerPath(directory + "/iverilog"), runtimePath(directory + "/vvp"), tracePath(directory + "/trace.log") {
        const auto realCompiler = QFileInfo(compiler).canonicalFilePath();
        const auto realRuntime = QFileInfo(runtime).canonicalFilePath();
        ON04_CHECK(!realCompiler.isEmpty() && QFileInfo(realCompiler).isExecutable());
        ON04_CHECK(!realRuntime.isEmpty() && QFileInfo(realRuntime).isExecutable());
        ON04_CHECK(qputenv("ON04_EXAMPLE_REAL_COMPILER", QFile::encodeName(realCompiler)));
        ON04_CHECK(qputenv("ON04_EXAMPLE_REAL_RUNTIME", QFile::encodeName(realRuntime)));
        ON04_CHECK(qputenv("ON04_EXAMPLE_TRACE", QFile::encodeName(tracePath)));
        create(compilerPath, "iverilog", "ON04_EXAMPLE_REAL_COMPILER");
        create(runtimePath, "vvp", "ON04_EXAMPLE_REAL_RUNTIME");
        auto paths = qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
        QStringList isolated{directory};
        // Keep other useful programs. A second Icarus installation must not
        // silently replace the tool removed by this test.
        for (const auto& path : std::as_const(paths))
            if (!QFileInfo(path + "/iverilog").isExecutable() && !QFileInfo(path + "/vvp").isExecutable())
                isolated.append(path);
        ON04_CHECK(qputenv("PATH", QFile::encodeName(isolated.join(QDir::listSeparator()))));
        ON04_CHECK(QStandardPaths::findExecutable("iverilog") == compilerPath &&
                   QStandardPaths::findExecutable("vvp") == runtimePath);
        ON04_CHECK(!QFileInfo(QCoreApplication::applicationDirPath() + "/iverilog").exists());
    }

    QByteArray observedCalls() const { return read(tracePath); }
    QString compilerDigest() const { return sha(read(compilerPath)); }
    QString runtimeDigest() const { return sha(read(runtimePath)); }

    void removeCompiler() const {
        ON04_CHECK(QFile::rename(compilerPath, movedCompiler()));
        ON04_CHECK(!QFileInfo::exists(compilerPath) && QStandardPaths::findExecutable("iverilog").isEmpty());
        ON04_CHECK(QStandardPaths::findExecutable("vvp") == runtimePath);
    }

    void restoreCompiler() const {
        ON04_CHECK(QFile::rename(movedCompiler(), compilerPath) &&
                   QStandardPaths::findExecutable("iverilog") == compilerPath);
    }

    const QString compilerPath;
    const QString runtimePath;

private:
    const QString tracePath;

    QString movedCompiler() const { return compilerPath + ".unavailable"; }

    static void create(const QString& path, const QByteArray& name, const QByteArray& variable) {
        const auto script = "#!/bin/sh\n"
            "printf '%s %s\\n' '" + name + "' \"$*\" >> \"$ON04_EXAMPLE_TRACE\"\n"
            "exec \"$" + variable + "\" \"$@\"\n";
        write(path, script);
        ON04_CHECK(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        ON04_CHECK(!QFileInfo(path).isSymLink());
    }
};

void select(QComboBox* combo, const QString& value) {
    const auto index = combo->findData(value);
    ON04_CHECK(index >= 0 && !QApplication::activePopupWidget());
    click(combo);
    auto* view = combo->view();
    ON04_CHECK(QTest::qWaitFor([&] { return isExposed(view->viewport()); }, 2500));
    const auto item = combo->model()->index(index, combo->modelColumn(), combo->rootModelIndex());
    ON04_CHECK(item.isValid());
    view->scrollTo(item, QAbstractItemView::EnsureVisible);
    QTest::qWait(QApplication::doubleClickInterval() + 50);
    auto* viewport = view->viewport();
    const auto cell = view->visualRect(item).intersected(viewport->rect());
    ON04_CHECK(cell.isValid() && view->indexAt(cell.center()) == item && ux02_routes::hit(viewport, cell.center()));
    QTest::mouseMove(viewport, cell.center());
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, cell.center());
    ON04_CHECK(QTest::qWaitFor([&] {
        return !view->isVisible() && !QApplication::activePopupWidget() && combo->currentData().toString() == value;
    }, 3000));
}

void waitState(QWidget& panel, const QString& wanted) {
    if (!QTest::qWaitFor([&] { return panel.property("blueprintState").toString() == wanted; }, 30000)) {
        qFatal("Blueprint state %s, wanted %s. Visible status: %s",
               qPrintable(panel.property("blueprintState").toString()), qPrintable(wanted),
               qPrintable(field<QLabel>(panel, "blueprintStatus")->text()));
    }
}

struct Attempt {
    QByteArray stdoutBytes;
    QJsonObject result;
    int exitCode = -1;
};

Attempt run(QWidget& panel, Window& window, Evidence& evidence, const QString& name, const QString& finalState) {
    auto* process = panel.findChild<QProcess*>(QString{}, Qt::FindDirectChildrenOnly);
    ON04_CHECK(process && process->state() == QProcess::NotRunning);
    QObject observation;
    Attempt attempt;
    int started = 0;
    QObject::connect(process, &QProcess::started, &observation, [&] { ++started; });
    QObject::connect(process, &QProcess::readyReadStandardOutput, &observation, [&] {
        attempt.stdoutBytes = process->peek(process->bytesAvailable());
    });
    click(field<QPushButton>(panel, "blueprintRun"));
    waitState(panel, finalState);
    ON04_CHECK(started == 1 && process->state() == QProcess::NotRunning && process->exitStatus() == QProcess::NormalExit);
    attempt.exitCode = process->exitCode();
    attempt.result = json(attempt.stdoutBytes);
    const auto shown = field<QPlainTextEdit>(panel, "blueprintResult")->toPlainText().toUtf8();
    ON04_CHECK(json(shown) == attempt.result);
    write(evidence.path(name + "-child.stdout.json"), attempt.stdoutBytes);
    evidence.event("visible-blueprint-run", {{"stage", name}, {"cli-exit", attempt.exitCode},
                   {"stdout-sha256", sha(attempt.stdoutBytes)},
                   {"status", visibleLabel(panel, "blueprintStatus")}});
    evidence.capture(window, name + "-wizard-result");
    return attempt;
}

QJsonObject verify(const Attempt& attempt, const QString& report, const QString& state) {
    const auto isError = state == "error";
    const auto original = attempt.result;
    const auto backend = original["backend_result"].toObject();
    const auto judgment = backend["judgment"].toObject();
    ON04_CHECK(original["schema"] == "svut.blueprint.run.v1" && original["id"] == "alu-pipeline");
    ON04_CHECK(original["variant"] == "normal" && original["report"] == report &&
               original["status"] == state);
    ON04_CHECK(original["formal_signoff"] == false && original["verification_pass"] == !isError);
    ON04_CHECK(backend["schema"] == "svut.backend.quick.v1" && judgment["formal_pass"] == false &&
               judgment["smoke_pass"] == !isError);
    ON04_CHECK(backend["backend"].toObject()["name"] == "icarus");
    const auto audit = backend["audit"].toObject();
    ON04_CHECK(audit["verdict"] == judgment["audit"]);
    if (isError) {
        ON04_CHECK(attempt.exitCode == 1 && judgment["execution"] == "NOT_STARTED" &&
                   judgment["audit"] == "UNVERIFIED" && judgment["qualification"] == "UNSUPPORTED");
        ON04_CHECK(backend["error"].toString().contains("iverilog") && backend["actual_level"].isNull());
        ON04_CHECK(backend["backend"].toObject()["verified_executable"] == false);
        ON04_CHECK(backend["log"] == "" && backend["waveform_observed"] == false &&
                   !backend.contains("run_exit_code") && !backend.contains("exported_evidence") &&
                   audit["obligations"].toArray().isEmpty() && audit["fields"].toArray().isEmpty());
    } else {
        ON04_CHECK(attempt.exitCode == 0 && judgment["execution"] == "SUCCESS" &&
                   judgment["audit"] == "COMPLETE" && judgment["qualification"] == "LIMITED");
        ON04_CHECK(backend["actual_level"] == "L1" && backend["waveform_observed"] == true &&
                   backend["compile_exit_code"] == 0 && backend["run_exit_code"] == 0);
        ON04_CHECK(!audit["obligations"].toArray().isEmpty() && audit["first_issue"].isNull());
    }
    return backend;
}

QMap<QString, QByteArray> saveReport(const QString& root, const Attempt& attempt, Evidence& evidence, const QString& name) {
    const auto directory = QFileInfo(root + "/" + attempt.result["report"].toString()).absolutePath();
    const QDir source(directory);
    QMap<QString, QByteArray> files;
    for (const auto& item : source.entryList(QDir::Files | QDir::NoSymLinks)) {
        const auto bytes = read(source.filePath(item));
        files.insert(item, bytes);
        write(evidence.path(name + "/" + item), bytes);
    }
    ON04_CHECK(files.contains("result.json") && json(files["result.json"]) == attempt.result);
    const auto backend = attempt.result["backend_result"].toObject();
    const auto exports = backend["exported_evidence"].toObject();
    for (auto item = exports.constBegin(); item != exports.constEnd(); ++item)
        ON04_CHECK(files.contains(item.key()) && sha(files[item.key()]) == item.value());
    if (attempt.exitCode == 0) {
        ON04_CHECK(files["simulation.log"] == backend["log"].toString().toUtf8());
        ON04_CHECK(files["quick.vcd"].contains("$enddefinitions"));
    } else {
        for (const auto* file : {"simulation.log", "simulation.log.provenance.json", "quick.vcd", "golden-light.sv"})
            ON04_CHECK(!files.contains(file));
    }
    return files;
}

struct Archived {
    QString success;
    QString error;
};

Archived readLocalIndex(const QString& project, const Attempt& success, const Attempt& error, Evidence& evidence) {
    const auto key = sha(QFileInfo(project).canonicalFilePath().toUtf8());
    const auto path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/quick-runs/" + key;
    const QDir directory(path);
    Archived ids;
    for (const auto& file : directory.entryList({"example-*.json"}, QDir::Files | QDir::NoSymLinks)) {
        const auto bytes = read(directory.filePath(file));
        const auto receipt = json(bytes);
        ON04_CHECK(receipt["schema"] == "svut.studio.quick.v1" && receipt["project"] == key);
        const auto id = file.chopped(5);
        ON04_CHECK(id.endsWith("-" + sha(bytes)));
        if (receipt["result"].toObject() == success.result && receipt["exit_code"] == success.exitCode) {
            ON04_CHECK(ids.success.isEmpty());
            ids.success = id;
            write(evidence.path("successful-history-receipt.json"), bytes);
        } else if (receipt["result"].toObject() == error.result && receipt["exit_code"] == error.exitCode) {
            ON04_CHECK(ids.error.isEmpty());
            ids.error = id;
            write(evidence.path("tool-error-history-receipt.json"), bytes);
        } else {
            qFatal("Unexpected example record in isolated history %s", qPrintable(file));
        }
    }
    return ids;
}

void checkSelected(Window& receiver, const Attempt& attempt, const QString& id, Evidence& evidence, const QString& name) {
    const auto archived = on04::Json::parse(attempt.stdoutBytes.toStdString());
    const auto& backend = archived.at("backend_result");
    const auto matches = QTest::qWaitFor([&] {
        return on04::summary(receiver, backend.at("judgment"), backend.at("audit"), id);
    }, 8500);
    on04::report(receiver);
    ON04_CHECK(matches);
    QJsonObject labels;
    for (const auto* label : {"on04ResultIdentity", "on04ResultExecution", "on04ResultAudit", "on04ResultQualification",
                              "on04ResultCounts", "on04ResultApplicability", "on04ResultNext",
                              "trustSource", "trustBackend", "trustExecution", "trustAudit", "trustQualification",
                              "trustApplicability"})
        labels[label] = visibleLabel(receiver, label);
    ON04_CHECK(labels["trustSource"].toString().contains("历史"));
    if (attempt.exitCode) {
        const auto counts = labels["on04ResultCounts"].toString();
        ON04_CHECK(!counts.contains("PASS") && !counts.contains("通过") && counts.contains("已检 未知"));
        ON04_CHECK(labels["trustBackend"].toString().contains("未启动"));
        ON04_CHECK(labels["on04ResultNext"].toString().contains("后端") ||
                   labels["on04ResultNext"].toString().contains("工具"));
    } else {
        ON04_CHECK(labels["on04ResultCounts"].toString().contains("SMOKE_PASS") &&
                   labels["on04ResultQualification"].toString().contains("非正式"));
        ON04_CHECK(labels["on04ResultApplicability"].toString().contains("后端工具已变化或缺失") &&
                   labels["trustApplicability"].toString().contains("后端工具已变化或缺失"));
    }
    evidence.event("visible-history-summary", {{"stage", name}, {"id", id}, {"labels", labels}});
    evidence.capture(receiver, name + "-summary");

    auto* more = field<QToolButton>(receiver, "on04ResultDetails");
    auto* text = field<QPlainTextEdit>(receiver, "on04ResultOriginalJson");
    ON04_CHECK(!text->isVisible());
    click(more);
    ON04_CHECK(QTest::qWaitFor([&] { return isExposed(text); }, 3500) && text->isReadOnly());
    const auto visible = text->toPlainText().toUtf8();
    ON04_CHECK(json(visible) == attempt.result);
    write(evidence.path(name + "-gui-original.json"), visible);
    evidence.capture(receiver, name + "-details");
    click(more);
    ON04_CHECK(!text->isVisible());
}
} // namespace

int main(int argc, char** argv) {
    QTemporaryDir temp;
    ON04_CHECK(temp.isValid() && argc == 4);
    initialize(temp);
    QApplication app(argc, argv);
    app.setApplicationName("svut-studio");
    const auto args = app.arguments();
    ON04_CHECK(QFileInfo(args[1]).isExecutable() && QFileInfo(args[1]).canonicalFilePath() ==
               QFileInfo(QCoreApplication::applicationDirPath() + "/svut").canonicalFilePath());
    Evidence evidence(qEnvironmentVariable("SVUT_ON04_EXAMPLE_ERROR_EVIDENCE",
                                           QDir::current().filePath("on04-example-error-evidence")));
    LocalTools tools(temp.filePath("isolated-tools"), args[2], args[3]);
    const auto compilerHash = tools.compilerDigest();
    const auto runtimeHash = tools.runtimeDigest();
    const auto root = temp.filePath("ALU tool history 中文");
    const auto project = root + "/project";

    Window window;
    window.resize(1510, 950);
    window.move(15, 15);
    window.show();
    ON04_CHECK(QTest::qWaitForWindowExposed(&window) && window.project().isEmpty());
    click(field<QPushButton>(window, "overviewExamples"));
    auto* panel = field<QWidget>(window, "blueprintPanel");
    ON04_CHECK(QTest::qWaitFor([&] { return isExposed(panel); }, 3000));
    select(field<QComboBox>(*panel, "blueprintChoice"), "alu-pipeline");
    select(field<QComboBox>(*panel, "blueprintVariant"), "normal");
    f2_gui::text(field<QLineEdit>(*panel, "blueprintDestination"), root);
    click(field<QPushButton>(*panel, "blueprintGenerate"));
    waitState(*panel, "generated");
    ON04_CHECK(QFileInfo(project + "/svut.project.json").isFile());
    click(field<QPushButton>(*panel, "blueprintPreview"));
    waitState(*panel, "previewed");
    const auto firstProbe = tools.observedCalls();
    ON04_CHECK(firstProbe == "iverilog -V\nvvp -V\n");
    evidence.capture(window, "success-preview");
    const auto successful = run(*panel, window, evidence, "success", "smoke_pass");
    const auto backend = verify(successful, "reports/run-1/result.json", "smoke_pass");
    const auto actualTools = backend["backend"].toObject();
    ON04_CHECK(actualTools["compiler"].toObject()["path"] == tools.compilerPath &&
               actualTools["compiler"].toObject()["sha256"] == compilerHash);
    ON04_CHECK(actualTools["runtime"].toObject()["path"] == tools.runtimePath &&
               actualTools["runtime"].toObject()["sha256"] == runtimeHash);
    ON04_CHECK(actualTools["compiler"].toObject()["version"] == "12.0" &&
               actualTools["runtime"].toObject()["version"] == "12.0");
    const auto rawSuccess = saveReport(root, successful, evidence, "success");
    const auto physical = tools.observedCalls();
    ON04_CHECK(physical.count("iverilog -g2012") == 1 && physical.count("vvp quick.vvp") == 1);

    click(field<QPushButton>(*panel, "blueprintPreview"));
    waitState(*panel, "previewed");
    const auto reviewed = tools.observedCalls();
    ON04_CHECK(reviewed == physical + "iverilog -V\nvvp -V\n");
    ON04_CHECK(field<QPushButton>(*panel, "blueprintRun")->isEnabled());
    evidence.capture(window, "tool-error-preview");
    tools.removeCompiler();
    evidence.event("remove-test-compiler-after-second-real-probe",
                   {{"compiler-sha256", compilerHash}, {"runtime-still-available", true}});
    const auto failed = run(*panel, window, evidence, "tool-error", "tool_error");
    verify(failed, "reports/run-2/result.json", "error");
    saveReport(root, failed, evidence, "tool-error");
    ON04_CHECK(tools.observedCalls() == reviewed);
    write(evidence.path("physical-tools.log"), reviewed);
    evidence.event("missing-compiler-no-physical-launch", {{"new-tool-invocations", 0}});
    for (auto item = rawSuccess.cbegin(); item != rawSuccess.cend(); ++item)
        ON04_CHECK(read(root + "/reports/run-1/" + item.key()) == item.value());
    const auto archived = readLocalIndex(project, successful, failed, evidence);
    window.hide();

    Window receiver;
    f2_gui::openSaved(receiver, project, {1510, 950});
    nav(receiver, History);
    auto* choices = receiver.findChild<QComboBox*>("on04ResultSelection");
    if (isExposed(choices) && choices->count() > 0) {
        ON04_CHECK(QTest::qWaitFor([&] {
            return on04::text(receiver, "on04ResultIdentity").contains(choices->currentData().toString()) &&
                   !on04::text(receiver, "on04ResultApplicability").contains("正在核对");
        }, 8500));
    }
    evidence.capture(receiver, "reopened-project-history");
    evidence.event("reopen-project-using-visible-picker",
                   {{"visible-history-rows", isExposed(choices) ? choices->count() : 0},
                    {"successful-archive", archived.success}, {"error-archive", archived.error},
                    {"summary-execution", on04::text(receiver, "on04ResultExecution")},
                    {"summary-counts", on04::text(receiver, "on04ResultCounts")},
                    {"hud-execution", on04::text(receiver, "trustExecution")}});
    ON04_CHECK(choices && isExposed(choices) && choices->count() == 2);
    ON04_CHECK(!archived.success.isEmpty() && !archived.error.isEmpty() && archived.success != archived.error);
    ON04_CHECK(choices->itemData(0) == archived.error && choices->itemData(1) == archived.success &&
               choices->currentData() == archived.error);
    checkSelected(receiver, failed, archived.error, evidence, "latest-tool-error");
    select(choices, archived.success);
    checkSelected(receiver, successful, archived.success, evidence, "original-success");
    select(choices, archived.error);
    checkSelected(receiver, failed, archived.error, evidence, "reselected-tool-error");
    tools.restoreCompiler();
    ON04_CHECK(tools.observedCalls() == reviewed);
    evidence.event("finished", {{"separate-records", 2}, {"real-simulations", 1},
                   {"success-preserved", true}, {"latest-tool-error", true}});
}
