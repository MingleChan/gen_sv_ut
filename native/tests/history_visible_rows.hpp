#pragma once

#include "ux02_visible_routes.hpp"

namespace history_ui {
// The width of visualItemRect covers off-screen columns as well. Use the
// actual first column when possible and intersect it with the viewport
// before translating into the enclosing history and evidence scroll areas.
inline bool pick(QTreeWidget* tree, QTreeWidgetItem* row) {
    if (!tree || !row || !tree->isVisible() || !tree->isEnabled()) return false;
    const auto model = tree->indexFromItem(row);
    if (!model.isValid()) return false;
    const QPersistentModelIndex pinned(model);
    QPoint point;
    const bool exposed = QTest::qWaitFor([&] {
        if (!pinned.isValid()) return false;
        tree->scrollToItem(row, QAbstractItemView::PositionAtCenter);
        auto* view = tree->viewport();
        auto r = tree->visualRect(pinned).intersected(view->rect());
        if (r.isEmpty()) r = tree->visualItemRect(row).intersected(view->rect());
        if (r.isEmpty()) return false;
        for (auto* parent = tree->parentWidget(); parent; parent = parent->parentWidget()) {
            if (auto* scroll = qobject_cast<QScrollArea*>(parent)) {
                const auto p = view->mapTo(scroll->widget(), r.center());
                scroll->ensureVisible(p.x(), p.y(), 2, r.height() / 2 + 2);
            }
        }
        point = r.center();
        return tree->itemAt(point) == row && ux02_routes::hit(view, point);
    }, 3000);
    if (!exposed) {
        qWarning() << "History row is inaccessible" << tree->objectName() << pinned.row()
                   << tree->viewport()->visibleRegion() << point << tree->viewport()->rect();
        return false;
    }
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    return pinned.isValid() && tree->currentItem() == row;
}

inline bool tab(QTabWidget* tabs, int index) {
    if (!tabs || !tabs->isTabVisible(index) || !tabs->isTabEnabled(index)) return false;
    auto* bar = tabs->tabBar();
    const auto exposed = QTest::qWaitFor([&] {
        for (auto* p = bar->parentWidget(); p; p = p->parentWidget())
            if (auto* s = qobject_cast<QScrollArea*>(p)) s->ensureWidgetVisible(bar, 3, 4);
        const auto pt = bar->tabRect(index).center();
        return bar->tabAt(pt) == index && ux02_routes::hit(bar, pt);
    }, 2000);
    if (!exposed) return false;
    QTest::mouseClick(bar, Qt::LeftButton, {}, bar->tabRect(index).center());
    return tabs->currentIndex() == index;
}
} // namespace history_ui
