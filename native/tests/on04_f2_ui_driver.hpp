#pragma once

#include "f2_gui.hpp"

namespace on04_f2 {
using namespace svut::desktop;

#define ON04_CHECK(expression) \
    do { if (!(expression)) qFatal("ON04 F2 line %d: %s", __LINE__, #expression); } while (false)

inline QByteArray read(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Cannot read %s: %s", qPrintable(path), qPrintable(file.errorString()));
    return file.readAll();
}

inline void write(const QString& path, const QByteArray& bytes) {
    ON04_CHECK(QDir().mkpath(QFileInfo(path).absolutePath()));
    QSaveFile file(path);
    ON04_CHECK(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit());
}

inline QString sha(const QByteArray& bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

inline QJsonObject json(const QByteArray& bytes) {
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(bytes, &error);
    if (!document.isObject())
        qFatal("Expected a JSON object: %s", qPrintable(error.errorString()));
    return document.object();
}

inline QByteArray jsonBytes(const QJsonObject& object) {
    return QJsonDocument(object).toJson(QJsonDocument::Indented);
}

class Evidence {
public:
    explicit Evidence(QString directory) : directory(std::move(directory)) {
        ON04_CHECK(!this->directory.isEmpty() && QDir().mkpath(this->directory));
        actions.setFileName(path("actions.jsonl"));
        ON04_CHECK(actions.open(QIODevice::WriteOnly | QIODevice::Truncate));
    }

    QString path(const QString& name) const { return QDir(directory).filePath(name); }

    void event(const QString& name, QJsonObject values = {}) {
        values["action"] = name;
        const auto line = QJsonDocument(values).toJson(QJsonDocument::Compact) + '\n';
        ON04_CHECK(actions.write(line) == line.size() && actions.flush());
        qInfo().noquote() << line.trimmed();
    }

    void capture(QWidget& widget, const QString& name) {
        QApplication::processEvents();
        ON04_CHECK(widget.isVisible());
        const auto picture = widget.grab();
        ON04_CHECK(!picture.isNull() && picture.save(path(name + ".png")));
        event("actual-window", {{"file", name + ".png"}, {"width", picture.width()}, {"height", picture.height()}});
    }

private:
    QString directory;
    QFile actions;
};

template<class Widget>
Widget* field(QWidget& scope, const char* name) {
    return f2_gui::field<Widget>(&scope, name);
}

inline void click(QWidget* widget) {
    ON04_CHECK(ux02_routes::mouse(widget));
}

inline void nav(Window& window, Page page) {
    ON04_CHECK(ux02_routes::nav(window, page));
}

inline bool isExposed(QWidget* widget) {
    return widget && widget->isVisible() && !widget->visibleRegion().isEmpty() &&
        widget->screen()->availableGeometry().intersects(
            QRect(widget->mapToGlobal(widget->rect().topLeft()), widget->size()));
}

inline QString visibleLabel(QWidget& scope, const char* name) {
    auto* label = field<QLabel>(scope, name);
    if (!isExposed(label) || label->text().isEmpty())
        qFatal("Label %s is inaccessible or empty", name);
    return label->text();
}

inline void clickCell(QTableWidget* grid, int row, int column) {
    auto* item = grid->item(row, column);
    ON04_CHECK(item && !grid->isColumnHidden(column));
    grid->scrollToItem(item, QAbstractItemView::EnsureVisible);
    QTest::qWait(30);
    const auto rect = grid->visualItemRect(item).intersected(grid->viewport()->rect());
    ON04_CHECK(rect.isValid() && grid->itemAt(rect.center()) == item &&
               ux02_routes::hit(grid->viewport(), rect.center()));
    QTest::mouseClick(grid->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
    ON04_CHECK(grid->currentItem() == item);
}

inline int column(QTableWidget* grid, const QString& name) {
    for (int index = 0; index < grid->columnCount(); ++index)
        if (grid->horizontalHeaderItem(index)->text().contains(" " + name + " ·"))
            return index;
    qFatal("Table is missing column %s", qPrintable(name));
}

// This fixture has an actual compiled transitive header. Only the expression
// in that header changes between saturating and wrapping versions.
inline QByteArray header(bool fault) {
    return fault ? "`define ON04_SATURATE_(sum) sum\n" :
        "`define ON04_SATURATE_(sum) (sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum)\n";
}

struct Fixture {
    QString root;
    QString source;
    QString include;
    QString table;
    QString ir;
    QString model;

    Fixture(const QString& base, const QString& files, bool fault)
        : root(base + (fault ? "/wraparound project" : "/normal project")), source(base + "/top.f"), include(base + "/rtl/limits.svh"),
          table(root + "/svut.table.json"), ir(root + "/svut.project.json"), model(root + "/tb/env/dut_rm.sv") {
        write(source, read(files + "/top.f"));
        write(base + "/rtl/inputs.f", read(files + "/rtl/inputs.f"));
        auto rtl = read(files + "/rtl/sat_add13.sv");
        static const QByteArray saturation = "sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum";
        ON04_CHECK(rtl.count(saturation) == 1 && rtl.count("module sat_add13(") == 1);
        rtl.replace(saturation, "`ON04_SATURATE_(sum)");
        rtl.replace("module sat_add13(", "module sat_add13 #(parameter integer REVIEW_TAG = 0) (");
        write(base + "/rtl/sat_add13.sv", "`include \"limits.svh\"\n" + rtl);
        write(include, header(fault));
    }

    QDir archive() const {
        const auto key = sha(QFileInfo(root).canonicalFilePath().toUtf8());
        return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/table-runs/" + key);
    }

    QStringList records() const {
        return archive().entryList({"table-*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    }
};

inline void importProject(Window& window, const Fixture& fixture, Evidence& evidence, const QString& id) {
    f2_gui::driveImport(window, fixture.source, fixture.root, [&](QDialog* setup) {
        f2_gui::text(field<QLineEdit>(*setup, "newProjectPath"), fixture.root);
        auto* details = field<QPlainTextEdit>(*setup, "newProjectImportDetails");
        auto* buttons = setup->findChild<QDialogButtonBox*>();
        ON04_CHECK(buttons);
        auto* commit = buttons->button(QDialogButtonBox::Ok);
        ON04_CHECK(commit);
        click(field<QPushButton>(*setup, "newProjectRecheck"));
        ON04_CHECK(QTest::qWaitFor([&] {
            const auto report = QJsonDocument::fromJson(details->toPlainText().toUtf8()).object();
            return report["ready"] == true && report["output"].toObject()["path"] == fixture.root &&
                commit->isEnabled();
        }, 16000));
        const auto report = json(details->toPlainText().toUtf8());
        const auto ordered = report["source_order"].toArray();
        ON04_CHECK(ordered.size() == 1 && QFileInfo(ordered.first().toString()).fileName() == "sat_add13.sv");
        QSet<QString> fileLists;
        bool reviewedHeader = false;
        for (const auto& value : report["inputs"].toArray()) {
            const auto input = value.toObject();
            if (input["kind"] == "filelist")
                fileLists.insert(QFileInfo(input["path"].toString()).fileName());
            if (input["kind"] == "header" && input["path"] == fixture.include)
                reviewedHeader = input["sha256"] == sha(read(fixture.include));
        }
        const QSet<QString> expectedLists{"top.f", "inputs.f"};
        ON04_CHECK(fileLists == expectedLists && reviewedHeader);
        write(evidence.path(id + "-import.json"), details->toPlainText().toUtf8());
        evidence.capture(*setup, id + "-import");
        evidence.event("import-dual-file-list", {{"fixture", id}, {"compiled-rtl", "sat_add13.sv"},
                       {"file-lists", QJsonArray{"top.f", "inputs.f"}}, {"reviewed-header", "limits.svh"}});
        click(commit);
    });
    window.resize(1480, 970);
    window.move(15, 15);
    const auto ir = json(read(fixture.ir));
    ON04_CHECK(ir["dut"].toObject()["module"] == "sat_add13");
    const auto sources = ir["sources"].toArray();
    ON04_CHECK(std::any_of(sources.cbegin(), sources.cend(),
                          [](const auto& source) { return source.toObject()["kind"] == "header"; }));
}

inline void switchProject(Window& window, const Fixture& fixture, Evidence& evidence, const QString& id) {
    bool selected = false;
    bool sameWindow = false;
    bool driving = false;
    QTimer timer;
    timer.setInterval(30);
    QElapsedTimer elapsed;
    elapsed.start();
    QObject::connect(&timer, &QTimer::timeout, &window, [&] {
        if (elapsed.elapsed() > 24000)
            qFatal("Timed out switching to project %s", qPrintable(id));
        if (driving)
            return;
        QScopedValueRollback guard(driving, true);
        auto* modal = QApplication::activeModalWidget();
        if (auto* picker = qobject_cast<QFileDialog*>(modal); picker && !selected) {
            auto* path = field<QLineEdit>(*picker, "fileNameEdit");
            f2_gui::text(path, fixture.root);
            selected = true;
            QTest::keyClick(path, Qt::Key_Return);
            return;
        }
        if (auto* choice = qobject_cast<QMessageBox*>(modal); choice && selected && !sameWindow) {
            ON04_CHECK(choice->text() == "选择打开方式");
            for (auto* button : choice->buttons())
                if (button->text() == "当前窗口") {
                    sameWindow = true;
                    click(button);
                    return;
                }
            qFatal("No visible current-window project switch");
        }
    });
    timer.start();
    ON04_CHECK(ux02_routes::key(window, Qt::Key_O));
    ON04_CHECK(sameWindow && QTest::qWaitFor([&] {
        return !window.loading() && window.project() == fixture.root;
    }, 16000));
    timer.stop();
    evidence.event("switch-project-using-open-picker", {{"fixture", id}, {"current-window", sameWindow}});
}

inline void refresh(Window& window) {
    click(field<QPushButton>(window, "runHistoryRefresh"));
}

inline void selectRecord(QComboBox* combo, const QString& value) {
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
    if (!cell.isValid() || view->indexAt(cell.center()) != item || !ux02_routes::hit(viewport, cell.center())) {
        const auto pos = viewport->mapToGlobal(cell.center());
        qWarning() << "Combo target" << combo->objectName() << index << cell << item.isValid()
                   << view->isVisible() << viewport->visibleRegion() << pos
                   << QApplication::widgetAt(pos) << QApplication::activePopupWidget()
                   << QApplication::activeModalWidget() << QApplication::focusWidget();
        const auto dir = qEnvironmentVariable("SVUT_ON04_F2_EVIDENCE");
        if (!dir.isEmpty()) combo->window()->grab().save(dir + "/popup-interrupted.png");
    }
    ON04_CHECK(cell.isValid() && view->indexAt(cell.center()) == item && ux02_routes::hit(viewport, cell.center()));
    QTest::mouseMove(viewport, cell.center());
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, cell.center());
    ON04_CHECK(QTest::qWaitFor([&] {
        return !view->isVisible() && !QApplication::activePopupWidget() && combo->currentData().toString() == value;
    }, 3000));
}

inline void initialize(const QTemporaryDir& temp) {
    for (const auto* name : {"HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"}) {
        const auto folder = temp.filePath(name);
        ON04_CHECK(QDir().mkpath(folder) &&
                   QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner) &&
                   qputenv(name, QFile::encodeName(folder)));
    }
    if (qgetenv("QT_QPA_PLATFORM") == "offscreen") {
        const auto screen = temp.filePath("screen.json");
        write(screen, R"json({"synchronousWindowSystemEvents":true,"windowFrameMargins":false,"screens":[{"name":"ON04","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json");
        ON04_CHECK(qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" + QFile::encodeName(screen)));
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.filePath("prefs"));
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
}
} // namespace on04_f2
