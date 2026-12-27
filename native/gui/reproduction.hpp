#pragma once
#include "gui/run_summary.hpp"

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
};

SourceSnapshot captureSource(const QString& root,const QString& profile);
QString runProfile(const QString& mode,bool wave,bool coverage);
} // namespace svut::desktop
