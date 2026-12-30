#pragma once
#include "third_party/json.hpp"
#include <QDateTime>
#include <QStringList>
#include <QTemporaryDir>

namespace svut::desktop {
// Original CLI facts and current applicability are separate. A missing count
// is -1, including tool errors where no comparison receipt was collected.
struct TableReceipt {
    QString id,path,parentId,seed,wavePath; // parentId is a verified retest link
    QString execution,audit,qualification,status,summary,firstIssue,problem;
    QStringList staleReasons,uncheckedFields,observedPaths;
    QDateTime finished;
    qint64 required=-1,checked=-1,missed=-1,different=-1,unknown=-1;
    nlohmann::json result,table;
    bool verified() const {return !id.isEmpty()&&problem.isEmpty()&&!status.isEmpty();}
    bool current() const {return verified()&&staleReasons.isEmpty();}
};

// Optional, exact byte snapshots for a pinned retest. The project IR on
// disk may legitimately predate an implementation-only private snapshot.
struct TableInputs {
    std::string irBytes,tableBytes,baseIrSha;
    nlohmann::json retest;
    int retestDepth=0;
};
inline constexpr int tableRetestDepthLimit=16;
// Return the exact implementation-only delta, or reject any other change.
nlohmann::json tableRetestChanges(const nlohmann::json& parent,const nlohmann::json& child);
TableReceipt inspectTableReceipt(const QString& root,const QString& id,TableInputs& inputs);
QStringList tableReceiptIds(const QString& root,int limit=32);
TableReceipt readTableReceipt(const QString& root,const QString& id);

// One private, initially empty --evidence directory per real CLI invocation.
// Publishing never replaces a previous run, even for byte-identical inputs.
class TableRecording {
public:
    TableRecording(const QString& root,const std::string& irBytes,QByteArray inputs,QString parentId={});
    QString evidencePath() const {return staging.path();}
    TableReceipt finish(const QByteArray& output,int exitCode);
    TableReceipt finish(const QByteArray& output,int exitCode,const nlohmann::json& retest);
private:
    const QString project,parent;
    const std::string irRaw;
    const QByteArray tableRaw;
    QTemporaryDir staging;
};
}
