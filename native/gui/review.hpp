#pragma once
#include "core/workbench.hpp"
#include <QJsonObject>
#include <memory>

class QWidget;
namespace svut::desktop {
struct Recovery {
    std::filesystem::path backup;
    Images originals, expected;
    QStringList shared;
};

struct DiffLine {
    int oldLine=0, newLine=0; // Zero leaves the corresponding column blank.
};
QList<DiffLine> diffLineNumbers(QStringView text);

struct FileDiff {
    QString name, kind, text;
    int added=0, removed=0;
};

struct Pending {
    enum Kind { Patch, Restore, Resolve } kind=Patch;
    ProjectTree tree;
    QJsonObject data;
    QStringList warnings, shared;
    QString conflicts;
    QList<FileDiff> files;
    std::shared_ptr<Recovery> undo;

    explicit Pending(const std::filesystem::path& root):tree(root) {}
    void prepare(const EditRequest& request);
    void restore(const Recovery& previous);
    bool review(QWidget* owner) const;
private:
    void describe();
};
}
