#pragma once
#include <QString>
#include <functional>
class QWidget;
namespace svut::desktop {
struct ShrinkSelection {
    QString run,task,testcase,seed;
    // Only populate bundle/layoutSha from immutable original receipt
    // evidence, never by scanning a same-name/seed current file.
    QString bundle,layoutSha,problem;
    bool bound() const {return !run.isEmpty()&&!task.isEmpty();}
    QString key() const {return bound()?run+"/"+task:QString{};}
};
// Non-modal read-only authored-plan review and explicit bounded actual CLI
// run. The owner can guard current project/draft state and run exclusivity.
void showSequenceShrink(QWidget* owner,const QString& project,const QString& cli,
    std::function<bool()> ready={},std::function<void(bool)> busy={},const ShrinkSelection& selection={});
}
