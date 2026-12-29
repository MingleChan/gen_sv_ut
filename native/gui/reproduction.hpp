#pragma once
#include "gui/run_summary.hpp"
#include <memory>

namespace svut::desktop {
// Only compare immutable observations. Never replay the stored command or environment.
struct SourceSnapshot {
    QString state, make, inputs, options, profile, problem;
    QString difference(const SourceSnapshot& current) const;
    bool usable() const;
};

struct HistoryIntent {
    QString parent, transactions;
    RunPair pair;
    SourceSnapshot original;
    bool exact=false;
    SourceSnapshot hotExpected; // E08 stable current-disk guard, independent of the original failure
    QString hotKey;            // nonempty only for explicit hot rerun
};

struct HistoryGroupIntent {
    QString parent, transactions;
    QList<RunPair> pairs;
    SourceSnapshot original;
    // Frozen manifest and selected group, reverified at the actual start.
    nlohmann::json manifest, selectedGroup;
    std::shared_ptr<void> manifestReadGuard; // Windows deny write/delete while group is active
    std::string manifestIdentity; // frozen filesystem identity, checked at every child launch
    QString maxQualification, launchQualification; // effective parent ceiling and frozen actual request
};

SourceSnapshot captureSource(const QString& root,const QString& profile);
QString runProfile(const QString& mode,bool wave,bool coverage);
} // namespace svut::desktop
