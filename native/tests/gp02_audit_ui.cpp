#include "on04_f2_ui_driver.hpp"
#include "gui/run_history.hpp"
#include "history_visible_rows.hpp"

namespace {
using namespace on04_f2;
#define CHECK(x) do { if (!(x)) qFatal("GP02 line %d: %s", __LINE__, #x); } while(false)

QDialog* openAudit(Window& window, Evidence& evidence, bool project) {
    auto* menu = field<QMenu>(window, project ? "zoneTaskMenu" : "fileMenu");
    bool selected = false;
    QTimer observe;
    observe.setInterval(35);
    QObject::connect(&observe, &QTimer::timeout, &window, [&] {
        if (!menu->isVisible()) return;
        observe.stop();
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        auto* action = window.findChild<QAction*>("auditExternalLogAction");
        evidence.event("open-menu", {{"menu", menu->objectName()},
                                     {"visible-audit", ux02_routes::menuHit(menu, action)}});
        evidence.capture(*menu, project ? "result-menu" : "file-menu");
        CHECK(ux02_routes::menuHit(menu, action) && action->isEnabled());
        CHECK(action->text().contains("审计外部日志"));
        const auto point = menu->actionGeometry(action).center();
        // Qt ignores the opening click until the pointer has moved within
        // the popup. Verify that the actual hovered action owns the click.
        for (int offset = 10; offset >= 0; --offset)
            QTest::mouseMove(menu, point - QPoint(offset, 0), 6);
        CHECK(QTest::qWaitFor([&] { return menu->activeAction() == action; }));
        QSignalSpy triggered(action, &QAction::triggered);
        QTest::mouseClick(menu, Qt::LeftButton, {}, point);
        CHECK(triggered.count() == 1);
        selected = true;
    });
    observe.start();
    if (project) {
        click(field<QToolButton>(window, "zoneTaskActions"));
    } else {
        auto* bar = field<QMenuBar>(window, "studioMenu");
        const auto point = bar->actionGeometry(menu->menuAction()).center();
        CHECK(bar->actionAt(point) == menu->menuAction() && ux02_routes::hit(bar, point));
        QTest::mouseClick(bar, Qt::LeftButton, {}, point);
    }
    CHECK(QTest::qWaitFor([&] { return selected && QApplication::activeModalWidget(); }));
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    CHECK(dialog && dialog->objectName() == "gp02AuditDialog" && QTest::qWaitForWindowExposed(dialog));
    return dialog;
}
}

namespace {
enum class Choice { Open, Save, Cancel, Collision };

void choose(QDialog& dialog, const char* button, const QString& path, Choice choice = Choice::Open) {
    bool picked = false, cancelled = false, driving = false;
    QTimer watcher;
    watcher.setInterval(30);
    QObject::connect(&watcher, &QTimer::timeout, &dialog, [&] {
        if (driving) return;
        QScopedValueRollback<bool> guard(driving, true);
        auto* modal = QApplication::activeModalWidget();
        if (auto* file = qobject_cast<QFileDialog*>(modal); file && !picked) {
            CHECK(QTest::qWaitForWindowExposed(file));
            auto* input = field<QLineEdit>(*file, "fileNameEdit");
            f2_gui::text(input, path);
            auto* buttons = file->findChild<QDialogButtonBox*>();
            CHECK(buttons);
            auto option = choice == Choice::Open ? QDialogButtonBox::Open :
                          choice == Choice::Cancel ? QDialogButtonBox::Cancel : QDialogButtonBox::Save;
            picked = true;
            click(buttons->button(option));
        } else if (auto* warning = qobject_cast<QMessageBox*>(modal)) {
            CHECK(picked && choice == Choice::Collision && warning->text().contains("不能覆盖"));
            click(warning->button(QMessageBox::Cancel));
            cancelled = true;
        }
    });
    watcher.start();
    click(field<QPushButton>(dialog, button));
    watcher.stop();
    CHECK(picked && cancelled == (choice == Choice::Collision) && QApplication::activeModalWidget() == &dialog);
}

void selectFormat(QDialog& dialog, bool xml) {
    auto* combo = field<QComboBox>(dialog, "gp02Format");
    CHECK(combo->count() == 2);
    if (combo->currentIndex() == int(xml)) return;
    click(combo);
    auto* view = combo->view();
    CHECK(QTest::qWaitFor([&] { return view->isVisible(); }));
    const auto item = combo->model()->index(xml, 0);
    QTest::qWait(QApplication::doubleClickInterval() + 50);
    const auto point = view->visualRect(item).center();
    CHECK(view->indexAt(point) == item && ux02_routes::hit(view->viewport(), point));
    QTest::mouseMove(view->viewport(), point);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, point);
    CHECK(combo->currentIndex() == int(xml));
}

struct Sample {
    QString name;
    QByteArray log;
    QString verdict;
    QString status;
    QString cause;
    QByteArray adjacent{};
    QByteArray manual{};
};

struct Driver {
    Evidence& evidence;
    QString cli, base;

    QByteArray reference(const QStringList& args, const QString& verdict) {
        QProcess command;
        command.start(cli, args);
        CHECK(command.waitForFinished() && command.exitStatus() == QProcess::NormalExit);
        CHECK(command.exitCode() == (verdict == "COMPLETE" ? 0 : 1));
        return command.readAllStandardOutput();
    }

    void check(QDialog& dialog, const Sample& sample) {
        auto* run = field<QPushButton>(dialog, "gp02Run");
        auto* save = field<QPushButton>(dialog, "gp02Export");
        auto* details = field<QPlainTextEdit>(dialog, "gp02Details");
        auto* preview = field<QPlainTextEdit>(dialog, "gp02Preview");
        auto* log = field<QLineEdit>(dialog, "gp02Log");
        auto* sidecar = field<QLineEdit>(dialog, "gp02Sidecar");
        const auto input = base + "/" + sample.name + " 中文 日志.log";
        const auto adjacent = input + ".provenance.json";
        const auto manual = input + ".手选.json";
        write(input, sample.log);
        if (!sample.adjacent.isEmpty()) write(adjacent, sample.adjacent);
        if (!sample.manual.isEmpty()) write(manual, sample.manual);
        const bool first = sample.name == "legacy";
        if (first) choose(dialog, "gp02LogBrowse", input);
        else f2_gui::text(log, input);
        CHECK(log->text() == input && sidecar->text().isEmpty() && run->isEnabled() && !save->isEnabled());
        CHECK(details->toPlainText().isEmpty() && preview->toPlainText().isEmpty());
        QStringList args{"audit", input};
        if (!sample.manual.isEmpty()) {
            choose(dialog, "gp02SidecarBrowse", manual);
            CHECK(sidecar->text() == manual && !save->isEnabled());
            args << "--provenance" << manual;
        }
        click(run);
        CHECK(QTest::qWaitFor([&] { return run->isEnabled(); }));
        const auto status = visibleLabel(dialog, "gp02Status");
        CHECK(save->isEnabled() && details->isReadOnly() && preview->isReadOnly() && isExposed(details));
        const auto text = details->toPlainText();
        const auto expected = reference(args + QStringList{"--json"}, sample.verdict);
        const auto judgment = json(expected)["judgment"].toObject();
        CHECK(judgment["qualification"] == "LIMITED" && judgment["formal_pass"] == false);
        CHECK(judgment["audit"] == sample.verdict && judgment["status"] == sample.status);
        CHECK(judgment["smoke_pass"] == (sample.status == "SMOKE_PASS"));
        CHECK(status.contains("执行 " + judgment["execution"].toString()) && status.contains("审计 " + sample.verdict));
        CHECK(status.startsWith(sample.status + " ") && status.contains("资格 LIMITED"));
        CHECK(status.contains("formal_pass=false") && status.contains("smoke_pass=" + judgment["smoke_pass"].toVariant().toString()));
        CHECK(text.contains(judgment["reason"].toString()) && text.contains(sha(sample.log)));
        CHECK(text.contains(!sample.manual.isEmpty() ? "手选旁证  " + manual :
                            !sample.adjacent.isEmpty() ? "自动旁证  " + adjacent : QString("未发现相邻")));
        if (!sample.cause.isEmpty()) CHECK(text.contains(sample.cause));
        auto* tabs = field<QTabWidget>(dialog, "gp02Tabs");
        evidence.capture(dialog, sample.name);
        CHECK(history_ui::tab(tabs, 1) && isExposed(preview));
        CHECK(preview->toPlainText() == QString::fromUtf8(sample.log.left(65536)));
        if (sample.log.size() > 65536) CHECK(tabs->tabText(1).contains("64 KiB"));
        if (first) evidence.capture(dialog, "log-preview");
        CHECK(history_ui::tab(tabs, 0));
        evidence.event("audit", {{"sample", sample.name}, {"log_sha256", sha(sample.log)}, {"status", status},
                                {"sidecar_sha256", sha(sample.manual.isEmpty() ? sample.adjacent : sample.manual)},
                                {"judgment", judgment}});
        write(evidence.path(sample.name + "/input.log"), sample.log);
        if (!sample.adjacent.isEmpty()) write(evidence.path(sample.name + "/input.log.provenance.json"), read(adjacent));
        if (!sample.manual.isEmpty()) write(evidence.path(sample.name + "/manual.json"), read(manual));

        const auto xml = reference(args + QStringList{"--junit"}, sample.verdict);
        if (sample.name == "changed") {
            write(input, "[TIMEOUT] changed after reading\n");
            write(evidence.path("changed/after-selection.log"), read(input));
        }
        for (const bool useXml : {false, true}) {
            const auto ext = useXml ? ".xml" : ".json";
            const auto file = base + "/" + sample.name + ext;
            const auto& gold = useXml ? xml : expected;
            selectFormat(dialog, useXml);
            choose(dialog, "gp02Export", file, Choice::Save);
            CHECK(read(file) == gold);
            write(evidence.path(sample.name + "/studio" + ext), read(file));
            write(evidence.path(sample.name + "/cli" + ext), gold);
            evidence.event("compare-export", {{"sample", sample.name}, {"type", ext}, {"sha256", sha(read(file))}});
            if (first && !useXml) {
                const auto other = base + "/cancel.json";
                choose(dialog, "gp02Export", other, Choice::Cancel);
                CHECK(!QFileInfo::exists(other));
                choose(dialog, "gp02Export", adjacent, Choice::Save);
                CHECK(!QFileInfo::exists(adjacent) && visibleLabel(dialog, "gp02Message").contains("旁证路径"));
                write(file, "original file\n");
                choose(dialog, "gp02Export", file, Choice::Collision);
                CHECK(read(file) == "original file\n");
                CHECK(visibleLabel(dialog, "gp02Message").contains("取消覆盖"));
                evidence.event("cancel-export", {{"file-preserved", sha(read(file))}, {"cancelled-target-absent", true}});
                write(evidence.path("collision-preserved.txt"),read(file));
            }
        }
        if (sample.name == "changed") CHECK(read(input) == "[TIMEOUT] changed after reading\n");
        else CHECK(read(input) == sample.log);
        CHECK(!QFileInfo::exists(base + "/executed"));
        if (!sample.adjacent.isEmpty()) CHECK(read(adjacent) == sample.adjacent);
        if (!sample.manual.isEmpty()) CHECK(read(manual) == sample.manual);
    }
};

QJsonObject treeDigest(const QString& root) {
    QJsonObject result;
    QDirIterator it(root, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const auto file = it.next();
        result[QDir(root).relativeFilePath(file)] = sha(read(file));
    }
    CHECK(!result.isEmpty());
    return result;
}

void seedFailure(const QString& root, const QByteArray& log) {
    // A controlled, persisted history record. Its contents, canonical
    // selection and archived verdict must survive an unrelated log import.
    RunHistoryEntry record;
    auto& summary = record.summary;
    auto& request = summary.request;
    request.runId = "6aceec40-69fe-4a60-bd37-b042e153fc89";
    request.kind = RunKind::Single;
    request.target = "sim";
    request.testcase = "tc_add_smoke";
    request.seed = "102";
    request.transactions = "25";
    request.requestedJobs = request.effectiveJobs = 1;
    request.pairs = {{request.testcase, request.seed}};
    record.proof.directory = "run-" + request.runId;
    const auto relative = record.proof.directory + "/sim_tc_add_smoke_102.log";
    const auto original = root + "/sim/log/" + relative;
    write(original, log);
    record.proof.logs.insert(relative, QCryptographicHash::hash(log, QCryptographicHash::Sha256));
    request.auditContext.qualification = "LIMITED";
    summary.judgment = svut::judge::evaluate(svut::audit::read_file(original.toStdString()), request.auditContext);
    CHECK(summary.judgment->status() == "FAIL");
    summary.tasks = {{request.pairs.first(), TaskState::Failed, true, 1, summary.judgment, {}, {}}};
    summary.process = ProcessDisposition::Nonzero;
    summary.counts.tasks = summary.counts.completed = summary.counts.unpassed = summary.counts.failed = 1;
    summary.counts.collected = true;
    record.at = "2026-12-21T12:00:01.000Z";
    record.state = "执行失败";
    record.exitCode = 1;
    CHECK(persistRunHistory(root, record));
}

void checkProject(Window& window, Driver& driver, const QString& source, const QByteArray& failure, const Sample& success) {
    const auto root = driver.base + "/project";
    CHECK(QProcess::execute(driver.cli, {"-f", source + "/examples/demo_alu.sv", "-o", root}) == 0);
    seedFailure(root, failure);
    f2_gui::openSaved(window, root, {790, 545});
    CHECK(ux02_routes::nav(window, History));
    auto* records = field<QTreeWidget>(window, "runHistoryList");
    CHECK(records->topLevelItemCount() == 1 && history_ui::pick(records, records->topLevelItem(0)));
    const auto original = readRunHistory(root);
    CHECK(original.total == 1 && original.entries.front().summary.tasks.front().state == TaskState::Failed);
    const auto saved = historyRecordPath(root, original.entries.front().summary.request.runId);
    CHECK(!saved.isEmpty());
    const auto history = QFileInfo(saved).absolutePath();
    const auto projectBefore = treeDigest(root), historyBefore = treeDigest(history);
    const auto identities = window.observedCaseIdentities();
    const auto index = QPersistentModelIndex(records->currentIndex());
    auto* dialog = openAudit(window, driver.evidence, true);
    driver.check(*dialog, success);
    click(field<QPushButton>(*dialog, "gp02Close"));
    CHECK(QTest::qWaitFor([] { return !QApplication::activeModalWidget(); }));
    CHECK(window.project() == root && window.currentPage() == History && window.observedCaseIdentities() == identities);
    CHECK(index.isValid() && records->currentIndex() == index && records->topLevelItemCount() == 1);
    CHECK(treeDigest(root) == projectBefore && treeDigest(history) == historyBefore);
    const auto current = readRunHistory(root);
    CHECK(current.total == 1 && current.entries.front().summary.tasks.front().state == TaskState::Failed);
    driver.evidence.event("preserved", {{"project-before", sha(jsonBytes(projectBefore))},
                          {"project-after", sha(jsonBytes(treeDigest(root)))}, {"files", projectBefore.size()},
                          {"history-before", historyBefore}, {"history-after", treeDigest(history)}, {"task", "FAIL"}});
}
} // namespace

int main(int argc, char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid() && argc == 4);
    for (const auto* variable : {"HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"})
        qputenv(variable, QFile::encodeName(tmp.filePath(variable)));
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    const auto args = app.arguments();
    Evidence evidence(args[3]);
    Driver driver{evidence, args[1], tmp.filePath("外部 记录")};
    qputenv("GP02_MARKER", QFile::encodeName(driver.base + "/executed"));
    qputenv("SVUT_QUALIFICATION", "FULL");
    qputenv("SVUT_SMOKE", "1");
    const auto fixtures = QJsonDocument::fromJson(read(args[2] + "/native/tests/e01/legacy-audit-fixtures.json")).array();
    const auto legacy = [&](int index) {
        QStringList lines;
        for (const auto& line : fixtures[index].toArray()[1].toArray()) lines.append(line.toString());
        return (lines.join('\n') + '\n').toUtf8();
    };
    const auto raw = args[2] + "/docs/delivery/v3/evidence/ON04/ON04-02/on04-f2-evidence/";
    const auto normal = read(raw + "normal/simulation.log");
    const auto failure = read(raw + "wraparound/simulation.log");
    const auto sidecar = read(raw + "normal/simulation.log.provenance.json");
    const auto mismatch = read(raw + "wraparound/simulation.log.provenance.json");
    CHECK(json(sidecar)["log_sha256"] == sha(normal) && json(mismatch)["log_sha256"] == sha(failure));
    CHECK(json(sidecar)["backend"].toObject()["name"] == "icarus" && normal.startsWith("[SVUT_BACKEND_V1]"));
    Window window;
    window.resize(790, 545);
    window.move(3, 3);
    window.show();
    CHECK(QTest::qWaitForWindowExposed(&window) && window.project().isEmpty());
    auto* dialog = openAudit(window, evidence, false);
    auto* action = window.findChild<QAction*>("auditExternalLogAction");
    auto* run = field<QPushButton>(*dialog, "gp02Run");
    auto* save = field<QPushButton>(*dialog, "gp02Export");
    auto* log = field<QLineEdit>(*dialog, "gp02Log");
    CHECK(!run->isEnabled() && !save->isEnabled() && visibleLabel(*dialog, "gp02Scope").contains("不可签核"));
    for (auto* button : dialog->findChildren<QAbstractButton*>()) CHECK(!button->text().contains("FULL"));
    CHECK(dialog->findChildren<QComboBox*>().size() == 1);
    driver.check(*dialog, {"legacy", legacy(0), "COMPLETE", "UNCHECKED", "应检 1  已检 1"});
    driver.check(*dialog, {"quick", normal, "COMPLETE", "SMOKE_PASS", "应检 4  已检 4", sidecar});
    driver.check(*dialog, {"detached", normal, "COMPLETE", "SMOKE_PASS", "L1_LIGHTWEIGHT"});
    driver.check(*dialog, {"manual", normal, "COMPLETE", "SMOKE_PASS", {}, {}, sidecar});
    driver.check(*dialog, {"failure", failure, "FAIL", "FAIL", "期望 0fff  实际 1000", mismatch});
    driver.check(*dialog, {"missed", legacy(2), "INCOMPLETE", "UNCHECKED", "漏检 1"});
    driver.check(*dialog, {"timeout", "[TIMEOUT] watchdog\n", "FAIL", "TIMEOUT", {}});
    driver.check(*dialog, {"truncated", normal.mid(normal.indexOf('\n') + 1), "INVALID", "ERROR", "MARKER_TRUNCATED"});
    driver.check(*dialog, {"mismatch", normal, "INVALID", "ERROR", "PROVENANCE_DIGEST_MISMATCH", {}, mismatch});
    driver.check(*dialog, {"corrupt", normal, "INVALID", "ERROR", "PROVENANCE_INVALID", "{invalid"});
    auto forged = json(sidecar);
    forged["qualification"] = "FULL";
    driver.check(*dialog, {"forged", normal, "INVALID", "ERROR", "PROVENANCE_FORGED", jsonBytes(forged)});
    driver.check(*dialog, {"sim_all_group", legacy(0), "UNVERIFIED", "UNCHECKED", "unattributed"});
    driver.check(*dialog, {"changed", legacy(0), "COMPLETE", "UNCHECKED", {}});
    driver.check(*dialog, {"tail", QByteArray("comment\n").repeated(9000) + legacy(5), "FAIL", "FAIL", "差异 1"});
    driver.check(*dialog, {"literal", "touch \"$GP02_MARKER\"\n<a href='file:///'>open</a>\n" + legacy(0),
                            "COMPLETE", "UNCHECKED", {}});
    const auto missing = driver.base + "/" + QString(150, 'x') + ".log";
    f2_gui::text(log, missing);
    QTest::keyClick(log, Qt::Key_Return);
    CHECK(QTest::qWaitFor([&] { return run->isEnabled() && field<QLabel>(*dialog, "gp02Status")->text().contains("读取失败"); }));
    CHECK(!save->isEnabled() && log->text() == missing);
    evidence.capture(*dialog, "missing");
    write(missing, QByteArray("controlled noise\n").repeated(250000) + normal);
    QTest::keyClick(log, Qt::Key_Return);
    CHECK(!run->isEnabled());
    f2_gui::text(log, driver.base + "/legacy 中文 日志.log");
    CHECK(!save->isEnabled() && run->isEnabled());
    QTest::keyClick(log, Qt::Key_Return);
    CHECK(QTest::qWaitFor([&] { return save->isEnabled(); }));
    CHECK(visibleLabel(*dialog, "gp02Status").startsWith("UNCHECKED"));
    CHECK(field<QPlainTextEdit>(*dialog, "gp02Details")->toPlainText().contains(sha(legacy(0))));
    QSet<QWidget*> visited;
    for (int step = 0; step < 20; ++step) {
        auto* focus = QApplication::focusWidget();
        CHECK(focus && focus->isVisible() && focus->window() == dialog);
        if (visited.contains(focus)) break;
        visited.insert(focus);
        QTest::keyClick(focus, Qt::Key_Tab);
    }
    CHECK(visited.contains(run) && visited.contains(save) && visited.contains(field<QPushButton>(*dialog, "gp02Close")));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    CHECK(QTest::qWaitFor([] { return !QApplication::activeModalWidget(); }));
    CHECK(window.project().isEmpty());
    evidence.event("keyboard", {{"tested", "missing, retry, cancel pending read by editing, new verdict, Escape"}});
    checkProject(window, driver, args[2], legacy(5), {"project", normal, "COMPLETE", "SMOKE_PASS", {}, sidecar});
    CHECK(window.findChild<QAction*>("auditExternalLogAction") == action);
}
