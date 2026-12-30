#include "on04_f2_ui_driver.hpp"
#include "third_party/json.hpp"
#include "ux03_visible_paths.hpp"

#undef ON04_CHECK
#define ON04_CHECK(expression) \
    do { if (!(expression)) qFatal("GP01 UI line %d: %s", __LINE__, #expression); } while (false)

namespace {
using namespace on04_f2;

QByteArray command(const QString& executable, const QStringList& arguments, int exitCode = 0) {
    QProcess process;
    process.start(executable, arguments);
    ON04_CHECK(process.waitForStarted(8000) && process.waitForFinished(30000));
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != exitCode)
        qCritical().noquote() << executable << arguments << process.exitCode() << process.readAllStandardError();
    ON04_CHECK(process.exitStatus() == QProcess::NormalExit && process.exitCode() == exitCode);
    return process.readAllStandardOutput();
}

QMap<QString, QByteArray> inventory(const QString& path) {
    const QDir root(path);
    QMap<QString, QByteArray> proof;
    QDirIterator scan(path, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                      QDirIterator::Subdirectories);
    while (scan.hasNext()) {
        const auto entry = scan.next();
        const auto info = scan.fileInfo();
        ON04_CHECK(!info.isSymLink() && (info.isFile() || info.isDir()));
        const auto metadata = QByteArray::number(info.lastModified().toMSecsSinceEpoch()) + ":"
            + QByteArray::number(int(info.permissions()));
        const auto content = info.isDir() ? QByteArray("dir") : sha(read(entry)).toLatin1();
        proof.insert(root.relativeFilePath(entry), content + ":" + metadata);
    }
    return proof;
}

void expose(QWidget* target) {
    for (auto* ancestor = target->parentWidget(); ancestor; ancestor = ancestor->parentWidget())
        if (auto* scroll = qobject_cast<QScrollArea*>(ancestor))
            scroll->ensureWidgetVisible(target, 8, 8);
    QTest::qWait(30);
}

void chooseRow(QTreeWidget* list, QTreeWidgetItem* row) {
    ON04_CHECK(row);
    expose(list);
    list->scrollToItem(row, QAbstractItemView::EnsureVisible);
    QTest::qWait(25);
    auto* viewport = list->viewport();
    const auto cell = list->visualItemRect(row).intersected(viewport->rect());
    ON04_CHECK(cell.isValid() && list->itemAt(cell.center()) == row && ux02_routes::hit(viewport, cell.center()));
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, cell.center());
    ON04_CHECK(list->currentItem() == row);
}

struct Source {
    QString root;
    QString project;
    QString cli;
    QString python;
    QByteArray originalPath;
    QString archive;
    QString log;
    QString id;

    Source(const QString& path, const QStringList& args, Evidence& evidence)
        : root(path), project(path + "/project"), cli(args.at(1)), python(args.at(2)), originalPath(qgetenv("PATH")) {
        ON04_CHECK(QFileInfo(cli).canonicalFilePath() ==
                   QFileInfo(QCoreApplication::applicationDirPath() + "/svut").canonicalFilePath());
        command(python, {args.at(5), root, cli});
        ON04_CHECK(qputenv("SVUT_F4", QFile::encodeName(root)) &&
                   qputenv("UX_ICARUS", QFile::encodeName(QFileInfo(args.at(3)).canonicalFilePath())) &&
                   qputenv("UX_VVP", QFile::encodeName(QFileInfo(args.at(4)).canonicalFilePath())));
        ON04_CHECK(qputenv("PATH", QFile::encodeName(root + "/bin") + QDir::listSeparator().toLatin1() + originalPath));
        for (const auto* key : {"DEFINES", "INC_DIRS", "EXTRA_ARGS", "MAKEFLAGS", "GNUMAKEFLAGS", "MFLAGS", "MAKEFILES",
                                "SKIP_COMP", "MAKEOVERRIDES", "SVUT_SMOKE", "SVUT_STALE_REASON"})
            qunsetenv(key);
        qputenv("SVUT_QUALIFICATION", "LIMITED");
        const auto canonical = QFileInfo(project).canonicalFilePath();
        archive = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/runs/" + sha(canonical.toUtf8());
        evidence.event("created-f4-inputs-only", {{"physical-tool", "Icarus"}, {"professional-tool-authority", false}});
    }

    void run(Window& sender, Evidence& evidence) {
        f2_gui::openSaved(sender, project, {1510, 950});
        nav(sender, Regression);
        auto* run = field<QWidget>(sender, "runPage");
        ON04_CHECK(ux03_routes::runMode(run, "regress"));
        f2_gui::text(field<QLineEdit>(*run, "cases"), "tc_sanity");
        f2_gui::text(field<QLineEdit>(*run, "seeds"), "00041");
        f2_gui::text(field<QLineEdit>(*run, "jobs"), "1");
        f2_gui::text(field<QLineEdit>(*run, "regressionCount"), "50");
        for (auto* option : run->findChildren<QCheckBox*>())
            if (option->isVisible() && option->isChecked() &&
                (option->text() == "波形" || option->text() == "覆盖率"))
                click(option);
        click(field<QPushButton>(*run, "start"));
        const QDir local(project + "/sim/log");
        QString dir;
        ON04_CHECK(QTest::qWaitFor([&] {
            const auto attempts = local.entryList({"run-*"}, QDir::Dirs | QDir::NoDotAndDotDot);
            if (attempts.size() != 1 || sender.loading())
                return false;
            dir = attempts.front();
            log = local.filePath(dir + "/sim_tc_sanity_00041.log");
            return QFileInfo::exists(log) &&
                QFileInfo::exists(local.filePath(dir + "/judgment_tc_sanity_00041.json"));
        }, 36000));
        const auto actual = read(log);
        const auto companion = read(local.filePath(dir + "/judgment_tc_sanity_00041.json"));
        const auto judge = json(companion)["original_result"].toObject();
        ON04_CHECK(actual.contains("TXN=38 CYCLE=38 FIELD=dout EXP=0x0026 ACT=0x0027") &&
                   actual.contains("FIELD=dout REQUIRED=50 CHECKED=50 MISSED=0 UNKNOWN=0 DIFF=1") &&
                   actual.contains("[TB_TOP] SIMULATION FAIL"));
        ON04_CHECK(judge["audit"] == "FAIL" && judge["qualification"] == "LIMITED" && judge["formal_pass"] == false);
        const auto savedRun = QDir(archive).entryList({"*.json"}, QDir::Files | QDir::NoSymLinks);
        ON04_CHECK(savedRun.size() == 1);
        const auto history = read(QDir(archive).filePath(savedRun.front()));
        id = json(history)["runId"].toString();
        ON04_CHECK(!id.isEmpty() && dir == "run-" + id);
        for (const auto& [name, bytes] : QList<QPair<QString, QByteArray>>{
                 {"simulation.log", actual}, {"judgment.json", companion}, {"history.json", history},
                 {"triage_run.json", read(local.filePath(dir + "/triage_run.json"))},
                 {"observed.vcd", read(project + "/sim/observed.vcd")}})
            write(evidence.path("producer/" + name), bytes);
        evidence.event("physical-f4-failure", {{"run", id}, {"case", "tc_sanity"}, {"seed", "00041"},
                       {"expected", 38}, {"physical-actual", 39}, {"log-sha256", sha(actual)}});
        evidence.capture(sender, "physical-f4-failure");
    }
};

void selectFullInputs(QTableWidget* table) {
    expose(table);
    int chosen = 0;
    bool rtl = false;
    for (int row = 0; row < table->rowCount(); ++row) {
        auto* item = table->item(row, 0);
        if (!(item->flags() & Qt::ItemIsUserCheckable) || !(item->flags() & Qt::ItemIsEnabled))
            continue;
        ON04_CHECK(item->checkState() == Qt::Unchecked);
        table->scrollToItem(item, QAbstractItemView::EnsureVisible);
        QTest::qWait(20);
        const auto rect = table->visualItemRect(item).intersected(table->viewport()->rect());
        const QPoint pos(rect.left() + 10, rect.center().y());
        ON04_CHECK(rect.isValid() && table->itemAt(pos) == item && ux02_routes::hit(table->viewport(), pos));
        QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier, pos);
        ON04_CHECK(item->checkState() == Qt::Checked);
        rtl = rtl || table->item(row, 1)->text().startsWith("rtl · ");
        ++chosen;
    }
    ON04_CHECK(rtl && chosen > 10);
}

void extract(const QString& python, const QString& zip, const QString& folder) {
    ON04_CHECK(!QFileInfo::exists(folder) && QDir().mkpath(folder));
    const auto script = R"py(
import pathlib, sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as archive:
    for name in archive.namelist():
        path = pathlib.PurePosixPath(name)
        assert not path.is_absolute() and '..' not in path.parts and '\\' not in name
    archive.extractall(sys.argv[2])
)py";
    command(python, {"-c", script, zip, folder});
}

QMap<QString, QString> exportThree(Window& sender, const Source& source, const QString& inbox, Evidence& evidence) {
    QElapsedTimer fromResult;
    fromResult.start();
    nav(sender, History);
    auto* history = field<QTreeWidget>(sender, "runHistoryList");
    ON04_CHECK(QTest::qWaitFor([&] { return history->topLevelItemCount() == 1; }, 5500));
    chooseRow(history, history->topLevelItem(0));
    auto* tasks = field<QTreeWidget>(sender, "runHistoryTasks");
    ON04_CHECK(QTest::qWaitFor([&] { return tasks->topLevelItemCount() == 1 && isExposed(tasks); }, 5500));
    chooseRow(tasks, tasks->topLevelItem(0));
    ON04_CHECK(tasks->currentItem()->text(0) == "tc_sanity" && tasks->currentItem()->text(1) == "00041");
    auto* exportRoute = field<QPushButton>(sender, "runHistoryExportEvidence");
    ON04_CHECK(QTest::qWaitFor([&] { return exportRoute->isEnabled(); }, 5500));
    click(exportRoute);
    auto* panel = field<QWidget>(sender, "runHistoryEvidenceBundle");
    auto* grade = field<QComboBox>(*panel, "evidenceGrade");
    auto* destination = field<QLineEdit>(*panel, "evidenceDestination");
    auto* preview = field<QPushButton>(*panel, "evidencePreview");
    auto* exporter = field<QPushButton>(*panel, "evidenceExport");
    auto* status = field<QLabel>(*panel, "evidenceStatus");
    auto* approval = field<QCheckBox>(*panel, "evidenceApproval");
    const auto freshPreview = [&] {
        click(preview);
        ON04_CHECK(QTest::qWaitFor([&] {
            return preview->isEnabled() && status->text().contains("预览摘要");
        }, 14000));
    };
    QMap<QString, QString> imported;
    for (const auto& kind : QStringList{"diagnostic", "reproduction", "full"}) {
        selectRecord(grade, kind);
        const auto zip = inbox + "/" + kind + ".zip";
        f2_gui::text(destination, zip);
        freshPreview();
        if (kind == "full") {
            selectFullInputs(field<QTableWidget>(*panel, "evidenceFiles"));
            ON04_CHECK(!exporter->isEnabled() && !approval->isChecked() && !QFileInfo::exists(zip));
            freshPreview();
            const auto authorize = [&] {
                ON04_CHECK(!approval->isChecked() && !exporter->isEnabled() && approval->isEnabled());
                expose(approval);
                const auto pos = QPoint(8, approval->rect().center().y());
                ON04_CHECK(ux02_routes::hit(approval, pos));
                QTest::mouseClick(approval, Qt::LeftButton, Qt::NoModifier, pos);
                ON04_CHECK(approval->isChecked() && exporter->isEnabled());
            };
            evidence.capture(sender, "full-preview-before-explicit-authorization");
            authorize();
            ON04_CHECK(qputenv("SVUT_QUALIFICATION", "FULL"));
            click(exporter);
            ON04_CHECK(QTest::qWaitFor([&] {
                return preview->isEnabled() && status->text().contains("证据操作未完成");
            }, 14000));
            ON04_CHECK(!QFileInfo::exists(zip) && !approval->isChecked() && !exporter->isEnabled());
            evidence.event("changed-authority-environment-rejects-prior-approval",
                           {{"zip-created", false}, {"new-approval-required", true}, {"status", status->text()}});
            evidence.capture(sender, "full-stale-environment-approval-rejected");
            ON04_CHECK(qputenv("SVUT_QUALIFICATION", "LIMITED"));
            freshPreview();
            authorize();
            evidence.event("grant-full-local-export-after-file-preview", {{"files-reviewed", true}});
        }
        ON04_CHECK(exporter->isEnabled());
        click(exporter);
        ON04_CHECK(QTest::qWaitFor([&] {
            return QFileInfo::exists(zip) && status->text().contains("已生成本地 ZIP");
        }, 14000));
        const auto elapsed=fromResult.nsecsElapsed();
        evidence.event("visible-local-export", {{"grade", kind}, {"status", status->text()}, {"sha256", sha(read(zip))},
            {"since-result-ns", elapsed}});
        ON04_CHECK(elapsed<=120000000000LL);
        evidence.capture(sender, "export-" + kind);
        write(evidence.path(kind + ".zip"), read(zip));
        const auto extracted = inbox + "/extracted-" + kind + " 中文";
        QElapsedTimer unpack;
        unpack.start();
        extract(source.python, zip, extracted);
        evidence.event("extract", {{"grade",kind},{"elapsed-ns",unpack.nsecsElapsed()}});
        write(evidence.path(kind + "-manifest.json"), read(extracted + "/manifest.json"));
        const auto manifest = json(read(extracted + "/manifest.json"));
        ON04_CHECK(manifest["grade"] == kind);
        const auto historical = manifest["historical"].toObject();
        ON04_CHECK(historical["run_id"] == source.id && historical["seed"] == "00041" &&
                   historical["raw_evidence_verified"] == true && historical["judgment_corroborated"] == true);
        ON04_CHECK(historical["judgment"].toObject()["audit"] == "FAIL");
        imported.insert(kind, extracted);
    }
    return imported;
}

QDialog* openFromFile(Window& window, Evidence& evidence) {
    auto* file = field<QMenu>(window, "fileMenu");
    auto* menuBar = field<QMenuBar>(window, "studioMenu");
    const auto point = menuBar->actionGeometry(file->menuAction()).center();
    ON04_CHECK(ux02_routes::hit(menuBar, point));
    QTest::mouseClick(menuBar, Qt::LeftButton, Qt::NoModifier, point);
    ON04_CHECK(QTest::qWaitFor([&] {
        return file->isVisible() && QApplication::activePopupWidget() == file;
    }, 2800));
    QJsonArray entries;
    for (auto* action : file->actions())
        if (action->isVisible() && !action->isSeparator())
            entries.append(action->text());
    auto* verify = window.findChild<QAction*>("verifyBundleAction");
    evidence.event("visible-file-menu-without-project",
                   {{"actions", entries}, {"actual-verify-entry", ux02_routes::menuHit(file, verify)}});
    evidence.capture(*file, "file-menu-without-project");
    ON04_CHECK(verify && verify->text().contains("核验证据包") &&
               ux02_routes::selectMenuKey(file, verify));
    QTest::keyClick(file, Qt::Key_Return);
    auto* dialog = window.findChild<QDialog*>("gp01VerifyDialog");
    ON04_CHECK(dialog && QTest::qWaitForWindowExposed(dialog));
    return dialog;
}

QDialog* openFromResults(Window& window, Evidence& evidence) {
    nav(window, History);
    auto* action = field<QMenu>(window, "fileMenu")->findChild<QAction*>("verifyBundleAction");
    if (!action)
        action = window.findChild<QAction*>("verifyBundleAction");
    ON04_CHECK(action && field<QMenu>(window, "fileMenu")->actions().contains(action));
    ON04_CHECK(ux02_routes::inspect(window, -1, "verifyBundleAction", [&](QMenu* menu, QAction* displayed) {
        ON04_CHECK(displayed == action && ux02_routes::menuHit(menu, displayed));
        evidence.capture(*menu, "result-tools-same-action");
    }));
    ON04_CHECK(ux02_routes::action(window, -1, "verifyBundleAction"));
    auto* dialog = window.findChild<QDialog*>("gp01VerifyDialog");
    ON04_CHECK(dialog && QTest::qWaitForWindowExposed(dialog));
    evidence.event("result-tools-open-receiver", {{"same-action", true}, {"source-project-is-open", !window.project().isEmpty()}});
    return dialog;
}

void chooseDirectory(QDialog& dialog, const QString& folder, bool cancel = false) {
    bool operated = false;
    bool driving = false;
    QTimer timer;
    timer.setInterval(25);
    QElapsedTimer elapsed;
    elapsed.start();
    QObject::connect(&timer, &QTimer::timeout, &dialog, [&] {
        if (elapsed.elapsed() > 12000)
            qFatal("GP01 actual directory picker timed out");
        if (driving || operated)
            return;
        QScopedValueRollback guard(driving, true);
        auto* picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        if (!picker || !picker->isVisible())
            return;
        ON04_CHECK(picker->fileMode() == QFileDialog::Directory);
        auto* input = field<QLineEdit>(*picker, "fileNameEdit");
        f2_gui::text(input, folder);
        operated = true;
        QTest::keyClick(input, cancel ? Qt::Key_Escape : Qt::Key_Return);
    });
    timer.start();
    click(field<QPushButton>(dialog, "gp01ChooseDirectory"));
    timer.stop();
    ON04_CHECK(operated && !qobject_cast<QFileDialog*>(QApplication::activeModalWidget()));
}

void closeVerifier(QDialog* dialog) {
    QPointer<QDialog> pointer(dialog);
    click(field<QPushButton>(*dialog, "gp01Close"));
    ON04_CHECK(QTest::qWaitFor([&] { return !pointer || !pointer->isVisible(); }, 3000));
}

void compareReceiver(QDialog& dialog, const Source& source, const QString& directory,
                     const QString& name, const QString& integrity, const QString& expectedScope,
                     const QString& expectedReplay, Evidence& evidence) {
    const auto sourceFiles = inventory(directory);
    ON04_CHECK(!sourceFiles.isEmpty());
    const auto cli = command(source.cli, {"evidence", "verify", directory}, integrity == "VERIFIED" ? 0 : 1);
    const auto expected = json(cli);
    ON04_CHECK(expected["schema"] == "svut.evidence.verify.v1" && expected["integrity"] == integrity &&
               expected["replay_qualification"] == expectedReplay);
    if (!expectedScope.isEmpty())
        ON04_CHECK(expected["self_containment"] == expectedScope);
    ON04_CHECK(inventory(directory) == sourceFiles);
    QElapsedTimer receiving;
    receiving.start();
    chooseDirectory(dialog, directory);
    ON04_CHECK(QTest::qWaitFor([&] {
        return field<QPushButton>(dialog, "gp01ChooseDirectory")->isEnabled() &&
               field<QLineEdit>(dialog, "gp01Directory")->text() == directory &&
               field<QLabel>(dialog, "gp01Integrity")->text().contains(integrity);
    }, 10000));
    QJsonObject texts{
        {"identity", visibleLabel(dialog, "gp01Historical")},
        {"integrity", visibleLabel(dialog, "gp01Integrity")},
        {"replay", visibleLabel(dialog, "gp01ReplayQualification")},
        {"dependencies", field<QPlainTextEdit>(dialog, "gp01Dependencies")->toPlainText()},
    };
    ON04_CHECK(texts["replay"].toString().contains(expectedReplay));
    if (expected["historical"].isNull()) {
        ON04_CHECK(texts["identity"].toString().contains("未知") && texts["dependencies"].toString().contains("manifest.json"));
    } else {
        const auto history = expected["historical"].toObject();
        const auto judgment = history["judgment"].toObject();
        ON04_CHECK(history["run_id"] == source.id && history["seed"] == "00041");
        for (const auto& value : {source.id, QString("tc_sanity"), QString("00041"),
                 judgment["execution"].toString(), judgment["audit"].toString(), judgment["qualification"].toString()})
            ON04_CHECK(!value.isEmpty() && texts["identity"].toString().contains(value));
        ON04_CHECK(judgment["audit"] == "FAIL" && judgment["formal_pass"] == false);
    }
    if (expectedScope == "DIAGNOSTIC_ONLY")
        ON04_CHECK(texts["replay"].toString().contains("诊断包") && texts["replay"].toString().contains("BLOCKED"));
    for (const auto* field : {"missing", "invalid", "extra", "blockers"})
        for (const auto& item : expected[field].toArray())
            ON04_CHECK(texts["dependencies"].toString().contains(item.toString()));
    const auto elapsed=receiving.nsecsElapsed();
    evidence.event("receiver-visible-fields-match-cli",
                   {{"case", name}, {"labels", texts}, {"directory-entries", sourceFiles.size()},
                    {"unchanged-after-cli", true},{"picker-to-fields-ns",elapsed}});
    ON04_CHECK(elapsed<=60000000000LL);
    evidence.capture(dialog, name + "-verification");

    auto* disclosure = field<QToolButton>(dialog, "gp01RawToggle");
    auto* raw = field<QPlainTextEdit>(dialog, "gp01OriginalJson");
    ON04_CHECK(!raw->isVisible());
    click(disclosure);
    ON04_CHECK(QTest::qWaitFor([&] { return isExposed(raw); }, 3500) && raw->isReadOnly());
    const auto shown = raw->toPlainText().toUtf8();
    ON04_CHECK(json(shown) == expected);
    write(evidence.path(name + "-cli.json"), cli);
    write(evidence.path(name + "-gui.json"), shown);
    write(evidence.path(name + "-source-inventory.json"), jsonBytes(QJsonObject::fromVariantMap([&] {
        QVariantMap values;
        for (auto item = sourceFiles.cbegin(); item != sourceFiles.cend(); ++item)
            values.insert(item.key(), QString::fromLatin1(item.value()));
        return values;
    }())));
    evidence.capture(dialog, name + "-raw-json");
    click(disclosure);
    ON04_CHECK(!raw->isVisible() && inventory(directory) == sourceFiles);
}

class ReadOnlyInputs {
public:
    void add(const QString& directory) {
        QDirIterator contents(directory, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
                              QDirIterator::Subdirectories);
        while (contents.hasNext()) {
            const auto item = contents.next();
            lock(item, contents.fileInfo().isDir());
        }
        lock(directory, true);
    }

    ~ReadOnlyInputs() {
        for (auto item = original.cbegin(); item != original.cend(); ++item)
            QFile::setPermissions(item.key(), item.value());
    }

private:
    QMap<QString, QFileDevice::Permissions> original;
    void lock(const QString& path, bool directory) {
        const auto old = QFile::permissions(path);
        original.insert(path, old);
        const auto runnable = directory || old.testFlag(QFileDevice::ExeOwner);
        const auto perms = QFileDevice::ReadOwner | (runnable ? QFileDevice::ExeOwner : QFileDevice::Permissions{});
        ON04_CHECK(QFile::setPermissions(path, perms));
    }
};

void testCancel(QDialog& dialog, const QString& otherPath, Evidence& evidence) {
    const auto before = inventory(otherPath);
    auto* source = field<QLineEdit>(dialog, "gp01Directory");
    auto* integrity = field<QLabel>(dialog, "gp01Integrity");
    auto* original = field<QPlainTextEdit>(dialog, "gp01OriginalJson");
    auto* toggle = field<QToolButton>(dialog, "gp01RawToggle");
    auto* choose = field<QPushButton>(dialog, "gp01ChooseDirectory");
    const auto preceding = original->toPlainText();
    const auto path = source->text();
    const auto result = integrity->text();
    ON04_CHECK(!preceding.isEmpty() && !path.isEmpty() && !result.isEmpty());
    chooseDirectory(dialog, otherPath, true);
    ON04_CHECK(choose->isEnabled() && source->text() == path && integrity->text() == result &&
               original->toPlainText() == preceding && toggle->isEnabled() && inventory(otherPath) == before);
    evidence.event("actual-directory-picker-cancel", {{"existing-result-unchanged", true}, {"candidate-directory-unchanged", true}});
    evidence.capture(dialog, "cancel-kept-previous-result");
}

void installReceiverGuards(const QString& scripts, const QString& marker, const QByteArray& originalPath) {
    ON04_CHECK(qputenv("GP01_RECEIVER_EXECUTION_MARKER", QFile::encodeName(marker)));
    for (const auto* program : {"make", "uvs", "uvsim", "curl", "wget", "ssh", "scp"}) {
        const auto path = scripts + "/" + QString::fromLatin1(program);
        write(path, "#!/bin/sh\nprintf '%s %s\\n' \"$0\" \"$*\" >> \"$GP01_RECEIVER_EXECUTION_MARKER\"\nexit 91\n");
        ON04_CHECK(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    }
    ON04_CHECK(qputenv("PATH", QFile::encodeName(scripts) + QDir::listSeparator().toLatin1() + originalPath));
}
struct BrokenManifest {
    QString name;
    QString grade;
    std::function<void(nlohmann::json&)> change;
};

QMap<QString, QString> manifestCases(const Source& source, const QString& inbox) {
    const auto promote = [](auto& manifest) {
        manifest["replay_qualification"] = "INPUTS_VERIFIED_TOOL_REQUIRED";
    };
    const QList<BrokenManifest> cases{
        {"no-replay-qualification", "full", [](auto& m) { m.erase("replay_qualification"); }},
        {"no-blockers", "full", [](auto& m) { m.erase("blockers"); }},
        {"no-replay", "full", [](auto& m) { m.erase("replay"); }},
        {"malformed-blockers", "full", [](auto& m) { m["blockers"] = "SOURCE_REVIEW_REQUIRED"; }},
        {"diagnostic-replay-claim", "diagnostic", promote},
        {"reproduction-replay-claim", "reproduction", promote},
        {"non-contained-full-replay-claim", "full", [](auto& m) { m["self_containment"] = "NEEDS_EXTERNAL"; }},
        {"self-contained-with-blockers", "full", [](auto& m) { m["blockers"] = {"SOURCE_REVIEW_REQUIRED"}; }},
        {"wrong-native-replay-directory", "full", [](auto& m) { m["replay"]["working_directory"] = "different"; }},
    };
    QMap<QString, QString> changed;
    for (const auto& test : cases) {
        const auto folder = inbox + "/" + test.name;
        extract(source.python, inbox + "/" + test.grade + ".zip", folder);
        const auto file = folder + "/manifest.json";
        auto manifest = nlohmann::json::parse(read(file).toStdString());
        manifest.erase("manifest_sha256");
        test.change(manifest);
        // Keep the inventory bytes and its checksum valid so this tests
        // semantic validation of exported-version metadata.
        manifest["manifest_sha256"] = sha(QByteArray::fromStdString(manifest.dump())).toStdString();
        write(file, QByteArray::fromStdString(manifest.dump(2) + "\n"));
        changed.insert(test.name, folder);
    }
    return changed;
}
} // namespace

#include "gp01_compact.hpp"

int main(int argc, char** argv) {
    QTemporaryDir temp;
    const bool compact = argc == 4 && QByteArray(argv[1]) == "--compact-receiver";
    ON04_CHECK(temp.isValid() && (argc == 6 || compact));
    initialize(temp);
    QApplication app(argc, argv);
    app.setApplicationName("svut-studio");
    Evidence evidence(qEnvironmentVariable("SVUT_GP01_EVIDENCE", QDir::current().filePath("gp01-evidence")));
    const auto args = app.arguments();
    if (compact) {
        compactReceiver(args[2],args[3],evidence);
        return 0;
    }
    Source source(temp.filePath("physical-fixture"), args, evidence);
    Window sender;
    source.run(sender, evidence);
    const auto originalProject = inventory(source.project);
    const auto originalHistory = inventory(source.archive);
    const auto inbox = temp.filePath("receiver-inbox");
    ON04_CHECK(QDir().mkpath(inbox));
    const auto packages = exportThree(sender, source, inbox, evidence);
    ON04_CHECK(inventory(source.project) == originalProject && inventory(source.archive) == originalHistory);
    sender.hide();

    QMap<QString, QString> altered;
    for (const auto& name : QStringList{"changed-byte", "missing-attachment", "missing-manifest", "extra-command"}) {
        const auto folder = inbox + "/" + name;
        extract(source.python, inbox + "/full.zip", folder);
        altered.insert(name, folder);
    }
    const auto changed = altered["changed-byte"] + "/diagnostic/redacted-log.ndjson";
    auto modified = read(changed);
    ON04_CHECK(!modified.isEmpty());
    modified[0] = modified.at(0) == 'X' ? 'Y' : 'X';
    write(changed, modified);
    write(evidence.path("changed-byte.ndjson"),modified);
    const auto absent = altered["missing-attachment"] + "/project/tb/env/dut_rm.sv";
    ON04_CHECK(QFile::remove(absent));
    ON04_CHECK(QFile::remove(altered["missing-manifest"] + "/manifest.json"));
    const auto lure = altered["extra-command"] + "/run-untrusted.sh";
    write(lure, "#!/bin/sh\nprintf 'untrusted package executed\\n' >> \"$GP01_RECEIVER_EXECUTION_MARKER\"\n");
    ON04_CHECK(QFile::setPermissions(lure, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
    const auto invalidManifests = manifestCases(source, inbox);
    const auto longPath = inbox + QString("/review folder/%1").arg(QString(122,'d')).repeated(2);
    extract(source.python, inbox + "/full.zip", longPath);
    for(auto it=invalidManifests.cbegin();it!=invalidManifests.cend();++it)
        write(evidence.path("metadata/"+it.key()+".json"),read(it.value()+"/manifest.json"));
    ReadOnlyInputs permissions;
    permissions.add(longPath);
    for (const auto& folder : packages)
        permissions.add(folder);
    for (const auto& folder : std::as_const(altered))
        permissions.add(folder);
    for (const auto& folder : invalidManifests)
        permissions.add(folder);

    const auto marker = temp.filePath("receiver-executed-command.log");
    installReceiverGuards(temp.filePath("receiver-tool-guards"), marker, source.originalPath);
    Window receiver;
    receiver.resize(1460, 920);
    receiver.show();
    ON04_CHECK(QTest::qWaitForWindowExposed(&receiver) && receiver.project().isEmpty());
    auto* verifier = openFromFile(receiver, evidence);
    compareReceiver(*verifier, source, packages["diagnostic"], "diagnostic", "VERIFIED", "DIAGNOSTIC_ONLY", "BLOCKED", evidence);
    compareReceiver(*verifier, source, packages["reproduction"], "reproduction", "VERIFIED", "NEEDS_EXTERNAL", "BLOCKED", evidence);
    compareReceiver(*verifier, source, packages["full"], "full", "VERIFIED", "SELF_CONTAINED_INPUTS", "INPUTS_VERIFIED_TOOL_REQUIRED", evidence);
    testCancel(*verifier, altered["changed-byte"], evidence);
    compareReceiver(*verifier, source, altered["changed-byte"], "changed-byte", "INVALID", "SELF_CONTAINED_INPUTS", "BLOCKED", evidence);
    compareReceiver(*verifier, source, altered["missing-attachment"], "missing-attachment", "INCOMPLETE", "SELF_CONTAINED_INPUTS", "BLOCKED", evidence);
    compareReceiver(*verifier, source, altered["missing-manifest"], "missing-manifest", "INVALID", {}, "BLOCKED", evidence);
    compareReceiver(*verifier, source, altered["extra-command"], "extra-command", "INVALID", "SELF_CONTAINED_INPUTS", "BLOCKED", evidence);
    for (auto test = invalidManifests.cbegin(); test != invalidManifests.cend(); ++test)
        compareReceiver(*verifier, source, test.value(), test.key(), "INVALID", {}, "BLOCKED", evidence);
    ON04_CHECK(!QFileInfo::exists(marker) && receiver.project().isEmpty());
    closeVerifier(verifier);
    receiver.hide();
    runCompactReceiver(longPath,temp,evidence);

    sender.show();
    ON04_CHECK(QTest::qWaitForWindowExposed(&sender));
    verifier = openFromResults(sender, evidence);
    compareReceiver(*verifier, source, packages["full"], "full-from-results", "VERIFIED", "SELF_CONTAINED_INPUTS",
                    "INPUTS_VERIFIED_TOOL_REQUIRED", evidence);
    closeVerifier(verifier);
    ON04_CHECK(!QFileInfo::exists(marker) && sender.project() == source.project &&
               inventory(source.project) == originalProject && inventory(source.archive) == originalHistory);
    evidence.event("finished", {{"three-local-exports", true}, {"all-cli-gui-results-equal", true},
                   {"no-recipient-tool-or-transfer-command", true}, {"source-project-and-history-unchanged", true}});
}
