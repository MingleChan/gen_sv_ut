#pragma once
#include <QtWidgets>
#include <algorithm>
#include <functional>

namespace svut::desktop {

// Bounded contents measurement. Resizes only redistribute cached widths,
// never loop over the model. Locking a column represents an explicit gesture.
class TableWidths final : public QObject {
public:
    static TableWidths* attach(QAbstractItemView* view,QHeaderView* header,bool shared=false,bool dynamicVisibility=false) {
        auto* widths=new TableWidths(view,header,shared,dynamicVisibility);
        widths->setObjectName("svut-table-width-policy");
        return widths;
    }
    static TableWidths* lookup(QAbstractItemView* view) {
        auto* entry=view->findChild<QObject*>("svut-table-width-policy",Qt::FindDirectChildrenOnly);
        return dynamic_cast<TableWidths*>(entry);
    }
    void refresh() { queue(true); }
    void configure(QString id,QStringList keys,bool narrow,const QHash<QString,int>& /*initial*/={}) {
        const auto next=QString("layout/v3/columns/%1/%2").arg(id,narrow?"narrow":"wide");
        const bool changed=next!=scope || keys!=columns;
        if (changed) {
            scope=next;
            columns=std::move(keys);
            fixed.clear();
            const QSettings settings("SVUT","Studio");
            if (settings.contains(scope)) {
                const auto saved=settings.value(scope).toMap();
                for (const auto& key:columns) {
                    bool ok=false;
                    const int value=saved.value(key).toInt(&ok);
                    if (ok && value>=24 && value<=3000) fixed[key]=value;
                }
            }
            measured.clear();
            if (!shared) restoreLayout();
        }
        queue(changed);
    }
    bool adjusting() const {return resizing;}
    int fixedWidth(int index,int fallback) const {
        return fixed.value(columns.value(index),fallback);
    }
    void adaptOne(int index) {
        if (index<0 || index>=columns.size()) return;
        fixed.remove(columns.at(index));
        persist();
        queue(true);
    }
    void adaptAll() {
        fixed.clear();
        persist();
        queue(true);
    }
    void addSizeActions(QMenu* menu,int selected) {
        auto* fit=menu->addAction(tr("适应此列"),this,[this,selected]{adaptOne(selected);});
        fit->setEnabled(selected>=0 && selected<columns.size());
        menu->addAction(tr("适应全部"),this,&TableWidths::adaptAll);
    }
protected:
    bool eventFilter(QObject* owner,QEvent* event) override {
        if (owner==header->viewport()) {
            if (event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseButtonDblClick) {
                const auto* mouse=static_cast<QMouseEvent*>(event);
                if (mouse->button()==Qt::LeftButton) {
                    const int x=mouse->position().toPoint().x();
                    const int column=boundary(x);
                    if (event->type()==QEvent::MouseButtonDblClick && column>=0) {
                        dragging=-1;
                        adaptOne(column);
                        return true;
                    }
                    dragging=column;
                }
            } else if (event->type()==QEvent::MouseButtonRelease) {
                dragging=-1;
            }
        }
        if (owner==view->viewport() && event->type()==QEvent::ToolTip) {
            const auto help=static_cast<QHelpEvent*>(event);
            const auto index=view->indexAt(help->pos());
            if (index.isValid() && !index.data(Qt::ToolTipRole).isValid()) {
                const auto text=index.data().toString();
                if (view->fontMetrics().horizontalAdvance(text)+15>view->visualRect(index).width()) {
                    QToolTip::showText(help->globalPos(),text.toHtmlEscaped(),view);
                    return true;
                }
            }
        }
        if (event->type()==QEvent::Resize || event->type()==QEvent::Show)
            queue(event->type()==QEvent::Show);
        if (owner==view && (event->type()==QEvent::StyleChange || event->type()==QEvent::FontChange))
            queue(true);
        return QObject::eventFilter(owner,event);
    }
private:
    TableWidths(QAbstractItemView* owner,QHeaderView* sections,bool sharedView,bool dynamicVis)
        : QObject(owner),view(owner),header(sections),shared(sharedView),dynamicVisibility(dynamicVis) {
        view->installEventFilter(this);
        view->viewport()->installEventFilter(this);
        header->viewport()->installEventFilter(this);
        QSet<int> initiallyHidden;
        for (int i=0;i<header->count();++i)
            if (header->isSectionHidden(i)) initiallyHidden.insert(i);
        header->setStretchLastSection(false);
        header->setSectionResizeMode(QHeaderView::Interactive);
        for (int i:initiallyHidden) {
            header->setSectionHidden(i,false);
            header->resizeSection(i,0);
            header->setSectionHidden(i,true);
        }
        connect(header,&QHeaderView::sectionResized,this,[this](int col,int,int width){
            if (col==dragging && col>=0 && col<columns.size() && width>0) {
                fixed[columns.at(col)]=width;
                persist();
            }
        });
        connect(header,&QHeaderView::sectionCountChanged,this,[this]{queue(true);});
        connect(view->model(),&QAbstractItemModel::modelReset,this,[this]{queue(true);});
        connect(view->model(),&QAbstractItemModel::rowsInserted,this,[this]{queue(true);});
        connect(view->model(),&QAbstractItemModel::rowsRemoved,this,[this]{queue(true);});
        // Live simulation queues can receive thousands of cell updates.
        // Bound the measurement rate; selection/colour changes need no layout.
        auto* contentTimer=new QTimer(this);
        contentTimer->setSingleShot(true);
        connect(contentTimer,&QTimer::timeout,this,[this]{queue(true);});
        connect(view->model(),&QAbstractItemModel::dataChanged,this,
            [this,contentTimer](const QModelIndex&,const QModelIndex&,const QList<int>& roles){
                if (!roles.isEmpty() && !roles.contains(Qt::DisplayRole) && !roles.contains(Qt::FontRole)) return;
                if (view->isVisible() && !contentTimer->isActive()) contentTimer->start(120);
            });
        if (!shared) {
            header->setSectionsMovable(true);
            connect(header,&QHeaderView::sectionMoved,this,[this]{persistLayout();});
            connect(header,&QHeaderView::sortIndicatorChanged,this,[this]{persistLayout();});
            header->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(header,&QHeaderView::customContextMenuRequested,this,[this](const QPoint& pos){
                auto* menu=new QMenu(view);
                menu->setAttribute(Qt::WA_DeleteOnClose);
                addSizeActions(menu,header->logicalIndexAt(pos));
                menu->addAction(tr("恢复默认"),this,[this]{
                    adaptAll();
                    const QSignalBlocker guard(header);
                    for (int i=0;i<header->count();++i) {
                        if (!dynamicVisibility) header->setSectionHidden(i,defaultHidden.contains(i));
                        header->moveSection(header->visualIndex(i),i);
                    }
                    QSettings("SVUT","Studio").remove(scope+"/view");
                });
                if (!dynamicVisibility) {
                    auto* show=menu->addMenu(tr("显示列"));
                    for (int i=0;i<header->count();++i) {
                        auto* item=show->addAction(view->model()->headerData(i,Qt::Horizontal).toString());
                        item->setCheckable(true);
                        item->setChecked(!header->isSectionHidden(i));
                        item->setEnabled(i!=0 && !defaultHidden.contains(i));
                        connect(item,&QAction::toggled,this,[this,i](bool visible){
                            header->setSectionHidden(i,!visible);
                            persistLayout();
                            queue(true);
                        });
                    }
                }
                menu->popup(header->mapToGlobal(pos));
            });
            if (!dynamicVisibility) {
                for (int i=0;i<header->count();++i)
                    if (header->isSectionHidden(i)) defaultHidden.insert(i);
            }
        }
    }
    int boundary(int x) const {
        const int margin=qMax(4,header->style()->pixelMetric(QStyle::PM_HeaderGripMargin,nullptr,header));
        auto logical=header->logicalIndexAt(x);
        if (logical>=0 && qAbs(header->sectionViewportPosition(logical)+header->sectionSize(logical)-x)<=margin)
            return logical;
        logical=header->logicalIndexAt(x-margin);
        if (logical>=0 && qAbs(header->sectionViewportPosition(logical)+header->sectionSize(logical)-x)<=margin)
            return logical;
        return -1;
    }
    void persist() {
        if (scope.isEmpty()) return;
        QVariantMap widths;
        for (auto it=fixed.cbegin();it!=fixed.cend();++it) widths[it.key()]=it.value();
        QSettings("SVUT","Studio").setValue(scope,widths);
    }
    void persistLayout() {
        if (scope.isEmpty()) return;
        QStringList order,hidden;
        for (int i=0;i<header->count();++i) {
            const auto logical=header->logicalIndex(i);
            if (logical<0 || logical>=columns.size()) continue;
            const auto key=columns.at(logical);
            order<<key;
            if (!dynamicVisibility && header->isSectionHidden(logical) && !defaultHidden.contains(logical)) hidden<<key;
        }
        const auto sort=columns.value(header->sortIndicatorSection());
        QSettings("SVUT","Studio").setValue(scope+"/view",QVariantMap{
            {"order",order},{"hidden",hidden},{"sort",sort},{"descending",header->sortIndicatorOrder()==Qt::DescendingOrder}});
    }
    void restoreLayout() {
        const auto value=QSettings("SVUT","Studio").value(scope+"/view").toMap();
        const auto order=value.value("order").toStringList(),hidden=value.value("hidden").toStringList();
        const QSignalBlocker guard(header);
        QSet<int> used;
        int to=0;
        for (const auto& field:order) {
            const int logical=columns.indexOf(field);
            if (logical<0 || logical>=header->count() || used.contains(logical)) continue;
            used.insert(logical);
            header->moveSection(header->visualIndex(logical),to++);
        }
        if (!dynamicVisibility) {
            for (int logical=0;logical<header->count();++logical)
                header->setSectionHidden(logical,defaultHidden.contains(logical) ||
                    (logical>0 && hidden.contains(columns.value(logical))));
        }
        const int sort=columns.indexOf(value.value("sort").toString());
        if (sort>=0 && sort<header->count() && header->isSortIndicatorShown())
            header->setSortIndicator(sort,value.value("descending").toBool()?Qt::DescendingOrder:Qt::AscendingOrder);
    }
    static bool elastic(QString key) {
        return key.contains("name") || key.contains("path") || key.contains("message") ||
               key.contains("condition") || key.contains("custom") || key.contains("basis") ||
               key.contains("expression") || key.contains("value") || key.contains("source") ||
               key.contains("evidence") || key.contains("input") || key.contains("references");
    }
    static bool compactKey(const QString& key) {
        return key=="selected" || key=="select" || key=="action";
    }
    void measure() {
        measured.clear();
        minimum.clear();
        const auto* model=view->model();
        if (!model) return;
        const auto* tableWidget=qobject_cast<QTableWidget*>(view);
        for (int c=0;c<header->count() && c<columns.size();++c) {
            const QString label=model->headerData(c,Qt::Horizontal).toString();
            // Header stylesheet padding, indicator and sort arrow take real space.
            const int title=header->fontMetrics().horizontalAdvance(label)+
                (header->isSortIndicatorShown()?32:24);
            const int limit=elastic(columns.at(c))?420:240;
            int cell=0;
            const auto inspect=[&](int row){
                if (row<0 || row>=model->rowCount()) return;
                const auto value=model->index(row,c);
                const auto text=value.data().toString().left(256);
                const bool check=value.flags().testFlag(Qt::ItemIsUserCheckable) && value.data(Qt::CheckStateRole).isValid();
                cell=qMax(cell,view->fontMetrics().horizontalAdvance(text)+(check?39:20));
                if (tableWidget) {
                    if (auto* w=tableWidget->cellWidget(row,c))
                        cell=qMax(cell,w->sizeHint().width()+12);
                }
            };
            auto top=view->indexAt({1,1});
            const int start=top.isValid()?top.row():0;
            const int end=qMin(model->rowCount(),start+72);
            for (int r=start;r<end;++r) inspect(r);
            const int n=model->rowCount();
            const int stride=qMax(1,(n+127)/128);
            for (int r=0;r<n;r+=stride) if (r<start || r>=end) inspect(r);
            const int floor=columns.at(c)=="name" && cell>0?qBound(64,cell,146):42;
            minimum<<qMax(floor,title);
            measured<<qMax(minimum.last(),qBound(42,cell,limit));
        }
    }
    void queue(bool remeasure) {
        measureNeeded|=remeasure;
        if (queued) return;
        queued=true;
        QTimer::singleShot(0,this,[this]{
            queued=false;
            if (dragging>=0 && !(QApplication::mouseButtons() & Qt::LeftButton)) dragging=-1;
            if (!view->isVisible() || columns.isEmpty() || dragging>=0) return;
            if (measureNeeded || measured.size()!=qMin(header->count(),int(columns.size()))) measure();
            measureNeeded=false;
            const int viewportW=view->viewport()->width();
            if (viewportW<=0) return;
            QList<int> sizes=measured;
            QList<int> elasticCols, regularCols, allUnlocked, visibleNonCompact, visibleAll;
            int total=0;
            for (int c=0;c<sizes.size();++c) {
                if (header->isSectionHidden(c)) continue;
                visibleAll<<c;
                const auto& key=columns.at(c);
                if (!compactKey(key)) visibleNonCompact<<c;
                if (fixed.contains(key)) sizes[c]=fixed.value(key);
                else {
                    allUnlocked<<c;
                    if (!compactKey(key)) {
                        if (elastic(key)) elasticCols<<c;
                        else regularCols<<c;
                    }
                }
                total+=sizes.at(c);
            }
            // If every non-compact visible column was locked (e.g. legacy/stale saved widths),
            // keep them responsive to card width changes instead of freezing or stretching checkboxes.
            if (elasticCols.isEmpty() && regularCols.isEmpty()) {
                const auto& fallbackCols=!visibleNonCompact.isEmpty()?visibleNonCompact:visibleAll;
                for (int c:fallbackCols) {
                    if (elastic(columns.at(c))) elasticCols<<c;
                    else regularCols<<c;
                }
                if (allUnlocked.isEmpty()) allUnlocked=fallbackCols;
            }
            auto shrinkPass=[&](const QList<int>& cols,const std::function<int(int)>& floorOf,int& excess){
                int capacity=0;
                for (int c:cols) capacity+=qMax(0,sizes.at(c)-floorOf(c));
                for (int c:cols) {
                    if (!capacity || !excess) break;
                    const int room=qMax(0,sizes.at(c)-floorOf(c));
                    const int reduction=qMin(room,int((qint64(excess)*room+capacity-1)/capacity));
                    capacity-=room;
                    sizes[c]-=reduction;
                    total-=reduction;
                    excess-=reduction;
                }
            };
            // These tables are often narrower than their combined fields.
            // Preserve readable run time, identity and verdict columns.
            // The remaining fields stay available by horizontal scrolling.
            const bool history=view->objectName()=="runHistoryList" || view->objectName()=="runHistoryTasks";
            int excess=history?0:qMax(0,total-viewportW);
            if (excess>0) shrinkPass(elasticCols,[this](int c){return minimum.value(c);},excess);
            if (excess>0) shrinkPass(regularCols,[this](int c){return minimum.value(c);},excess);
            if (excess>0) {
                QList<int> flex=elasticCols+regularCols;
                shrinkPass(flex,[](int){return 42;},excess);
            }
            int remaining=qMax(0,viewportW-total);
            QList<int> growCols=elasticCols+regularCols;
            if (growCols.isEmpty()) growCols=allUnlocked;
            if (remaining>0 && !growCols.isEmpty()) {
                qint64 weightSum=0;
                QHash<int,int> weights;
                for (int c:growCols) {
                    const int base=qMax(42,sizes.at(c));
                    const int w=elastic(columns.at(c))?base*2:base;
                    weights.insert(c,w);
                    weightSum+=w;
                }
                for (int i=0;i<growCols.size() && remaining>0 && weightSum>0;++i) {
                    const int c=growCols.at(i);
                    const int w=weights.value(c);
                    const int share=(i==growCols.size()-1)?remaining:int((qint64(remaining)*w+weightSum/2)/weightSum);
                    sizes[c]+=share;
                    remaining-=share;
                    weightSum-=w;
                }
            }
            // QTableView needs sectionResized to update its scroll range.
            // Ignore auto sizing in the preference writer only.
            QScopedValueRollback<bool> guard(resizing,true);
            for (int c=0;c<sizes.size();++c) if (!header->isSectionHidden(c)) {
                if (header->sectionSize(c)!=sizes.at(c)) header->resizeSection(c,sizes.at(c));
            }
        });
    }
    QAbstractItemView* view;
    QHeaderView* header;
    bool shared;
    bool dynamicVisibility=false;
    QString scope;
    QStringList columns;
    QHash<QString,int> fixed;
    QList<int> measured,minimum;
    QSet<int> defaultHidden;
    int dragging=-1;
    bool resizing=false,queued=false,measureNeeded=false;
};
}
