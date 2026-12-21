#pragma once
#include "core/workbench.hpp"
#include <QJsonObject>
#include <memory>
#include <functional>
#include <QWidget>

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
private:
    void describe();
};

// Presentation only. The caller owns the review session and all disk operations.
class ReviewPane final : public QWidget {
public:
    explicit ReviewPane(QWidget* parent=nullptr);
    ~ReviewPane() override;
    void showPending(std::shared_ptr<Pending>);
    void showStatus(const QString& title,const QString& message,bool regen=false);
    void markStale(const QString&);
    void setApplying();
    void setBlocked(bool);
    void setJumpInputVisible(bool);
    void refreshTheme();
    bool approved() const;
    std::function<void()> onApply,onCancel,onRegenerate,onJumpInput;
protected:
    void resizeEvent(QResizeEvent*) override;
    void showEvent(QShowEvent*) override;
    bool event(QEvent*) override;
    bool eventFilter(QObject*,QEvent*) override;
private:
    struct View;
    std::unique_ptr<View> view;
    void reflow();
    void trackTheme();
    void queueTheme();
};
}
