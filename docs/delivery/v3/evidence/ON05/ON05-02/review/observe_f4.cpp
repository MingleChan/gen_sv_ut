#include "gui/run_summary.hpp"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
using namespace svut::desktop;

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    QFile entry(QString::fromLocal8Bit(argv[1])), log(QString::fromLocal8Bit(argv[2]));
    if (!entry.open(QIODevice::ReadOnly) || !log.open(QIODevice::ReadOnly)) return 3;
    const auto history = QJsonDocument::fromJson(entry.readAll()).object();
    const QString mode = QString::fromLocal8Bit(argv[3]);
    RunRequest request;
    request.kind = RunKind::Single;
    request.runId = history["runId"].toString();
    request.testcase = history["testcase"].toString();
    request.seed = history["seed"].toString();
    request.target = "all";
    RunLedger ledger;
    ledger.begin(request);
    ledger.beginSegment(true, true);
    int events = 0, hints = 0;
    while (!log.atEnd()) {
        const QString line = QString::fromUtf8(log.readLine()).trimmed();
        if (line.startsWith("[SVUT_EVENT_V2] ")) ++events;
        if (line.startsWith("[TB_TOP] Runtime override")) {
            ++hints;
            if (mode == "cancel-without-override") continue;
        }
        ledger.observeLine(line);
    }
    const bool stop = mode.startsWith("cancel");
    ledger.finish(stop ? ProcessDisposition::Stopped : ProcessDisposition::Success, {}, 150);
    const auto& result = ledger.summary();
    const auto& task = result.tasks.first();
    const auto judgment = *result.judgment;
    QTextStream(stdout) << mode << " events=" << events << " override-lines=" << hints
        << " started=" << task.started << " pair=" << taskStateKey(task.state)
        << " completed=" << result.counts.completed << " stopped=" << result.counts.stopped
        << " unknown=" << result.counts.unknown << " audit=" << QString::fromStdString(judgment.audit)
        << " formal=" << judgment.formal_pass() << '\n';
    return task.started ? 0 : 1;
}
