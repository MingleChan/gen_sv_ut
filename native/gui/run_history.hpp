#pragma once
#include "gui/run_summary.hpp"
#include "gui/reproduction.hpp"
#include <QByteArray>
#include <QHash>
#include <QStringList>

namespace svut::desktop {

// Every fingerprint applies solely to the isolated directory from this
// producing run (not to the latest same-named output in sim/log or sim/wave).
struct RunEvidenceProof {
    QString directory, database;
    QHash<QString,QByteArray> logs, waves;
};

struct RunHistoryEntry {
    RunSummary summary;
    QString at,state,command,tail,revision,evidenceRevision;
    SourceSnapshot source;
    QString retryMode,retryDifference;
    int exitCode=-1;
    RunEvidenceProof proof;
    QString projectKey;  // Canonical-path digest, not a persisted private path.
    bool sessionOnly=false;
};

struct RunHistoryPage {
    QList<RunHistoryEntry> entries;
    int total=0, skipped=0;
    QStringList skipReasons;
};

struct HistoryEvidence {
    QByteArray bytes;
    QString logPath,wavePath,logProblem,waveProblem;
};

bool persistRunHistory(const QString& root, RunHistoryEntry entry);
RunHistoryPage readRunHistory(const QString& root,int limit=32);
QString computeSimDatabaseFingerprint(const QString& simDir);
QByteArray computeWaveFingerprint(const QString& wavePath);
HistoryEvidence verifyHistoryEvidence(const QString& root,const RunHistoryEntry&,
                                      const RunPair&,bool includeWave=false);
}
