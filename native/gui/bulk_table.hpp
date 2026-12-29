#pragma once
#include <QAbstractItemModel>
#include <QWidget>
#include <QStringList>
#include <functional>
#include <memory>

class QTableView;

namespace svut::desktop::bulk {
struct Cell {int row=0,column=0; QString value;};
struct Patch {QList<Cell> cells; QString error;};
struct Matrix {QList<QStringList> rows; QString error;};
Matrix parseTsv(QString clipboard);
// A single selected cell is an anchor. A larger selection must be one
// unambiguous rectangle exactly matching the incoming shape.
Patch planPaste(const QAbstractItemModel& model,const QModelIndexList& selected,
                const QModelIndex& current,const Matrix& clipboard);
QString copyRectangle(const QAbstractItemModel& model,const QModelIndexList& selected,
                      const QModelIndex& current,QString& error);

class ScenarioTable final : public QWidget {
public:
    using Commit=std::function<bool(const QString& snapshot,const QString& candidate)>;
    using Report=std::function<void(const QString&)>;
    ScenarioTable(QStringList keys,Commit commit,Report report,
                  std::function<void()> undo,std::function<void()> redo,QWidget* parent=nullptr);
    ~ScenarioTable() override;
    void setSource(const QString& text);
    void setWritable(bool writable);
    void paste();
    void copy();
    bool focused() const;
    // Physical source line and exact column key, never display order or
    // an English exception substring. Keep the original rectangle selected.
    int fieldColumn(const QString& field) const;
    bool focusCell(unsigned sourceLine,const QString& field);
    void clearError();
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}
