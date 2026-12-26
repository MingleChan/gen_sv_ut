#include "gui/window.hpp"
#include "gui/editor.hpp"
#include "gui/table_widths.hpp"
#include "gui/run_history.hpp"
#include <QtWidgets>
#include <QTest>
#include <algorithm>

#define CHECK(c) do { if (!(c)) { qCritical() << "CHECK FAILED at line" << __LINE__ << ":" << #c; return 1; } } while (false)
using namespace svut::desktop;

namespace {

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

void settle(QApplication& app, int ms = 45) {
    app.processEvents();
    QTest::qWait(ms);
    app.processEvents();
}

struct TableReport {
    QString name;
    int viewportW = 0;
    int totalColW = 0;
    int hScrollMax = 0;
    QList<int> colWidths;
    QList<int> fixedCols;
};

QHeaderView* headerOf(QAbstractItemView* view) {
    if (auto* t = qobject_cast<QTableView*>(view)) return t->horizontalHeader();
    if (auto* tr = qobject_cast<QTreeView*>(view)) return tr->header();
    return nullptr;
}

QList<QAbstractItemView*> visibleTables(QWidget& root) {
    QList<QAbstractItemView*> out;
    for (auto* v : root.findChildren<QAbstractItemView*>()) {
        if (!v->isVisibleTo(&root)) continue;
        if (qobject_cast<QListWidget*>(v) || qobject_cast<QListView*>(v)) continue;
        if (!headerOf(v)) continue;
        // Skip internal Qt header/combo popups or uninitialized empty views without columns.
        if (headerOf(v)->count() == 0) continue;
        out << v;
    }
    return out;
}

TableReport inspectTable(QAbstractItemView* view) {
    TableReport r;
    r.name = view->objectName().isEmpty() ? view->accessibleName() : view->objectName();
    r.viewportW = view->viewport()->width();
    r.hScrollMax = view->horizontalScrollBar()->maximum();
    if (auto* h = headerOf(view)) {
        for (int c = 0; c < h->count(); ++c) {
            if (h->isSectionHidden(c)) continue;
            const int w = h->sectionSize(c);
            r.colWidths << w;
            r.totalColW += w;
            if (h->sectionResizeMode(c) == QHeaderView::Fixed) r.fixedCols << c;
        }
    }
    return r;
}

QStringList findOverlaps(QWidget& root) {
    QStringList issues;
    QList<QWidget*> all = root.findChildren<QWidget*>();
    all.prepend(&root);
    for (auto* container : all) {
        if (!container->isVisibleTo(&root)) continue;
        if (qobject_cast<QStackedWidget*>(container) || qobject_cast<QTabWidget*>(container) ||
            qobject_cast<QScrollBar*>(container) || qobject_cast<QAbstractItemView*>(container))
            continue;
        auto* lay = container->layout();
        auto* split = qobject_cast<QSplitter*>(container);
        if (!lay && !split) continue;
        QList<QWidget*> kids;
        if (split) {
            for (int i = 0; i < split->count(); ++i) {
                if (auto* w = split->widget(i); w && w->isVisibleTo(&root) && w->width() > 0 && w->height() > 0)
                    kids << w;
            }
        } else {
            for (int i = 0; i < lay->count(); ++i) {
                if (auto* w = lay->itemAt(i)->widget(); w && w->isVisibleTo(&root) && w->width() > 0 && w->height() > 0)
                    kids << w;
            }
        }
        for (int i = 0; i < kids.size(); ++i) {
            const QRect ri(kids[i]->mapTo(&root, QPoint()), kids[i]->size());
            for (int j = i + 1; j < kids.size(); ++j) {
                const QRect rj(kids[j]->mapTo(&root, QPoint()), kids[j]->size());
                const QRect inter = ri.intersected(rj);
                if (inter.width() > 1 && inter.height() > 1) {
                    issues << QString("OVERLAP in %1: %2 %3x%4@(%5,%6) vs %7 %8x%9@(%10,%11)")
                                  .arg(container->objectName())
                                  .arg(kids[i]->objectName()).arg(ri.width()).arg(ri.height()).arg(ri.x()).arg(ri.y())
                                  .arg(kids[j]->objectName()).arg(rj.width()).arg(rj.height()).arg(rj.x()).arg(rj.y());
                }
            }
        }
    }
    return issues;
}

void dumpPage(QApplication& app, Window& w, const QString& label) {
    settle(app, 50);
    qInfo().noquote() << "=== PAGE" << label << "win=" << w.size() << "===";
    for (auto* v : visibleTables(w)) {
        const auto r = inspectTable(v);
        qInfo().noquote() << "  TABLE" << r.name << "vpW=" << r.viewportW
                          << "sumW=" << r.totalColW << "diff=" << (r.totalColW - r.viewportW)
                          << "hScroll=" << r.hScrollMax << "fixedCols=" << r.fixedCols
                          << "cols=" << r.colWidths;
    }
    for (auto* sa : w.findChildren<QScrollArea*>()) {
        if (!sa->isVisibleTo(&w)) continue;
        const int vmax = sa->verticalScrollBar()->maximum();
        const int hmax = sa->horizontalScrollBar()->maximum();
        const QSize hint = sa->widget() ? sa->widget()->sizeHint() : QSize();
        qInfo().noquote() << "  SCROLL" << sa->objectName()
                          << "vp=" << sa->viewport()->size()
                          << "hint=" << hint
                          << "vMax=" << vmax << "hMax=" << hmax;
    }
    for (const auto& o : findOverlaps(w)) qInfo().noquote() << "  " << o;
}

} // namespace

int main(int argc, char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
#ifdef Q_OS_UNIX
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(tmp.filePath("prefs")));
    qputenv("XDG_DATA_HOME", QFile::encodeName(tmp.filePath("data")));
#endif
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, tmp.filePath("prefs"));
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.filePath("prefs"));

    QApplication app(argc, argv);
    const auto args = app.arguments();
    const bool probe = args.contains("--probe");
    CHECK(args.size() >= 3);

    const auto root = tmp.filePath("demo_alu_proj");
    CHECK(QProcess::execute(args[1], {"-f", args[2], "-o", root}) == 0);

    const QString rmAdd =
        "virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);\n"
        "    exp_txn = init_exp_from_in(in_txn);\n"
        "    {exp_txn.carry_o, exp_txn.result_o} = {1'b0, in_txn.data_a_i} + {1'b0, in_txn.data_b_i};\n"
        "    exp_txn.check_result_o = 1'b1;\n"
        "    exp_txn.check_carry_o = 1'b1;\n"
        "endfunction\n";
    const QJsonObject gui{
        {"draft", true},
        {"in_cond", "valid_i"},
        {"instrs", QJsonArray{
            QJsonObject{{"name", "ADD"}, {"beats", "1"}, {"cond", "valid_i && !opcode_i"}, {"lat", "2"}},
            QJsonObject{{"name", "XOR"}, {"beats", "1"}, {"cond", "valid_i && opcode_i"}, {"lat", "2"}}}},
        {"stim", QJsonArray{
            QJsonObject{{"sig", "data_a_i"}, {"typ", "inside"}, {"val", "[0:127]"}},
            QJsonObject{{"sig", "valid_i"}, {"typ", "dist"}, {"val", "0:50, 1:50"}}}},
        {"cases", QJsonArray{
            QJsonObject{{"name", "add_smoke"}, {"kind", "ADD"}, {"rm_code", rmAdd},
                        {"custom", QJsonArray{QJsonObject{{"sig", "data_a_i"}, {"val", "16'h00ff"}}}}},
            QJsonObject{{"name", "xor_mask"}, {"kind", "XOR"}, {"rm_code", rmAdd}}}},
        {"run", QJsonObject{{"case", "tc_add_smoke"}, {"seed", "101"}, {"txn_num", "100"}}}
    };
    CHECK(writeFile(root + "/ut_gui_config.json", QJsonDocument(QJsonObject{{"gui", gui}}).toJson()));

    RunHistoryEntry hist;
    hist.at = "2026-12-25T00:00:00.000Z";
    hist.state = "完成";
    hist.command = "make regress";
    hist.exitCode = 0;
    hist.summary.request.runId = "run-001";
    hist.summary.request.kind = RunKind::Regression;
    hist.summary.request.pairs = {{"tc_sanity", "101"}, {"tc_add_smoke", "102"}};
    hist.summary.counts.applicable = true;
    hist.summary.counts.collected = true;
    hist.summary.counts.tasks = 2;
    hist.summary.counts.completed = 2;
    hist.summary.counts.passed = 1;
    hist.summary.counts.unpassed = 1;
    RunTask t1;
    t1.pair = {"tc_sanity", "101"};
    t1.state = TaskState::Passed;
    RunTask t2;
    t2.pair = {"tc_add_smoke", "102"};
    t2.state = TaskState::Failed;
    hist.summary.tasks = {t1, t2};
    persistRunHistory(root, hist);

    Window w;
    w.show();
    w.openProject(root);
    CHECK(QTest::qWaitFor([&] { return !w.loading(); }, 10000) && w.project() == root);

    const QList<QPair<Page, QString>> allPages{
        {Overview, "Overview"}, {Parameters, "Parameters"}, {Ports, "Ports"},
        {Instructions, "Instructions"}, {Stimulus, "Stimulus"},
        {Cases, "Cases"}, {Regression, "Regression"}, {History, "History"}, {Review, "Review"}
    };

    auto openPage = [&](Page page) {
        w.selectPage(page);
        if (page == Review) {
            (void)QTest::qWaitFor([&] {
                auto* tbl = w.findChild<QTableWidget*>("reviewTable");
                return tbl && tbl->isVisible() && tbl->rowCount() > 0;
            }, 5000);
        }
        settle(app, 55);
    };

    if (probe) {
        for (const auto& sz : QList<QSize>{{1480, 900}, {1024, 700}, {800, 560}, {1920, 1080}}) {
            w.resize(sz);
            settle(app, 60);
            for (const auto& [page, name] : allPages) {
                openPage(page);
                dumpPage(app, w, name);
            }
        }
        return 0;
    }

    // -----------------------------------------------------------------------
    // Acceptance 1 & 3: Default window size (1480x900) — zero scrollbars on
    // cards, zero Fixed table columns, zero horizontal table overflow, and
    // dynamic column width adaptation when resizing wider/narrower.
    // -----------------------------------------------------------------------
    const QSize defaultSize(1480, 900);
    w.resize(defaultSize);
    settle(app, 60);

    for (const auto& [page, name] : allPages) {
        openPage(page);

        auto verifyCurrentView = [&](const QString& tag) -> bool {
            // 1. No overlapping cards/widgets
            const auto overlaps = findOverlaps(w);
            if (!overlaps.isEmpty()) {
                qCritical().noquote() << "Overlaps on" << tag << "at" << w.size() << ":" << overlaps;
                return false;
            }
            // 2. Every visible card scroll area needs zero scrollbar dragging at default size
            for (auto* sa : w.findChildren<QScrollArea*>()) {
                if (!sa->isVisibleTo(&w)) continue;
                const int vmax = sa->verticalScrollBar()->maximum();
                const int hmax = sa->horizontalScrollBar()->maximum();
                if (vmax > 0 || hmax > 0) {
                    qCritical().noquote() << "Scroll bar needed on" << tag << sa->objectName()
                                          << "vp=" << sa->viewport()->size()
                                          << "vMax=" << vmax << "hMax=" << hmax;
                    return false;
                }
            }
            // 3. Every visible table has zero Fixed columns, zero hScroll, and fills viewport cleanly
            const auto tables = visibleTables(w);
            QHash<QAbstractItemView*, TableReport> before;
            for (auto* v : tables) {
                const auto r = inspectTable(v);
                before.insert(v, r);
                if (!r.fixedCols.isEmpty()) {
                    qCritical().noquote() << "Fixed column(s) on" << tag << r.name << r.fixedCols;
                    return false;
                }
                if (r.hScrollMax > 0) {
                    qCritical().noquote() << "Horizontal scroll on" << tag << r.name
                                          << "vpW=" << r.viewportW << "sumW=" << r.totalColW
                                          << "hScroll=" << r.hScrollMax << "cols=" << r.colWidths;
                    return false;
                }
                if (qAbs(r.totalColW - r.viewportW) > 2) {
                    qCritical().noquote() << "Table does not fill viewport on" << tag << r.name
                                          << "vpW=" << r.viewportW << "sumW=" << r.totalColW;
                    return false;
                }
            }
            // 4. Resize wider (+320px) and verify columns dynamically adapt
            if (!tables.isEmpty()) {
                w.resize(1800, 960);
                settle(app, 60);
                for (auto* v : tables) {
                    if (!v->isVisibleTo(&w)) continue;
                    const auto b = before.value(v);
                    const auto a = inspectTable(v);
                    if (a.viewportW > b.viewportW + 20) {
                        if (qAbs(a.totalColW - a.viewportW) > 2 || a.totalColW <= b.totalColW + 15) {
                            qCritical().noquote() << "Table failed to grow on" << tag << a.name
                                                  << "before:" << b.viewportW << b.colWidths
                                                  << "after:" << a.viewportW << a.colWidths;
                            return false;
                        }
                        if (a.name == "runHistoryList") {
                            int grownCols = 0;
                            for (int i = 0; i < qMin(a.colWidths.size(), b.colWidths.size()); ++i)
                                if (a.colWidths.at(i) > b.colWidths.at(i)) ++grownCols;
                            if (grownCols < 8) {
                                qCritical().noquote() << "runHistoryList columns did not scale proportionally:"
                                                      << "before=" << b.colWidths << "after=" << a.colWidths;
                                return false;
                            }
                        }
                    }
                }
                // Restore default size and verify tables shrink back cleanly
                w.resize(defaultSize);
                settle(app, 60);
                for (auto* v : tables) {
                    if (!v->isVisibleTo(&w)) continue;
                    const auto a = inspectTable(v);
                    if (qAbs(a.totalColW - a.viewportW) > 2 || a.hScrollMax > 0) {
                        qCritical().noquote() << "Table failed to shrink cleanly back on" << tag << a.name
                                              << "vpW=" << a.viewportW << "sumW=" << a.totalColW
                                              << "hScroll=" << a.hScrollMax;
                        return false;
                    }
                }
            }
            return true;
        };

        CHECK(verifyCurrentView(name));

        if (page == Cases) {
            if (auto* tbl = w.findChild<QTableView*>("workingTable")) {
                tbl->selectRow(1);
                settle(app, 40);
            }
            if (auto* btn = w.findChild<QPushButton*>("caseTabValues")) {
                btn->click();
                settle(app, 55);
                CHECK(verifyCurrentView("Cases(CustomSignals)"));
            }
            if (auto* btn = w.findChild<QPushButton*>("caseTabPreview")) {
                btn->click();
                settle(app, 40);
            }
        }
        if (page == History) {
            if (auto* tabs = w.findChild<QTabWidget*>("runHistoryTabs"); tabs && tabs->count() > 1) {
                tabs->setCurrentIndex(1);
                settle(app, 55);
                CHECK(verifyCurrentView("History(Comparison)"));
                tabs->setCurrentIndex(0);
                settle(app, 30);
            }
        }
    }

    // -----------------------------------------------------------------------
    // Acceptance 2: Resize across wide, tall, medium, and narrow breakpoints
    // with ZERO card overlap and dynamic vertical card expansion (no fixed-height
    // dead whitespace in Parameters / Cases RM / Instructions candidates).
    // -----------------------------------------------------------------------
    for (const auto& sz : QList<QSize>{{1920, 1080}, {1280, 760}, {1024, 700}, {800, 560}, {1480, 900}}) {
        w.resize(sz);
        settle(app, 55);
        for (const auto& [page, name] : allPages) {
            openPage(page);
            const auto overlaps = findOverlaps(w);
            if (!overlaps.isEmpty()) {
                qCritical().noquote() << "Overlap at" << sz << "on" << name << ":" << overlaps;
                return 1;
            }
        }
    }

    // Verify Parameters RTL code card grows vertically when window grows taller (no fixed 232px gap).
    openPage(Parameters);
    w.resize(1480, 900);
    settle(app, 50);
    auto* paramCode = w.findChild<QPlainTextEdit*>("parameterRtlCode");
    CHECK(paramCode && paramCode->isVisible());
    const int paramH900 = paramCode->height();
    w.resize(1480, 1120);
    settle(app, 50);
    const int paramH1120 = paramCode->height();
    CHECK(paramH1120 > paramH900 + 120);

    // Verify Cases RM preview grows vertically when window grows taller (no fixed 237px gap).
    openPage(Cases);
    w.resize(1480, 900);
    settle(app, 50);
    auto* rmCode = w.findChild<QPlainTextEdit*>("caseRmCode");
    if (!rmCode) {
        for (auto* ed : w.findChildren<QPlainTextEdit*>())
            if (ed->isVisibleTo(&w)) { rmCode = ed; break; }
    }
    CHECK(rmCode && rmCode->isVisible());
    const int rmH900 = rmCode->height();
    w.resize(1480, 1120);
    settle(app, 50);
    const int rmH1120 = rmCode->height();
    CHECK(rmH1120 > rmH900 + 120);

    // Verify Run page Swiss grid alignment holds cleanly at default 1480x900.
    openPage(Regression);
    w.resize(defaultSize);
    settle(app, 60);
    auto* singleCard = w.findChild<QWidget*>("runSingleCard");
    auto* regCard = w.findChild<QWidget*>("runRegressionCard");
    auto* consoleCard = w.findChild<QWidget*>("runConsoleCard");
    auto* resultsCanvas = w.findChild<QWidget*>("runResultsCanvas");
    auto* outputCanvas = w.findChild<QWidget*>("runOutputCanvas");
    CHECK(singleCard && regCard && consoleCard && resultsCanvas && outputCanvas);
    const auto mapRect = [&](QWidget* x) { return QRect(x->mapTo(&w, QPoint()), x->size()); };
    const auto rSingle = mapRect(singleCard), rReg = mapRect(regCard), rConsole = mapRect(consoleCard),
               rRes = mapRect(resultsCanvas), rOut = mapRect(outputCanvas);
    CHECK(qAbs(rSingle.height() - rReg.height()) <= 2);
    CHECK(qAbs(rReg.bottom() - rRes.bottom()) <= 2);
    CHECK(qAbs(rConsole.left() - rSingle.left()) <= 2);
    CHECK(qAbs(rConsole.right() - rOut.right()) <= 2);

    qInfo() << "layout_responsive acceptance PASSED";
    return 0;
}
