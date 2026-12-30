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
    // D10 full VCD SHA-256, keyed by exact run-relative filename.
    // Never reuse a legacy/sampled .usdb fingerprint as a full hash.
    QHash<QString,QByteArray> fullVcds;
    // D05 full original run/task-scoped artifact receipts, never minted on selection.
    QHash<QString,nlohmann::json> waveJumpSources;
};

struct RunHistoryEntry {
    RunSummary summary;
    QString at,state,command,tail,revision,evidenceRevision;
    SourceSnapshot source;
    nlohmann::json trustIdentity; // optional versioned U04 launch/finish evidence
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
nlohmann::json triageHistoryManifest(const RunHistoryEntry& entry);
RunHistoryPage readRunHistory(const QString& root,int limit=32);
// Exact persisted history record only; no session fallback or ambiguous path.
QString historyRecordPath(const QString& root,const QString& runId);
QString computeSimDatabaseFingerprint(const QString& simDir);
QByteArray computeWaveFingerprint(const QString& wavePath);
QString scopedVcdRelative(const QString& directory,const RunPair&);
QString scopedVcdPath(const QString& root,const QString& directory,const RunPair&);
QByteArray captureFullVcdDigest(const QString& root,const QString& directory,const RunPair&,qint64 byteLimit);
// Returns only a path candidate with an original full digest and original log
// digest. D10 worker must rehash the bytes before publishing the waveform.
QString historyVcdPath(const QString& root,const RunHistoryEntry&,const RunPair&);
// Safe canonical task log path, independently of the bounded text preview.
QString historyEventLogPath(const QString& root,const RunHistoryEntry&,const RunPair&);
HistoryEvidence verifyHistoryEvidence(const QString& root,const RunHistoryEntry&,
                                      const RunPair&,bool includeWave=false);
// Explicit selected-task audit of original stable raw bytes, not the writable
// history claim. Callers displaying a protected current result must use this
// or the independently verified grouped triage path.
std::optional<judge::Outcome> revalidateHistoryTask(const QString& root,const RunHistoryEntry&,const RunPair&,
                                                      audit::Result* observed=nullptr);

}
