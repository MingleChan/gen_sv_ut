#include "gui/project_warnings.hpp"
#include "gui/case_identity.hpp"
#include "gui/table_widths.hpp"
#include "gui/workspace_split.hpp"
#include <optional>
#include <algorithm>
#include <stdexcept>
#include "gui/diagnostics.hpp"
#include "gui/run_history.hpp"
#include "gui/result_summary.hpp"
#include "gui/trust_hud.hpp"
#include "gui/task_workspace.hpp"
#include "gui/hot_reverify.hpp"
#include "gui/blueprint_panel.hpp"
#include "gui/protocol_dialog.hpp"
#include "gui/protocol_runs.hpp"
#include "gui/validation_tools_panel.hpp"
#include "gui/parameter_sweep.hpp"
#include "gui/sequence_shrink.hpp"
#include "core/project_ir.hpp"
#include "core/output_beats.hpp"
#include "core/project.hpp"
#include "sim/triage.hpp"
#include "core/sv_text.hpp"
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include "gui/event_evidence.hpp"
#include "gui/history_issue_view.hpp"
#include "gui/scenario_coverage_panel.hpp"
#include "gui/code_coverage_panel.hpp"
#include "gui/coverage_gap_panel.hpp"
#include "gui/coverage_merge_panel.hpp"
#include "gui/ev03_regression_panel.hpp"
#include "gui/ev04_behaviors_panel.hpp"
#include "gui/multiclock_panel.hpp"
#include "gui/dpi_model_panel.hpp"
#include "gui/ai_assist_panel.hpp"
#include "gui/ai_diagnosis_panel.hpp"
#include "gui/ai_draft_panel.hpp"
#include "gui/coverage_suggestions_panel.hpp"
#include "gui/evidence_bundle_panel.hpp"
#include "gui/evidence_verify_dialog.hpp"
#include "gui/external_audit_dialog.hpp"
#include "gui/wave_context.hpp"
#include "gui/backend_quick.hpp"
#include "gui/window.hpp"
#include "gui/action_routes.hpp"
#include "gui/scenario_editor.hpp"
#include "gui/editor.hpp"
#include "gui/case_form.hpp"
#include "gui/quick_values.hpp"
#include "gui/pages/conditions.hpp"
#include "gui/pages/stimulus.hpp"
#include "core/workbench.hpp"
#include <QtWidgets>
#include "gui/studio.hpp"
#include "gui/review.hpp"
#include "gui/overview_pane.hpp"
#include "gui/overview_facts.hpp"
#include "gui/port_details.hpp"
#include "gui/view_state.hpp"

namespace svut::desktop {
namespace {
const QStringList pages{"DUT 端口","指令与采样","随机激励","测试用例","运行与结果","工程概览","参数","回归历史","回写审阅"};
QString pageKey(int page) {
    static const QStringList keys{"ports","instructions","stimulus","cases","run","overview","parameters","history","review"};
    return keys.value(page);
}
QStringList columnKeys(int page) {
    switch(page) {
    case Ports:return {"name","direction","width","purpose","basis"};
    case Parameters:return {"name","kind","value","ports","references"};
    case Instructions:return {"name","beats","latency","condition","select"};
    case Stimulus:return {"name","type","value","width"};
    case Cases:return {"name","instruction","origin","custom","selected"};
    case Regression:return {"name","seed","transactions"};
    case Overview:return {"name","content"};
    case History:return {"name"};
    default:return {};
    }
}
QString rowKey(const QModelIndex& row,int) {
    return row.isValid()?row.siblingAtColumn(0).data().toString():QString{};
}
bool editableTable(int page) {
    return page==Instructions || page==Stimulus || page==Cases;
}

// Headers are real disabled items. The view's selection model skips them
// without a pixel hit-test or synthetic page entry.
struct NavEntry { Page page; const char* section; int stage; int zone; const char* title=nullptr; };
constexpr NavEntry navigationOrder[]{
    {Overview,"工程",0,0},{Ports,nullptr,0,0},{Parameters,nullptr,0,0},{Review,nullptr,1,0},
    {Instructions,"用例与检查",1,1},{Stimulus,nullptr,2,1},{Cases,nullptr,2,1},
    {Regression,"运行",3,2},
    {History,"结果",4,3},{Regression,nullptr,5,3,"覆盖与波形"}
};
enum NavRole { SectionRole=Qt::UserRole+1, CountRole, PendingReviewRole, StageRole, ZoneRole, RouteIdRole };

// QMenu itself is a top-level QWidget, so QWidget::isAncestorOf may
// stop at the window boundary. The QObject ownership chain identifies
// a menu actually created under this Studio without considering unrelated
// top-level menu windows.
bool ownsPopup(const QWidget* owner,const QWidget* popup){
    if(!owner||!qobject_cast<const QMenu*>(popup))return false;
    for(const QObject* p=popup;p;p=p->parent())if(p==owner)return true;
    return false;
}
// A hidden popup can transiently remain QApplication's active top-level.
// Actual mouse input directed to a visible widget in its owning Studio
// window must not be delivered into that invalid keyboard context. Never
// activate through another visible window, popup or modal, and never
// intercept the mouse event itself (normal widget focus/selection follows).
class StudioMouseActivation final : public QObject {
    QPointer<QWidget> owner;
public:
    explicit StudioMouseActivation(QWidget* w):QObject(w),owner(w){
        qApp->installEventFilter(this);
    }
protected:
    bool eventFilter(QObject* watched,QEvent* e)override{
        if(e->type()!=QEvent::MouseButtonPress||!owner||!owner->isVisible())return false;
        auto* target=qobject_cast<QWidget*>(watched);
        if(!target||target->window()!=owner||!target->isVisibleTo(owner))return false;
        auto* active=QApplication::activeWindow();
        auto* popup=QApplication::activePopupWidget();
        auto* modal=QApplication::activeModalWidget();
        if((popup&&popup->isVisible())||(modal&&modal->isVisible())||
           (active&&active!=owner&&active->isVisible()))return false;
        if(active==owner)return false;
        // Only repair focus for this user's real click on this window
        // (or when its own hidden menu is the stale active top-level).
        if(active&&!ownsPopup(owner,active))return false;
        QApplication::setActiveWindow(owner);
        return false;
    }
};

// Focused content can sit inside both an evidence scrollbar and the
// outer compact history pane. Expose inner-to-outer, not only the first
// scroll area: otherwise the actual keyboard caret remains off-screen.
void exposeTaskControl(QWidget* focused){
    if(!focused||!focused->isVisible())return;
    if(auto* log=dynamic_cast<HistoryLog*>(focused)){log->revealCaret();return;}
    for(auto* p=focused->parentWidget();p;p=p->parentWidget())
        if(auto* scroll=qobject_cast<QScrollArea*>(p);scroll&&scroll->widget()&&
           (scroll->widget()==focused||scroll->widget()->isAncestorOf(focused)))
            scroll->ensureWidgetVisible(focused,4,6);
}

// Observe actual keyboard input in this one Studio window. Native dialogs,
// popup menus, text editing and grid delegates keep their own Escape keys.
class StudioTaskKeys final : public QObject {
    QPointer<QWidget> owner;
    std::function<bool(QWidget*)> escape;
public:
    StudioTaskKeys(QWidget* w,std::function<bool(QWidget*)> dismiss):QObject(w),owner(w),escape(std::move(dismiss)){
        qApp->installEventFilter(this);
    }
protected:
    bool eventFilter(QObject* watched,QEvent* e)override{
        auto* target=qobject_cast<QWidget*>(watched);
        if(!owner||!target||target->window()!=owner||!owner->isVisible()||
           QApplication::activeWindow()!=owner||QApplication::activePopupWidget()||QApplication::activeModalWidget())return false;
        if(e->type()==QEvent::KeyPress){
            auto* k=static_cast<QKeyEvent*>(e);
            if(k->key()==Qt::Key_Escape&&!k->modifiers()&&escape(target)){
                k->accept();return true;
            }
        }else if(e->type()==QEvent::FocusIn){
            const auto why=static_cast<QFocusEvent*>(e)->reason();
            if(why!=Qt::TabFocusReason&&why!=Qt::BacktabFocusReason&&why!=Qt::ShortcutFocusReason)return false;
            // A focused control in a short nested form must actually be in
            // view. Let Qt settle the new layout first; never move focus
            // or scroll another, unrelated window, and yield if the user
            // already scrolled the container before this deferred tick.
            QPointer<QWidget> focused(target);
            QList<QPair<QPointer<QScrollArea>,int>> captured;
            if(why!=Qt::ShortcutFocusReason)
                for(auto* p=target->parentWidget();p;p=p->parentWidget())
                    if(auto* s=qobject_cast<QScrollArea*>(p))
                        captured.append({s,s->verticalScrollBar()?s->verticalScrollBar()->value():0});
            QTimer::singleShot(0,this,[this,focused,captured]{
                if(!owner||!focused||QApplication::focusWidget()!=focused||
                   QApplication::activeWindow()!=owner||!focused->isVisibleTo(owner))return;
                for(const auto& item:captured)
                    if(item.first&&item.first->verticalScrollBar()&&item.first->verticalScrollBar()->value()!=item.second)return;
                exposeTaskControl(focused);
            });
        }
        return false;
    }
};

class TableFilter final : public QLineEdit {
public:
    std::function<void()> escape;
protected:
    void keyPressEvent(QKeyEvent* event) override {
        if (event->key()==Qt::Key_Escape && !event->modifiers() && escape) {
            event->accept();
            escape();
            return;
        }
        QLineEdit::keyPressEvent(event);
    }
};

class NavigationDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& opt,const QModelIndex& index) const override {
        auto size=QStyledItemDelegate::sizeHint(opt,index);
        size.rheight()=index.data(SectionRole).toBool()?23:33;
        return size;
    }
    void paint(QPainter* p,const QStyleOptionViewItem& opt,const QModelIndex& index) const override {
        if (index.data(SectionRole).toBool()) {
            p->save();
            auto font=opt.font;
            font.setPixelSize(11);
            font.setWeight(QFont::DemiBold);
            p->setFont(font);
            p->setPen(opt.palette.placeholderText().color());
            p->drawText(opt.rect.adjusted(10,0,0,-4),Qt::AlignLeft|Qt::AlignBottom,index.data().toString());
            p->restore();
            return;
        }
        const bool on=opt.state.testFlag(QStyle::State_Selected);
        const bool dark=opt.widget && opt.widget->window()->property("studioDark").toBool();
        const auto palette=opt.palette;
        const auto rect=opt.rect.adjusted(0,1,0,-1);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (on) {
            p->setPen(QPen(QColor(dark?"#334155":"#CBD5E1"),1));
            p->setBrush(QColor(dark?"#1E293B":"#FFFFFF"));
            p->drawRoundedRect(rect.adjusted(0,0,-1,-1),6,6);
        } else if (opt.state.testFlag(QStyle::State_MouseOver)) {
            p->setPen(Qt::NoPen);
            p->setBrush(palette.alternateBase());
            p->drawRoundedRect(rect,6,6);
        }
        const QIcon icon=qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        icon.paint(p,QRect(rect.x()+10,rect.center().y()-8,16,16),Qt::AlignCenter,on?QIcon::Selected:QIcon::Normal);
        auto textFont=opt.font; textFont.setPixelSize(13); textFont.setBold(on); p->setFont(textFont);
        p->setPen(on?palette.highlightedText().color():palette.windowText().color());
        const bool pending=index.data(PendingReviewRole).toBool();
        const auto title=index.data().toString();
        p->drawText(rect.adjusted(36,0,pending?-42:-3,0),Qt::AlignLeft|Qt::AlignVCenter,title);
        const auto count=index.data(CountRole).toString();
        if (!count.isEmpty() && !pending) {
            const auto space=rect.width()-44-p->fontMetrics().horizontalAdvance(title);
            textFont.setPixelSize(12);
            textFont.setBold(false);
            p->setFont(textFont);
            if (space>p->fontMetrics().horizontalAdvance(count)+5)
                p->drawText(rect.adjusted(0,0,-9,0),Qt::AlignRight|Qt::AlignVCenter,count);
        }
        if (pending) {
            textFont.setPixelSize(11);
            textFont.setBold(true);
            p->setFont(textFont);
            const QString tag="待审阅";
            const int tw=p->fontMetrics().horizontalAdvance(tag)+10;
            const QRect pill(rect.right()-tw-6,rect.center().y()-9,tw,18);
            p->setPen(QPen(QColor(dark?"#B45309":"#FDE68A"),1));
            p->setBrush(QColor(dark?"#451A03":"#FEF3C7"));
            p->drawRoundedRect(pill,4,4);
            p->setPen(QColor(dark?"#FBBF24":"#B45309"));
            p->drawText(pill,Qt::AlignCenter,tag);
        }
        p->restore();

    }
};

class Navigation final : public QListWidget {
    int pendingMouseRoute=-1;
    quint64 mouseRouteSerial=0;
    void finishMouseRoute(quint64 serial){
        if(serial!=mouseRouteSerial)return;
        const int target=pendingMouseRoute;pendingMouseRoute=-1;
        if(target>=0&&currentRow()==target&&afterMouseRoute)afterMouseRoute();
    }
    void resizeEvent(QResizeEvent* event) override {
        // A theme/HUD/canvas relayout can occur after the user has scrolled
        // the open narrow navigation away from the current (old) Run item.
        // Preserve the actual browse offset rather than jumping back to it.
        const auto top=verticalScrollBar()->value();
        // A real keyboard/programmatic selection that was visible before this
        // resize remains discoverable. A deliberately scrolled-away selection
        // must not pull the open navigation back to an old Run item.
        const bool followed=currentItem()&&viewport()->rect().contains(visualItemRect(currentItem()));
        QListWidget::resizeEvent(event);
        if(followed)scrollToItem(currentItem(),QAbstractItemView::EnsureVisible);
        else verticalScrollBar()->setValue(qMin(top,verticalScrollBar()->maximum()));
    }
    void showEvent(QShowEvent* event) override {
        QListWidget::showEvent(event);
        if(currentItem())scrollToItem(currentItem(),QAbstractItemView::EnsureVisible);
    }
    void mousePressEvent(QMouseEvent* event) override {
        pendingMouseRoute=-1;const auto serial=++mouseRouteSerial;
        auto* target=itemAt(event->position().toPoint());
        if(target&&target!=currentItem()&&target->data(Qt::UserRole).toInt()>=0&&beforeRoute&&!beforeRoute()){
            event->accept();return;
        }
        const int route=target&&target->flags().testFlag(Qt::ItemIsSelectable)&&event->button()==Qt::LeftButton?row(target):-1;
        QListWidget::mousePressEvent(event);
        // Qt can relayout the sidebar synchronously during the selection
        // signal (e.g. the newly visible hot-review work area changes the
        // shell height). A release at the former row pixel then emits no
        // itemClicked although navigation already happened. Complete the
        // actual accepted mouse route, not a second programmatic route.
        if(route>=0&&currentRow()==route&&afterMouseRoute){
            pendingMouseRoute=route;
            QTimer::singleShot(0,this,[this,serial]{finishMouseRoute(serial);});
        }
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        QListWidget::mouseReleaseEvent(event);
        // The ordinary release completes immediately, so the selected
        // work area is already visible at the end of a click. The queued
        // fallback handles toolkit reflow/lost release and is consumed
        // exactly once by the same serial.
        if(event->button()==Qt::LeftButton)finishMouseRoute(mouseRouteSerial);
    }
    void keyPressEvent(QKeyEvent* event) override {
        pendingMouseRoute=-1;++mouseRouteSerial;
        const auto key=event->key();
        if(!(event->modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier))&&
           (key==Qt::Key_Home||key==Qt::Key_End||key==Qt::Key_Up||key==Qt::Key_Down)){
            if(beforeRoute&&!beforeRoute()){event->accept();return;}
            const bool backward=key==Qt::Key_End||key==Qt::Key_Up;
            int row=key==Qt::Key_Home?0:key==Qt::Key_End?count()-1:
                qBound(0,currentRow()+(backward?-1:1),qMax(0,count()-1));
            // Section headers are not business actions. Qt Home on a
            // disabled first row can otherwise retain the old child.
            while(row>=0&&row<count()&&!item(row)->flags().testFlag(Qt::ItemIsSelectable))
                row+=backward?-1:1;
            if(row>=0&&row<count()){
                setCurrentRow(row);
                if(currentItem()&&isVisible())scrollToItem(currentItem(),QAbstractItemView::EnsureVisible);
            }
            event->accept();return;
        }
        if((key==Qt::Key_PageUp||key==Qt::Key_PageDown)&&beforeRoute&&!beforeRoute()){event->accept();return;}
        QListWidget::keyPressEvent(event);
        if(currentItem()&&isVisible())scrollToItem(currentItem(),QAbstractItemView::EnsureVisible);
    }
public:
    std::function<bool()> beforeRoute;
    std::function<void()> afterMouseRoute;
    Navigation() {
        setObjectName("navigation");
        setItemDelegate(new NavigationDelegate(this));
        setVerticalScrollMode(ScrollPerPixel);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setIconSize(QSize(20,20));
        setAccessibleName("四区任务导航");
        QString section;
        for(const auto& entry:navigationOrder){
            const auto page=entry.page;
            if(entry.section){
                section=entry.section;
                auto* header=new QListWidgetItem(section,this);
                header->setData(Qt::UserRole,-1);
                header->setData(SectionRole,true);
                header->setData(ZoneRole,entry.zone);
                header->setFlags(Qt::NoItemFlags);
            }
            auto item=new QListWidgetItem(entry.title?QString::fromUtf8(entry.title):pages.at(page),this);
            item->setData(Qt::UserRole,int(page));
            item->setData(StageRole,entry.stage);
            item->setData(ZoneRole,entry.zone);
            if(entry.stage==3)item->setData(RouteIdRole,"run.open");
            item->setData(Qt::AccessibleDescriptionRole,section);
        }
    }
};

// These viewports use solid backgrounds. Paint even the area beyond the
// last cell/line, so a filter change need not repaint ancestor widgets.
template<class View>
class SolidViewport : public View {
public:
    template<class... Args>
    explicit SolidViewport(Args&&... args):View(std::forward<Args>(args)...) {
        this->viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    }
protected:
    void paintEvent(QPaintEvent* event) override {
        auto area=this->viewport();
        {
            QPainter painter(area);
            painter.fillRect(event->rect(),area->palette().base());
        }
        View::paintEvent(event);
    }
};

// The square inspector owns its entire background, including the margins
// around its children. Opaque widgets must explicitly paint the stylesheet.
class Inspector final : public QFrame {
    void paintEvent(QPaintEvent*) override {
        QStyleOption opt;
        opt.initFrom(this);
        QPainter painter(this);
        style()->drawPrimitive(QStyle::PE_Widget,&opt,&painter,this);
    }
};

// Fit once per page or actual resize. Header stretch otherwise schedules a
// second full viewport paint as the filtered scrollbar appears/disappears.
class Grid final : public SolidViewport<QTableView> {
public:
    bool editing() const { return state()==EditingState; }
    bool finishForRoute(){
        if(!editing())return true;
        QLineEdit* line=qobject_cast<QLineEdit*>(QApplication::focusWidget());
        if(!line||!isAncestorOf(line)){
            line=nullptr;
            for(auto* e:viewport()->findChildren<QLineEdit*>())if(e->isVisible()){
                if(line)return false;
                line=e;
            }
        }
        auto* cellDelegate=dynamic_cast<Delegate*>(itemDelegate());
        if(!line||!cellDelegate)return false;
        const QPointer<QLineEdit> safe(line);
        // The original persistent editor binding owns the model write;
        // currentIndex may have changed during a mouse focus transfer.
        if(!cellDelegate->commitLiveEditor(line)){
            if(safe)safe->setFocus(Qt::OtherFocusReason);
            return false;
        }
        if(safe&&editing()){
            safe->setProperty("svutLiveClosing",true);
            closeEditor(safe,QAbstractItemDelegate::NoHint);
        }
        return true;
    }
private:
    void keyPressEvent(QKeyEvent* event) override {
        if (event->key()==Qt::Key_Space && currentIndex().column()==4) {
            if (property("configTable")=="instruction") {
                selectionModel()->select(currentIndex(),QItemSelectionModel::Toggle|QItemSelectionModel::Rows);
                event->accept();
                return;
            }
            if (currentIndex().flags().testFlag(Qt::ItemIsUserCheckable) &&
                currentIndex().data(Qt::CheckStateRole).isValid()) {
                const auto next=currentIndex().data(Qt::CheckStateRole).toInt()==Qt::Checked?Qt::Unchecked:Qt::Checked;
                model()->setData(currentIndex(),next,Qt::CheckStateRole);
                event->accept();
                return;
            }
        }
        QTableView::keyPressEvent(event);
    }
    void mousePressEvent(QMouseEvent* event) override {
        const auto index=indexAt(event->position().toPoint());
        if(editing()&&index.isValid()&&index!=currentIndex()&&!finishForRoute()){
            event->accept();return;
        }
        if (event->button()==Qt::LeftButton && index.isValid() && index.column()==4) {
            if (property("configTable")=="instruction") {
                selectionModel()->setCurrentIndex(index,QItemSelectionModel::NoUpdate);
                selectionModel()->select(index,QItemSelectionModel::Toggle|QItemSelectionModel::Rows);
                event->accept();
                return;
            }
            if (index.flags().testFlag(Qt::ItemIsUserCheckable) &&
                index.data(Qt::CheckStateRole).isValid()) {
                const auto next=index.data(Qt::CheckStateRole).toInt()==Qt::Checked?Qt::Unchecked:Qt::Checked;
                model()->setData(index,next,Qt::CheckStateRole);
                event->accept();
                return;
            }
        }
        QTableView::mousePressEvent(event);
    }
    void paintEvent(QPaintEvent* event) override {
        // Ports have no editors, spans or per-cell styles. Resolve the common
        // style once and draw only exposed cells with our normal delegate.
        auto delegate=dynamic_cast<Delegate*>(itemDelegate());
        if (!delegate || delegate->page!=Ports || !isEnabled() || isRightToLeft())
            return SolidViewport::paintEvent(event);
        QPainter painter(viewport());
        painter.setRenderHint(QPainter::Antialiasing);
        const auto dirty=event->rect();
        painter.fillRect(dirty,viewport()->palette().base());
        QStyleOptionViewItem opt;
        initViewItemOption(&opt);
        auto signalFont=QFontDatabase::systemFont(QFontDatabase::FixedFont);
        signalFont.setPixelSize(opt.font.pixelSize()>0?opt.font.pixelSize()-1:13);
        const QFontMetrics signalMetrics(signalFont);
        const bool dark=window()->property("studioDark").toBool();
        const QColor line=dark?QColor("#1E2C42"):QColor("#E2E7F0");
        const int rows=model()->rowCount(),columns=model()->columnCount();
        for (int row=rowAt(dirty.top());row>=0 && row<rows;++row) {
            const int top=rowViewportPosition(row);
            if (top>dirty.bottom()) break;
            opt.features.setFlag(QStyleOptionViewItem::Alternate,row%2);
            // Keep the row strip continuous without stretching a manually
            // sized column (including when the viewport has unused space).
            const bool selected=selectionModel()->isRowSelected(row,{});
            if (selected)
                painter.fillRect(QRect(0,top,viewport()->width(),rowHeight(row)).intersected(dirty),opt.palette.highlight());
            for (int col=0;col<columns;++col) {
                if (isColumnHidden(col)) continue;
                opt.rect=QRect(columnViewportPosition(col),top,columnWidth(col),rowHeight(row));
                if (!dirty.intersects(opt.rect)) continue;
                const auto index=model()->index(row,col);
                const auto value=index.data().toString();
                const auto textRect=opt.rect.adjusted(10,0,-8,0);
                painter.setFont(col==0?signalFont:opt.font);
                const auto badgeWidth=opt.fontMetrics.horizontalAdvance(value)+14;
                if (col==1 && textRect.width()>=badgeWidth) {
                    const bool input=value=="输入",output=value=="输出";
                    const auto ink=input?QColor(dark?"#4ADE80":"#15803D"):
                        output?QColor(dark?"#5EEAD4":"#0F766E"):opt.palette.windowText().color();
                    const auto fill=input?QColor(dark?"#14532D":"#DCFCE7"):
                        output?QColor(dark?"#134E4A":"#F0FDFA"):QColor(dark?"#273549":"#F1F5F9");
                    const QRect badge(textRect.left(),textRect.center().y()-opt.fontMetrics.height()/2-1,badgeWidth,opt.fontMetrics.height()+2);
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(fill);
                    painter.drawRoundedRect(badge,6,6);
                    painter.setPen(ink);
                    painter.drawText(badge,Qt::AlignCenter,value);
                    continue;
                }
                painter.setPen(col==4?opt.palette.windowText().color():opt.palette.text().color());
                painter.drawText(textRect,Qt::AlignLeft|Qt::AlignVCenter,
                    (col==0?signalMetrics:opt.fontMetrics).elidedText(value,col==0?Qt::ElideMiddle:Qt::ElideRight,textRect.width()));
            }
            painter.fillRect(QRect(0,top+rowHeight(row)-1,viewport()->width(),1),line);
            if (selected) painter.fillRect(QRect(0,top,3,rowHeight(row)-1),opt.palette.highlightedText());
        }
    }

};

struct Row {
    QStringList cells;
    QString detail;
    QString search=cells.join(' ').toCaseFolded();
};

Row caseRow(const QJsonObject& item) {
    const auto meta=item["meta"].toObject();
    const auto custom=caseSummary(item);
    auto code=item["rm_code"].toString();
    if (code.isEmpty()) code="未配置自定义 RM 代码";
    return {{item["name"].toString(),item["kind"].toString(),meta["origin"]=="external"?"手写定义":"本工程生成（v4）",
             QString(custom).replace("\n",", ")},
            QStringList{meta["source_file"].toString(),meta["rm_file"].toString(),
                        custom,code}.join("\n").trimmed()};
}
// Keep the actual label geometry bounded while retaining the exact full
// identity as a tooltip/accessibility value. The resize filter recalculates
// after the splitter/layout has settled, not from an old window width.
class ResponsiveLabelElider final:public QObject {
public:
    explicit ResponsiveLabelElider(QLabel* label):QObject(label){label->installEventFilter(this);}
    bool eventFilter(QObject* object,QEvent* event) override{
        const bool full=event->type()==QEvent::DynamicPropertyChange&&static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName()=="responsiveFullText";
        if(full||event->type()==QEvent::Resize||event->type()==QEvent::FontChange||event->type()==QEvent::StyleChange){
            auto* label=static_cast<QLabel*>(object);if(label->property("responsiveFullText").isValid()){
                const auto text=label->property("responsiveFullText").toString();
                const auto width=qMax(0,label->contentsRect().width()-2*label->margin()-2);
                auto rendered=label->fontMetrics().elidedText(text,Qt::ElideMiddle,width);
                if(label->text()!=rendered)label->setText(rendered);
                if(full){label->setToolTip(text.toHtmlEscaped());label->setAccessibleDescription(text);}
            }
        }
        return false;
    }
};
QLabel* label(const QString& name) {
    auto w=new QLabel;
    w->setObjectName(name);
    w->setTextFormat(Qt::PlainText);
    w->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if(name=="railProject"||name=="railModule"||name=="overviewCrumb"||name=="footerPath"){
        w->setMinimumWidth(0);w->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);new ResponsiveLabelElider(w);
    }
    return w;
}
}

class Change final : public QUndoCommand {
    std::function<void(bool)> apply;
public:
    explicit Change(std::function<void(bool)> fn):apply(std::move(fn)) {}
    void undo() override { apply(false); }
    void redo() override { apply(true); }
};

class Rows final : public QAbstractTableModel {
    QStringList headers;
    QList<Row> items;
public:
    QSet<QString> eligiblePorts;
    using QAbstractTableModel::QAbstractTableModel;
    std::function<bool(int,int)> editable;
    std::function<bool(int,int,QString)> commit;
    std::function<QVariant(const QModelIndex&)> checkState;
    std::function<bool(int)> selectionCheckboxColumn;
    std::function<bool(const QModelIndex&,bool)> changeCheck;
    Qt::ItemFlags flags(const QModelIndex& index) const override {
        auto flags=QAbstractTableModel::flags(index);
        if (index.isValid() && editable && editable(index.row(),index.column())) flags|=Qt::ItemIsEditable;
        if (index.isValid() &&
            ((selectionCheckboxColumn && selectionCheckboxColumn(index.column())) ||
             (checkState && checkState(index).isValid())))
            flags|=Qt::ItemIsUserCheckable;
        return flags;
    }
    bool setData(const QModelIndex& index,const QVariant& value,int role) override {
        if (role==Qt::CheckStateRole && index.isValid() && changeCheck &&
            (value.toInt()==Qt::Checked || value.toInt()==Qt::Unchecked)) {
            if(!changeCheck(index,value.toInt()==Qt::Checked)) return false;
            emit dataChanged(index,index,{Qt::CheckStateRole});
            return true;
        }
        if (role!=Qt::EditRole || !(flags(index)&Qt::ItemIsEditable)) return false;
        return commit&&commit(index.row(),index.column(),value.toString().trimmed());
    }
    bool matches(int row,const QStringMatcher& needle) const {
        return needle.indexIn(items.at(row).search)>=0;
    }
    void updateRow(int row,Row item) {
        items[row]=std::move(item);
        if (items[row].detail.isEmpty()) for (int i=0;i<headers.size();++i)
            items[row].detail+=headers.at(i)+"    "+items.at(row).cells.value(i)+"\n";
        emit dataChanged(index(row,0),index(row,headers.size()-1));
    }
    int rowCount(const QModelIndex& p={}) const override { return p.isValid()?0:items.size(); }
    int columnCount(const QModelIndex& p={}) const override { return p.isValid()?0:headers.size(); }
    QVariant headerData(int i,Qt::Orientation o,int role) const override {
        if (o==Qt::Horizontal && role==Qt::DisplayRole) return headers.value(i);
        return QAbstractTableModel::headerData(i,o,role);
    }
    QVariant data(const QModelIndex& index,int role) const override {
        if (!index.isValid() || index.row()>=items.size()) return {};
        if (role==Qt::CheckStateRole && checkState) return checkState(index);
        const auto& item=items.at(index.row());
        if (role==Qt::DisplayRole || role==Qt::EditRole) return item.cells.value(index.column());
        if (role==Qt::UserRole) return item.detail;
        return {};
    }
    void replace(QStringList columns,QList<Row> values) {
        beginResetModel();
        headers=std::move(columns);
        items=std::move(values);
        endResetModel();
    }
};

// Cache one folded string per row to avoid converting every cell to a
// QVariant and running a regular expression on each keystroke.
class Search final : public QSortFilterProxyModel {
    QStringMatcher needle;
    QString direction, purpose;
    bool active=false;
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    void search(const QString& text,const QString& dir={},const QString& role={}) {
        const auto folded=text.toCaseFolded();
        if (direction==dir && purpose==role && needle.pattern()==folded) return;
        active=!folded.isEmpty();
        direction=dir; purpose=role;
        needle.setPattern(folded);
        invalidateRowsFilter();
    }
    bool filterAcceptsRow(int row,const QModelIndex&) const override {
        const auto m=sourceModel();
        if (!direction.isEmpty() && m->index(row,1).data().toString()!=direction) return false;
        if (!purpose.isEmpty()) {
            const auto value=m->index(row,3).data().toString();
            const bool opcode=purpose=="操作码" && value=="指令选择";
            if (!opcode && !value.startsWith(purpose)) return false;
        }
        return !active || static_cast<Rows*>(m)->matches(row,needle);
    }
};

static void focusSelectedHistoryFailure(QWidget*);
Window::Window() {
    setWindowTitle("SVUT Studio  ·  验证工作台[*]");
    new StudioMouseActivation(this);
    new StudioTaskKeys(this,[this](QWidget* focus){return dismissTaskContext(focus);});
    setMinimumSize(780,460);
    sizeForScreen(*this,1760,1020);
    auto shell=new QWidget;
    setCentralWidget(shell);
    auto outer=new QVBoxLayout(shell);
    outer->setContentsMargins(0,0,0,0);
    outer->setSpacing(0);
    auto titlebar=new QWidget;
    titlebar->setObjectName("studioTopBar");
    titlebar->setFixedHeight(48);
    auto bar=new QHBoxLayout(titlebar);
    bar->setContentsMargins(16,0,12,0);
    bar->setSpacing(8);
    outer->addWidget(titlebar);
    trustHud=new TrustHud(shell);
    outer->addWidget(trustHud);
    taskWorkspace=new TaskWorkspace(shell);outer->addWidget(taskWorkspace);
    taskWorkspace->onStage=[this](int stage){selectWorkspaceStage(stage);};
    taskWorkspace->onCoverage=[this]{configureWorkspaceCoverage();};
    hotReverify=new HotReverify(shell,[this](const HistoryIntent& intent)->QString {
        // The component freezes an observed current-disk identity; do not
        // route via editing controls or bypass the existing Run entry gate.
        if(root.isEmpty()||busy||!history->isClean()||configPanelEditing()||pendingCaseInput()||
           document.value("gui")["draft"].toBool()||QApplication::activeModalWidget())return {};
        selectPage(Regression);
        if(currentPage()!=Regression||!runPage||runRoot!=root)return {};
        if(auto* quick=runPage->findChild<QPushButton*>("backendQuickToggle");quick&&quick->isChecked())quick->click();
        return launchHotHistoryRun(runPage,intent);
    },[this]{if(!busy&&!root.isEmpty())selectPage(Review);});
    taskWorkspace->mountAccessory(hotReverify->compactControl(),hotReverify);
    for(int stage=0;stage<6;++stage){
        auto* key=new QShortcut(QKeySequence(QString("Ctrl+%1").arg(stage+1)),this);
        connect(key,&QShortcut::activated,this,[this,stage]{selectWorkspaceStage(stage);});
    }
    auto mark=label("mark");
    mark->setFixedSize(26,26);
    QPixmap wave(60,60);
    wave.fill(Qt::transparent);
    QPainter painter(&wave);
    painter.setPen(QPen(Qt::white,5));
    painter.drawPolyline(QPolygon{{5,34},{17,34},{17,14},{30,14},{30,46},{43,46},{43,24},{55,24}});
    painter.end();
    wave.setDevicePixelRatio(2.7);
    mark->setPixmap(wave);
    mark->setAlignment(Qt::AlignCenter);
    bar->addWidget(mark);
    auto logo=label("brand");
    brand=logo;
    logo->setText("SVUT Studio");
    auto brandFont=logo->font();
    brandFont.setLetterSpacing(QFont::AbsoluteSpacing,-0.4);
    logo->setFont(brandFont);
    bar->addWidget(logo);
    auto verPill=label("brandVersion");
    verPill->setText("v3");
    verPill->setToolTip("Studio v3 · 兼容原 v4 工程格式");
    bar->addWidget(verPill,0,Qt::AlignVCenter);
    auto fold=foldNav=new QPushButton("☰");
    fold->setObjectName("navFold");
    fold->setFixedSize(28,30);
    fold->setToolTip("单击临时导航；Ctrl+B 并排键盘导航");
    fold->setAccessibleName("切换导航栏");
    bar->insertWidget(0,fold);
    auto divider=new QFrame;
    divider->setObjectName("topDivider"); divider->setFixedSize(1,22);
    bar->addSpacing(4); bar->addWidget(divider);
    const auto foldRail=[this](bool keyboard){
        if (width()<1050) {
            narrowNavOpen=!narrowNavOpen;
            narrowKeyboardRail=narrowNavOpen&&keyboard;
        } else collapsed=!collapsed;
        updateLayout();
        if(keyboard&&nav->isVisible())nav->setFocus(Qt::ShortcutFocusReason);
        else if(keyboard)restoreTaskFocus(Qt::ShortcutFocusReason);
    };
    connect(fold,&QPushButton::clicked,this,[foldRail]{foldRail(false);});
    connect(new QShortcut(QKeySequence("Ctrl+B"),this),&QShortcut::activated,this,[foldRail]{foldRail(true);});
    auto menus=new QMenuBar;
    menus->setObjectName("studioMenu");
    menus->setNativeMenuBar(false);
    auto fileMenu=menus->addMenu("文件");
    fileMenu->setObjectName("fileMenu");
    editMenu=menus->addMenu("编辑");
    editMenu->setObjectName("editMenu");
    auto projectMenu=menus->addMenu("工程");
    projectMenu->setObjectName("projectMenu");
    zoneActions=new QToolButton(taskWorkspace);
    zoneActions->setObjectName("zoneTaskActions");
    zoneActions->setPopupMode(QToolButton::InstantPopup);
    zoneActions->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    zoneActions->setAccessibleName("当前任务区操作");
    zoneMenu=new QMenu(zoneActions);
    zoneMenu->setObjectName("zoneTaskMenu");
    zoneActions->setMenu(zoneMenu);
    taskWorkspace->mountTaskControl(zoneActions);
    auto viewMenu=menus->addMenu("视图");
    auto helpMenu=menus->addMenu("帮助");
    helpMenu->setObjectName("studioHelpMenu");
    // Popup Escape and action selection must return keyboard ownership
    // to the Studio window. In Qt offscreen (and some real WMs) a hidden
    // QMenu remains the active window until another user key is lost.
    // Do not steal focus from a newly opened dialog or another window.
    for(auto* menu:{fileMenu,editMenu,projectMenu,zoneMenu,viewMenu,helpMenu}){
        const auto previous=std::make_shared<QPointer<QWidget>>();
        connect(menu,&QMenu::aboutToShow,this,[previous]{*previous=QApplication::focusWidget();});
        connect(menu,&QMenu::aboutToHide,this,[this,menus,previous]{
            const auto prior=*previous;
            const auto restore=[this,menus,prior]{
                if(!isVisible())return;
                auto* popup=QApplication::activePopupWidget();
                auto* modal=QApplication::activeModalWidget();
                if((popup&&popup->isVisible())||(modal&&modal->isVisible()))return;
                auto* active=QApplication::activeWindow();
                if(active&&active!=this&&(active->isVisible()||!ownsPopup(this,active)))return;
                if(QApplication::applicationState()!=Qt::ApplicationActive)return;
                auto* focus=QApplication::focusWidget();
                const bool goodFocus=focus&&focus!=menus&&focus->window()==this&&focus->isVisible()&&focus->isEnabled();
                // A Widget can transiently report retained focus while the
                // activeWindow remains the closed menu, then lose focus on
                // the next event. Require BOTH a valid active top-level and
                // valid focus before declaring the handoff complete.
                if(active==this&&goodFocus)return;
                QWidget* fallback=goodFocus?focus:cmdTrigger;
                if(!goodFocus&&prior&&prior!=menus&&prior->window()==this&&prior->isVisible()&&prior->isEnabled())
                    fallback=prior;
                if(fallback&&fallback->isVisible()&&fallback->isEnabled()){
                    if(active!=this)QApplication::setActiveWindow(this);
                    fallback->setFocus(Qt::ShortcutFocusReason);
                }
            };
            QTimer::singleShot(0,this,restore);
            // Some Qt backends finish a QAction's popup ownership change
            // after queued page layout work; re-evaluate once rather than
            // losing the user's next shortcut to a hidden popup.
            QTimer::singleShot(25,this,restore);
        });
    }
    bar->addWidget(menus,0,Qt::AlignVCenter);
    open=new QPushButton("打开工程");
    open->setObjectName("open");
    open->setProperty("compactTop",true);
    module=label("railModule");
    module->setText("未打开工程");
    module->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bar->addStretch(1);
    cmdTrigger=new QPushButton("⌘  搜索端口、指令、用例或命令…   Ctrl+K");
    cmdTrigger->setObjectName("cmdTrigger");
    cmdTrigger->setToolTip("命令面板   Ctrl+K");
    cmdTrigger->setAccessibleName("命令面板");
    cmdTrigger->setCursor(Qt::PointingHandCursor);
    connect(cmdTrigger,&QPushButton::clicked,this,&Window::openCommandPalette);
    connect(new QShortcut(QKeySequence("Ctrl+K"),this),&QShortcut::activated,this,&Window::openCommandPalette);
    bar->addWidget(cmdTrigger,0,Qt::AlignVCenter);
    bar->addSpacing(4);
    topUndo=new QPushButton("↩");
    topUndo->setObjectName("topUndo");
    topUndo->setFixedSize(28,28);
    topUndo->setToolTip("撤销   Ctrl+Z");
    topUndo->setAccessibleName("撤销");
    topUndo->setEnabled(false);
    topRedo=new QPushButton("↪");
    topRedo->setObjectName("topRedo");
    topRedo->setFixedSize(28,28);
    topRedo->setToolTip("重做   Ctrl+Y");
    topRedo->setAccessibleName("重做");
    topRedo->setEnabled(false);
    bar->addWidget(topUndo,0,Qt::AlignVCenter);
    bar->addWidget(topRedo,0,Qt::AlignVCenter);
    version=label("version");
    bar->addWidget(version,0,Qt::AlignVCenter);
    auto layout=new WorkspaceSplit("workspaceNavigationSplit");
    layout->setHandleWidth(7);
    outer->addWidget(layout,1);
    sidebar=new QFrame;
    sidebar->setObjectName("side");
    layout->addWidget(sidebar);
    auto rail=new QVBoxLayout(sidebar);
    rail->setContentsMargins(10,10,10,10);
    rail->setSpacing(0);
    auto railInfo=new QFrame;
    railInfo->setObjectName("railProjectCard");
    railInfo->setFixedHeight(48);
    auto railFields=new QVBoxLayout(railInfo);
    railFields->setContentsMargins(10,4,10,4); railFields->setSpacing(1);
    railProject=label("railProject"); railProject->setText("验证工作台");
    railProject->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    railFields->addWidget(railProject); railFields->addWidget(module);
    rail->addWidget(railInfo); rail->addSpacing(4);
    auto* navigation=new Navigation;nav=navigation;
    navigation->beforeRoute=[this]{
        if(blueprintBusy){report("示例任务正在执行，请等待实际结果或放弃本次结果后结束。");return false;}
        return finishPageEditor();
    };
    nav->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Ignored);
    nav->setMinimumHeight(120);
    rail->addWidget(nav,1);
    auto* standaloneDock=new QFrame;
    standaloneDock->setObjectName("standaloneToolsDock");
    standaloneDock->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);
    auto* standaloneLayout=new QVBoxLayout(standaloneDock);
    standaloneLayout->setContentsMargins(0,4,0,2);
    standaloneLayout->setSpacing(2);
    auto* standaloneTitle=label("standaloneToolsTitle");
    standaloneTitle->setText("独立工具");
    standaloneLayout->addWidget(standaloneTitle);
    auto* standaloneVerify=new QPushButton("核验证据包");
    standaloneVerify->setObjectName("standaloneVerifyBtn");
    standaloneVerify->setToolTip("只读核验已解压的证据包目录，不依赖当前工程");
    standaloneVerify->setCursor(Qt::PointingHandCursor);
    connect(standaloneVerify,&QPushButton::clicked,this,[this]{invokeAction("result.verify");});
    standaloneLayout->addWidget(standaloneVerify);
    auto* standaloneAudit=new QPushButton("外部日志审计");
    standaloneAudit->setObjectName("standaloneAuditBtn");
    standaloneAudit->setToolTip("只读审计本地仿真日志及旁证，不依赖当前工程");
    standaloneAudit->setCursor(Qt::PointingHandCursor);
    connect(standaloneAudit,&QPushButton::clicked,this,[this]{invokeAction("result.audit");});
    standaloneLayout->addWidget(standaloneAudit);
    auto* standaloneEnvCheck=new QPushButton("环境检查");
    standaloneEnvCheck->setObjectName("standaloneEnvCheckBtn");
    standaloneEnvCheck->setToolTip("检查 Qt 运行库、仿真器、字体与输出目录可写性，不依赖当前工程");
    standaloneEnvCheck->setCursor(Qt::PointingHandCursor);
    connect(standaloneEnvCheck,&QPushButton::clicked,this,[this]{
        if(auto* a=findChild<QAction*>("envCheckAction"))a->trigger();
    });
    standaloneLayout->addWidget(standaloneEnvCheck);
    rail->addSpacing(2);
    rail->addWidget(standaloneDock);
    railDensity=new QPushButton("紧凑行高");
    railDensity->setObjectName("density");
    railDensity->setProperty("studioSubtle",true);
    railDensity->setToolTip("切换表格密度   Ctrl+Shift+D");
    rail->addSpacing(4);
    rail->addWidget(railDensity);
    reload=new QPushButton("刷新");
    reload->setObjectName("reload");
    reload->setEnabled(false);
    shortcutsBtn=new QPushButton("?");
    shortcutsBtn->setObjectName("shortcutsHelp");
    shortcutsBtn->setFixedSize(28,28);
    shortcutsBtn->setToolTip("快捷键速查");
    shortcutsBtn->setAccessibleName("快捷键速查");
    connect(shortcutsBtn,&QPushButton::clicked,this,&Window::showShortcutsDialog);
    bar->addWidget(shortcutsBtn);
    themeButton=new QPushButton;
    themeButton->setObjectName("theme");
    themeButton->setFixedSize(28,28);
    bar->addWidget(themeButton);
    auto mainPane=new QWidget;
    mainPane->setObjectName("workspacePane");
    mainPane->setMinimumWidth(590);
    layout->addWidget(mainPane);
    layout->setStretchFactor(0,0);
    layout->setStretchFactor(1,1);
    auto body=pageLayout=new QVBoxLayout(mainPane);
    body->setContentsMargins(20,16,20,15);
    body->setSpacing(10);
    auto tools=new QHBoxLayout;
    tools->setObjectName("workspaceHeadingRow");
    tools->setSpacing(10);
    body->addLayout(tools);
    heading=label("heading");
    heading->setMinimumHeight(35);
    tools->addWidget(heading);
    overviewCrumb=label("overviewCrumb"); tools->addWidget(overviewCrumb,1);
    count=label("count");
    count->setFixedHeight(30);
    count->setAlignment(Qt::AlignVCenter|Qt::AlignLeft);
    count->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    tools->addWidget(count);
    tools->addStretch();
    tools->addWidget(open);
    auto parameterSearch=new QPushButton("搜索源文件");
    parameterSearch->setObjectName("parameterSearch");
    parameterSearch->setIcon(studioGlyph(-6,QColor("#536981"),devicePixelRatioF()));
    tools->addWidget(parameterSearch);
    parameterSearch->hide();
    connect(parameterSearch,&QPushButton::clicked,this,[this]{
        if (auto command=findChild<QAction*>("searchProjectSource")) command->trigger();
    });
    auto* queryField=new TableFilter;
    filter=queryField;
    filter->setObjectName("filter");
    // A standard trailing action clears the query without an opacity
    // animation invalidating the input on subsequent keystrokes.
    auto clearQuery=filter->addAction(studioGlyph(-9,QColor("#172B45"),devicePixelRatioF()),QLineEdit::TrailingPosition);
    clearQuery->setObjectName("filterClearIcon");clearQuery->setText("清除筛选");
    // Keep the icon in the layout so first input only changes its enabled state.
    clearQuery->setEnabled(false);
    connect(clearQuery,&QAction::triggered,this,[this,clearQuery]{
        if (currentPage()==Ports) {
            {
                const QSignalBlocker d(portDirection),p(portPurpose),q(filter);
                portDirection->setCurrentIndex(0);
                portPurpose->setCurrentIndex(0);
                filter->clear();
            }
            updateFilter();
            clearQuery->setEnabled(false);
        } else filter->clear();
        filter->setFocus();
    });

    filter->setPlaceholderText("筛选当前表格   Ctrl+F");
    filter->setAccessibleName("筛选当前表格");
    filter->setToolTip("Ctrl+F 搜索，Esc 清除筛选");
    filter->setMinimumWidth(180);
    filter->setMinimumHeight(38);
    auto searchIcon=filter->addAction(studioGlyph(-6,QColor("#536981"),devicePixelRatioF()),QLineEdit::LeadingPosition);
    searchIcon->setObjectName("filterSearchIcon");searchIcon->setText("按名称、用途或声明搜索");
    auto searchRow=new QWidget;
    searchRow->setObjectName("sharedSearch");
    auto searchLayout=new QGridLayout(searchRow);
    searchLayout->setContentsMargins(0,0,0,0);
    searchLayout->setSpacing(10);
    searchLayout->addWidget(filter,0,0);
    searchLayout->setColumnStretch(0,1);
    portFilters=new QWidget;
    auto portFilterRow=new QHBoxLayout(portFilters);
    portFilterRow->setContentsMargins(0,0,0,0);
    portFilterRow->setSpacing(10);
    portDirection=new QComboBox;
    portDirection->setObjectName("portDirectionFilter");
    portDirection->setAccessibleName("端口方向");
    portDirection->addItem("全部方向");
    portDirection->addItem("输入","输入");
    portDirection->addItem("输出","输出");
    portDirection->addItem("双向","双向");
    portPurpose=new QComboBox;
    portPurpose->setObjectName("portPurposeFilter");
    portPurpose->setAccessibleName("端口用途");
    portPurpose->addItem("全部用途");
    for(const QString& purpose:QStringList{"时钟","复位","握手","请求","应答","操作码","使能","地址","数据","掩码","状态","追踪标记","其他"})
        portPurpose->addItem(purpose,purpose);
    auto visibleCols=new QPushButton("显示列");
    visibleCols->setObjectName("portColumns");
    auto dutColumns=new QMenu(visibleCols);
    visibleCols->setMenu(dutColumns);
    portFilterRow->addWidget(portDirection);
    portFilterRow->addWidget(portPurpose);
    portFilterRow->addWidget(visibleCols);
    const auto updateClear=[this,clearQuery]{
        const bool selected=currentPage()==Ports && (portDirection->currentIndex()>0 || portPurpose->currentIndex()>0);
        clearQuery->setEnabled(selected || !filter->text().isEmpty());
        clearQuery->setToolTip(selected?"清除搜索、方向和用途":"清除搜索");
    };
    connect(filter,&QLineEdit::textChanged,this,updateClear);
    connect(portDirection,&QComboBox::currentIndexChanged,this,updateClear);
    connect(portPurpose,&QComboBox::currentIndexChanged,this,updateClear);
    searchLayout->addWidget(portFilters,0,1);
    auto searchToggle=new QPushButton("筛选");
    searchToggle->setObjectName("showTableFilter");
    searchToggle->setToolTip("筛选当前表格   Ctrl+F");
    searchToggle->setIcon(studioGlyph(-6,QColor("#536981"),devicePixelRatioF()));
    tools->addWidget(searchToggle);
    connect(searchToggle,&QPushButton::clicked,this,[this,searchRow]{
        if (searchRow->isVisible() && filter->text().isEmpty()) {
            searchRow->hide();
            table->setFocus();
        } else {
            searchRow->show();
            filter->setFocus();
            filter->selectAll();
        }
    });
    auto toggle=new QPushButton("属性");
    toggle->setObjectName("toggleInfo");
    toggle->setToolTip("切换端口详情");
    tools->addWidget(toggle);
    connect(toggle,&QPushButton::clicked,this,[this]{if(width()<1050)narrowPortDetailsOpen=!narrowPortDetailsOpen;else hideInfo=!hideInfo;updateLayout();});
    auto portSample=new QPushButton("设置采样条件");
    portSample->setObjectName("portSample");
    tools->addWidget(portSample);
    tools->addWidget(reload);
    reload->setProperty("workspaceRefresh",true);
    connect(portSample,&QPushButton::clicked,this,[this]{invokeAction("input.sample");});
    auto portStimulus=new QPushButton("配置随机激励");
    portStimulus->setObjectName("portStimulus");
    tools->addWidget(portStimulus);
    connect(portStimulus,&QPushButton::clicked,this,[this]{invokeAction("input.drive");});
    summary=label("summary");
    summary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    summary->setMaximumHeight(55);
    summary->setWordWrap(true);
    body->addWidget(summary);
    auto split=tableSplit=new WorkspaceSplit("studioMainSplit");
    split->setOrientation(Qt::Vertical);
    auto workTablePane=new QWidget;
    workTablePane->setObjectName("workspaceTablePane");
    auto tableLayout=new QVBoxLayout(workTablePane);
    tableLayout->setContentsMargins(0,0,0,0); tableLayout->setSpacing(0);
    auto parameterHeader=new QWidget;
    parameterHeader->setObjectName("parameterHeader");
    parameterHeader->setFixedHeight(53);
    auto paramTitleRow=new QHBoxLayout(parameterHeader);
    paramTitleRow->setContentsMargins(18,0,18,0);
    paramTitleRow->addWidget(studioLabel("studioSectionTitle","顶层参数"),1);
    paramTitleRow->addWidget(studioLabel("studioMuted","来自 RTL，只读"));
    tableLayout->addWidget(parameterHeader);
    parameterHeader->hide();
    tableLayout->addWidget(split,1);
    contentSplit=new WorkspaceSplit("workspaceContentSplit");
    contentSplit->setChildrenCollapsible(false); contentSplit->setHandleWidth(16);
    body->addWidget(contentSplit,1);
    contentSplit->addWidget(workTablePane);
    auto paramCard=new QFrame;
    paramCard->setObjectName("parameterSourceCard");
    auto paramBody=new QVBoxLayout(paramCard);
    paramBody->setContentsMargins(18,12,18,14);
    paramBody->setSpacing(12);
    auto paramActions=new QHBoxLayout;
    paramActions->addWidget(studioLabel("studioSectionTitle","RTL 声明"));
    paramActions->addWidget(studioLabel("studioMuted","只读"));
    paramActions->addStretch();
    auto sourceLink=new QPushButton("打开源文件");
    sourceLink->setObjectName("studioLink");
    connect(sourceLink,&QPushButton::clicked,this,&Window::showDutSource);
    paramActions->addWidget(sourceLink);
    paramBody->addLayout(paramActions);
    auto paramPath=studioLabel("parameterRtlPath",{});
    paramPath->setFixedHeight(43);
    paramBody->addWidget(paramPath);
    auto paramCode=new RmCodeView;
    paramCode->setObjectName("parameterRtlCode");
    paramCode->useEditor(false);
    paramCode->setMinimumHeight(160);
    paramCode->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    paramBody->addWidget(paramCode,1);
    auto paramFooter=new QHBoxLayout;
    auto note=studioLabel("studioMuted","位宽依据当前解析的参数值。未解析时保留原始表达式。");
    note->setWordWrap(true);
    paramFooter->addWidget(note,1);
    auto returnPorts=new QPushButton("←  返回 DUT 端口");
    connect(returnPorts,&QPushButton::clicked,this,[this]{selectPage(Ports);});
    paramFooter->addWidget(returnPorts);
    paramBody->addLayout(paramFooter);
    auto paramPane=new QScrollArea;
    paramPane->setObjectName("parameterSourcePane");
    paramPane->setFrameShape(QFrame::NoFrame);
    paramPane->setWidgetResizable(true);
    paramPane->setWidget(paramCard);
    body->addWidget(paramPane,1);
    paramPane->hide();

    overview=new OverviewPane;
    blueprintPanel=new BlueprintPanel(overview,[this](const QString& path){
        if(!busy){
            overview->setExampleMode(false);
            openProject(path);
        }
    });
    overview->mountBlueprint(blueprintPanel);
    blueprintPanel->setBusyHandler([this](bool active){
        if(active){blueprintBusy=true;busy=true;++generation;}
        else if(blueprintBusy){blueprintBusy=false;busy=false;++generation;}
        overview->setExampleBusy(active);
        refreshReviewActions();refreshTrustHUD();updateOverview();
    });
    auto* protocolAction=projectMenu->addAction("协议激励快速配置…",this,[this]{
        if (busy) return report("请等待当前任务完成。");
        ProtocolDialog dialog(this);
        dialog.exec();
    });
    protocolAction->setObjectName("protocolQuickAction");
    auto* protocolHistory=projectMenu->addMenu("协议工程与历史回归");
    protocolHistory->setObjectName("protocolRecentMenu");
    connect(protocolHistory,&QMenu::aboutToShow,this,[this,protocolHistory]{
        protocolHistory->clear();
        for(const auto& path:ProtocolRuns::recent()){
            if(!QFileInfo::exists(path+"/studio.json"))continue;
            protocolHistory->addAction(path,this,[this,path]{
                if(busy)return report("请等待当前任务完成。");
                ProtocolDialog dialog(this,{},path);dialog.exec();
            });
        }
        if(protocolHistory->isEmpty())protocolHistory->addAction("尚未保存协议运行")->setEnabled(false);
    });
    addTaskAction(projectMenu,"project.examples","体验示例…","projectExamplesAction",[this]{
        selectPage(Overview);
        if(currentPage()!=Overview)return;
        blueprintPanel->protectProject(root);
        overview->setExampleMode(true);
    });
    connect(projectMenu,&QMenu::aboutToShow,this,&Window::refreshActionRoutes);
    connect(overview->examplesButton,&QPushButton::clicked,this,[this]{invokeAction("project.examples");});
    overviewWatcher=new QFileSystemWatcher(this);
    connect(overviewWatcher,&QFileSystemWatcher::fileChanged,this,[this]{invalidateOverviewFacts();});
    connect(overviewWatcher,&QFileSystemWatcher::directoryChanged,this,[this]{invalidateOverviewFacts();});
    advancedDock=new QScrollArea;
    advancedDock->setObjectName("taskAdvancedPanel");
    advancedDock->setWidgetResizable(true);advancedDock->setFrameShape(QFrame::NoFrame);
    advancedDock->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    auto* advancedBody=new QWidget;
    advancedLayout=new QVBoxLayout(advancedBody);
    advancedLayout->setContentsMargins(4,2,4,2);
    advancedLayout->setSpacing(2);
    auto* advBar=new QFrame;
    advBar->setObjectName("advancedPanelBar");
    auto* advHeader=new QHBoxLayout(advBar);
    advHeader->setContentsMargins(6,1,6,1);
    advHeader->setSpacing(8);
    auto* closeAdvanced=new QPushButton("← 返回当前任务");
    closeAdvanced->setObjectName("closeTaskAdvanced");
    connect(closeAdvanced,&QPushButton::clicked,this,[this]{closeAdvancedPanel(true);});
    advHeader->addWidget(closeAdvanced,0,Qt::AlignLeft);
    auto* advTitle=label("advancedPanelTitle");
    advTitle->setText("高级工具");
    advHeader->addWidget(advTitle,1);
    advancedLayout->addWidget(advBar);
    advancedDock->setWidget(advancedBody);
    body->addWidget(advancedDock,1);advancedDock->hide();
    validationTools=new ValidationToolsPanel(advancedBody);
    advancedLayout->addWidget(validationTools,1);validationTools->hide();
    if(auto* close=validationTools->findChild<QPushButton*>("validationToolsClose"))
        connect(close,&QPushButton::clicked,this,[this]{closeAdvancedPanel(true);});
    validationTools->setReadyHandler([this]{
        return !root.isEmpty()&&!busy&&!stale&&history->isClean()&&!configPanelEditing()&&
            !pendingCaseInput()&&!document.value("gui").toObject().value("draft").toBool()&&
            !QApplication::activeModalWidget()&&validationToolsRoot==root;
    });
    validationTools->setBusyHandler([this](bool active){
        if(active){
            if(busy||root.isEmpty()||validationToolsRoot!=root)return;
            validationToolsBusy=true;busy=true;
        }else{
            if(!validationToolsBusy)return;
            validationToolsBusy=false;busy=false;
        }
        ++generation;refreshReviewActions();refreshTrustHUD();
        if(!active)updateOverview();
    });
    validationTools->setReloadHandler([this]{
        if(!busy&&!root.isEmpty()&&root==validationToolsRoot)openProject(root);
    });
    dpiModel=new DpiModelPanel(advancedBody);
    advancedLayout->addWidget(dpiModel,1);dpiModel->hide();
    if(auto* close=dpiModel->findChild<QPushButton*>("dpiModelClose"))
        connect(close,&QPushButton::clicked,this,[this]{closeAdvancedPanel(true);});
    dpiModel->setReadyHandler([this]{
        return !root.isEmpty()&&!busy&&!stale&&history->isClean()&&!configPanelEditing()&&
            !pendingCaseInput()&&!document.value("gui").toObject().value("draft").toBool()&&
            !QApplication::activeModalWidget()&&dpiModelRoot==root;
    });
    dpiModel->setBusyHandler([this](bool active){
        if(active){if(busy||root.isEmpty()||dpiModelRoot!=root)return;dpiModelBusy=true;busy=true;}
        else {if(!dpiModelBusy)return;dpiModelBusy=false;busy=false;}
        ++generation;refreshReviewActions();refreshTrustHUD();if(!active)updateOverview();
    });
    dpiModel->setReloadHandler([this]{if(!busy&&!root.isEmpty()&&dpiModelRoot==root)openProject(root);});
    aiAssist=new AiAssistPanel(advancedBody);
    advancedLayout->addWidget(aiAssist,1);aiAssist->hide();
    for(auto* close:aiAssist->findChildren<QPushButton*>(Qt::FindDirectChildrenOnly))
        if(close->text()=="收起")connect(close,&QPushButton::clicked,this,[this]{closeAdvancedPanel(true);});
    auto aiReady=[this]{return !root.isEmpty()&&!busy&&!stale&&history->isClean()&&!configPanelEditing()&&
        !pendingCaseInput()&&!document.value("gui").toObject().value("draft").toBool()&&!QApplication::activeModalWidget()&&aiAssistRoot==root;};
    auto aiBusy=[this](bool active){
        if(active){if(busy||root.isEmpty()||aiAssistRoot!=root)return;aiAssistBusy=true;busy=true;}
        else{if(!aiAssistBusy)return;aiAssistBusy=false;busy=false;}
        ++generation;refreshReviewActions();refreshTrustHUD();if(!active)updateOverview();
    };
    aiDiagnosis=new AiDiagnosisPanel(aiAssist->tabs());
    aiAssist->tabs()->addTab(aiDiagnosis,"引用式诊断");
    aiDiagnosis->setReadyHandler(aiReady);aiDiagnosis->setBusyHandler(aiBusy);
    aiDraft=new AiDraftPanel(aiAssist->tabs());
    aiAssist->tabs()->addTab(aiDraft,"规格草稿");
    aiDraft->setReadyHandler(aiReady);aiDraft->setBusyHandler(aiBusy);
    aiDraft->setAppliedHandler([this]{if(!busy&&!root.isEmpty()&&aiAssistRoot==root)openProject(root);});
    aiCoverageSuggestions=new CoverageSuggestionsPanel(aiAssist->tabs());
    aiAssist->tabs()->addTab(aiCoverageSuggestions,"覆盖缺口建议");
    aiCoverageSuggestions->setReadyHandler(aiReady);aiCoverageSuggestions->setBusyHandler(aiBusy);
    aiCoverageSuggestions->setHandoffHandler([this,aiReady](const nlohmann::json& draft){
        if(!aiReady()||!draft.is_object())return false;
        selectWorkspaceStage(5);showCoverageSurface(3);
        if(!coverageGap||!coverageGap->adoptReviewedDraft(draft))return false;
        coverageGapM04Pinned=true;report("已交给现有 C03 审阅，须另行指定新目录并应用；不会自动运行或增加覆盖率。");return true;
    });
    body->addWidget(overview,1);
    table=new Grid;
    auto header=new SolidViewport<QHeaderView>(Qt::Horizontal,table);
    header->setSectionsClickable(true);
    // Whole-row selection always spans every column. Keep the header stable.
    header->setHighlightSections(false);
    table->setHorizontalHeader(header);
    table->setObjectName("workingTable");
    header->setSectionsMovable(true);
    header->setStretchLastSection(false);
    rows=new Rows(this);
    proxy=new Search(this);
    proxy->setSourceModel(rows);
    table->setModel(proxy);
    auto* blank=studioLabel("emptyTableHint");
    blank->setParent(table->viewport());
    blank->setAttribute(Qt::WA_TransparentForMouseEvents);
    blank->setAlignment(Qt::AlignCenter);
    blank->setWordWrap(true);
    blank->hide();
    auto* emptyLayout=new QVBoxLayout(table->viewport());
    emptyLayout->setContentsMargins(6,0,6,0);
    emptyLayout->addWidget(blank);
    auto* widths=TableWidths::attach(table,header,true);
    table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setAlternatingRowColors(false);
    table->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setShowGrid(false);
    // Allow Chinese labels to use the application face; the DUT name column
    // uses the fixed font in the delegate rather than forcing every cell mono.
    table->setWordWrap(false);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(45);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->horizontalHeader()->setMinimumSectionSize(42);
    table->horizontalHeader()->setDefaultSectionSize(128);
    table->horizontalHeader()->setSortIndicator(-1,Qt::AscendingOrder);
    table->horizontalHeader()->setSortIndicatorClearable(true);
    table->setSortingEnabled(true);
    split->addWidget(table);
    status=label("status");
    initEditing(body);
    body->insertWidget(2,searchRow);
    timing=new TimingView;
    split->addWidget(timing);
    codeBox=new QWidget;
    auto codeLayout=new QVBoxLayout(codeBox);
    codeLayout->setContentsMargins(0,5,0,0);
    split->addWidget(codeBox);
    split->setChildrenCollapsible(false);
    split->setHandleWidth(9);
    table->setMinimumHeight(92);
    inspector=new Inspector;
    inspector->setObjectName("inspector");
    contentSplit->addWidget(inspector);
    contentSplit->setStretchFactor(0,1);
    contentSplit->setStretchFactor(1,0);
    auto right=new QVBoxLayout(inspector);
    right->setContentsMargins(16,20,16,14);
    right->setSpacing(15);
    portDetails=new PortDetails;
    auto* portDetailsScroll=new QScrollArea(inspector);
    portDetailsScroll->setObjectName("portDetailsScroll");portDetailsScroll->setFrameShape(QFrame::NoFrame);
    portDetailsScroll->setWidgetResizable(true);portDetailsScroll->setMinimumSize(0,0);
    portDetailsScroll->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
    portDetailsScroll->setWidget(portDetails);right->addWidget(portDetailsScroll,1);
    connect(portDetails->viewRtl,&QPushButton::clicked,this,&Window::showDutSource);
    connect(portDetails->editPurpose,&QPushButton::clicked,this,[this]{
        const auto pin=table->currentIndex().siblingAtColumn(0).data().toString();
        showPortPurposeMenu(pin,portDetails->editPurpose->mapToGlobal(portDetails->editPurpose->rect().bottomLeft()));
    });
    context=label("inspectorTitle");
    right->addWidget(context);
    objectNameLabel=label("object");
    objectNameLabel->setFixedHeight(46);
    objectNameLabel->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    right->addWidget(objectNameLabel);
    details=new SolidViewport<QPlainTextEdit>;
    details->setObjectName("rowDetails");
    details->setReadOnly(true);
    details->setUndoRedoEnabled(false);
    details->setAccessibleName("行详情");
    details->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    details->setMinimumWidth(50);
    details->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
    right->addWidget(details,1);
    details->setMaximumHeight(320);
    info=label("hint");
    info->setWordWrap(true);
    right->addWidget(info);
    follow=new QPushButton;
    follow->setObjectName("follow");
    right->addWidget(follow);
    right->addStretch(0);
    connect(follow,&QPushButton::clicked,this,&Window::followSelection);
    initCaseModelPane(codeLayout);
    initConfigSurface(body,tools);
    connect(layout,&QSplitter::splitterMoved,this,[this]{
        if (currentPage()==Instructions) updateConfigSurface();
    });
    deleteShortcut=new QPushButton;
    deleteShortcut->setObjectName("deleteSelected");
    deleteShortcut->hide();
    tools->addWidget(deleteShortcut);
    deleteSelection=new QAction(this);
    deleteSelection->setObjectName("deleteSelectionCommand");
    connect(deleteSelection,&QAction::triggered,this,&Window::requestDelete);
    connect(deleteShortcut,&QPushButton::clicked,deleteSelection,&QAction::trigger);
    deleteImpact=new QFrame;
    deleteImpact->setObjectName("deleteImpact");
    auto impact=new QHBoxLayout(deleteImpact);
    impact->setContentsMargins(10,5,10,5);
    deleteTargets=label("deleteTargets");
    deleteTargets->setWordWrap(true);
    impact->addWidget(deleteTargets,1);
    auto noDelete=new QPushButton("取消");
    noDelete->setObjectName("cancelDeletion");
    auto yesDelete=new QPushButton("从草稿删除");
    yesDelete->setObjectName("confirmDeletion");
    impact->addWidget(noDelete);
    impact->addWidget(yesDelete);
    body->insertWidget(3,deleteImpact);
    deleteImpact->hide();
    connect(noDelete,&QPushButton::clicked,this,&Window::clearDeletion);
    connect(yesDelete,&QPushButton::clicked,this,[this]{
        // Release the stored plan before performing it so repeat events cannot
        // execute it twice. Validation in the captured plan precedes mutation.
        auto action=std::move(confirmDeletion);
        clearDeletion();
        if (action) action();
    });
    split->setSizes({125,370,370});
    auto footer=new QFrame;
    footer->setObjectName("footer");
    outer->addWidget(footer);
    footer->setFixedHeight(32);
    auto bottom=new QHBoxLayout(footer);
    bottom->setContentsMargins(19,0,19,0); bottom->setSpacing(14);
    footerPath=label("footerPath");
    bottom->addWidget(footerPath,1);
    status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bottom->addWidget(status,1);
    connect(new QShortcut(QKeySequence("Ctrl+Shift+D"),this),&QShortcut::activated,railDensity,&QPushButton::click);
    footerNote=label("footerNote");
    footerNote->setText("仿真读取磁盘 SV");
    bottom->addWidget(footerNote);
    viewState=new ViewStateStore(this);
    viewSaveTimer=new QTimer(this);
    viewSaveTimer->setSingleShot(true);
    viewSaveTimer->setInterval(250);
    connect(viewSaveTimer,&QTimer::timeout,this,[this]{viewState->flush();});
    const auto changedView=[this]{
        if (!restoringView && viewPage>=0) rememberView(true);
    };
    connect(header,&QHeaderView::sectionMoved,this,changedView);
    connect(header,&QHeaderView::sectionResized,this,[widths,changedView]{
        if (!widths->adjusting()) changedView();
    });
    connect(header,&QHeaderView::sortIndicatorChanged,this,changedView);
    QSettings settings("SVUT","Studio");
    theme=qBound(0,settings.value("theme",0).toInt(),2);
    fontSize=qBound(12,settings.value("font",14).toInt(),20);
    compact=settings.value("compact",false).toBool();
    auto densityChanged=[this]{
        if (railDensity) railDensity->setText(compact?"表格密度：紧凑":"表格密度：标准");
        table->verticalHeader()->setDefaultSectionSize(qMax(fontMetrics().height()+6,
            compact?32:(width()<1050 && currentPage()==Ports)?40:45));
    };
    connect(railDensity,&QPushButton::clicked,this,[this,densityChanged]{
        compact=!compact;
        QSettings("SVUT","Studio").setValue("compact",compact);
        densityChanged();
        updateConfigSurface();
    });
    connect(themeButton,&QPushButton::clicked,this,[this]{
        theme=(theme+1)%3;
        QSettings("SVUT","Studio").setValue("theme",theme);
        appearance();
        report(theme==0?"已切换为浅色主题":theme==1?"已切换为深色主题":"已切换为跟随系统主题");
    });
    for (int delta:{-1,0,1}) {
        auto key=delta==0?"Ctrl+0":delta<0?"Ctrl+-":"Ctrl+=";
        connect(new QShortcut(QKeySequence(key),this),&QShortcut::activated,this,[this,delta,densityChanged]{
            fontSize=delta?qBound(12,fontSize+delta,20):14;
            QSettings("SVUT","Studio").setValue("font",fontSize);
            appearance();
            densityChanged();
        });
    }
    initProjectMenu(fileMenu,projectMenu,editMenu);
    auto* reviewAction=addTaskAction(nullptr,"project.review","审阅回写…","reviewRouteAction",[this]{requestReview();});
    reviewAction->setShortcut(QKeySequence("Ctrl+Return"));
    addAction(reviewAction);fileMenu->addAction(reviewAction);
    fileMenu->addSeparator();
    // File is an alias for recipients without a project. Both menus share
    // the exact same guarded action and read-only dialog.
    addTaskAction(fileMenu,"result.verify","核验证据包","verifyBundleAction",[this]{
        auto* dialog=new EvidenceVerifyDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    });
    addTaskAction(fileMenu,"result.audit","审计外部日志","auditExternalLogAction",[this]{
        auto* dialog=new ExternalAuditDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    });
    addTaskAction(nullptr,"project.filelist","编辑 rtl.f（直接保存）","quickEditRtlf",[this]{editProjectFileDirect("rtl/rtl.f");});
    addTaskAction(nullptr,"project.makefile","编辑 Makefile（直接保存）","quickEditMakefile",[this]{editProjectFileDirect("sim/Makefile");});
    auto refresh=projectMenu->addAction("重新读取工程",reload,&QPushButton::click);
    refresh->setShortcut(QKeySequence::Refresh);
    connect(projectMenu,&QMenu::aboutToShow,refresh,[this,refresh]{refresh->setEnabled(reload->isEnabled());});

    // Task actions retain the UX01 unique dispatcher but are mounted only
    // under the current task zone, replacing the old global Verify menu.
    auto* runAction=addTaskAction(nullptr,"run.open","运行与结果","runOpenAction",[this]{
        selectWorkspaceStage(3);
        if(currentPage()==Regression&&(!runPage||!runPage->isVisible()))showRunSurface(Regression);
    });
    runAction->setShortcut(QKeySequence("Ctrl+J"));
    addAction(runAction);
    actionBindings["run.open"].surface=nav;
    actionBindings["run.open"].mousePath="工程导航 / 运行 / 运行与结果";
    addTaskAction(nullptr,"case.scene","场景编辑器…","scenarioEditor",[this]{
        selectPage(Stimulus);
        if(currentPage()==Stimulus)showScenarioEditor(this,root);
    });
    addTaskAction(nullptr,"check.models","黄金模型与协议断言…","validationToolsAction",[this]{showModelRoute();});
    addTaskAction(nullptr,"check.dpi","C/C++ 参考模型 (DPI)…","dpiModelAction",[this]{
        revealAdvancedPanel(dpiModel,Cases);refreshTrustHUD();
    });
    addTaskAction(nullptr,"result.assist","本地诊断与覆盖建议…","aiAssistAction",[this]{
        // Capture an exact selected original D04 identity before switching page.
        std::optional<DiagnosisSelection> original;
        if(taskWorkspace&&aiDiagnosis){
            const auto selected=taskWorkspace->selection();const auto run=selected.value("run").toString(),task=selected.value("task").toString(),seq=selected.value("eventSeq").toString();
            const RunPair pair{selected.value("case").toString(),selected.value("seed").toString()};
            if(!run.isEmpty()&&!seq.isEmpty()&&!pair.first.isEmpty()&&!pair.second.isEmpty()&&task==pair.first+"_"+pair.second){
                std::optional<RunHistoryEntry> entry;
                // Exact persisted run lookup; constructor must not depend on a later private board type.
                const auto page=readRunHistory(root,128);for(const auto& e:page.entries)if(e.summary.request.runId==run){entry=e;break;}
                if(entry){const auto log=historyEventLogPath(root,*entry,pair);const auto relative=entry->proof.directory+"/sim_"+pair.first+"_"+pair.second+".log";const auto sha=entry->proof.logs.value(relative);
                    if(!log.isEmpty()&&sha.size()==32){auto optionalValue=[&](const char* key){auto v=selected.value(key).toString();return v.isEmpty()?nlohmann::json(nullptr):nlohmann::json(v.toStdString());};
                        DiagnosisSelection d;d.project=root;d.log=log;d.proofDir=QFileInfo(log).absolutePath();d.run=run;d.task=task;d.expectedDigest=QString::fromLatin1(sha.toHex());d.caseName=pair.first;d.seed=pair.second;
                        d.selector={{"run_id",run.toStdString()},{"task_id",task.toStdString()},{"domain",optionalValue("domain")},{"epoch",optionalValue("epoch")},{"channel",optionalValue("channel")},{"input_seq",optionalValue("transaction")},{"beat",optionalValue("beat")},{"field",optionalValue("field")},{"event_seq",seq.toStdString()}};original=std::move(d);
                    }
                }
            }
        }
        revealAdvancedPanel(aiAssist,History);refreshTrustHUD();
        if(advancedPanel==aiAssist&&original&&aiDiagnosis){aiDiagnosis->setEvidence(*original);aiAssist->tabs()->setCurrentWidget(aiDiagnosis);}

    });
    auto canStartIndependent=[this]{return !root.isEmpty()&&!busy&&!stale&&history->isClean()&&
        !document.value("gui")["draft"].toBool()&&!configPanelEditing()&&!pendingCaseInput();};
    auto adjacentCli=[] {return QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
        ".exe"
#endif
        ;};
    addTaskAction(nullptr,"run.sweep","参数矩阵扫描…","parameterSweepAction",[this,adjacentCli]{
        selectWorkspaceStage(3);
        if(currentPage()==Regression)showParameterSweep(this,root,adjacentCli());
    });
    addTaskAction(nullptr,"result.rtlcov","RTL 源码覆盖率","codeCoverageAction",[this]{
        selectWorkspaceStage(5);showCoverageSurface(2);
    });
    addTaskAction(nullptr,"result.scenes","激励漏斗与场景覆盖","scenarioCoverageAction",[this]{
        selectWorkspaceStage(5);showCoverageSurface(0);
    });
    addTaskAction(nullptr,"result.gap","缺口定向激励草稿","coverageGapAction",[this]{
        selectWorkspaceStage(5);showCoverageSurface(3);
    });
    addTaskAction(nullptr,"result.merge","回归覆盖汇总","coverageMergeAction",[this]{
        selectWorkspaceStage(5);showCoverageSurface(4);
    });
    addTaskAction(nullptr,"result.clocks","多时钟观察（非 CDC 签核）","multiclockAction",[this]{
        selectWorkspaceStage(5);showCoverageSurface(5);
    });
    addTaskAction(nullptr,"result.shrink","失败序列缩减…","sequenceShrinkAction",[this,canStartIndependent,adjacentCli]{
        if(!canStartIndependent())return;
        const auto bound=root;
        const auto frozen=selectedShrinkTask();
        if(!frozen.problem.isEmpty())return report(frozen.problem);
        auto owns=std::make_shared<bool>(false);
        QPointer<Window> owner(this);
        showSequenceShrink(this,bound,adjacentCli(),[owner,bound,canStartIndependent]{
            return owner&&owner->root==bound&&canStartIndependent();
        },[owner,bound,owns](bool active){
            if(!owner)return;
            if(active){
                if(owner->busy||owner->root!=bound)return;
                *owns=true;owner->busy=true;
            }else{
                if(!*owns)return;
                *owns=false;owner->busy=false;
            }
            ++owner->generation;owner->refreshReviewActions();owner->refreshTrustHUD();
            if(!active)owner->updateOverview();
        },frozen);

    });
    bindAction("input.sample",portSample,[this]{sampleSelection();},false,"工程 / DUT 端口 / 设置采样条件");
    addTaskAction(nullptr,"input.drive","为所选输入配置激励","inputDriveAction",[this]{
        const auto selected=table->selectionModel()->selectedRows();
        if(currentPage()==Ports&&selected.size()==1)configurePortStimulus(selected.first().data().toString());
        else if(auto* batch=findChild<QPushButton*>("batch"))batch->click();
    });
    connect(zoneMenu,&QMenu::aboutToShow,this,[this]{refreshZoneMenu();refreshActionRoutes();});
    connect(zoneMenu,&QMenu::aboutToHide,this,[this]{QTimer::singleShot(0,this,&Window::refreshZoneMenu);});
    auto* modelTabs=validationTools->findChild<QTabWidget*>("validationToolsTabs");
    if(modelTabs){
        bindAction("check.fixed",modelTabs,[this]{showModelRoute(0);},false,"用例与检查 / 期望模型 / 定点黄金");
        bindAction("check.golden",modelTabs,[this]{showModelRoute(1);},false,"用例与检查 / 期望模型 / 离线黄金");
        addTaskAction(nullptr,"check.sva","协议与复位断言","protocolAssertionsAction",[this]{showModelRoute(2);});
        bindAction("check.python",modelTabs,[this]{showModelRoute(3);},false,"用例与检查 / 期望模型 / 脚本黄金");
    }
    // Lazy run/history widgets are reached through actual existing navigation,
    // but invocation still requires the eventual concrete control.
    addTaskAction(nullptr,"run.quick","配置本地快跑","backendQuickRouteAction",[this]{
        invokeAction("run.open");
        if(runPage)if(auto* b=runPage->findChild<QPushButton*>("backendQuickToggle");b&&b->isEnabled()&&!b->isChecked())b->click();
    });
    addTaskAction(nullptr,"run.policy","选择回归判定要求","regressionPolicyRouteAction",[this]{
        if(!invokeAction("run.open")||currentPage()!=Regression||!runPage||!runPage->isVisibleTo(this))return;
        if(auto* quick=runPage->findChild<QPushButton*>("backendQuickToggle");quick&&quick->isChecked())quick->click();
        if(auto* batch=runPage->findChild<QPushButton*>("launchBatch");batch&&batch->isEnabled()&&!batch->isChecked())batch->click();
        auto* policy=runPage->findChild<QComboBox*>("regressionPolicy");
        if(!policy||!policy->isVisible()||!policy->isEnabled())return;
        // Let the menu finish restoring its previous focus before focusing
        // the policy chooser, including on Qt 6.4's offscreen platform.
        QTimer::singleShot(0,policy,[this,policy]{
            if(!policy->isVisible()||!policy->isEnabled()||currentPage()!=Regression)return;
            policy->setFocus(Qt::ShortcutFocusReason);
            for(auto* p=policy->parentWidget();p&&p!=runPage;p=p->parentWidget())
                if(auto* scroll=qobject_cast<QScrollArea*>(p))scroll->ensureWidgetVisible(policy);
        });
    });
    addTaskAction(nullptr,"run.source","选择草稿试跑来源","runSourceRouteAction",[this]{
        invokeAction("run.open");
        if(runPage)if(auto* b=runPage->findChild<QPushButton*>("draftTrial");b&&b->isEnabled()){
            if(auto* quick=runPage->findChild<QPushButton*>("backendQuickToggle");quick&&quick->isChecked())quick->click();
            b->setFocus();
        }
    });
    addTaskAction(nullptr,"result.history","失败聚类与历史对比","historyTriageAction",[this]{
        selectWorkspaceStage(4);
        if(runHistory)if(auto* tabs=runHistory->findChild<QTabWidget*>("runHistoryTabs"))tabs->setCurrentIndex(3);
    });
    addTaskAction(nullptr,"result.export","导出团队证据包","exportRouteAction",[this]{
        const auto before=taskWorkspace->selection();
        selectWorkspaceStage(4);
        const auto after=taskWorkspace->selection();
        auto* b=runHistory?runHistory->findChild<QPushButton*>("runHistoryExportEvidence"):nullptr;
        if(b&&b->isEnabled()&&before.value("run")==after.value("run")&&before.value("task")==after.value("task"))b->click();
        else report("请先选择历史记录与具体用例、种子，再预览证据包。");
    });
    addTaskAction(nullptr,"result.first","查看首错与波形","firstErrorRouteAction",[this]{
        if(auto* summary=activeResultSummary();summary&&summary->hasTableFailure())
            return summary->openTableFailure();
        const auto context=taskWorkspace->selection();
        const bool historical=context.value("origin").toString()=="history";
        if(historical){
            if(currentPage()!=History)selectWorkspaceStage(4);
        }else invokeAction("run.open");
        const auto current=taskWorkspace->selection();
        if(current.value("run")!=context.value("run")||current.value("task")!=context.value("task"))
            return report("当前首错身份已变化；请重新选定原任务。");
        if(historical&&activeResultSummary())return focusSelectedHistoryFailure(runHistory);
        if(runPage)if(auto* first=runPage->findChild<QPushButton*>("eventTimelineFirst");first&&first->isEnabled())first->click();
    });
    if(auto* toggle=taskWorkspace->findChild<QPushButton*>("hotReverifyToggle");toggle)
        bindAction("result.retest",toggle,[this,toggle]{
            if(auto* summary=activeResultSummary();summary&&summary->hasTableFailure())
                return summary->openTableFailure(true);
            selectWorkspaceStage(4);
            if(currentPage()==History&&toggle->isVisible()&&!toggle->isChecked())toggle->click();
        },false,"结果 / 热复测");
    viewMenu->addAction("切换导航",fold,&QPushButton::click);
    viewMenu->addAction("切换主题",themeButton,&QPushButton::click);
    viewMenu->addAction("切换行高",railDensity,&QPushButton::click);
    auto togglePropAction=viewMenu->addAction("切换属性",toggle,&QPushButton::click);
    columnsMenu=viewMenu->addMenu("显示列");
    columnsMenu->setObjectName("viewColumns");
    auto populateColumns=[this](QMenu* menu){
        menu->clear();
        if (currentPage()==Overview || table->isHidden()) return;
        const auto keys=columnKeys(currentPage());
        auto header=table->horizontalHeader();
        for (int c=0;c<proxy->columnCount() && c<keys.size();++c) {
            auto action=menu->addAction(proxy->headerData(c,Qt::Horizontal).toString());
            action->setCheckable(true);
            action->setChecked(!header->isSectionHidden(c));
            action->setEnabled(c!=0);
            connect(action,&QAction::toggled,this,[this,header,c](bool shown){
                header->setSectionHidden(c,!shown);
                if (auto* policy=TableWidths::lookup(table)) policy->refresh();
                rememberView(true);
            });
        }
        menu->addSeparator();
        menu->addAction("重置当前表格布局",this,&Window::resetCurrentView);
    };
    connect(columnsMenu,&QMenu::aboutToShow,this,[populateColumns,menu=columnsMenu]{populateColumns(menu);});
    connect(dutColumns,&QMenu::aboutToShow,this,[populateColumns,dutColumns]{populateColumns(dutColumns);});
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header,&QHeaderView::customContextMenuRequested,this,[this,header,populateColumns](const QPoint& pos){
        auto menu=new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        if (auto* policy=TableWidths::lookup(table)) policy->addSizeActions(menu,header->logicalIndexAt(pos));
        auto* shown=menu->addMenu("显示列");
        populateColumns(shown);
        menu->addAction("恢复默认",this,&Window::resetCurrentView);
        menu->popup(header->mapToGlobal(pos));
    });
    auto resetLayoutAction=viewMenu->addAction("重置当前表格布局",this,&Window::resetCurrentView);
    connect(viewMenu,&QMenu::aboutToShow,this,[this,togglePropAction,resetLayoutAction]{
        const int p=currentPage();
        const bool hasTable=!root.isEmpty() && (p==Ports || p==Parameters || p==Instructions || p==Stimulus || p==Cases);
        togglePropAction->setEnabled(p==Ports);
        columnsMenu->setEnabled(hasTable);
        resetLayoutAction->setEnabled(hasTable);
    });
    helpMenu->addAction("快捷键速查…",this,&Window::showShortcutsDialog);
    helpMenu->addAction("验证工作台说明",this,[this]{
        report("打开工程 → 配置端口、指令和激励 → 选择用例 → 运行与结果。GUI 修改自动暂存，审阅回写确认后更新磁盘 SV。");
    });
    connect(overview->primaryAction(),&QPushButton::clicked,this,&Window::activateOverviewPrimary);
    connect(overview->secondaryAction(),&QPushButton::clicked,this,&Window::activateOverviewSecondary);
    connect(overview->openButton,&QPushButton::clicked,open,&QPushButton::click);
    connect(overview->historyAction(),&QPushButton::clicked,this,[this]{openOverviewResult();});
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table,&QTableView::customContextMenuRequested,this,&Window::showTableMenu);
    const auto parameterReferences=[this](const QModelIndex& cell){
        if (busy || root.isEmpty() || currentPage()!=Parameters || cell.column()!=4 ||
            cell.data().toString().isEmpty()) return;
        const auto refs=cell.siblingAtColumn(3).data().toString().split(", ",Qt::SkipEmptyParts);
        if (refs.isEmpty()) return;
        const QSet<QString> pins(refs.begin(),refs.end());
        selectPage(Ports);
        portDirection->setCurrentIndex(0);
        portPurpose->setCurrentIndex(0);
        filter->clear();
        QItemSelection matching;
        QModelIndex first;
        const auto model=table->model();
        for (int row=0;row<model->rowCount();++row) {
            const auto index=model->index(row,0);
            if (!pins.contains(index.data().toString())) continue;
            if (!first.isValid()) first=index;
            matching.select(index,index.siblingAtColumn(model->columnCount()-1));
        }
        table->selectionModel()->select(matching,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
        if (first.isValid()) {
            table->selectionModel()->setCurrentIndex(first,QItemSelectionModel::NoUpdate);
            table->scrollTo(first);
        }
    };
    connect(table,&QTableView::clicked,this,parameterReferences);
    connect(table,&QTableView::activated,this,parameterReferences);
    appearance();
    densityChanged();
    connect(reload,&QPushButton::clicked,this,[this]{ openProject(root); });
    initReviewPane(pageLayout);
    connect(nav,&QListWidget::currentRowChanged,this,[this]{
        showPage(currentPage());
        if(nav->isVisible()&&nav->currentItem())nav->scrollToItem(nav->currentItem(),QAbstractItemView::EnsureVisible);
    });
    // Complete an actual mouse route even when the current-row change
    // caused a layout reflow before the physical release. The side-by-side
    // Ctrl+B keyboard rail keeps its explicitly requested presentation.
    navigation->afterMouseRoute=[this]{
        const bool closeDrawer=width()<1050&&narrowNavOpen&&!narrowKeyboardRail;
        if(advancedPanel){closeAdvancedPanel(false);showPage(currentPage());}
        if(closeDrawer){
            narrowNavOpen=false;updateLayout();
            if(QApplication::activeWindow()==this&&!QApplication::activeModalWidget()&&!QApplication::activePopupWidget()){
                restoreTaskFocus(Qt::MouseFocusReason);
            }
        }else if(nav->isVisible()&&QApplication::activeWindow()==this&&
                 !QApplication::activeModalWidget()&&!QApplication::activePopupWidget()&&!QApplication::focusWidget())
            nav->setFocus(Qt::MouseFocusReason);
    };
    auto findTable=viewMenu->addAction("搜索当前表格",this,[this]{
        const int page=currentPage();
        if (page==Regression && runPage) {
            if (auto* search=runPage->findChild<QLineEdit*>("consoleSearch")) {
                search->setFocus();
                search->selectAll();
                return;
            }
        }
        if (page==Instructions && !rmOpen) {
            auto* pins=conditionPanel->findChild<QTableView*>("conditionPins");
            auto* query=conditionPanel->findChild<QLineEdit*>("conditionSearch");
            if (query && (query->hasFocus() || (pins && pins->hasFocus()))) {
                query->setFocus();
                query->selectAll();
                return;
            }
        }
        if (page==Cases) {
            caseSearchExpanded=true;
            fitCasePane();
        } else if (page==Instructions || page==Stimulus || page==Parameters) {
            if (auto search=findChild<QWidget*>("sharedSearch")) search->show();
        }
        if (page!=Ports && page!=Cases && page!=Instructions && page!=Stimulus && page!=Parameters) return;
        if (filter->isVisible()) {filter->setFocus(); filter->selectAll();}
    });
    findTable->setShortcut(QKeySequence::Find);
    queryField->escape=[this,clearQuery,searchRow]{
        if (clearQuery->isEnabled()) {clearQuery->trigger();return;}
        if (currentPage()!=Ports) searchRow->hide();
        if (currentPage()==Cases) caseSearchExpanded=false;
        table->setFocus();
    };
    connect(filter,&QLineEdit::textChanged,this,&Window::updateFilter);
    connect(portDirection,&QComboBox::currentIndexChanged,this,&Window::updateFilter);
    connect(portPurpose,&QComboBox::currentIndexChanged,this,&Window::updateFilter);
    connect(table->selectionModel(),&QItemSelectionModel::currentRowChanged,this,[this](const QModelIndex& index){
        summary->hide();
        refreshDetails();
        workspaceTableSelection(index);
    });
    connect(table,&QTableView::clicked,this,&Window::workspaceTableSelection);
    connect(table,&QTableView::activated,this,&Window::workspaceTableSelection);
    connect(table,&QTableView::doubleClicked,this,[this](const QModelIndex& index){
        if (currentPage()==Stimulus && index.isValid() && table->currentIndex().row()==index.row())
            focusStimulusEditor();
    });
    auto* editStimulus=new QShortcut(QKeySequence(Qt::Key_F2),table);
    editStimulus->setContext(Qt::WidgetShortcut);
    connect(editStimulus,&QShortcut::activated,this,[this]{
        if (currentPage()==Stimulus) focusStimulusEditor();
        else if (table->currentIndex().flags().testFlag(Qt::ItemIsEditable)) table->edit(table->currentIndex());
    });
    connect(table->selectionModel(),&QItemSelectionModel::selectionChanged,this,&Window::updateActions);
    viewNarrow=width()<1050;
    selectPage(Overview);
    refreshActionRoutes();
}

int Window::currentPage() const {
    const auto row=nav->currentRow();
    return row<0 || !nav->currentItem() ? -1 : nav->currentItem()->data(Qt::UserRole).toInt();
}

void Window::restoreTaskFocus(Qt::FocusReason reason){
    if(!isVisible()||QApplication::activeWindow()!=this||
       QApplication::activeModalWidget()||QApplication::activePopupWidget())return;
    const auto usable=[this](QWidget* w){
        return w&&w->window()==this&&w->isVisibleTo(this)&&w->isEnabled()&&w->focusPolicy()!=Qt::NoFocus;
    };
    QWidget* next=nullptr;
    if(currentPage()==Overview){
        next=overview?overview->primaryAction():nullptr;
        if(!usable(next)&&overview)next=overview->createButton;
        if(!usable(next)&&overview)next=overview->openButton;
    }else if(currentPage()==History&&runHistory)
        next=runHistory->findChild<QWidget*>("runHistoryList");
    else if(currentPage()==Regression){
        if(taskWorkspace&&taskWorkspace->stage()==5&&coverageTabs&&coverageTabs->isVisible())
            next=coverageTabs->tabBar();
        else if(runPage){
            // Normal and historical Run use the single real primary. If
            // validation blocks it, focus an actual visible scope/control
            // rather than a hidden legacy target.
            next=runPage->findChild<QWidget*>(busy?"cancel":"start");
            if(!usable(next))next=runPage->findChild<QWidget*>("target");
            if(!usable(next))next=runPage->findChild<QWidget*>("launchSingle");
            if(!usable(next))next=runPage->findChild<QWidget*>("backendQuickToggle");
        }
    }else if(table&&table->isVisible())next=table;
    if(!usable(next)&&advancedPanel&&advancedDock){
        for(auto* child:advancedPanel->findChildren<QWidget*>())if(usable(child)){next=child;break;}
    }
    if(!usable(next)&&usable(nav))next=nav;
    if(!usable(next)&&usable(zoneActions))next=zoneActions;
    if(!usable(next)&&taskWorkspace)next=taskWorkspace->findChild<QPushButton*>("workspaceSelectionDetails");
    if(!usable(next)&&usable(foldNav))next=foldNav;
    if(!usable(next)&&usable(cmdTrigger))next=cmdTrigger;
    if(usable(next))next->setFocus(reason);
}

bool Window::dismissTaskContext(QWidget* focus){
    if(!focus||!nav||!taskWorkspace)return false;
    // A local editor owns its own Esc, including completion and draft
    // cancellation. Never discard a pending input to leave a task.
    for(auto* w=focus;w&&w!=this;w=w->parentWidget()){
        if(auto* line=qobject_cast<QLineEdit*>(w);line&&!line->isReadOnly())return false;
        if(auto* plain=qobject_cast<QPlainTextEdit*>(w);plain&&!plain->isReadOnly())return false;
        if(auto* rich=qobject_cast<QTextEdit*>(w);rich&&!rich->isReadOnly())return false;
        if(qobject_cast<QAbstractSpinBox*>(w)||qobject_cast<QComboBox*>(w))return false;
        if(auto* grid=dynamic_cast<Grid*>(w);grid&&grid->editing())return false;
    }
    if(taskWorkspace->dismissDetails())return true;
    if(currentPage()==History&&runHistory)
        if(auto* back=runHistory->findChild<QPushButton*>("on05IssueBack");back&&back->isVisible()){
            back->click();return true;
        }
    if(auto* toggle=taskWorkspace->findChild<QPushButton*>("hotReverifyToggle");
       toggle&&toggle->isVisible()&&toggle->isChecked()&&hotReverify&&hotReverify->isVisible()){
        // Closing this presentation does not stop a worker or change the
        // pinned original run. Its compact status remains available.
        toggle->setChecked(false);toggle->setFocus(Qt::ShortcutFocusReason);return true;
    }
    if(advancedPanel){
        if(busy){report("当前任务仍在执行；请先在此查看进度或停止。");return true;}
        closeAdvancedPanel(true);restoreTaskFocus(Qt::ShortcutFocusReason);return true;
    }
    if(width()<1050&&narrowNavOpen){
        narrowNavOpen=false;narrowKeyboardRail=false;updateLayout();
        restoreTaskFocus(Qt::ShortcutFocusReason);return true;
    }
    // Return only from an explicitly Overview-originated result path in
    // the same project. This is navigation, not replay or re-selection.
    const bool resultPage=currentPage()==History||
        (currentPage()==Regression&&taskWorkspace->stage()==5);
    if(resultPage&&!root.isEmpty()&&overviewReturnRoot==root){
        if(!finishPageEditor())return true;
        selectPage(Overview);
        if(currentPage()==Overview)restoreTaskFocus(Qt::ShortcutFocusReason);
        return true;
    }
    return false;
}

bool Window::finishPageEditor(){
    auto* grid=dynamic_cast<Grid*>(table);
    if(!grid||!grid->editing())return true;
    if(delegate->page!=currentPage()){
        report("原单元格已变化；请按 Esc 取消此单元格，再切换任务区。");
        return false;
    }
    if(!grid->finishForRoute()){
        // Keep the field-specific reason issued by the delegate/model.
        // An invalid editor stays open for correction, not a new widget.
        if(status->text().isEmpty())report("有未提交的表格输入；请修正或按 Esc 取消，再切换任务区。");
        return false;
    }
    return true;
}
void Window::selectPage(int page) {
    if(blueprintBusy&&page!=Overview){report("示例任务正在执行，暂不能切换任务区。");return;}
    const int desiredStage=workspaceRequest>=0?workspaceRequest:TaskWorkspace::stageForPage(page);
    for(int row=0;row<nav->count();++row){
        auto* item=nav->item(row);
        if(item->data(Qt::UserRole).toInt()!=page||
           (page==Regression&&item->data(StageRole).toInt()!=desiredStage))continue;
        if(nav->currentRow()!=row&&!finishPageEditor())return;
        const bool closeDrawer=width()<1050&&narrowNavOpen&&!narrowKeyboardRail;
        if(closeDrawer)narrowNavOpen=false;
        if(nav->currentRow()!=row)nav->setCurrentRow(row);
        else{
            if(taskWorkspace)taskWorkspace->setStage(desiredStage,page);
            if(advancedPanel){closeAdvancedPanel(true);return;}
            if(page==Regression){
                if(desiredStage==5){showRunSurface(Regression);showCoverageSurface();}
                else showRunSurface(Regression);
            }else if(closeDrawer)updateLayout();
            refreshZoneMenu();
        }
        return;
    }
}

void Window::selectPageKey(const QString& key) {
    if(key=="issues")return selectPage(Overview);
    if(key=="coverage")return selectWorkspaceStage(5);
    for(const auto& entry:navigationOrder)if(pageKey(entry.page)==key)return selectPage(entry.page);
    selectPage(Overview);
}

void Window::selectWorkspaceStage(int stage){
    if(!taskWorkspace||stage<0||stage>=6)return;
    if(!finishPageEditor())return;
    const int page=taskWorkspace->route(stage);
    QScopedValueRollback<int> request(workspaceRequest,stage);
    selectPage(page);
    if(currentPage()!=page)return;
    if(stage==3&&page==Regression&&!busy&&runPage&&taskWorkspace->canStageCase()){
        const auto tc=taskWorkspace->selection().value("case").toString();
        dispatchRunPage(runPage,{tc},false,false); // stage only, never launch.
    }
    if(stage==4)taskWorkspace->activateSource("history");
    else if(stage==3||stage==5)taskWorkspace->activateSource("run");
    taskWorkspace->setCoverageEnabled(!busy);
    auto* focused=QApplication::focusWidget();
    if(!focused||focused->window()!=this||!focused->isVisibleTo(this))
        restoreTaskFocus(Qt::ShortcutFocusReason);
}
void Window::configureWorkspaceCoverage(){
    if(!taskWorkspace||taskWorkspace->stage()!=5||root.isEmpty()||busy||currentPage()!=Regression||!runPage)return;
    if(coverageTabs)coverageTabs->hide();
    runPage->show();
    if(auto* quick=runPage->findChild<QPushButton*>("backendQuickToggle");quick&&quick->isChecked())quick->click();
    if(auto* mode=runPage->findChild<QComboBox*>("mode")){
        mode->setCurrentText("coverage");mode->setFocus();
        for(auto* p=mode->parentWidget();p;p=p->parentWidget())
            if(auto* scroll=qobject_cast<QScrollArea*>(p))scroll->ensureWidgetVisible(mode);
        report("覆盖率模式已准备，未启动仿真；覆盖率结果以实际采集为准。");
    }
}
void Window::resetWorkspaceProject(){
    overviewReturnRoot.clear();
    if(taskWorkspace)taskWorkspace->resetProject(root);
    // Destroy previous project's Run/History and their cancellable workers
    // now, not merely the next time the Run page is opened.
    restoreRunSurface();
    resetCoverageSurface();
    delete runHistory;runHistory=nullptr;
    delete runPage;runPage=nullptr;
    runRoot.clear();
}
void Window::syncWorkspaceParameterGroup(){
    if(!taskWorkspace||root.isEmpty())return;
    try {
        const auto ir=svut::ir::load(sv::path_from_utf8(root.toStdString()));
        const auto active=ir.at("dut").at("parameter_set_id").get<std::string>();
        for(const auto& set:ir.at("parameter_sets"))if(set.at("id")==active){
            const auto identity=svut::sha256(nlohmann::json{{"definitions",ir.at("parameters")},{"active",set}}.dump());
            taskWorkspace->setParameterGroup(QString::fromStdString(active),QString::fromStdString(set.at("name").get<std::string>()),QString::fromStdString(identity));return;
        }
    }catch(...){}
    taskWorkspace->setParameterGroup({},QString("未采集（旧工程或 IR 不可核验）"),{});
}
void Window::workspaceTableSelection(const QModelIndex& index){
    if(!taskWorkspace||root.isEmpty()||restoringView||filtering||!index.isValid())return;
    if(currentPage()==Parameters)taskWorkspace->selectParameter(index.siblingAtColumn(0).data().toString(),index.siblingAtColumn(2).data().toString());
    else if(currentPage()==Cases){
        const auto row=caseRowNumber(index);const auto cases=document.value("gui")["cases"].toArray();
        const auto reg=row>=0&&row<cases.size()?caseRegistration(cases.at(row).toObject()):index.siblingAtColumn(0).data().toString();
        taskWorkspace->selectCase(reg,caseRowRegistered(index));
    }
}
void Window::syncWorkspaceRunTask(){
    if(!taskWorkspace||!runPage||!lastRun||runRoot!=root)return;
    const auto* rows=runPage->findChild<QTreeWidget*>("results");
    const auto* selected=rows?rows->currentItem():nullptr;
    const RunPair pair=selected?RunPair{selected->text(0),selected->text(1)}:RunPair{lastRun->testcase,lastRun->seed};
    if(!selected&&lastRun->regression.requested&&lastRun->replayDir.isEmpty())return;
    const auto* debug=runPage->findChild<QPushButton*>("replayLog");
    const auto run=selected?(debug&&debug->isChecked()?lastRun->regression.debugRunIds.value(pair):lastRun->regression.runId):lastRun->runId;
    if(run.isEmpty()||pair.first.isEmpty()||pair.second.isEmpty())return;
    taskWorkspace->selectTask("run",run,pair.first+"_"+pair.second,pair.first,pair.second);
}

void Window::jumpFromRun(const Jump& jump) {
    if (jump.target==Jump::TrialRun) {
        if (busy || root.isEmpty()) return;
        if (pendingCaseInput() || configPanelEditing())
            return report("请先应用页面编辑，再准备草稿副本。");
        if (stale) return report("工程已外部变更，请先重新载入。");
        if (autoDraftInFlight) return report("正在保存草稿，请待保存完成后试跑。");
        if (autoDraftTimer) autoDraftTimer->stop();
        busy=true;
        const auto message=showDraftTrial(this,root,document,lastRun.get());
        busy=false;
        if (autoDraftDirty) scheduleAutoDraft();
        report(message);
        return;
    }
    if(jump.target==Jump::Preview){invokeAction("project.review");return;}
    if (jump.target==Jump::RunHistory) return selectPage(History);
    if (jump.target==Jump::CaseList) return selectPage(Cases);
    if (jump.target==Jump::None) return;
    selectPage(Cases);
    filter->clear();
    for (int r=0;r<proxy->rowCount();++r) {
        const auto idx=proxy->index(r,0);
        auto name=idx.data().toString();
        if (idx.siblingAtColumn(2).data().toString()=="本工程生成（v4）") {
            name=name.toLower();
            if (!name.startsWith("tc_")) name.prepend("tc_");
        }
        if (name!=jump.testcase) continue;
        auto* selection=table->selectionModel();
        selection->select(idx,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
        selection->setCurrentIndex(idx,QItemSelectionModel::NoUpdate);
        table->scrollTo(idx);
        if (jump.target==Jump::Timing) {
            followSelection();
            if (currentPage()==Instructions && table->currentIndex().isValid()) {
                rmOpen=false;
                configTimingOpen=true;
                switchInstructionMode(false);
                QTimer::singleShot(0,this,[this]{
                    if (currentPage()!=Instructions || rmOpen || !configTimingOpen) return;
                    ensureInstructionVisible(timing);
                    timing->setFocus(Qt::OtherFocusReason);
                });
            }
        }
        if (!jump.context.isEmpty()) {
            summary->setText(jump.context);
            summary->setToolTip(jump.context.toHtmlEscaped());
            summary->show();
        }
        return;
    }
    table->setCurrentIndex({});
    report("当前配置找不到对应的用例    "+jump.testcase);
}

void Window::restoreRunSurface() {
    if(coverageTabs)coverageTabs->hide();
    if (runPage) runPage->hide();
    if (runHistory) runHistory->hide();
    for (const auto& w:hiddenForRun) if (w) w->show();
    hiddenForRun.clear();
}

namespace {
QString historyKind(RunKind kind) {
    switch (kind) {
    case RunKind::Single: return "单次仿真";
    case RunKind::Regression: return "回归";
    case RunKind::Replay: return "重试 / 调试";
    case RunKind::Tool: return "工具操作";
    }
    return "未识别";
}

QString historyTaskState(TaskState state) {
    switch (state) {
    case TaskState::Passed: return "正式通过";
    case TaskState::SmokePassed: return "冒烟通过（非正式）";
    case TaskState::Failed: return "失败";
    case TaskState::Error: return "执行异常";
    case TaskState::Timeout: return "超时";
    case TaskState::Unchecked: return "未校验";
    default: return taskStateLabel(state);
    }
}

QString historyResult(const RunHistoryEntry& entry) {
    const auto& sum=entry.summary;
    if (!sum.counts.applicable)
        return entry.state.isEmpty()?"工具操作 · 不适用":entry.state+" · 不适用";
    if (!sum.counts.collected) return "未采集";
    if (sum.counts.running || sum.counts.queued) return "运行中";
    const auto& counts=sum.counts;
    if (sum.process==ProcessDisposition::Stopped) return "已停止";
    if (sum.process==ProcessDisposition::CompileFailed) return "编译失败";
    if (sum.process==ProcessDisposition::Crashed || sum.process==ProcessDisposition::LaunchFailed) return "执行异常";
    // Stored aggregate counts are historical claims, not live authority.
    // Show an explicitly recorded policy result separately from effective
    // current qualification, never with an unqualified green PASS label.
    if(sum.historical&&sum.recordedCounts&&sum.request.regressionPolicy){
        const auto& recorded=*sum.recordedCounts;
        if(sum.process==ProcessDisposition::Success&&
           sim::regression_policy_accepts(*sum.request.regressionPolicy,recorded.tasks,recorded.passed,recorded.smokePassed)){
            return recorded.smokePassed>0?
                QString("原记录：冒烟策略满足（非正式；待核验）"):
                QString("历史原判通过 · 当前资格待核验");
        }
    }
    if (counts.unpassed>0) return "未通过";
    if (counts.unknown>0) return "证据不足";
    if (counts.tasks>0 && counts.passed==counts.tasks) return "历史记录 · 全部任务通过";
    return entry.state.isEmpty()?"未采集":entry.state;
}

QStringList historyCells(const RunHistoryEntry& entry) {
    const auto& sum=entry.summary;
    const auto& req=sum.request;
    const auto& c=sum.counts;
    const auto count=[&](int value){return !c.applicable?QString("不适用"):c.collected?QString::number(value):QString("未采集");};
    QSet<QString> cases,seenSeed;
    QStringList seeds;
    auto collect=[&](const RunPair& pair) {
        if (!pair.first.isEmpty() && pair.first.compare("all",Qt::CaseInsensitive)!=0) cases.insert(pair.first);
        if (!pair.second.isEmpty() && !seenSeed.contains(pair.second)) {
            seenSeed.insert(pair.second);
            seeds.append(pair.second);
        }
    };
    collect({req.testcase,req.seed});
    for (const auto& pair:req.pairs) collect(pair);
    for (const auto& item:sum.tasks) collect(item.pair);
    const auto local=QDateTime::fromString(entry.at,Qt::ISODateWithMs).toLocalTime();
    const auto when=local.isValid()?local.toString("yyyy-MM-dd HH:mm:ss"):QString("未采集");
    const auto elapsed=sum.elapsedMs>=0 && (sum.elapsedMs>0 || sum.process!=ProcessDisposition::Pending)?
        QString::number(sum.elapsedMs/1000.0,'f',3)+" s":QString("未采集");
    auto kind=historyKind(req.kind);
    if (entry.sessionOnly) kind+="（仅本次会话）";
    // Number of requested tasks can be proven independently of outcomes;
    // in particular an old single-run snapshot kept one exact TC / seed.
    const auto knownTasks=c.tasks>0 || !req.pairs.isEmpty() || c.collected;
    const auto taskTotal=knownTasks?QString::number(qMax<qsizetype>(c.tasks,req.pairs.size())):QString("未采集");
    auto seedCell=seeds.isEmpty()?QString("未采集"):seeds.join(' ');
    if (seeds.size()>4) seedCell=seeds.mid(0,3).join(' ')+QString(" 等 %1 个").arg(seeds.size());
    return {kind,when,historyResult(entry),
        c.applicable?(cases.isEmpty()?"未采集":QString::number(cases.size())):"不适用",
        c.applicable?taskTotal:"不适用",c.applicable?seedCell:"不适用",
        count(c.passed),count(c.unpassed),count(c.stopped),count(c.cancelled),count(c.unknown),
        elapsed,count(c.running),count(c.queued)};
}

class RunHistoryBoard final : public QWidget {
public:
    RunHistoryBoard(QWidget* parent,QString project,std::function<void(Jump)> jump,
                    std::function<void(HistoryIntent)> stageRetry,std::function<void(HistoryGroupIntent)> stageGroupRetry,
                    std::function<void()> backToRun)
        : QWidget(parent),project(std::move(project)),navigate(std::move(jump)),stage(std::move(stageRetry)),
          stageGroup(std::move(stageGroupRetry)) {
        setObjectName("runHistory");
        setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
        auto* layout=new QVBoxLayout(this);
        layout->setContentsMargins(0,0,0,0);
        layout->setSpacing(10);
        auto* head=new QHBoxLayout;
        head->addWidget(label("结果摘要","heading"));
        head->addWidget(count=label({},"summary"),1);
        count->setObjectName("runHistoryCount");
        // Primary task rerun actions stay outside both history/evidence
        // scroll areas. A first-hit jump can expose a deep timeline without
        // making the selected task's rerun buttons disappear above it.
        retry=button("当前重跑","runHistoryStageRetry");
        retry->setToolTip("准备在当前磁盘工程重跑，不自动启动。");
        exact=button("原样复现","runHistoryStageExact");
        head->addWidget(retry);head->addWidget(exact);
        auto back=button("返回运行与结果","runHistoryBack");
        head->addWidget(back);
        layout->addLayout(head);
        connect(back,&QPushButton::clicked,this,std::move(backToRun));
        split=new WorkspaceSplit("historyCards");
        split->setHandleWidth(14);split->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        // A small window previously squeezed the detail tab to eight
        // logical pixels (task viewport exactly zero). Scroll the *whole*
        // existing pair of cards on short screens, instead of clipping the
        // lower task/diagnostic tab. The ordinary wide splitter is unchanged.
        historyScroll=new QScrollArea(this);historyScroll->setObjectName("historyContentScroll");
        historyScroll->setFrameShape(QFrame::NoFrame);historyScroll->setWidgetResizable(true);
        historyScroll->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);historyScroll->setMinimumSize(0,0);
        auto* sheet=new QWidget;
        auto* stack=new QVBoxLayout(sheet);
        stack->setContentsMargins(0,0,0,0);stack->setSpacing(5);
        result=new ResultSummary(this->project,sheet);
        stack->addWidget(result);
        firstIssue=button("查看首错与波形","on05HistoryFirst");
        firstIssue->setProperty("taskPrimary",true);
        firstIssue->setAccessibleName("定位这次失败的首笔异常、字段和原始值");
        firstIssue->setToolTip("只定位当前任务，不运行或修改工程");
        firstIssue->hide();
        stack->addWidget(firstIssue,0,Qt::AlignLeft);
        stack->addWidget(split,1);
        stack->addStretch(0);
        historyScroll->setWidget(sheet);layout->addWidget(historyScroll,1);

        auto* top=card();
        auto* tools=new QHBoxLayout;
        tools->addWidget(label("运行记录","module"),1);
        previousPage=button("加载更早记录","runHistoryMore");
        auto refresh=button("刷新","runHistoryRefresh");
        tools->addWidget(previousPage);
        head->insertWidget(2,refresh);
        result->selectTask=[this]{taskSelected();};
        result->changed=[this]{
            syncResultMode();
            if(summaryChanged)QTimer::singleShot(0,this,summaryChanged);
        };
        top->addLayout(tools);
        scope=label({},"summary");
        scope->setObjectName("runHistoryScope");
        top->addWidget(scope);
        table=grid("runHistoryList",{"类型","运行时间","最终状态","用例数","任务数","原始种子","通过","未通过","停止","取消","未知","耗时","运行中","排队"},
            {"kind","time","verdict","cases","tasks","seeds","passed","failed","stopped","cancelled","unknown","elapsed","running","queued"});
        table->setMinimumHeight(100);
        top->addWidget(table,1);
        table->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(table,&QTreeWidget::customContextMenuRequested,this,[this](QPoint pos) {
            if (auto* row=table->itemAt(pos)) table->setCurrentItem(row);
            else return;
            auto* menu=new QMenu(table);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->addAction("复制运行标识",this,[this]{
                if (auto* e=entry()) QApplication::clipboard()->setText(e->summary.request.runId);
            });
            menu->popup(table->viewport()->mapToGlobal(pos));
        });

        auto* detail=card();
        detailCard=detail->parentWidget();
        auto* detailHeader=new QHBoxLayout;
        detailHeader->addWidget(label("运行详情","module"));
        detailHeader->addWidget(identity=label({},"summary"),1);
        identity->setObjectName("runHistoryIdentity");
        identity->setWordWrap(false);
        identity->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        detail->addLayout(detailHeader);
        compareNotice=label("没有可比较的上次回归","summary");
        compareNotice->setObjectName("runHistoryCompareStatus");
        compareNotice->setWordWrap(false);
        compareNotice->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        detail->addWidget(compareNotice);
        tabs=new QTabWidget;
        tabs->setObjectName("runHistoryTabs");
        detail->addWidget(tabs,1);

        auto detailPage=new QWidget;
        auto taskLayout=new QVBoxLayout(detailPage);
        taskLayout->setContentsMargins(0,4,0,0);
        taskLayout->setSpacing(4);
        auto* taskBar=new QWidget;
        taskBar->setFixedHeight(32);
        auto taskTools=new QHBoxLayout(taskBar);
        taskTools->setContentsMargins(0,0,0,0);
        taskTools->addWidget(taskCount=label({},"summary"),1);
        taskCount->setObjectName("runHistoryTaskCount");
        taskCount->setWordWrap(false);
        moreTasks=button("加载更多任务","runHistoryMoreTasks");
        nextFailure=button("定位未通过","runHistoryNextFailure");
        nextFailure->setToolTip("从当前任务向后查找未通过项，包含尚未展开的任务");
        nextFailure->setAccessibleName("定位下一个未通过的任务");
        taskTools->addWidget(nextFailure);
        taskTools->addWidget(moreTasks);
        taskLayout->addWidget(taskBar);
        auto evidenceSplit=new WorkspaceSplit("historyTaskEvidence");
        evidenceSplit->setHandleWidth(12);
        // The navigation actions stay reachable even if a short window
        // needs to scroll the task list and evidence together.
        auto* taskScroll=new QScrollArea;
        taskScroll->setObjectName("runHistoryTaskScroll");
        taskScroll->setFrameShape(QFrame::NoFrame);
        taskScroll->setWidgetResizable(true);
        // The viewport may shrink in a very short detail tab; its content
        // remains scrollable. Do not compete for minimum height with the
        // fixed task toolbar above (especially with the permanent HUD).
        taskScroll->setMinimumSize(0,105);
        taskScroll->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        taskLayout->addWidget(taskScroll,1);
        tasks=grid("runHistoryTasks",{"原始用例","原始种子","任务状态","采集来源"},
            {"name","seed","status","source"});
        tasks->setMinimumSize(200,90);
        evidenceSplit->addWidget(tasks);
        auto evidencePanel=new QWidget;
        auto eBox=new QVBoxLayout(evidencePanel);
        eBox->setContentsMargins(0,0,0,0);
        eBox->setSpacing(4);
        taskIdentity=label({},"summary");
        taskIdentity->setObjectName("runHistoryTaskIdentity");
        taskIdentity->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
        eBox->addWidget(taskIdentity);
        auto actions=new QHBoxLayout;
        locateCase=button("用例","runHistoryLocateCase");
        locateCase->setToolTip("定位当前工程中的同名注册用例。");
        openLog=button("原日志","runHistoryOpenLog");
        wave=button("波形路径","runHistoryWave");
        for (auto* b:{locateCase,openLog,wave}) actions->addWidget(b);
        eBox->addLayout(actions);
        evidenceNote=label({},"summary");
        evidenceNote->setObjectName("runHistoryEvidenceStatus");
        evidenceNote->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Minimum);
        eBox->addWidget(evidenceNote);
        exportEvidence=button("导出团队证据包","runHistoryExportEvidence");
        exportEvidence->setToolTip("按所选历史任务生成本地证据包；默认脱敏，不自动上传或执行。");
        eBox->addWidget(exportEvidence);
        eventEvidence=new EventEvidencePanel(evidencePanel);
        eventEvidence->setStateHandler([this]{updateFirstIssue();});
        eBox->addWidget(eventEvidence);
        evidence=terminal("runHistoryEvidence");
        evidence->setMinimumHeight(62);
        eBox->addWidget(evidence,1);
        issueView=new HistoryIssueView(eventEvidence,eBox,evidence,historyScroll,firstIssue,this);
        layout->addWidget(issueView,1);
        // The task list must scroll by its own visible height, not by the
        // minimum size of a potentially very tall log and waveform panel.
        auto* proofScroll=new QScrollArea;
        proofScroll->setObjectName("runHistoryProofScroll");
        proofScroll->setFrameShape(QFrame::NoFrame);
        proofScroll->setWidgetResizable(true);
        proofScroll->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        proofScroll->setMinimumSize(180,105);
        proofScroll->setWidget(evidencePanel);
        evidenceSplit->addWidget(proofScroll);
        this->evidenceSplit=evidenceSplit;
        taskScroll->setWidget(evidenceSplit);
        tabs->addTab(detailPage,"任务与证据");

        auto comparePage=new QWidget;
        auto compareLayout=new QVBoxLayout(comparePage);
        compareLayout->setContentsMargins(0,8,0,0);
        compareLayout->setSpacing(7);
        comparePicker=new QWidget;
        auto compareTools=new QHBoxLayout(comparePicker);
        compareTools->setContentsMargins(0,0,0,0);
        compareTools->addWidget(baselineLabel=label("比较基准","summary"));
        baseline=new QComboBox;
        baseline->setObjectName("runHistoryBaseline");
        baseline->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        compareTools->addWidget(baseline,1);
        moreCompare=button("加载更多比较项","runHistoryMoreCompare");
        compareTools->addWidget(moreCompare);
        compareLayout->addWidget(comparePicker);
        compareSummary=label({},"summary");
        compareSummary->setObjectName("runHistoryCompareSummary");
        compareLayout->addWidget(compareSummary);
        comparison=grid("historyComparison",{"原始用例","原始种子","基准状态","当前状态","变化"},
            {"name","seed","prior","current","evidence"});
        compareLayout->addWidget(comparison,1);
        auto* compareScroll=new QScrollArea;
        compareScroll->setObjectName("runHistoryCompareScroll");
        compareScroll->setFrameShape(QFrame::NoFrame);
        compareScroll->setWidgetResizable(true);
        compareScroll->setWidget(comparePage);
        tabs->addTab(compareScroll,"运行对比");

        auto excerptPage=new QWidget;
        auto excerptLayout=new QVBoxLayout(excerptPage);
        excerptLayout->setContentsMargins(0,8,0,0);
        excerptLayout->addWidget(label("终端摘录仅供回看，不代表已验证的原始日志，也不能用来推断失败拍。","summary"));
        excerpt=terminal("runHistoryLog");
        excerptLayout->addWidget(excerpt,1);
        tabs->addTab(excerptPage,"终端摘录");

        auto* triagePage=new QWidget;
        auto* triageLayout=new QVBoxLayout(triagePage);
        triageLayout->setContentsMargins(0,8,0,0);
        triageLayout->setSpacing(5);
        auto* groupTools=new QHBoxLayout;
        groupNotice=label("选择回归记录后核对每个任务的原始日志与判定证据。","summary");
        groupNotice->setObjectName("runHistoryTriageStatus");
        groupTools->addWidget(groupNotice,1);
        moreGroups=button("加载更多分组","runHistoryMoreGroups");
        moreGroups->hide();
        groupTools->addWidget(moreGroups);
        triageLayout->addLayout(groupTools);
        groupList=grid("runHistoryGroups",{"首因类型","通道","字段","相对时序","任务数","资格"},
                       {"kind","channel","field","timing","members","qualification"});
        triageLayout->addWidget(groupList,1);
        auto* memberTools=new QHBoxLayout;
        memberNotice=label("选择分组查看完整成员。","summary");
        memberNotice->setObjectName("runHistoryGroupMembersStatus");
        memberTools->addWidget(memberNotice,1);
        moreMembers=button("加载更多成员","runHistoryMoreGroupMembers");
        moreMembers->hide();
        launchGroup=button("原样重跑本组","runHistoryStageGroup");
        launchGroup->setEnabled(false);
        memberTools->addWidget(moreMembers);
        memberTools->addWidget(launchGroup);
        triageLayout->addLayout(memberTools);
        memberList=grid("runHistoryGroupMembers",{"原始用例","原始种子","证据状态","说明"},
                        {"name","seed","status","evidence"});
        triageLayout->addWidget(memberList,1);
        tabs->addTab(triagePage,"失败聚类");
        // A same-level workbench tab keeps the reviewer usable even at the
        // minimum window height without introducing a modal window.
        auto* bundleScroll=new QScrollArea;
        bundleScroll->setObjectName("runHistoryBundleScroll");
        bundleScroll->setWidgetResizable(true);
        bundleScroll->setFrameShape(QFrame::NoFrame);
        evidenceBundle=new EvidenceBundlePanel(bundleScroll);
        evidenceBundle->setObjectName("runHistoryEvidenceBundle");
        bundleScroll->setWidget(evidenceBundle);
        bundleTab=tabs->addTab(bundleScroll,"证据导出");
        tabs->setTabVisible(bundleTab,false);
        connect(exportEvidence,&QPushButton::clicked,this,[this]{
            const auto* current=entry();
            const auto pair=selectedPair();
            if (!current || pair.first.isEmpty() || pair.second.isEmpty()) return;
            evidenceBundle->setHistory(this->project,triageHistoryManifest(*current),pair.first,pair.second);
            tabs->setTabVisible(bundleTab,true);
            tabs->setCurrentIndex(bundleTab);
        });

        connect(moreGroups,&QPushButton::clicked,this,[this]{groupLimit+=2000;appendGroups();});
        connect(moreMembers,&QPushButton::clicked,this,[this]{memberLimit+=2000;appendMembers();});
        connect(groupList,&QTreeWidget::currentItemChanged,this,[this]{memberLimit=2000;memberList->clear();appendMembers();});
        connect(launchGroup,&QPushButton::clicked,this,[this]{
            const auto* e=entry();
            const auto* group=selectedGroup();
            if(!e || !group || !stageGroup || !launchGroup->isEnabled()) return;
            const auto& members=group->at("members");
            HistoryGroupIntent intent;
            intent.parent=e->summary.request.runId;
            intent.transactions=e->summary.request.transactions;
            intent.original=e->source;
            intent.manifest=triageHistoryManifest(*e);
            intent.selectedGroup=*group;
            intent.maxQualification="FULL";
            for(const auto& m:members) {
                if(!m.value("retryable",false)) return; // never run a partly verified group
                const auto effective=m.value("qualification",std::string{});
                if(effective!="FULL"&&effective!="LIMITED")return;
                if(effective=="LIMITED")intent.maxQualification="LIMITED";
                intent.pairs.append({QString::fromStdString(m.at("case").get<std::string>()),
                                     QString::fromStdString(m.at("seed").get<std::string>())});
            }
            if(intent.pairs.isEmpty() || !sourceChange(*e).isEmpty()) {
                launchGroup->setEnabled(false);groupNotice->setText("原始输入已变化，无法原样重跑本组。");return;
            }
            stageGroup(std::move(intent));
        });

        auto* revealTask=new HistoryTaskReveal(tasks,nextFailure,taskScroll,historyScroll);
        connect(nextFailure,&QPushButton::clicked,this,[this,revealTask]{
            const auto* current=entry();
            if (!current || !current->summary.counts.collected) return;
            if (tabs && tabs->currentIndex()!=0) tabs->setCurrentIndex(0);
            const auto& list=current->summary.tasks;
            QList<int> failIndices,unverified;
            for (int i=0;i<list.size();++i) {
                const auto state=list.at(i).state;
                if(state==TaskState::Failed||state==TaskState::Error||state==TaskState::Timeout||state==TaskState::Conflict)
                    failIndices<<i;
                else if(isRetryableVerdict(state))unverified<<i;
            }
            // Historical claimed positives are now effective UNCHECKED
            // until raw qualification is verified; they must not bury the
            // first actual failure or its original task in large histories.
            if(failIndices.isEmpty())failIndices=unverified;
            if (failIndices.isEmpty()) return;
            const int currentIdx=tasks->indexOfTopLevelItem(tasks->currentItem());
            if (failIndices.size()==1 && currentIdx==failIndices.first()) {
                auto* row=tasks->topLevelItem(currentIdx);
                if (row) {
                    tasks->scrollToItem(row,QAbstractItemView::PositionAtCenter);
                    revealTask->reveal();
                }
                if (!failureLines.isEmpty() && jumpToFailureLine(failureLineIndex+1)) {
                    const auto note=QString("已定位未通过（第 1/1 项 · 错误点 %1/%2，第 %3 行）")
                        .arg(failureLineIndex+1).arg(failureLines.size()).arg(failureLines.at(failureLineIndex)+1);
                    evidenceNote->setText(note);
                    evidenceNote->setToolTip(note.toHtmlEscaped());
                } else {
                    const auto note=QString("已定位未通过任务（第 1/1 项）");
                    evidenceNote->setText(note);
                    evidenceNote->setToolTip(note.toHtmlEscaped());
                }
                return;
            }
            int nextOrder=0;
            for (int k=0;k<failIndices.size();++k) {
                if (failIndices.at(k)>currentIdx) {nextOrder=k;break;}
            }
            const int i=failIndices.at(nextOrder);
            if (i>=tasks->topLevelItemCount()) {
                taskLimit=(i/2000+1)*2000;
                appendTasks();
            }
            auto* row=tasks->topLevelItem(i);
            if (row==tasks->currentItem()) taskSelected();
            else tasks->setCurrentItem(row);
            tasks->scrollToItem(row,QAbstractItemView::PositionAtCenter);
            tasks->setFocus();
            revealTask->reveal();
            QString note=QString("已定位未通过（第 %1/%2 项").arg(nextOrder+1).arg(failIndices.size());
            if (!failureLines.isEmpty() && jumpToFailureLine(0)) {
                note+=QString(" · 第 %1 行").arg(failureLines.at(0)+1);
            }
            note+="）";
            evidenceNote->setText(note);
            evidenceNote->setToolTip(note.toHtmlEscaped());
        });
        connect(tabs,&QTabWidget::currentChanged,this,[this](int index){
            if (index==1 && comparisonPending) renderComparison();
            if (index==3 && triagePending) requestTriage();
        });
        connect(previousPage,&QPushButton::clicked,this,[this]{pageSize+=32;reload();});
        connect(refresh,&QPushButton::clicked,this,[this]{reload();});
        connect(table,&QTreeWidget::currentItemChanged,this,[this]{runSelected();});
        connect(tasks,&QTreeWidget::currentItemChanged,this,[this]{taskSelected();});
        connect(moreTasks,&QPushButton::clicked,this,[this]{taskLimit+=2000;appendTasks();});
        connect(baseline,&QComboBox::currentIndexChanged,this,[this]{compareLimit=2000;compareData=nullptr;compareLoading=false;++compareEpoch;renderComparison();});
        connect(moreCompare,&QPushButton::clicked,this,[this]{compareLimit+=2000;renderComparison();});
        connect(locateCase,&QPushButton::clicked,this,[this] {
            if (const auto pair=selectedPair();!pair.first.isEmpty() && navigate)
                navigate({Jump::Case,pair.first,"历史用例 · 原始 seed "+pair.second});
        });
        for (auto* action:{retry,exact}) connect(action,&QPushButton::clicked,this,[this,action]{
            const auto* e=entry();
            if (!e || !stage || !retryable(*e)) return;
            const auto& request=e->summary.request;
            if (action==exact && !sourceChange(*e).isEmpty()) {
                taskSelected();
                return;
            }
            stage({request.runId,request.transactions,selectedPair(),e->source,action==exact});
        });
        connect(openLog,&QPushButton::clicked,this,[this]{taskSelected();});
        connect(wave,&QPushButton::clicked,this,[this]{
            const auto pair=selectedPair();
            if (auto* e=entry();e && !pair.first.isEmpty()) {
                const auto proof=verifyHistoryEvidence(this->project,*e,pair,true);
                if (!proof.wavePath.isEmpty() && proof.waveProblem.isEmpty()) {
                    QApplication::clipboard()->setText(proof.wavePath);
                    const auto note=QString("已复制波形路径：%1").arg(proof.wavePath);
                    evidenceNote->setText(note);
                    evidenceNote->setToolTip(note.toHtmlEscaped());
                } else taskSelected();
            }
        });
        originalLogRefresh.setSingleShot(true);
        connect(&originalLogWatch,&QFileSystemWatcher::fileChanged,this,[this](const QString& path){
            // Replacing a receipt alone revokes the task even if its raw
            // bytes were not touched. Coalesce a save/rename sequence.
            if(path!=observedLogPath)observedContextStamp.clear();
            forceOriginalRefresh=true;originalLogRefresh.start(25);
        });
        connect(&originalLogWatch,&QFileSystemWatcher::directoryChanged,this,[this]{originalLogRefresh.start(25);});
        connect(&originalLogRefresh,&QTimer::timeout,this,[this]{
            const bool force=forceOriginalRefresh;forceOriginalRefresh=false;
            refreshSelectedOriginal(force);
        });
        clearEvidence();
    }

    std::function<void()> summaryChanged;
    QPushButton* firstIssue=nullptr;
    bool canFocusFirst() const {
        if(result->local()||!entry()||!observedLogVerified||selectedPair().first.isEmpty())return false;
        auto* first=eventEvidence->findChild<QPushButton*>("eventTimelineFirst");
        return (first&&first->isEnabled())||(!failureLines.isEmpty()&&
            eventEvidence->property("eventState")=="legacy");
    }
    void focusFirst(){
        if(!canFocusFirst())return;
        if(logStamp(observedLogPath)!=observedLogStamp||observedContextStamp!=contextStamp()){
            refreshSelectedOriginal(true);return;
        }
        tabs->setCurrentIndex(0);
        auto* first=eventEvidence->findChild<QPushButton*>("eventTimelineFirst");
        if(!first||!first->isEnabled()){
            if(!failureLines.isEmpty())focusOriginalFirstError(failureLines.first(),observedLogDigest);
            return;
        }
        auto* summary=result->findChild<QLabel*>("on04ResultNext");
        const auto context=summary&&summary->text().contains("首错")?
            summary->text().section("首错",1):QString{};
        issueView->open("原始首错"+context+"  ·  "+selectedPair().first+"  ·  seed "+selectedPair().second);
        first->click();
        const auto serial=trustSelection;
        QTimer::singleShot(0,this,[this,serial]{
            if(serial!=trustSelection||!canFocusFirst()||!isVisible())return;
            auto* detail=eventEvidence->findChild<QLabel*>("eventTimelineDetail");
            if(detail&&!detail->text().isEmpty())exposeTaskControl(detail);
        });
    }
    ResultSummary* summaryView() const {return result;}
    const TrustHudEvidence* resultHeader() const {return result->header();}
    void setVersionNotice(const QString& text) {result->setVersionNotice(text);}
    const RunHistoryEntry* trustEntry() const {return result->local()?nullptr:entry();}
    RunPair trustPair() const {return result->local()?RunPair{}:selectedPair();}
    quint64 trustSelectionVersion() const {return trustSelection;}
    bool selectArchivedTask(const QString& run,const RunPair& pair){
        for(int i=0;i<data.entries.size();++i){
            if(data.entries.at(i).summary.request.runId!=run)continue;
            const auto& list=data.entries.at(i).summary.tasks;
            auto found=std::find_if(list.cbegin(),list.cend(),[&](const RunTask& t){return t.pair==pair;});
            if(found==list.cend())return false;
            result->selectRegression();
            if(table->currentItem()!=table->topLevelItem(i))table->setCurrentItem(table->topLevelItem(i));
            const int index=int(std::distance(list.cbegin(),found));
            if(index>=tasks->topLevelItemCount()){taskLimit=(index/2000+1)*2000;appendTasks();}
            auto* row=tasks->topLevelItem(index);
            if(!row||RunPair{row->text(0),row->text(1)}!=pair)return false;
            tabs->setCurrentIndex(0);
            if(tasks->currentItem()!=row)tasks->setCurrentItem(row);
            tasks->scrollToItem(row,QAbstractItemView::PositionAtCenter);
            return true;
        }
        return false;
    }
    bool focusOriginalFirstError(int originalLine,const QByteArray& expected){
        if(!entry()||selectedPair().first.isEmpty())return false;
        const auto run=entry()->summary.request.runId;const auto pair=selectedPair();
        if(tabs&&tabs->currentIndex()!=0)tabs->setCurrentIndex(0);
        const auto key=entry()->proof.directory+"/sim_"+pair.first+"_"+pair.second+".log";
        const auto proof=verifyHistoryEvidence(project,*entry(),pair,false);
        if(expected.isEmpty()||entry()->proof.logs.value(key)!=expected||
           proof.logPath.isEmpty()||!proof.logProblem.isEmpty()){
            taskSelected();
            evidence->setExtraSelections({});
            evidenceNote->setText("原始日志或归档身份已变化，不能继续显示旧首错；请重新核对证据。");
            return false;
        }
        const auto actual=QString::fromUtf8(proof.bytes).replace("\r\n","\n").replace('\r','\n');
        if(evidence->toPlainText()!=actual){evidence->setPlainText(actual);failureLines=findFailureLines(actual);}
        if(originalLine>=0&&evidence->document()->findBlockByNumber(originalLine).isValid()){
            if(!failureLines.contains(originalLine)){failureLines<<originalLine;std::sort(failureLines.begin(),failureLines.end());}
        }
        const int failure=originalLine>=0?failureLines.indexOf(originalLine):-1;
        if(failure>=0&&jumpToFailureLine(failure)){
            const auto note=QString("已定位经核对的原日志第 %1 行。原始时间轴未采集时，不推断失败拍或波形。")
                .arg(originalLine+1);
            evidenceNote->setText(note);evidenceNote->setToolTip(note.toHtmlEscaped());
            exposeTaskControl(evidence);
            evidence->setFocus(Qt::ShortcutFocusReason);
            // A just-opened detail tab can still be resizing its nested
            // splitters. Only reveal the same actual focused proof after
            // layout settles, never reselect or steal later keyboard input.
            QPointer<QWidget> original(evidence);
            QTimer::singleShot(0,this,[original]{
                if(original&&QApplication::focusWidget()==original)exposeTaskControl(original);
            });
            return true;
        }
        // Structured evidence may still be indexing. Reuse its real first
        // error action after it reports ready; never synthesize a record.
        QPointer<RunHistoryBoard> self(this);
        auto tryFirst=std::make_shared<std::function<void(int)>>();
        std::weak_ptr<std::function<void(int)>> weak=tryFirst;
        *tryFirst=[self,run,pair,weak](int retries){
            if(!self||!self->isVisible()||!self->entry()||self->entry()->summary.request.runId!=run||self->selectedPair()!=pair)return;
            auto* first=self->eventEvidence->findChild<QPushButton*>("eventTimelineFirst");
            if(first&&first->isEnabled()&&first->isVisible()){first->click();return;}
            if(retries<1||self->eventEvidence->property("eventState").toString()!="loading")return;
            if(auto keep=weak.lock())QTimer::singleShot(100,self.data(),[keep,retries]{(*keep)(retries-1);});
        };
        (*tryFirst)(100);
        return false;
    }
    // Archived verdicts remain visible. Only the currently selected
    // original evidence is rechecked on its own file notification, or when
    // a cheap exact-file identity check detects replacement/deletion.
    void refreshSelectedOriginal(bool force=false){
        if(result->local())return;
        const auto* e=entry();const auto pair=selectedPair();
        if(!e||pair.first.isEmpty()||pair.second.isEmpty()||observedLogScope.isEmpty())return;
        const auto scope=e->summary.request.runId+"\n"+pair.first+"\n"+pair.second;
        if(scope!=observedLogScope)return;
        const auto actualPath=historyEventLogPath(project,*e,pair);
        const auto path=actualPath.isEmpty()?observedLogPath:actualPath;
        const auto stamp=logStamp(path);
        if(observedContextStamp!=contextStamp()){
            taskSelected();
            return;
        }
        const auto digest=e->proof.logs.value(e->proof.directory+"/sim_"+pair.first+"_"+pair.second+".log");
        if(!force&&path==observedLogPath&&stamp==observedLogStamp&&digest==observedLogDigest)return;
        const auto proof=verifyHistoryEvidence(project,*e,pair,false);
        // An equal-byte editor save does not discard a user's original
        // selection/highlight: retain only if the exact previous SHA and
        // actual original bytes still agree before and after the read.
        if(observedLogVerified&&!actualPath.isEmpty()&&actualPath==observedLogPath&&
           !stamp.empty()&&stamp==logStamp(path)&&digest==observedLogDigest&&
           !proof.logPath.isEmpty()&&proof.logProblem.isEmpty()){
            observedLogStamp=stamp;armOriginalWatch();return;
        }
        // Reset the proof/selected event, not the archived task verdict or
        // run/seed identity. taskSelected uses the existing audit-safe raw
        // path and asynchronous event index; never scans other history.
        taskSelected();
    }

    void reload(bool preserveEvidence=false) {
        const auto id=entry()?entry()->summary.request.runId:QString{};
        const auto pair=selectedPair();
        const auto oldBaseline=baseline->currentText();
        auto next=readRunHistory(project,pageSize);
        bool retain=false;
        if(preserveEvidence&&entry()&&!pair.first.isEmpty()&&!pair.second.isEmpty()){
            const auto current=entry();
            const auto same=std::find_if(next.entries.cbegin(),next.entries.cend(),[&](const auto& e){return e.summary.request.runId==id;});
            if(same!=next.entries.cend())try{
                retain=triageHistoryManifest(*current)==triageHistoryManifest(*same);
                // An already indexed immutable source may only remain
                // selected if the same archived bytes and source stamp
                // still identify it. Otherwise the normal re-index path
                // clears evidence and rejects replaced logs.
                if(retain)if(const auto* index=eventEvidence->index()){
                    const auto path=historyEventLogPath(project,*same,pair);
                    retain=!path.isEmpty()&&events::file_identity(path.toStdString())==index->source.identity;
                    const auto relative=same->proof.directory+"/sim_"+pair.first+"_"+pair.second+".log";
                    const auto digest=same->proof.logs.value(relative);
                    retain=retain&&!digest.isEmpty()&&digest.toHex().toStdString()==index->source.digest&&
                        index->summary.run==id.toStdString()&&index->summary.task==(pair.first+"_"+pair.second).toStdString()&&
                        QFileInfo(path).canonicalFilePath()==path&&eventEvidence->property("eventOriginalVerified").toBool();
                }
            }catch(...){retain=false;}
        }
        {
            const QSignalBlocker block(table);
            table->clear();
            data=std::move(next);
            QTreeWidgetItem* retained=nullptr;
            for (int i=0;i<data.entries.size();++i) {
                const auto& e=data.entries.at(i);
                auto* row=makeRow(table,historyCells(e));
                row->setData(0,Qt::UserRole,i);
                row->setToolTip(0,e.summary.request.runId+"  ·  "+e.summary.request.target);
                if (!id.isEmpty() && e.summary.request.runId==id) retained=row;
            }
            if (retained || table->topLevelItemCount())
                table->setCurrentItem(retained?retained:table->topLevelItem(0));
        }
        result->reload(data);
        syncResultMode();
        QString description=data.entries.isEmpty()?
            "此项目没有已保存的本机运行记录。只读取当前工程的历史，不扫描工程日志。":
            "只读记录 · 当前工程本机历史";
        if (data.skipped) description+=QString("  ·  跳过 %1 条：%2").arg(data.skipped).arg(data.skipReasons.join("； "));
        scope->setVisible(data.entries.isEmpty() || data.skipped>0);
        scope->setText(description);
        scope->setToolTip(description.toHtmlEscaped());
        previousPage->setVisible(data.entries.size()<data.total);
        detailCard->setVisible(!data.entries.isEmpty());
        if(retain){
            // Update the run list and remap comparison options after a new
            // run was archived without tearing down the unchanged selected
            // task, its exact event row, bitfield or micro-wave window.
            QSignalBlocker block(baseline);baseline->clear();
            if(const auto* e=entry();e&&comparable(*e)){
                const int selected=table->indexOfTopLevelItem(table->currentItem());
                for(int i=selected+1;i<data.entries.size();++i)if(comparable(data.entries.at(i)))
                    baseline->addItem(data.entries.at(i).summary.request.runId,i);
                const auto keep=baseline->findText(oldBaseline);if(keep>=0)baseline->setCurrentIndex(keep);
            }
            // Baseline rows are re-indexed, so never leave stale comparison
            // output under a newly selected baseline; original task data is
            // untouched.
            ++compareEpoch;compareData=nullptr;compareLoading=false;comparisonPending=tabs->currentIndex()!=1;
            if(!comparisonPending)renderComparison();
            refreshSelectedOriginal();
            return;
        }
        preservePair=pair;
        preserveBaseline=oldBaseline;
        runSelected();
    }

protected:
    void resizeEvent(QResizeEvent* e) override {
        QWidget::resizeEvent(e);
        const bool compactHeight=height()<545;
        // Keep the selected task next to its run on wide workstations.
        // Stacking both tall cards below the summary hid all but the
        // first task and forced a scroll away from the selected verdict.
        const bool sideBySide=width()>=1190;
        split->setMinimumHeight(sideBySide?345:compactHeight?640:440);
        split->configure("history/list-details",sideBySide?Qt::Horizontal:Qt::Vertical,
                         width()<900,sideBySide?(width()>=1400?4700:3150):2900);
        const bool narrow=width()<780;
        evidenceSplit->configure("history/tasks-evidence",narrow?Qt::Vertical:Qt::Horizontal,narrow,4300);
    }
private:
    QString project;
    std::function<void(Jump)> navigate;
    std::function<void(HistoryIntent)> stage;
    std::function<void(HistoryGroupIntent)> stageGroup;
    RunHistoryPage data;
    nlohmann::json triageData,compareData;
    quint64 triageEpoch=0,compareEpoch=0,trustSelection=0;
    bool triagePending=true,compareLoading=false;
    int groupLimit=2000,memberLimit=2000;
    QTreeWidget *groupList=nullptr,*memberList=nullptr;
    QLabel *groupNotice=nullptr,*memberNotice=nullptr;
    QPushButton *moreGroups=nullptr,*moreMembers=nullptr,*launchGroup=nullptr;
    QTabWidget* tabs=nullptr;
    QPushButton* nextFailure=nullptr;
    bool comparisonPending=false;
    QWidget *detailCard=nullptr,*comparePicker=nullptr;
    QTreeWidget *table=nullptr,*tasks=nullptr,*comparison=nullptr;
    QLabel *count=nullptr,*scope=nullptr,*identity=nullptr,*compareNotice=nullptr,*taskCount=nullptr,
           *taskIdentity=nullptr,*evidenceNote=nullptr,*compareSummary=nullptr,*baselineLabel=nullptr;
    QPushButton *previousPage=nullptr,*moreTasks=nullptr,*moreCompare=nullptr,*locateCase=nullptr,
                *openLog=nullptr,*wave=nullptr,*retry=nullptr,*exact=nullptr,*exportEvidence=nullptr;
    QComboBox* baseline=nullptr;
    QPlainTextEdit *excerpt=nullptr,*evidence=nullptr;
    EventEvidencePanel* eventEvidence=nullptr;
    EvidenceBundlePanel* evidenceBundle=nullptr;
    int bundleTab=-1;
    HistoryIssueView* issueView=nullptr;
    ResultSummary* result=nullptr;
    void updateFirstIssue(){
        const bool selected=canFocusFirst();
        firstIssue->setVisible(selected);
        firstIssue->setText(selected&&eventEvidence->property("eventState")=="legacy"?
            "定位原日志首错":"查看首错与波形");
    }
    void syncResultMode() {
        updateFirstIssue();
        const bool standalone=result->local();
        split->setVisible(!standalone);
        retry->setVisible(!standalone);exact->setVisible(!standalone);
        count->setText(standalone?"本机历史 · 只读":QString("已显示 %1 / %2 条").arg(data.entries.size()).arg(data.total));
    }
    WorkspaceSplit *split=nullptr,*evidenceSplit=nullptr;
    QScrollArea* historyScroll=nullptr;
    RunPair preservePair;
    QString preserveBaseline;
    int pageSize=32, taskLimit=2000, compareLimit=2000;
    QList<int> failureLines;
    int failureLineIndex=-1;
    QFileSystemWatcher originalLogWatch;
    QTimer originalLogRefresh;
    QString observedLogPath,observedLogScope;
    std::string observedLogStamp,observedContextStamp;
    QStringList observedContext;
    QByteArray observedLogDigest;
    bool observedLogVerified=false,forceOriginalRefresh=false;

    static std::string logStamp(const QString& path){
        const QFileInfo info(path);
        if(path.isEmpty()||!info.isFile()||info.isSymLink()||info.canonicalFilePath()!=path)return {};
        try{return events::file_identity(path.toStdString());}
        catch(const std::exception&){return {};}
    }
    std::string contextStamp() const {
        std::string out="task";
        for(const auto& file:observedContext)out+="\n"+logStamp(file);
        return out;
    }
    void armOriginalWatch(){
        QStringList wanted;
        for(const auto& file:observedContext){
            const QFileInfo info(file);
            if(info.isFile()&&!info.isSymLink()&&info.canonicalFilePath()==file)wanted<<file;
            if(info.absoluteDir().exists()&&info.absoluteDir().canonicalPath()==info.absolutePath())wanted<<info.absolutePath();
        }
        if(!observedLogPath.isEmpty()){
            const QFileInfo info(observedLogPath);
            // The path came from a previously validated exact task log.
            // Watch only that file and its original directory for restore.
            if(info.isFile()&&!info.isSymLink()&&info.canonicalFilePath()==observedLogPath)wanted<<observedLogPath;
            if(info.absoluteDir().exists()&&info.absoluteDir().canonicalPath()==info.absolutePath())wanted<<info.absolutePath();
        }
        wanted.removeDuplicates();
        const auto current=originalLogWatch.files()+originalLogWatch.directories();
        QStringList remove,add;
        for(const auto& path:current)if(!wanted.contains(path))remove<<path;
        for(const auto& path:wanted)if(!current.contains(path))add<<path;
        if(!remove.isEmpty())originalLogWatch.removePaths(remove);
        if(!add.isEmpty())originalLogWatch.addPaths(add);
    }

    static QLabel* label(const QString& text,const char* name) {
        auto* result=new QLabel(text);
        result->setTextFormat(Qt::PlainText);
        result->setObjectName(name);
        result->setWordWrap(true);
        return result;
    }
    static QPlainTextEdit* terminal(const char* name) {
        auto* result=new HistoryLog;
        result->setObjectName(name);
        result->setReadOnly(true);
        // Read-only must not mean mouse-only. Qt otherwise may scroll
        // on End instead of moving the original text cursor, leaving a
        // wide EXPECTED/ACTUAL value unreachable by the keyboard.
        result->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
        result->setFocusPolicy(Qt::StrongFocus);
        result->setTabChangesFocus(true);
        result->setLineWrapMode(QPlainTextEdit::NoWrap);
        result->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        result->setMinimumHeight(82);
        return result;
    }
    static QPushButton* button(const QString& title,const char* name) {
        auto* result=new QPushButton(title);
        result->setObjectName(name);
        result->setAutoDefault(false);
        return result;
    }
    QVBoxLayout* card() {
        auto* frame=new QFrame;
        frame->setObjectName("runCard");
        auto* box=new QVBoxLayout(frame);
        box->setContentsMargins(14,12,14,12);
        box->setSpacing(8);
        split->addWidget(frame);
        return box;
    }
    static QTreeWidget* grid(const char* name,const QStringList& headers,const QStringList& keys) {
        auto* result=new QTreeWidget;
        result->setObjectName(name);
        result->setHeaderLabels(headers);
        result->setRootIsDecorated(false);
        result->setUniformRowHeights(true);
        result->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        result->setSelectionBehavior(QAbstractItemView::SelectRows);
        result->setSelectionMode(QAbstractItemView::SingleSelection);
        result->setTextElideMode(Qt::ElideRight);
        result->header()->setSectionsMovable(false);
        result->header()->setStretchLastSection(false);
        result->header()->setMinimumSectionSize(42);
        TableWidths::attach(result,result->header())->configure(QString::fromLatin1(name),keys,false);
        return result;
    }
    static QTreeWidgetItem* makeRow(QTreeWidget* into,const QStringList& cells) {
        auto* result=new QTreeWidgetItem(into,cells);
        for (int col=0;col<cells.size();++col) {
            result->setToolTip(col,cells.at(col).toHtmlEscaped());
            const auto name=into->objectName();const bool number=(name=="runHistoryList"&&col>=3)||(name=="runHistoryTasks"&&col==1)||(name=="historyComparison"&&col==1);
            if(number){result->setFont(col,QFontDatabase::systemFont(QFontDatabase::FixedFont));result->setTextAlignment(col,Qt::AlignRight|Qt::AlignVCenter);}
        }
        return result;
    }
    const RunHistoryEntry* entry() const {
        auto* row=table->currentItem();
        const auto i=row?row->data(0,Qt::UserRole).toInt():-1;
        return i>=0 && i<data.entries.size()?&data.entries.at(i):nullptr;
    }
    RunPair selectedPair() const {
        auto* row=tasks->currentItem();
        return row?RunPair{row->text(0),row->text(1)}:RunPair{};
    }
    static bool comparable(const RunHistoryEntry& e) {
        return e.summary.request.kind==RunKind::Regression && !e.summary.tasks.isEmpty() &&
            e.summary.counts.collected;
    }
    void runSelected() {
        ++trustSelection;
        auto* e=entry();
        taskLimit=compareLimit=2000;
        ++triageEpoch;++compareEpoch;
        triageData=nullptr;compareData=nullptr;triagePending=true;compareLoading=false;
        groupLimit=memberLimit=2000;
        groupList->clear();memberList->clear();launchGroup->setEnabled(false);
        moreGroups->hide();moreMembers->hide();
        groupNotice->setText("选择回归记录并核对原始证据。");
        memberNotice->setText("选择分组查看完整成员。");
        nextFailure->setVisible(e && e->summary.counts.collected &&
            std::any_of(e->summary.tasks.cbegin(),e->summary.tasks.cend(),
                        [](const RunTask& task){return isRetryableVerdict(task.state);}));
        tasks->clear();
        comparison->clear();
        clearEvidence();
        if (e) {
            const auto& req=e->summary.request;
            identity->setText(req.runId+(req.parentRun.isEmpty()?QString():"  ·  父运行 "+req.parentRun)+
                (e->retryMode.isEmpty()?QString():"  ·  "+e->retryMode)+
                (e->retryDifference.isEmpty()?QString():"  ·  "+e->retryDifference)+
                (req.transactions.isEmpty()?QString():"  ·  事务数 "+req.transactions)+
                (req.requestedJobs>0?QString("  ·  并行请求 %1 / 实际 %2").arg(req.requestedJobs).arg(req.effectiveJobs):QString())+
                (e->summary.recordedCounts?QString("  ·  原始声明通过 %1 / %2；当前正式通过 %3 / %4")
                    .arg(e->summary.recordedCounts->passed).arg(e->summary.recordedCounts->tasks)
                    .arg(e->summary.counts.passed).arg(e->summary.counts.tasks):QString())+
                (e->summary.reason.isEmpty()?QString():"  ·  "+e->summary.reason));
            identity->setToolTip(identity->text().toHtmlEscaped());
            excerpt->setPlainText(e->tail.isEmpty()?"终端摘录未采集。":e->tail);
        } else {
            identity->clear();
            excerpt->setPlainText("本项目没有已保留的运行记录。");
        }
        if (!preservePair.first.isEmpty() && e) {
            const auto& saved=e->summary.tasks;
            const auto found=std::find_if(saved.begin(),saved.end(),[&](const RunTask& t){return t.pair==preservePair;});
            if (found!=saved.end()) taskLimit=qMax(2000,(int(std::distance(saved.begin(),found))/2000+1)*2000);
        }
        appendTasks();
        if (!preservePair.first.isEmpty() && e) {
            for (int i=0;i<tasks->topLevelItemCount();++i) {
                auto* row=tasks->topLevelItem(i);
                if (RunPair{row->text(0),row->text(1)}==preservePair) {tasks->setCurrentItem(row);break;}
            }
        }
        // Preserve an explicit choice on refresh. Never infer an identity
        // from terminal text or load thousands of hidden tasks on entry.
        if(!result->local()&&e&&!tasks->currentItem()&&e->summary.counts.collected){
            const auto& list=e->summary.tasks;
            for(int i=0;i<tasks->topLevelItemCount()&&i<list.size();++i){
                const auto& task=list.at(i);
                if(task.judgment&&(list.size()==1||task.state==TaskState::Failed)){
                    tasks->setCurrentItem(tasks->topLevelItem(i));
                    break;
                }
            }
        }
        preservePair={};
        {
            QSignalBlocker block(baseline);
            baseline->clear();
            if (e && comparable(*e)) {
                const auto selected=table->indexOfTopLevelItem(table->currentItem());
                for (int i=selected+1;i<data.entries.size();++i) {
                    const auto& other=data.entries.at(i);
                    if (comparable(other))
                        baseline->addItem(other.summary.request.runId,i);
                }
                const auto keep=baseline->findText(preserveBaseline);
                if (keep>=0) baseline->setCurrentIndex(keep);
            }
        }
        preserveBaseline.clear();
        comparisonPending=tabs->currentIndex()!=1;
        // Keep compareNotice visible with fixed single-line height so tabs and
        // inner table headers never shift vertically when switching records.
        compareNotice->setVisible(true);
        compareNotice->setText(!e?QString("选择运行记录查看详情"):
                               baseline->count()?QString("选择更早回归作为基准（共 %1 条，需核对源身份）").arg(baseline->count()):
                               QString("没有可比较的上次回归"));
        if (!comparisonPending) renderComparison();
        if(tabs->currentIndex()==3) requestTriage();
    }
    static QString txt(const nlohmann::json& j,const char* name) {
        return QString::fromStdString(j.value(name,std::string{}));
    }
    const nlohmann::json* selectedGroup() const {
        auto* item=groupList->currentItem();
        if(!item || !triageData.contains("groups")) return nullptr;
        const auto& groups=triageData.at("groups");
        const auto i=item->data(0,Qt::UserRole).toInt();
        return i>=0 && static_cast<size_t>(i)<groups.size()?&groups.at(i):nullptr;
    }
    void appendGroups() {
        if(!triageData.contains("groups")) return;
        const auto& groups=triageData.at("groups");
        for(int i=groupList->topLevelItemCount();i<groupLimit && static_cast<size_t>(i)<groups.size();++i) {
            const auto& g=groups.at(i);
            const auto& members=g.at("members");
            const bool eligible=!members.empty() && std::all_of(members.begin(),members.end(),[](const auto& m){
                return m.value("retryable",false);});
            auto* row=makeRow(groupList,{txt(g,"kind"),txt(g,"channel"),txt(g,"field"),txt(g,"timing"),
                QString::number(qulonglong(members.size())),eligible?"证据已核对":"未确认/未运行"});
            row->setData(0,Qt::UserRole,i);
        }
        moreGroups->setVisible(static_cast<size_t>(groupList->topLevelItemCount())<groups.size());
        groupNotice->setText(QString("分组 %1 / %2 · 共 %3 项 · 证据不足不会判为已修复")
            .arg(groupList->topLevelItemCount()).arg(qulonglong(groups.size())).arg(qulonglong(triageData.value("tasks",size_t(0)))));
        if(groupList->topLevelItemCount() && !groupList->currentItem()) groupList->setCurrentItem(groupList->topLevelItem(0));
    }
    void appendMembers() {
        const auto* group=selectedGroup();
        launchGroup->setEnabled(false);moreMembers->hide();
        if(!group) {memberNotice->setText("选择分组查看完整成员。");return;}
        const auto& members=group->at("members");
        for(int i=memberList->topLevelItemCount();i<memberLimit && static_cast<size_t>(i)<members.size();++i) {
            const auto& m=members.at(i);
            makeRow(memberList,{txt(m,"case"),txt(m,"seed"),txt(m,"evidence"),txt(m,"diagnostic")});
        }
        const bool eligible=!members.empty() && std::all_of(members.begin(),members.end(),[](const auto& m){
            return m.value("retryable",false);});
        memberNotice->setText(QString("已显示 %1 / %2 项 · 重跑使用完整分组（不受分页限制）")
            .arg(memberList->topLevelItemCount()).arg(qulonglong(members.size())));
        moreMembers->setVisible(static_cast<size_t>(memberList->topLevelItemCount())<members.size());
        launchGroup->setEnabled(eligible);
        launchGroup->setText(QString("原样重跑本组（%1）").arg(qulonglong(members.size())));
        launchGroup->setToolTip(eligible?"只使用已核对的原始配对和配置；启动前重新验证。":"未确认或缺测证据不得当作已验证的失败分组。");
    }
    void requestTriage() {
        triagePending=false;
        const auto* e=entry();
        if(!e || e->summary.request.kind!=RunKind::Regression) {
            groupNotice->setText("失败分组仅用于已归档的回归任务。");return;
        }
        const auto generation=++triageEpoch;
        auto manifest=triageHistoryManifest(*e);
        const auto root=project.toStdString();
        groupNotice->setText("后台核对原始日志 SHA 与历史判定…");
        auto* watch=new QFutureWatcher<nlohmann::json>(this);
        connect(watch,&QFutureWatcher<nlohmann::json>::finished,this,[this,watch,generation]{
            auto result=watch->result();watch->deleteLater();
            if(generation!=triageEpoch) return;
            if(result.contains("error")) {
                groupNotice->setText("证据无法核对："+txt(result,"error"));return;
            }
            triageData=std::move(result);appendGroups();
        });
        watch->setFuture(QtConcurrent::run([manifest=std::move(manifest),root]{
            try {
                auto index=triage::inspect_history(sv::path_from_utf8(root),manifest);
                return triage::summarize(index).json;
            }catch(const std::exception& ex){return nlohmann::json{{"error",ex.what()}};}
        }));
    }
    void appendTasks() {
        auto* e=entry();
        const auto actual=e?e->summary.tasks.size():0;
        const auto total=e?qMax<qsizetype>(actual,e->summary.counts.tasks):0;
        if (e) for (qsizetype i=tasks->topLevelItemCount();i<actual && i<taskLimit;++i) {
            const auto& task=e->summary.tasks.at(i);
            auto state=e->summary.counts.collected?historyTaskState(task.state):QString("未采集");
            if(task.recordedState&&*task.recordedState!=task.state)
                state="原判 "+historyTaskState(*task.recordedState)+" · 当前 "+state;
            QStringList sources;
            if (task.evidenceSources&1) sources<<"任务结束事件";
            if (task.evidenceSources&2) sources<<"回归汇总";
            if (task.evidenceSources&4) sources<<"单次仿真证据";
            makeRow(tasks,{task.pair.first,task.pair.second,state,
                           sources.isEmpty()?QString("未标注"):sources.join(" + ")});
        }
        taskCount->setText(actual?QString("已显示 %1 / %2 项").arg(tasks->topLevelItemCount()).arg(total):
            total?QString("有 %1 个请求；任务明细未采集").arg(total):QString("无可查看任务"));
        if (actual && total>actual)
            taskCount->setText(taskCount->text()+QString("  ·  %1 项未采集明细").arg(total-actual));
        moreTasks->setVisible(tasks->topLevelItemCount()<actual);
        tasks->setVisible(actual>0);
    }
    static QList<int> findFailureLines(const QString& text) {
        static const QRegularExpression failRe(
            R"re(\[SCB MISMATCH\]|\[DIFF\]|\[SVUT_FAIL_V1\]|\[SVUT_ISSUE_V1\]|\[FAIL\]|\[ERROR\]|\[FATAL\]|\bUVM_(?:ERROR|FATAL)\b|\bSIMULATION FAIL\b|\bWATCHDOG TIMEOUT\b|\bDRAIN TIMEOUT\b|\bTEST_FAIL\b|\bassert on\b|\b(?:Error|ERROR|FATAL)\s*:)re");
        static const QRegularExpression zeroSummaryRe(
            R"re(\b(?:UVM_ERROR|UVM_FATAL|Errors|FAIL)\s*[:=]\s*0\b)re");
        QList<int> lines;
        int lineNo=0;
        qsizetype pos=0;
        const qsizetype len=text.size();
        while (pos<=len) {
            qsizetype nl=text.indexOf(u'\n',pos);
            if (nl<0) nl=len;
            const auto line=text.mid(pos,nl-pos);
            if (!line.isEmpty() && failRe.match(line).hasMatch() && !zeroSummaryRe.match(line).hasMatch())
                lines<<lineNo;
            if (nl==len) break;
            pos=nl+1;
            ++lineNo;
        }
        return lines;
    }
    bool jumpToFailureLine(int matchIdx) {
        if (failureLines.isEmpty()) {
            evidence->setExtraSelections({});
            failureLineIndex=-1;
            return false;
        }
        const int n=int(failureLines.size());
        const int idx=((matchIdx%n)+n)%n;
        const int lineNo=failureLines.at(idx);
        const auto block=evidence->document()->findBlockByNumber(lineNo);
        if (!block.isValid()) return false;
        QTextCursor cursor(block);
        evidence->setTextCursor(cursor);
        evidence->centerCursor();
        QTextEdit::ExtraSelection hi;
        const bool dark=palette().color(QPalette::Window).lightness()<128;
        hi.format.setBackground(dark?QColor("#4C1D24"):QColor("#FEE2E2"));
        hi.format.setProperty(QTextFormat::FullWidthSelection,true);
        hi.cursor=cursor;
        hi.cursor.clearSelection();
        evidence->setExtraSelections({hi});
        failureLineIndex=idx;
        return true;
    }
    void clearEvidence() {
        if(issueView)issueView->restore();
        firstIssue->hide();
        result->clearTask();
        originalLogRefresh.stop();forceOriginalRefresh=false;
        observedContext.clear();observedContextStamp.clear();
        observedLogPath.clear();observedLogScope.clear();observedLogStamp.clear();observedLogDigest.clear();observedLogVerified=false;
        armOriginalWatch();
        if (eventEvidence) eventEvidence->reset();
        if (evidenceBundle) {
            evidenceBundle->clearSelection();
            if(tabs->currentIndex()==bundleTab) tabs->setCurrentIndex(0);
            tabs->setTabVisible(bundleTab,false);
        }
        failureLines.clear();
        failureLineIndex=-1;
        taskIdentity->setText("选择一个具体任务查看原始证据");
        evidence->setExtraSelections({});
        evidence->clear();
        evidenceNote->setText("未选择任务。终端摘录不能当作本任务的原始证据。");
        for (auto* b:{locateCase,retry,exact,openLog,wave,exportEvidence}) b->setEnabled(false);
    }
    bool retryable(const RunHistoryEntry& e) const {
        const auto i=tasks->currentItem()?tasks->indexOfTopLevelItem(tasks->currentItem()):-1;
        return e.summary.counts.collected && i>=0 && i<e.summary.tasks.size() &&
            isRetryableVerdict(e.summary.tasks.at(i).state);
    }
    QString sourceChange(const RunHistoryEntry& e) const {
        if (e.summary.request.transactions.isEmpty()) return "未记录原始事务数";
        if (!e.source.usable()) return e.source.difference({});
        return e.source.difference(captureSource(project,e.source.profile));
    }
    void taskSelected() {
        ++trustSelection;
        // Preserve an exact previously validated path through a removal
        // of this same selected log, so a genuine restore can be noticed.
        const auto previousScope=observedLogScope,previousPath=observedLogPath;
        clearEvidence(); // A new selection can never retain the previous file or evidence.
        auto* e=entry();
        const auto pair=selectedPair();
        if (result->local() || !e || pair.first.isEmpty() || pair.second.isEmpty()) return;
        taskIdentity->setText(pair.first+"  ·  原始种子 "+pair.second);
        locateCase->setEnabled(true);
        exportEvidence->setEnabled(true);
        retry->setEnabled(retryable(*e));
        if (retry->isEnabled()) {
            const auto change=sourceChange(*e);
            exact->setEnabled(change.isEmpty());
            exact->setToolTip(change.isEmpty()?"输入已核对，仅带入原配置，启动前再次校验。":change.toHtmlEscaped());
            taskIdentity->setText(taskIdentity->text()+"  ·  "+(change.isEmpty()?"输入已核对":"仅当前工程可重跑  "+change));
        }
        const auto eventPath=historyEventLogPath(project,*e,pair);
        const auto relative=e->proof.directory+"/sim_"+pair.first+"_"+pair.second+".log";
        const auto run=e->summary.request.runId,task=pair.first+"_"+pair.second;
        const auto digest=e->proof.logs.value(relative);
        observedLogScope=run+"\n"+pair.first+"\n"+pair.second;
        observedLogPath=eventPath.isEmpty()&&observedLogScope==previousScope?previousPath:eventPath;
        observedLogDigest=digest;
        if(!observedLogPath.isEmpty()&&e->summary.request.kind==RunKind::Regression){
            const auto dir=QFileInfo(observedLogPath).absolutePath();
            observedContext<<dir+"/judgment_"+task+".json"<<dir+"/triage_run.json";
#ifdef Q_OS_LINUX
            observedContext<<"/etc/svut/qualified-runs.v1.json";
#endif
        }
        observedContextStamp=contextStamp();
        const auto beforeLog=logStamp(observedLogPath);
        eventEvidence->load(eventPath,run,task,digest);
        eventEvidence->setDecodeContext(project,e->trustIdentity,run);
        const auto vcdKey=scopedVcdRelative(e->proof.directory,pair);
        const auto vcd=historyVcdPath(project,*e,pair);
        const auto full=e->proof.fullVcds.value(vcdKey);
        eventEvidence->setWaveSource(waveContext(project,e->trustIdentity,run,task,vcd,full,digest));
        auto jump=waveJumpContext(project,e->trustIdentity,run,task,e->proof.directory,
            vcd,full,digest,e->proof.waveJumpSources.value(relative));
        // The path-copy action below checks the simulator's USDB. D10/D05
        // carry separate full VCD receipts. Never imply that selecting
        // history verified today's bytes, or relabel a missing USDB as a
        // missing VCD when one of those receipts is available.
        const bool externalVcd=full.isEmpty()&&jump.source&&jump.source->wave.path.ends_with(".vcd");
        eventEvidence->setWaveJumpSource(std::move(jump));
        auto proof=verifyHistoryEvidence(project,*e,pair,true);
        observedLogStamp=logStamp(observedLogPath);
        if(beforeLog!=observedLogStamp){proof.logPath.clear();proof.bytes.clear();proof.logProblem="原始日志在核对期间已变化。";}
        const bool haveLog=!proof.logPath.isEmpty() && proof.logProblem.isEmpty();
        observedLogVerified=haveLog;
        updateFirstIssue();
        armOriginalWatch();
        const bool haveWave=!proof.wavePath.isEmpty() && proof.waveProblem.isEmpty();
        openLog->setEnabled(haveLog);
        openLog->setToolTip(haveLog?proof.logPath.toHtmlEscaped():proof.logProblem.toHtmlEscaped());
        wave->setEnabled(haveWave);
        wave->setToolTip(haveWave?("复制已核对的波形路径："+proof.wavePath).toHtmlEscaped():
            (!vcd.isEmpty()||externalVcd?QString("无可复制的已核验 USDB 路径。请在首错中查看或跳转 VCD。"):
                                         proof.waveProblem.toHtmlEscaped()));
        if (haveLog) {
            const auto text=QString::fromUtf8(proof.bytes).replace("\r\n","\n").replace('\r','\n');
            evidence->setPlainText(text);
            failureLines=findFailureLines(text);
        }
        if(!haveLog&&!proof.logProblem.contains("文本预览受限"))
            taskIdentity->setText(taskIdentity->text()+" · 原始日志不可核对");
        // Revalidate only the selected actual receipt, asynchronously; never
        // trust an archived SMOKE or FULL claim, and never rehash every row
        // of a large history table. Preserve the original label separately.
        const auto selected=std::find_if(e->summary.tasks.cbegin(),e->summary.tasks.cend(),
            [&](const RunTask& t){return t.pair==pair;});
        if(selected!=e->summary.tasks.cend()&&selected->recordedState){
            const auto original=historyTaskState(*selected->recordedState);
            const bool auditable=haveLog||(!eventPath.isEmpty()&&proof.logProblem.contains("文本预览受限"));
            result->task(*e,*selected,auditable?QString{}:proof.logProblem);
            if(auditable){
                const auto generation=trustSelection;
                const auto expectedLogStamp=observedLogStamp;
                const auto root=project;
                const auto archived=*e;
                taskIdentity->setText(taskIdentity->text()+" · 历史原判："+original+" · 当前证据核验中");
                auto audit=std::make_shared<svut::audit::Result>();
                auto* watch=new QFutureWatcher<std::optional<judge::Outcome>>(this);
                connect(watch,&QFutureWatcher<std::optional<judge::Outcome>>::finished,this,
                    [this,watch,generation,run,pair,original,expectedLogStamp,audit,task=*selected]{
                    const auto outcome=watch->result();watch->deleteLater();
                    if(generation!=trustSelection||result->local()||!entry()||entry()->summary.request.runId!=run||
                       selectedPair()!=pair)return;
                    if(expectedLogStamp.empty()||logStamp(observedLogPath)!=expectedLogStamp||
                       observedContextStamp!=contextStamp()){refreshSelectedOriginal(true);return;}
                    auto text=taskIdentity->text();text.replace(" · 当前证据核验中",QString{});
                    if(!outcome){
                        result->task(*entry(),task,"日志、任务旁证或授权信息未核验");
                        taskIdentity->setText(text+" · 当前原始证据不可核验");return;
                    }
                    result->task(*entry(),task,{},&*outcome,audit.get());
                    const auto status=QString::fromStdString(outcome->status());
                    const auto qualification=QString::fromStdString(outcome->context.qualification);
                    taskIdentity->setText(text+" · 当前核验："+status+" · 资格 "+qualification);
                    if(auto* item=tasks->currentItem())
                        item->setText(2,"原判 "+original+" · 当前 "+status+" ("+qualification+")");
                });
                watch->setFuture(QtConcurrent::run([root,archived,pair,audit]{return revalidateHistoryTask(root,archived,pair,audit.get());}));
            }else taskIdentity->setText(taskIdentity->text()+" · 历史原判："+original+" · 当前证据未核验");
        }
        const auto logText=haveLog?QString("原日志已核对"):proof.logProblem.contains("已变化")?
                               QString("原始日志缺失或已变化"):proof.logProblem.contains("文本预览受限")?
                               QString("原日志文本预览受限"):QString("原日志未采集");
        const auto waveText=haveWave?QString("波形已核对"):proof.waveProblem.contains("已经变化")?
            QString("USDB 波形已变化"):!vcd.isEmpty()?QString("VCD 在打开微波形时核验"):
            externalVcd?QString("VCD 在跳转外部查看器时核验"):
            !full.isEmpty()?QString("VCD 原件缺失或路径已变化"):QString("波形未采集");
        evidenceNote->setText(QStringList{logText,waveText}.join("  ·  "));
        evidenceNote->setToolTip(QStringList{haveLog?logText:proof.logProblem,
                                            haveWave||!vcd.isEmpty()||externalVcd||!full.isEmpty()?waveText:proof.waveProblem}.join("  ·  ").toHtmlEscaped());
    }
    void renderComparison() {
        comparisonPending=false;
        comparison->clear();
        auto* now=entry();
        const auto idx=baseline->currentData().toInt();
        const bool can=now && baseline->currentIndex()>=0 && idx>=0 && idx<data.entries.size();
        baseline->setEnabled(can);
        const bool chooseBaseline=can && baseline->count()>1;
        baseline->setVisible(chooseBaseline);
        baselineLabel->setVisible(chooseBaseline);
        comparePicker->hide();
        moreCompare->hide();
        comparison->setVisible(can);
        if (!can) {
            compareSummary->setText("需要同工程两次采集到任务明细的回归；没有用例或种子信息时不会猜测。");
            return;
        }
        const auto& prior=data.entries.at(idx);
        const auto& curr=now->summary;
        if(now->source.usable() && prior.source.usable()) {
            renderTrustedComparison(*now,prior,chooseBaseline);
            return;
        }
        // Frozen old history rows are transport observations only. Keep their
        // identity/status comparison for earlier Studio workflows, but never
        // call a status change a confirmed repair.

        QMap<RunPair,TaskState> previous;
        for (const auto& t:prior.summary.tasks) previous.insert(t.pair,t.state);
        int total=0, added=0, missing=0, changed=0;
        for (const auto& t:curr.tasks) {
            const auto found=previous.find(t.pair);
            if (found==previous.end()) {
                ++added;
                if (total++<compareLimit)
                    makeRow(comparison,{t.pair.first,t.pair.second,"不适用",historyTaskState(t.state),"新增"});
                continue;
            }
            const auto old=*found;
            previous.erase(found);
            if (old!=t.state) ++changed;
            if (total++<compareLimit)
                makeRow(comparison,{t.pair.first,t.pair.second,historyTaskState(old),historyTaskState(t.state),
                                    old==t.state?"一致":"状态变化"});
        }
        for (auto i=previous.cbegin();i!=previous.cend();++i) {
            ++missing;
            if (total++<compareLimit)
                makeRow(comparison,{i.key().first,i.key().second,historyTaskState(i.value()),"不适用","缺失"});
        }
        comparison->setToolTip("未核验旧记录 · 仅按相同注册名和原始种子配对，不代表已修复");
        compareSummary->setText(QString("基准 %1  →  当前 %2\n已显示 %3 / %4 项  ·  变化 %5  ·  新增 %6  ·  缺失 %7。未核验旧记录，不代表已修复。")
            .arg(prior.summary.request.runId,curr.request.runId).arg(comparison->topLevelItemCount())
            .arg(total).arg(changed).arg(added).arg(missing));
        moreCompare->setVisible(total>compareLimit);
        comparePicker->setVisible(chooseBaseline || total>compareLimit);
    }
    void renderTrustedComparison(const RunHistoryEntry& now,const RunHistoryEntry& old,bool chooseBaseline) {
        comparePicker->setVisible(chooseBaseline);
        if(compareData.is_null()) {
            if(compareLoading) return;
            compareLoading=true;
            const auto epoch=++compareEpoch;
            auto current=triageHistoryManifest(now),prior=triageHistoryManifest(old);
            const auto root=project.toStdString();
            compareSummary->setText("后台核对两次回归的原始身份与证据…");
            auto* watch=new QFutureWatcher<nlohmann::json>(this);
            connect(watch,&QFutureWatcher<nlohmann::json>::finished,this,[this,watch,epoch]{
                auto result=watch->result();watch->deleteLater();
                if(epoch!=compareEpoch) return;
                compareLoading=false;compareData=std::move(result);
                renderComparison();
            });
            watch->setFuture(QtConcurrent::run([current=std::move(current),prior=std::move(prior),root]{
                try {
                    auto a=triage::inspect_history(sv::path_from_utf8(root),current);
                    auto b=triage::inspect_history(sv::path_from_utf8(root),prior);
                    return triage::summarize(a,&b).json;
                } catch(const std::exception& e) {return nlohmann::json{{"error",e.what()}};}
            }));
            return;
        }
        if(compareData.contains("error") || compareData.value("baseline",std::string{})!="comparable") {
            compareSummary->setText("不可比：原始参数、模型/规则、构建、运行模式或证据身份未核验。"+txt(compareData,"error"));
            return;
        }
        const auto& changes=compareData.at("changes");
        int resolved=0,notRun=0,unknown=0;
        for(size_t i=0;i<changes.size();++i) {
            const auto& c=changes.at(i);
            const auto state=txt(c,"state");
            resolved+=state=="resolved";notRun+=state=="not_run";unknown+=state=="unverified";
            if(i>=static_cast<size_t>(compareLimit)) continue;
            const auto display=state=="not_run"?QStringLiteral("未运行（not_run）"):
                state=="resolved"?QStringLiteral("已修复（resolved）"):state;
            makeRow(comparison,{txt(c,"case"),txt(c,"seed"),txt(c,"previous"),txt(c,"current"),display});
        }
        comparison->setToolTip("基于已核实输入身份及每任务实际审计；仅正式通过才可确认修复。");
        compareSummary->setText(QString("已核对 %1 / %2 项 · 已修复 %3 · 未运行 %4 · 未验证 %5")
            .arg(comparison->topLevelItemCount()).arg(qulonglong(changes.size())).arg(resolved).arg(notRun).arg(unknown));
        moreCompare->setVisible(changes.size()>static_cast<size_t>(compareLimit));
        comparePicker->setVisible(chooseBaseline || moreCompare->isVisible());
    }
};
} // namespace

void Window::refreshTrustHUD() {
    if(taskWorkspace)taskWorkspace->setCoverageEnabled(!busy);
    if(!trustHud || !history || !nav)return;
    if(liveHudRoot!=root){liveHudRoot=root;liveHud.reset();selectedHistoryHud.reset();hudHistoryKey.clear();}
    const bool pending=!history->isClean()||document.value("gui")["draft"].toBool()||configPanelEditing()||pendingCaseInput();
    const bool historical=currentPage()==History;
    const bool overviewHistory=currentPage()==Overview&&overviewFacts&&overviewFacts->key==overviewFactsIdentity()&&
        overviewFacts->archive&&(overviewFacts->error||!lastRun||!lastRun->ledger.active()||
        lastRun->ledger.summary().request.runId!=overviewFacts->archive->summary.request.runId);
    if(scenarioCoverage)scenarioCoverage->setProject(root,QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
        ".exe"
#endif
        ,busy,pending,stale);
    if(validationTools){
        if(validationToolsRoot!=root){
            validationToolsRoot=root;
            validationTools->hide();
        }
        QString cli=QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
            ".exe"
#endif
        ;
        validationTools->setContext(root,cli,busy,pending,stale);
    }

    if(dpiModel){
        if(dpiModelRoot!=root){dpiModelRoot=root;dpiModel->hide();dpiModel->reset();}
        QString cli=QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
            ".exe"
#endif
        ;
        dpiModel->setContext(root,cli,busy,pending,stale);
    }
    if(aiAssist){
        if(aiAssistRoot!=root){aiAssistRoot=root;aiAssist->hide();aiAssist->tabs()->setCurrentIndex(0);}
        QString cli=QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
            ".exe"
#endif
        ;
        if(aiDiagnosis){aiDiagnosis->setProject(root);aiDiagnosis->setCli(cli);aiDiagnosis->setBusy(busy);}
        if(aiDraft){aiDraft->setProject(root);aiDraft->setCli(cli);aiDraft->setBusy(busy);}
        if(aiCoverageSuggestions)aiCoverageSuggestions->setProject(root,cli);
    }

    if(hotReverify){
        const auto* activeHistory=historical&&runHistory&&runRoot==root?
            static_cast<RunHistoryBoard*>(runHistory)->resultHeader():nullptr;
        const bool localActive=activeHistory&&!activeHistory->localState.isEmpty();
        hotReverify->setTaskRegionVisible(taskWorkspace&&taskWorkspace->zone()==3&&!localActive);
        const bool blocked=pending||QApplication::activeModalWidget()||localActive;
        // A safe implementation-only RTL change can be stale against the
        // old IR; E08 independently checks interface and exact disk source.
        // Never re-copy large history evidence merely on periodic HUD ticks.
        QString key=root+"\n"+QString::number(blocked)+"\n"+QString::number(busy);
        const RunHistoryEntry* entry=nullptr;RunPair pair;
        if(historical&&runHistory&&runRoot==root){
            auto* board=static_cast<RunHistoryBoard*>(runHistory);
            entry=board->trustEntry();pair=board->trustPair();
            key+="\nH"+QString::number(board->trustSelectionVersion());
            if(entry)key+="\n"+entry->summary.request.runId;
        }else if(lastRun)key+="\nR"+lastRun->runId;
        if(key!=hotContextKey){
            hotContextKey=key;
            hotReverify->setContext(root,blocked,busy,entry?std::optional<RunHistoryEntry>(*entry):std::nullopt,pair);
        }
    }
    TrustHudEvidence selected;
    if(lastRun && lastRun->ledger.active() && lastRun->ledger.summary().request.kind!=RunKind::Tool) {
        const auto& run=lastRun->ledger.summary();
        // Never walk a 10,000-task ledger every timer refresh. The busy
        // state alone blocks current signoff while actual execution runs.
        if(!busy && (!liveHud || liveHud->run!=run.request.runId || liveHud->proof!=lastRun->trustIdentity))
            liveHud=std::make_shared<TrustHudEvidence>(trustHudEvidence(run,lastRun->trustIdentity));
    }
    if(historical) {
        if(runHistory && runRoot==root){
            auto* board=static_cast<RunHistoryBoard*>(runHistory);
            board->refreshSelectedOriginal();
            if(auto* summary=board->resultHeader())selected=*summary;
            else if(const auto* e=board->trustEntry()){
                const auto key=root+"\n"+e->summary.request.runId+"\n"+QString::number(board->trustSelectionVersion());
                if(!selectedHistoryHud || hudHistoryKey!=key){
                    hudHistoryKey=key;
                    selectedHistoryHud=std::make_shared<TrustHudEvidence>(trustHudEvidence(e->summary,e->trustIdentity,board->trustPair()));
                }
                selected=*selectedHistoryHud;
            }
        }
    } else if(overviewHistory)selected=overviewFacts->hud;
    else if(liveHud) selected=*liveHud;
    trustHud->setContext(root,pending,historical||overviewHistory,busy&&!backendQuickBusy,selected);
    if(historical&&runHistory&&runRoot==root)
        static_cast<RunHistoryBoard*>(runHistory)->setVersionNotice(trustHud->applicabilityText());
    refreshOverviewWhenChanged();
}
void Window::resetCoverageSurface(){
    coverageGapM04Pinned=false;
    if(scenarioCoverage)scenarioCoverage->clearContext();
    delete coverageTabs;coverageTabs=nullptr;scenarioCoverage=nullptr;codeCoverage=nullptr;coverageGap=nullptr;coverageMerge=nullptr;ev04Behaviors=nullptr;multiclockPanel=nullptr;multiclockContextKey.clear();
    coverageLog.clear();coverageDigest.clear();coverageRun.clear();coverageTask.clear();coverageCase.clear();coverageSeed.clear();
}
void Window::syncCoverageContext(){
    if(!scenarioCoverage||!taskWorkspace||root.isEmpty())return;
    const auto selection=taskWorkspace->selection();
    const auto run=selection.value("run").toString(),task=selection.value("task").toString();
    const RunPair pair{selection.value("case").toString(),selection.value("seed").toString()};
    const auto executable=QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
        ".exe"
#endif
        ;
    scenarioCoverage->setProject(root,executable,busy,!history->isClean()||configPanelEditing()||pendingCaseInput()||
        document.value("gui").toObject().value("draft").toBool(),stale);
    if(coverageMerge){coverageMerge->setProject(root,executable);coverageMerge->setHistoryContext(historyRecordPath(root,run));}
    if(ev04Behaviors)ev04Behaviors->setProject(root);
    if(multiclockPanel)multiclockPanel->setProject(root,executable);
    const auto noEvidence=[&]{
        coverageLog.clear();coverageDigest.clear();coverageRun.clear();coverageTask.clear();coverageCase.clear();coverageSeed.clear();
        scenarioCoverage->setContext(root,executable,{},{},{},{},{},{});
        if(coverageGap&&!coverageGapM04Pinned)coverageGap->setContext(root,executable,{},{},{},{},{},{});
        if(multiclockPanel&&!multiclockContextKey.isEmpty()&&!coverageBusy){multiclockContextKey.clear();multiclockPanel->setRunContext({},{},{},{});}
    };
    if(run.isEmpty()||pair.first.isEmpty()||pair.second.isEmpty()||task!=pair.first+"_"+pair.second){
        noEvidence();return;
    }
    std::optional<RunHistoryEntry> source;
    if(runHistory&&runRoot==root){
        auto* board=static_cast<RunHistoryBoard*>(runHistory);
        if(const auto* e=board->trustEntry();e&&e->summary.request.runId==run&&board->trustPair()==pair)source=*e;
    }
    if(!source){
        // Most completed live runs have a persisted entry. Match exact run
        // and exact raw pair; never use a same-named newer/older log.
        const auto page=readRunHistory(root,128);
        for(const auto& e:page.entries)if(e.summary.request.runId==run){source=e;break;}
    }
    if(!source){noEvidence();return;}
    const auto log=historyEventLogPath(root,*source,pair);
    const auto relative=source->proof.directory+"/sim_"+pair.first+"_"+pair.second+".log";
    const auto sha=source->proof.logs.value(relative);
    if(log.isEmpty()||sha.size()!=32){noEvidence();return;}
    const auto dir=QFileInfo(log).absolutePath();
    coverageLog=log;coverageDigest=QString::fromLatin1(sha.toHex());coverageRun=run;coverageTask=task;
    coverageCase=pair.first;coverageSeed=pair.second;
    scenarioCoverage->setContext(root,executable,log,run,task,coverageDigest,
        {"--proof-dir",dir,"--case",pair.first,"--seed",pair.second},pair.second);
    if(coverageGap&&!coverageGapM04Pinned)coverageGap->setContext(root,executable,log,run,task,coverageDigest.toLatin1(),
        {"--proof-dir",dir,"--case",pair.first,"--seed",pair.second},pair.second);
    if(multiclockPanel&&!coverageBusy){
        const auto key=run+"\n"+task+"\n"+coverageDigest;
        if(multiclockContextKey!=key){multiclockContextKey=key;multiclockPanel->setRunContext(log,run,task,coverageDigest.toLatin1());}
    }
}
void Window::showCoverageSurface(int tab){
    if(!taskWorkspace||taskWorkspace->stage()!=5||currentPage()!=Regression||root.isEmpty()||busy||!runPage)return;
    if(!coverageTabs){
        coverageTabs=new QTabWidget(this);
        coverageTabs->setObjectName("coverageWorkspaceTabs");
        coverageTabs->setDocumentMode(true);
        scenarioCoverage=new ScenarioCoveragePanel(coverageTabs);
        const auto bound=root;
        scenarioCoverage->setReadyHandler([this,bound]{
            return root==bound&&!busy&&!stale&&history->isClean()&&!configPanelEditing()&&!pendingCaseInput()&&
                !document.value("gui").toObject().value("draft").toBool()&&!QApplication::activeModalWidget();
        });
        scenarioCoverage->setBusyHandler([this,bound](bool active){
            if(root!=bound)return;
            if(active){if(busy)return;coverageBusy=true;busy=true;}
            else{if(!coverageBusy)return;coverageBusy=false;busy=false;}
            ++generation;refreshReviewActions();refreshTrustHUD();if(!active)updateOverview();
        });
        scenarioCoverage->setReloadHandler([this,bound]{if(root==bound&&!busy)openProject(root);});
        scenarioCoverage->setLocatorHandler([this,bound](const nlohmann::json& locator){
            try {
                if(root!=bound||!coverageTabs||!coverageTabs->isVisible()||coverageLog.isEmpty()||
                   locator.value("run_id",std::string{})!=coverageRun.toStdString()||
                   locator.value("task_id",std::string{})!=coverageTask.toStdString()||
                   locator.value("raw_sha256",std::string{})!=coverageDigest.toStdString()||
                   !locator.contains("event_seq")||!locator.at("event_seq").is_number_unsigned()){
                    report("未采集对应原始 E03 事件，保留实际覆盖记录。");return;
                }
                const auto log=coverageLog,sha=coverageDigest,run=coverageRun,task=coverageTask;
                const RunPair pair{coverageCase,coverageSeed};
                auto* watcher=new QFutureWatcher<bool>(this);
                connect(watcher,&QFutureWatcher<bool>::finished,this,[this,watcher,bound,log,sha,run,task,pair,locator]{
                    const bool valid=watcher->result();watcher->deleteLater();
                    if(root!=bound||!coverageTabs||!coverageTabs->isVisible()||coverageLog!=log||coverageRun!=run||coverageTask!=task||coverageDigest!=sha)return;
                    if(!valid){report("原始证据已变化或不可核验；不跳转。");return;}
                    selectPage(History);
                    auto* board=runHistory?static_cast<RunHistoryBoard*>(runHistory):nullptr;
                    if(!board||!board->selectArchivedTask(run,pair)){report("此档案任务未在当前历史索引中，保留原始覆盖记录。");return;}
                    auto* timer=new QTimer(board);timer->setInterval(100);
                    auto remaining=std::make_shared<int>(80);
                    auto deepRequested=std::make_shared<bool>(false);
                    connect(timer,&QTimer::timeout,board,[this,bound,run,pair,locator,board,timer,remaining,deepRequested]{
                        if(root!=bound||currentPage()!=History||!board->trustEntry()||
                           board->trustEntry()->summary.request.runId!=run||board->trustPair()!=pair){timer->stop();timer->deleteLater();return;}
                        auto* event=dynamic_cast<EventEvidencePanel*>(board->findChild<QWidget*>("eventEvidencePanel"));
                        if(event&&event->index()&&event->selectExactCoverageEvent(locator)){
                            timer->stop();timer->deleteLater();
                            // Keep the actual selected event on-screen after expanding the
                            // historical timeline (especially a short docked window).
                            QPointer<QTableView> table=event->findChild<QTableView*>("eventTimelineTable");
                            QTimer::singleShot(0,board,[this,bound,board,run,pair,table]{
                                if(!table||root!=bound||currentPage()!=History||!board->trustEntry()||
                                   board->trustEntry()->summary.request.runId!=run||board->trustPair()!=pair)return;
                                for(auto* p=table->parentWidget();p;p=p->parentWidget())
                                    if(auto* scroll=qobject_cast<QScrollArea*>(p);scroll&&scroll->widget()){
                                        scroll->ensureWidgetVisible(table,6,6);
                                        if(table->currentIndex().isValid()){
                                            const auto hit=table->viewport()->mapTo(scroll->widget(),table->visualRect(table->currentIndex()).center());
                                            scroll->ensureVisible(hit.x(),hit.y(),4,18);
                                        }
                                    }
                            });
                            report("已核对并定位原始 E03 事件。");return;
                        }
                        if(event&&event->index()&&!*deepRequested&&event->property("eventOriginalVerified").toBool()){
                            if(auto* deep=event->findChild<QPushButton*>("eventTimelineDeep");deep&&deep->isEnabled()){
                                *deepRequested=true;deep->click(); // explicit original first-hit action, same bounded source
                            }
                        }
                        if(--*remaining<=0){timer->stop();timer->deleteLater();report("该原始事件未在当前有界索引；保留原始覆盖记录，未替换为其他事件。");}
                    });timer->start();
                });
                watcher->setFuture(QtConcurrent::run([log,sha,run,task]{
                    try{const auto data=events::index_file(log.toStdString(),0);return data.source.digest==sha.toStdString()&&
                        data.summary.run==run.toStdString()&&data.summary.task==task.toStdString();}catch(...){return false;}
                }));
            }catch(...){report("覆盖证据定位信息无效；不跳转。");}
        });
        coverageTabs->addTab(scenarioCoverage->funnelPage(),"激励漏斗");
        coverageTabs->addTab(scenarioCoverage->pointsPage(),"场景覆盖");
        codeCoverage=new CodeCoveragePanel(coverageTabs);
        codeCoverage->setProject(root);
        codeCoverage->setCli(QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
            ".exe"
#endif
        );
        coverageTabs->addTab(codeCoverage,"RTL 源码反标");
        coverageGap=new CoverageGapPanel(coverageTabs);
        coverageGap->setProject(root,QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
            ".exe"
#endif
        );
        coverageGap->setReady([this,bound]{return root==bound&&!busy&&!stale&&history->isClean()&&
            !configPanelEditing()&&!pendingCaseInput()&&!document.value("gui").toObject().value("draft").toBool()&&!QApplication::activeModalWidget();});
        coverageGap->setBusyHandler([this,bound](bool active){
            if(root!=bound)return;
            if(active){if(busy)return;coverageBusy=true;busy=true;}
            else{if(!coverageBusy)return;coverageBusy=false;busy=false;}
            ++generation;refreshReviewActions();refreshTrustHUD();if(!active)updateOverview();
        });
        coverageTabs->addTab(coverageGap,"缺口草稿");
        coverageMerge=new CoverageMergePanel(coverageTabs);
        coverageMerge->setProject(root,QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
            ".exe"
#endif
        );
        coverageTabs->addTab(coverageMerge,"回归覆盖汇总");
        multiclockPanel=new MulticlockPanel(coverageTabs);
        multiclockPanel->setProject(root,QCoreApplication::applicationDirPath()+"/svut"
#ifdef Q_OS_WIN
            ".exe"
#endif
        );
        multiclockPanel->setReadyHandler([this,bound]{return root==bound&&!busy&&!stale&&history->isClean()&&
            !configPanelEditing()&&!pendingCaseInput()&&!document.value("gui").toObject().value("draft").toBool()&&!QApplication::activeModalWidget();});
        multiclockPanel->setBusyHandler([this,bound](bool active){
            if(root!=bound)return;
            if(active){if(busy)return;coverageBusy=true;busy=true;}
            else{if(!coverageBusy)return;coverageBusy=false;busy=false;}
            ++generation;refreshReviewActions();refreshTrustHUD();if(!active)updateOverview();
        });
        multiclockPanel->setAppliedHandler([this,bound]{if(!busy&&root==bound)openProject(bound);});
        coverageTabs->addTab(multiclockPanel,"多时钟观察");
        ev04Behaviors=new Ev04BehaviorsPanel(coverageTabs);
        ev04Behaviors->setProject(root);
        ev04Behaviors->setJumpResultsHandler([this,bound]{
            if(root==bound&&!busy)selectPage(History);
        });
        coverageTabs->addTab(ev04Behaviors,"未验证行为");

        auto previous=std::make_shared<int>(coverageTabs->currentIndex());
        connect(coverageTabs,&QTabWidget::currentChanged,coverageTabs,[this,previous](int index){
            if(index==3&&coverageGap){
                if(*previous==2&&codeCoverage){
                    const auto p=codeCoverage->selectedUncoveredPoint();
                    if(p.is_object()){coverageGapM04Pinned=false;coverageGap->setCodeContext(QString::fromStdString(p.at("snapshot").get<std::string>()),
                        QString::fromStdString(p.at("source").get<std::string>()),QString::fromStdString(p.at("instance").get<std::string>()),
                        QString::fromStdString(p.at("metric").get<std::string>()),QString::fromStdString(p.at("point").get<std::string>()),p.at("line").get<unsigned>());}
                }else if(*previous==1&&scenarioCoverage){
                    auto* table=scenarioCoverage->pointsPage()->findChild<QTableWidget*>("coveragePoints");
                    if(table&&table->currentRow()>=0)if(auto* row=table->item(table->currentRow(),0)){
                        coverageGapM04Pinned=false;syncCoverageContext();
                        coverageGap->setSelectedBin(row->data(Qt::UserRole).toString(),table->currentColumn()==4?"stimulated":"verified");}
                }
            }
            *previous=index;
        });

        pageLayout->addWidget(coverageTabs,1);
    }
    syncCoverageContext();
    runPage->hide();if(runHistory)runHistory->hide();
    if(tab>=0&&tab<coverageTabs->count())coverageTabs->setCurrentIndex(tab);
    coverageTabs->show();
    updateLayout();
}
void Window::showRunSurface(int page) {
    if (page!=Regression && page!=History) return;
    if (root.isEmpty()) return;
    if (runRoot!=root || !runPage) {
        resetCoverageSurface();
        delete runPage;
        runPage=nullptr;
        delete runHistory;
        runHistory=nullptr;
        runRoot=root;
        if (!lastRun) lastRun=std::make_shared<RunRecord>();
        auto snapshot=[this]{return RunSnapshot{document,!history->isClean() || configPanelEditing() || pendingCaseInput(),stale};};
        runPage=createRunPage(this,root,lastRun,snapshot,[this](Jump jump){jumpFromRun(jump);},
            [this](bool active){
                busy=active;
                if(runPage)if(auto* control=runPage->findChild<QPushButton*>("backendQuickToggle"))
                    control->setEnabled(!active);
                refreshTrustHUD();
                ++generation;
                refreshReviewActions();
                if (!active) {updateOverview();syncWorkspaceRunTask();}
                if (lastRun && !lastRun->state.isEmpty() && !active) report(lastRun->state);
            });
        if(taskWorkspace){
            if(auto* evidence=dynamic_cast<EventEvidencePanel*>(runPage->findChild<QWidget*>("eventEvidencePanel")))
                taskWorkspace->bindEvidence("run",evidence,root);
            if(auto* results=runPage->findChild<QTreeWidget*>("results"))
                connect(results,&QTreeWidget::currentItemChanged,this,[this]{syncWorkspaceRunTask();});
            if(auto* replay=runPage->findChild<QPushButton*>("replayLog"))
                connect(replay,&QPushButton::toggled,this,[this]{syncWorkspaceRunTask();});
            if(auto* tc=runPage->findChild<QComboBox*>("testcase"))
                if(auto* seed=runPage->findChild<QLineEdit*>("seed")){
                    auto form=[this,tc,seed]{if(taskWorkspace&&currentPage()==Regression&&tc->isVisible())taskWorkspace->selectRunForm(tc->currentText(),seed->text());};
                    connect(tc,&QComboBox::activated,this,form);
                    connect(seed,&QLineEdit::textEdited,this,form);
                }
        }
        // E04 light backend uses the existing Run page, not a second
        // window or a formal ledger. Keep the normal body unchanged when
        // the compact header toggle is closed; show only the light panel
        // while it is selected to avoid stealing space from formal controls.
        if(auto* stack=qobject_cast<QVBoxLayout*>(runPage->layout())) {
            auto* header=stack->count()>0?qobject_cast<QHBoxLayout*>(stack->itemAt(0)->layout()):nullptr;
            if(header){
                auto* quickToggle=new QPushButton("本地快跑 · L1");
                quickToggle->setObjectName("backendQuickToggle");quickToggle->setCheckable(true);
                quickToggle->setAutoDefault(false);
                quickToggle->setToolTip("使用独立 L1 轻量检查，不修改工程或正式签核历史");
                header->addWidget(quickToggle);
                const auto bound=root;
                auto* quick=backendQuickPanel(this,[this,bound]{
                    return !busy && root==bound && !stale && history->isClean() &&
                        !configPanelEditing() && !pendingCaseInput() &&
                        !document.value("gui").toObject().value("draft").toBool();
                },[this,quickToggle,bound](bool active){
                    if(root!=bound)return;
                    backendQuickBusy=active;busy=active;
                    quickToggle->setEnabled(!active);
                    ++generation;refreshReviewActions();refreshTrustHUD();
                    if(!active)updateOverview();
                });
                auto visibleNormal=std::make_shared<QList<QPointer<QWidget>>>();
                // Collect direct body widgets but leave the common header.
                QList<QPointer<QWidget>> normal;
                std::function<void(QLayout*)> collect=[&](QLayout* l){
                    for(int i=0;i<l->count();++i){
                        if(auto* w=l->itemAt(i)->widget())normal.append(w);
                        else if(auto* sub=l->itemAt(i)->layout())collect(sub);
                    }
                };
                for(int i=1;i<stack->count();++i){
                    auto* item=stack->itemAt(i);
                    if(auto* w=item->widget())normal.append(w);
                    else if(auto* sub=item->layout())collect(sub);
                }
                stack->insertWidget(1,quick,1);quick->hide();
                connect(quickToggle,&QPushButton::toggled,runPage,[this,quickToggle,quick,normal,visibleNormal](bool open){
                    setRunQuickMode(runPage,open);
                    if(open){
                        visibleNormal->clear();
                        for(const auto& w:normal)if(w&&!w->isHidden()){visibleNormal->append(w);w->hide();}
                    }else{
                        for(const auto& w:*visibleNormal)if(w)w->show();
                        visibleNormal->clear();
                        if(runPage)refreshRunPage(runPage,{document,!history->isClean() || configPanelEditing() || pendingCaseInput(),stale});
                    }
                    quick->setVisible(open);
                    quickToggle->setText(open?"返回正式运行":"开源轻跑");
                });
            }
        }
        pageLayout->addWidget(runPage,1);
        runPage->hide();
    }
    if (page==History && !runHistory) {
        runHistory=new RunHistoryBoard(this,root,[this](Jump jump){jumpFromRun(jump);},
            [this](const HistoryIntent& intent) {
                if (busy || intent.pair.first.isEmpty() || intent.pair.second.isEmpty()) return;
                dispatchRun({intent.pair.first},false,false);
                if(currentPage()!=Regression||!runPage||runRoot!=root||!runPage->isVisibleTo(this))return;
                stageHistoryRun(runPage,intent);
                report(intent.exact?"已带入原始配置，尚未启动。":"已带入用例与种子，将按当前工程运行，尚未启动。");
                auto* f=QApplication::focusWidget();
                if(!f||f->window()!=this||!f->isVisibleTo(this)||!f->isEnabled())
                    restoreTaskFocus(Qt::ShortcutFocusReason);
            },[this](const HistoryGroupIntent& intent) {
                if(busy || intent.pairs.isEmpty()) return;
                dispatchRun({intent.pairs.first().first},false,false);
                if(currentPage()!=Regression||!runPage||runRoot!=root||!runPage->isVisibleTo(this))return;
                stageHistoryGroup(runPage,intent);
                report(QString("已准备完整分组 %1 项，尚未启动。").arg(intent.pairs.size()));
                auto* f=QApplication::focusWidget();
                if(!f||f->window()!=this||!f->isVisibleTo(this)||!f->isEnabled())
                    restoreTaskFocus(Qt::ShortcutFocusReason);
            },[this]{selectPage(Regression);});
        auto* board=static_cast<RunHistoryBoard*>(runHistory);
        const auto project=root;
        auto* summary=board->summaryView();
        connect(board->firstIssue,&QPushButton::clicked,this,[this,board]{
            if(board==runHistory&&currentPage()==History)invokeAction("result.first");
        });
        summary->tableExecutionBlock=[this,project,board]() -> QString {
            if(root.isEmpty()||root!=project||runRoot!=project||board!=runHistory||currentPage()!=History)
                return "所选工程或结果已变化，请重新选择原失败。";
            if(busy)return "工程正在读取或运行，请等待任务结束。";
            if(!history||!history->isClean()||configPanelEditing()||pendingCaseInput()||
               document.value("gui").toObject().value("draft").toBool())
                return "存在未提交的配置或草稿，请先处理后复测。";
            // The retest independently re-reads current inputs and checks
            // the interface before a source-only change can run.
            return {};
        };
        summary->tableReview=[this,project,board]{
            if(root==project&&board==runHistory&&!busy)selectPage(Review);
        };
        summary->tableRecorded=[this,project,board]{
            if(root==project&&runRoot==project&&board==runHistory)board->reload();
        };
        board->summaryChanged=[this]{
            if(runHistory&&runRoot==root&&currentPage()==History&&taskWorkspace){
                auto* board=static_cast<RunHistoryBoard*>(runHistory);
                const auto* entry=board->trustEntry();
                const auto pair=board->trustPair();
                taskWorkspace->selectTask("history",entry?entry->summary.request.runId:QString{},
                    pair.first.isEmpty()||pair.second.isEmpty()?QString{}:pair.first+"_"+pair.second,pair.first,pair.second);
            }
            refreshTrustHUD();
        };
        pageLayout->addWidget(runHistory,1);
        if(taskWorkspace)if(auto* evidence=dynamic_cast<EventEvidencePanel*>(runHistory->findChild<QWidget*>("eventEvidencePanel")))
            taskWorkspace->bindEvidence("history",evidence,root);
        for(const auto* name:{"runHistoryList","runHistoryTasks"})if(auto* tree=runHistory->findChild<QTreeWidget*>(name))
            connect(tree,&QTreeWidget::currentItemChanged,this,[this]{
                refreshTrustHUD();
                if(!taskWorkspace||!runHistory||runRoot!=root)return;
                auto* board=static_cast<RunHistoryBoard*>(runHistory);const auto* e=board->trustEntry();
                const auto pair=board->trustPair();const auto run=e?e->summary.request.runId:QString{};
                taskWorkspace->selectTask("history",run,pair.first.isEmpty()||pair.second.isEmpty()?QString{}:pair.first+"_"+pair.second,pair.first,pair.second);
            });
    }
    // Hide the generic editor pane and actions on these pages. Remember only
    // controls we hide, so editor-specific visibility can be recomputed on exit.
    auto hideWidget=[this](QWidget* widget){
        if (widget && widget!=runPage && widget!=runHistory && !widget->isHidden()) {
            hiddenForRun.append(widget);
            widget->hide();
        }
    };
    std::function<void(QLayout*)> hideLayout=[&](QLayout* layout){
        for (int i=0;i<layout->count();++i) {
            const auto item=layout->itemAt(i);
            if (auto* widget=item->widget()) hideWidget(widget);
            else if (auto* nested=item->layout()) hideLayout(nested);
        }
    };
    hideLayout(pageLayout);
    inspector->hide();
    runPage->setVisible(page==Regression);
    if (runHistory) runHistory->setVisible(page==History);
    if (page==History) static_cast<RunHistoryBoard*>(runHistory)->reload(true);
    else refreshRunPage(runPage,{document,!history->isClean() || configPanelEditing() || pendingCaseInput(),stale});
    refreshTrustHUD();
    updateLayout();
}

void Window::dispatchRun(const QStringList& registeredNames,bool regression,bool launch) {
    if (busy || root.isEmpty() || registeredNames.empty()) return;
    if (auto widget=focusWidget()) widget->clearFocus();
    selectPage(Regression);
    // Navigation may refuse to leave an invalid live editor. Never dispatch
    // through a cached hidden Run owner for the previous page/project.
    if(currentPage()!=Regression)return;
    if(!runPage||runRoot!=root||!runPage->isVisibleTo(this))showRunSurface(Regression);
    if(!runPage||runRoot!=root||!runPage->isVisibleTo(this))return;
    if(auto* quick=runPage->findChild<QPushButton*>("backendQuickToggle");quick&&quick->isChecked())quick->click();
    dispatchRunPage(runPage,registeredNames,regression,launch);
    // A keyboard-activated historical row or case action just hid the old
    // focused control. Keep focus on the actual current run surface; this
    // neither stages extra parameters nor triggers the primary.
    auto* f=QApplication::focusWidget();
    if(!f||f->window()!=this||!f->isVisibleTo(this)||!f->isEnabled())
        restoreTaskFocus(Qt::ShortcutFocusReason);
}

void Window::showPage(int page) {
    if (page<0) return;
    if(page!=viewPage)narrowPortDetailsOpen=false;
    if(taskWorkspace){
        const auto* chosen=nav->currentItem();
        const int stage=workspaceRequest>=0?workspaceRequest:
            chosen&&chosen->data(Qt::UserRole).toInt()==page?chosen->data(StageRole).toInt():TaskWorkspace::stageForPage(page);
        taskWorkspace->setStage(stage,page);
        taskWorkspace->setCoverageEnabled(!busy);
    }
    if(page!=History&&(page!=Regression||!taskWorkspace||taskWorkspace->stage()!=5))
        overviewReturnRoot.clear();
    closeAdvancedPanel(false);
    clearDeletion();
    restoreRunSurface();
    rememberView();
    viewState->flush();
    if (viewRoot!=root) viewState->resetSession();
    viewRoot=root;
    viewPage=page;
    restoringView=true;
    filtering=true;
    delegate->page=page;
    auto toolbar=findChild<QToolBar*>("editorTools");
    for (auto action:toolbar->actions()) {
        const auto widget=toolbar->widgetForAction(action);
        if (widget==add || widget==remove || widget==paste) action->setVisible(editableTable(page));
        else if (widget==edit) action->setVisible(page==Cases);
        else if (widget && widget->objectName()=="copy") action->setVisible(editableTable(page));
        else if (widget && widget->objectName()=="batch") action->setVisible(page==Stimulus);
    }
    findChild<QPushButton*>("batch")->setEnabled(!root.isEmpty());

    for(auto b:sidebar->findChildren<QPushButton*>())
        if (b->property("fileLink").toBool()) b->setEnabled(!root.isEmpty());
    const bool landing=page==Overview;
    const bool config=page==Instructions || page==Stimulus;
    const bool review=page==Review;
    overview->setVisible(landing);
    if (reviewPane) reviewPane->setVisible(review);
    heading->setVisible(!review);
    contentSplit->setVisible(!landing && !config && !review);
    tableSplit->setVisible(!landing && !review);
    findChild<QWidget*>("sharedSearch")->setVisible(!landing && !config && !review && page!=Parameters);
    findChild<QPushButton*>("showTableFilter")->setVisible(config || page==Parameters);
    filter->setPlaceholderText(page==Ports?"搜索信号名、用途或声明    Ctrl+F":
        page==Instructions?"搜索指令名或首拍条件":page==Stimulus?"搜索信号名、类型或取值":
        page==Cases?"搜索用例、指令或自定义信号":"搜索参数名、声明值或引用端口");
    portFilters->setVisible(page==Ports);
    findChild<QPushButton*>("portSample")->setVisible(page==Ports);
    findChild<QPushButton*>("portStimulus")->setVisible(page==Ports);
    count->setVisible(!landing && !config && !review && page!=Parameters);
    toolbar->setVisible(editableTable(page) && !config);
    if (auto b=findChild<QPushButton*>("toggleInfo")) b->setVisible(!landing && !config && !review);
    swapConfigSurface(page);
    heading->setText(pages.at(page));
    table->setAccessibleName(heading->text());

    QStringList columns;
    QList<Row> values;
    QString hint;
    const auto dut=document["dut"].toObject(), gui=document["gui"].toObject();
    const auto meta=document["sync_meta"].toObject();
    // Reuse the unfiltered sizes backing each page. No model walks or disk reads.
    if (!root.isEmpty()) {
        for (int row=0;row<nav->count();++row) {
            qsizetype total;
            switch (nav->item(row)->data(Qt::UserRole).toInt()) {
            case Ports: total=dut["ports"].toArray().size(); break;
            case Parameters: total=dut["params"].toArray().size(); break;
            case Instructions: total=gui["instrs"].toArray().size(); break;
            case Stimulus: total=gui["stim"].toArray().size(); break;
            case Cases: total=meta["builtin_cases"].toArray().size()+gui["cases"].toArray().size(); break;
            default: continue;
            }
            auto item=nav->item(row);
            item->setData(CountRole,QString::number(total));
            const auto countText=QString("%1 · %2 条").arg(item->text()).arg(total);
            item->setToolTip(countText);
        }
    }
    const auto sampling=gui["in_cond"].toString();
    const bool p08=!document["elastic_protocol"].toObject().isEmpty();
    sampleBox->setVisible(page==Instructions && !root.isEmpty() && !p08);
    timing->setVisible(page==Instructions && !root.isEmpty() && configTimingOpen && !p08);
    if(page==Instructions&&p08)heading->setText("弹性握手 · 统一 IR");
    if(conditionPanel)conditionPanel->setEnabled(!p08);
    // Case/RM pane visibility is resolved after the new row model is installed.
    details->setMaximumHeight(page==Cases?470:320);
    context->setText(pages.at(page)+"  /  属性");
    updateVersion();

    delegate->kinds.clear();
    for (QJsonValue v : gui["instrs"].toArray()) delegate->kinds<<v["name"].toString();
    const auto add=[&](QStringList cells,QString detail={}) {
        if (detail.isEmpty()) {
            for (int i=0;i<cells.size();++i)
                detail+=columns.value(i)+"    "+cells.at(i)+"\n";
        }
        Row item{std::move(cells),std::move(detail)};
        if (page==Ports) item.search+=u' '+item.detail.toCaseFolded();
        values.push_back(std::move(item));
    };
    switch (page) {
    case Ports: {
        columns={"信号名称","方向","位宽","用途","依据"};
        hint="原始声明在详情中只读显示；用途标注只保存在本机，不会改写 SV。";
        rows->eligiblePorts=QSet<QString>(delegate->inputs.cbegin(),delegate->inputs.cend());
        const auto localPurposes=ViewStateStore::purposes(root);
        const auto paramValues=parseParamValues(dut);
        for (QJsonValue p : dut["ports"].toArray()) {
            const auto port=p.toObject();
            const auto name=port["name"].toString();
            const auto declaration=port["text"].toString();
            auto inferred=portRole(dut,port);
            const QString inferenceSuffix="（推断）";
            if (inferred.endsWith(inferenceSuffix)) inferred.chop(inferenceSuffix.size());
            const auto own=localPurposes.value(name).toString();
            const bool actual=(dut["has_clk_port"].toBool()&&name==dut["clk_name"].toString()) ||
                (dut["has_rst_port"].toBool()&&name==dut["rst_name"].toString());
            const auto purpose=actual || own.isEmpty()?inferred:own;
            const auto basis=actual?"工程指定":own.isEmpty()?"名称推断":"用户标注";
            const int bits=packedWidth(QStringView(declaration),paramValues);
            const auto dir=port["direction"].toString();
            const QString display=dir=="input"?"输入":dir=="output"?"输出":dir=="inout"?"双向":dir;
            add({name,display,bits?QString::number(bits):"未解析",purpose,basis},declaration);
        }
        break;
    }
    case Parameters: {
        columns={"参数名称","类型","声明值","引用端口","操作"};
        hint="从 RTL 声明读取，不会在此修改参数。位宽无法求值时保留原始表达式。";
        const auto source=dut["dut_file"].toString();
        auto pathLabel=findChild<QLabel*>("parameterRtlPath");
        auto sourceCode=findChild<QPlainTextEdit*>("parameterRtlCode");
        const auto relative=QDir(root).relativeFilePath(source);
        pathLabel->setText(source.isEmpty()?QString("未选择 RTL") :
                           relative.startsWith("..") ? QFileInfo(source).fileName() : relative);
        struct RtlSnippetCache {
            QString path;
            qint64 size=-1;
            qint64 mtimeMs=-1;
            QString snippet;
        };
        static RtlSnippetCache rtlCache;
        QString snippet;
        qint64 curSize=-1, curMtime=-1;
        if (!source.isEmpty()) {
            const QFileInfo info(source);
            if (info.isFile()) {
                curSize=info.size();
                curMtime=info.lastModified().toMSecsSinceEpoch();
                if (rtlCache.path==source && rtlCache.size==curSize && rtlCache.mtimeMs==curMtime) {
                    snippet=rtlCache.snippet;
                } else {
                    QFile sourceFile(source);
                    if (sourceFile.open(QIODevice::ReadOnly)) {
                        const auto bytes=sourceFile.read(32768);
                        const auto normalized=QString::fromUtf8(bytes).split(u'\n');
                        QStringList visible;
                        visible.reserve(32);
                        bool foundModule=false;
                        for (const auto& line:normalized) {
                            if (visible.size()>=32) break;
                            if (line.trimmed().startsWith("module ")) foundModule=true;
                            visible.push_back(line);
                            if (foundModule && line.trimmed().endsWith(");")) break;
                        }
                        snippet=visible.join(u'\n');
                        rtlCache={source,curSize,curMtime,snippet};
                    }
                }
            }
        }
        const auto cacheKey=QString("%1|%2|%3|%4").arg(source).arg(curSize).arg(curMtime).arg(snippet.isEmpty()?0:1);
        if (sourceCode->property("loadedRtlKey").toString()!=cacheKey) {
            sourceCode->setProperty("loadedRtlKey",cacheKey);
            static_cast<RmCodeView*>(sourceCode)->loadText(
                snippet.isEmpty()?QString("无法读取 RTL 源文件，参数表仍显示上次解析结果。"):snippet);
        }
        const auto paramsArr=dut["params"].toArray();
        const auto portsArr=dut["ports"].toArray();
        auto isIdentChar=[](QChar c){
            const auto u=c.unicode();
            return (u>=u'a' && u<=u'z') || (u>=u'A' && u<=u'Z') ||
                   (u>=u'0' && u<=u'9') || u==u'_' || u==u'$';
        };
        QHash<QString,QStringList> refsByParam;
        refsByParam.reserve(paramsArr.size());
        QSet<QString> exoticParams;
        for (const QJsonValue& p:paramsArr) {
            const auto name=p["name"].toString();
            if (name.isEmpty()) continue;
            bool plain=true;
            for (QChar c:name) if (!isIdentChar(c)) {plain=false;break;}
            if (plain) refsByParam.insert(name,{});
            else exoticParams.insert(name);
        }
        if (!refsByParam.isEmpty()) {
            for (const QJsonValue& port:portsArr) {
                const auto text=port["text"].toString();
                const auto portName=port["name"].toString();
                const qsizetype len=text.size();
                QSet<QString> seenInPort;
                for (qsizetype i=0;i<len;) {
                    if (!isIdentChar(text[i])) {++i;continue;}
                    const qsizetype s=i++;
                    while (i<len && isIdentChar(text[i])) ++i;
                    const auto tok=text.mid(s,i-s);
                    auto it=refsByParam.find(tok);
                    if (it!=refsByParam.end() && !seenInPort.contains(tok)) {
                        seenInPort.insert(tok);
                        it->append(portName);
                    }
                }
            }
        }
        for (QJsonValue p : paramsArr) {
            const auto name=p["name"].toString();
            auto declaration=p["text"].toString();
            const int eq=declaration.indexOf(u'=');
            QStringList refs;
            if (!name.isEmpty()) {
                if (exoticParams.contains(name)) {
                    const QRegularExpression token("(?<![A-Za-z0-9_$])"+QRegularExpression::escape(name)+"(?![A-Za-z0-9_$])");
                    for (QJsonValue port:portsArr)
                        if (token.match(port["text"].toString()).hasMatch()) refs<<port["name"].toString();
                } else {
                    refs=refsByParam.value(name);
                }
            }
            add({name,p["kind"].toString(),eq<0?"未声明":declaration.mid(eq+1).trimmed(),
                 refs.empty()?"—":refs.join(", "),refs.empty()?QString{}:QString("查看引用")},declaration);
        }
        break;
    }
    case Instructions:
        columns={"指令","拍数","延迟","首拍条件","选择"};
        hint=p08?"实际 valid/ready 建立请求义务，不使用固定输出延迟。角色和限值见工程概览。":
            "多输出延迟用空格分隔，条件中直接使用输入信号名";
        for (QJsonValue v : gui["instrs"].toArray())
            add({v["name"].toString(),v["beats"].toString(),v["lat"].toString(),v["cond"].toString(),{}});
        break;
    case Stimulus: {
        SignalWidths widths;
        if (!gui["stim"].toArray().isEmpty()) widths.reset(dut);
        hint="类型可填 fixed、rand、inside 或 dist，例如 (0:10,1:90)";
        columns={"信号","类型","现有取值","位宽"};
        for (QJsonValue v : gui["stim"].toArray()) {
            const auto pin=v["sig"].toString();
            const int bits=widths.width(pin);
            add({pin,v["typ"].toString(),v["val"].toString(),bits?QString::number(bits):"—"});
        }
        break;
    }
    case Cases:
        columns={"用例","指令","来源","自定义信号","回归"};
        hint="选择用例查看自定义信号和参考模型。RM 只能在指令页编辑。";
        for (QJsonValue name : meta["builtin_cases"].toArray())
            add({name.toString(),"","模板示例 · 只读",""});
        for (QJsonValue v : gui["cases"].toArray()) values.append(caseRow(v.toObject()));
        break;
    case Regression:
        columns={"用例","种子","事务数"};
        hint="编辑默认运行设置，切换到“运行与结果”启动 make";
        if (!root.isEmpty()) {
            const auto run=gui["run"].toObject();
            add({run["case"].toString(),run["seed"].toString(),run["txn_num"].toString()});
        }
        break;
    case Overview:
        columns={"项目","内容"};
        if (!root.isEmpty()) {
            add({"顶层模块",dut["module"].toString()});
            add({"RTL 文件",dut["dut_file"].toString()});
            add({"端口数量",QString::number(dut["ports"].toArray().size())});
            add({"参数数量",QString::number(dut["params"].toArray().size())});
            add({"输入采样",sampling.isEmpty()?QString("默认采样条件"):sampling});
            add({"配置状态",gui["draft"].toBool()?"草稿":"已同步"});
        }
        break;
    case History:
        columns={"批次"};
        break;
    }
    updateOverview();
    summary->setText(hint);
    summary->setToolTip(hint.toHtmlEscaped());
    summary->hide();
    heading->setToolTip(hint);
    rows->replace(std::move(columns),std::move(values));
    // Put the inspector on the correct axis before applying per-profile
    // sizes. A late orientation switch would otherwise erase the restore.
    updateLayout();
    restoreView(page);
    if ((config || page==Parameters) && !filter->text().isEmpty())
        if (auto search=findChild<QWidget*>("sharedSearch")) search->show();
    updateConfigColumns();
    if (page==Cases && proxy->columnCount()>4) {
        auto header=table->horizontalHeader();
        const int visual=header->visualIndex(4);
        if (visual>0) header->moveSection(visual,0);
        table->setColumnHidden(4,false);
        const auto minimum=header->fontMetrics().horizontalAdvance(QStringLiteral("回归"))+20;
        table->setColumnWidth(4,qMax(minimum,table->columnWidth(4)));
    }
    restoringView=false;
    filtering=false;
    const auto maxCount=QString::number(rows->rowCount());
    const auto sampleCount=page==Ports?QString("匹配 %1 / %1"):QString("%1 / %1");
    count->setFixedWidth(count->fontMetrics().horizontalAdvance(sampleCount.arg(maxCount))+24);
    refreshDetails();
    updateActions();
    updateValidation();
    updateLayout();
    if(page==Regression||page==History)showRunSurface(page);
    if(page==Regression&&taskWorkspace->stage()==5)showCoverageSurface();
    refreshZoneMenu();
    if(review) {
        const auto state=reviewSession.state;
        const bool autoGen=state==ReviewState::Idle || state==ReviewState::Done ||
                           state==ReviewState::Cancelled || state==ReviewState::Empty ||
                           ((state==ReviewState::Stale || state==ReviewState::Error) &&
                            reviewSession.request==Operation::Preview);
        if (autoGen && !root.isEmpty()) beginReview(Operation::Preview,root);
    }
    refreshReviewActions();
}

void Window::refreshDetails() {
    if (filtering) return;
    const int activePage=currentPage();
    const auto countText=activePage==Ports
        ? (proxy->rowCount()==rows->rowCount()?QString("%1 个端口").arg(rows->rowCount())
           :QString("匹配 %1 / %2").arg(proxy->rowCount()).arg(rows->rowCount()))
        : QString("%1 / %2").arg(proxy->rowCount()).arg(rows->rowCount());
    if (count->text()!=countText) count->setText(countText);
    if (auto* blank=table->viewport()->findChild<QLabel*>("emptyTableHint",Qt::FindDirectChildrenOnly)) {
        const bool empty=proxy->rowCount()==0;
        if (empty) {
            const auto message=root.isEmpty()?"请先在工程概览打开或新建工程":
                rows->rowCount()?"没有匹配项，清除筛选后重试":
                activePage==Instructions&&!document["elastic_protocol"].toObject().isEmpty()?
                    "当前工程由真实 ACCEPT 与响应握手定义，没有固定延迟指令表。":
                activePage==Instructions?"暂无指令，点击「新增指令」开始配置":
                activePage==Stimulus?"暂无配置，点击「新增信号配置」选择输入":
                activePage==Parameters?"当前模块没有顶层参数":
                activePage==Cases?"点击「新增用例」关联指令":"当前模块没有端口";
            blank->setText(message);
        }
        blank->setVisible(empty);
    }
    const auto current=table->currentIndex();
    const int page=currentPage();
    updateConfigContext();
    auto value=[&](int c){return current.siblingAtColumn(c).data().toString();};
    const auto name=value(0);
    const auto displayName=name.isEmpty()?QString("未选择"):objectNameLabel->fontMetrics()
        .elidedText(name,Qt::ElideMiddle,inspector->width()-60);
    if (displayName!=objectNameLabel->text()) objectNameLabel->setText(displayName);
    if (objectNameLabel->toolTip()!=name) objectNameLabel->setToolTip(name);
    if (current.isValid()) {
        auto content=current.data(Qt::UserRole).toString();
        if (page==Ports) {
            content="方向      "+value(1)+"\n位宽      "+value(2)+"\n用途      "+value(3)+
                "\n依据      "+value(4)+"\n\n完整声明\n"+content;
        }
        if (page==Cases) {
            const auto item=document.value("gui")["cases"].toArray().at(proxy->mapToSource(current).row()-offset());
            const auto meta=item["meta"];
            auto key=name;
            if (!item.isUndefined() && item["meta"]["origin"]!="external") {
                key=key.toLower();
                if (!key.startsWith("tc_")) key.prepend("tc_");
            }
            const auto identity=scannedIdentity(caseIdentities,key);
            auto identityText=[&](const char* id,const char* file) {
                const auto text=identity.value(id).toString(), path=identity.value(file).toString();
                return (text.isEmpty()?QString("未识别"):text)+"\n"+(path.isEmpty()?QString("文件未识别"):path);
            };
            content="完整用例名  ·  磁盘 SV\n"+identityText("name","source_file")+
                    "\n\nRM 基类\n"+identityText("base","base_file")+
                    "\n\nRM 实现类\n"+identityText("implementation","rm_file");
            if (identity.contains("inherited_from"))
                content+="\n\n计算方法继承自\n"+identityText("inherited_from","method_file");
            const auto coverage=caseSummary(item.toObject());
            content+="\n\n绑定指令    "+(value(1).isEmpty()?QString("未识别"):value(1))+
                     "\n来源        "+value(2)+"\n\n自定义信号\n"+(coverage.isEmpty()?QString("—"):coverage);
            const auto source=item["rm_code"].toString();
            static const QRegularExpression check(R"(\bcheck_(\w+)\s*=\s*(?:1'b)?1\s*;)");
            auto matches=check.globalMatch(source);
            QStringList enabled;
            while (matches.hasNext()) enabled<<matches.next().captured(1);
            enabled.removeDuplicates();
            content+="\n\n检查赋值线索\n"+(enabled.empty()?"请核对实现":enabled.join(", "));
            if (meta["rm_shared"].toBool()) content+="\n\n共享 RM · 需再次确认";

        }
        if (page!=Instructions) {
            const auto previous=details->toPlainText();
            const auto split=content.lastIndexOf('\n')+1;
            // Often only the final declaration changes. Keep the identical
            // blocks laid out, but reset selection and scroll like setPlainText.
            if (content!=previous && page==Ports && split>0 && details->document()->lastBlock().position()==split &&
                QStringView(content).left(split)==QStringView(previous).left(split)) {
                QTextCursor cursor(details->document()->lastBlock());
                cursor.movePosition(QTextCursor::End,QTextCursor::KeepAnchor);
                cursor.insertText(content.mid(split));
                details->setTextCursor(QTextCursor(details->document()));
                details->verticalScrollBar()->setValue(0);
            } else if (content!=previous) details->setPlainText(content);
        }
    }
    else if (root.isEmpty()) details->setPlainText("打开工程后可浏览 DUT 端口、指令、激励和测试用例。");
    else details->setPlainText(rows->rowCount()?"没有匹配的记录":"当前工程没有此类记录");
    if (page==Instructions) {
        syncConditionPanel();
        timing->configure(name,value(1),value(2),value(3),projectSamplingEdge(root));
        // P02 edits the ordered declaration, never the tick-sorted drawing.
        // The canonical projection was verified in the same snapshot as the
        // formal SV. A legacy, opaque, elastic or auxiliary project stays read-only.
        const auto projection=document.value("_timing_drag").toObject().value(name).toObject();
        const auto ids=projection.value("output_beats").toArray();
        const int row=current.isValid()?proxy->mapToSource(current).row():-1;
        const auto instrs=document.value("gui")["instrs"].toArray();
        if(row>=0&&row<instrs.size()&&!ids.isEmpty()&&
           !document.value("sync_meta")["proto_unparsed"]["instrs"].toBool()&&
           document["auxiliary_config"].toObject().isEmpty()&&document["elastic_protocol"].toObject().isEmpty()){
            const auto original=instrs.at(row).toObject();
            // An unsaved cardinality change has no reviewed beat binding;
            // it must use the ordinary table and its review first.
            const auto count=original.value("lat").toString().split(QRegularExpression("[,\\s]+"),Qt::SkipEmptyParts).size();
            if(qMax(qsizetype(1),count)==ids.size()&&original.value("name").toString()==name){
                const auto dir=root;
                auto revision=std::make_shared<QJsonValue>();
                auto epoch=std::make_shared<quint64>();
                auto contextCurrent=[this,dir,row,original,projection,name]{
                    if(dir!=root||root.isEmpty()||busy||stale||autoDraftInFlight||
                       currentPage()!=Instructions||!reviewPendingReason().isEmpty())return false;
                    const auto now=table->currentIndex();
                    const auto items=document.value("gui")["instrs"].toArray();
                    return now.isValid()&&proxy->mapToSource(now).row()==row&&row<items.size()&&
                           items.at(row)==original&&document.value("_timing_drag").toObject().value(name)==projection;
                };
                timing->setDragHandler([this,row,original,ids,revision,epoch,contextCurrent](int ordinal,int from,int to){
                    if(!contextCurrent()||*revision!=document.value("_revision")||*epoch!=editEpoch){
                        report("时序拖动已取消：工程、指令或编辑版本已变化。");return false;
                    }
                    if(ordinal<0||ordinal>=ids.size()||ids.at(ordinal)["ordinal"].toInt(-1)!=ordinal||to<0||
                       !timing->sampleAt(from).outputs.contains(ordinal))return false;
                    auto items=document.value("gui")["instrs"].toArray();
                    try{
                        auto next=original;
                        next["lat"]=QString::fromStdString(ir::output_beats::replace_latency(
                            original.value("lat").toString().toStdString(),std::size_t(ordinal),to));
                        if(next==original)return false;
                        items[row]=next;
                        change(Instructions,"instrs",items,row);
                        return document.value("gui")["instrs"].toArray().at(row)==next;
                    }catch(const std::exception& e){
                        report(QString::fromUtf8(e.what()));return false;
                    }
                },[this,revision,epoch,contextCurrent]{
                    if(!contextCurrent()){
                        report("请先完成当前编辑或重新加载工程，再拖动输出延迟。");return false;
                    }
                    *revision=document.value("_revision");*epoch=editEpoch;return true;
                });
            }
        }
        if (current.isValid()) {
            QStringList names;
            for (QJsonValue item:document.value("gui")["cases"].toArray())
                if (!name.isEmpty() && item["kind"].toString()==name) names<<item["name"].toString();
            details->setPlainText("输入拍数     "+value(1)+"\n输出延迟     "+value(2)+
                "\n\n首拍条件\n"+value(3)+"\n\n关联用例\n"+(names.empty()?"暂无":names.join(", "))+
                "\n\n写入位置\ndut_protocol.sv");
        }
    }
    refreshCasePane();
    if (page==Ports) refreshPortDetails();
    if (page==Stimulus) syncStimulusPanel();
    static const QStringList hints{
        "完整端口声明可选择复制。通过信号名筛选激励配置。",
        "采样条件作用于所有输入。首拍条件用于识别当前指令。输出延迟相对首拍计算。",
        "先应用通用约束，再叠加用例级信号覆盖。",
        "自定义信号在用例页设置；参考模型仅在指令页编辑。",
        "默认参数供单次运行使用。仿真读取磁盘上的 SV 文件。",
        "GUI 修改自动暂存，审阅回写确认后才会更新 SV。",
        "参数值可能参与位宽表达式。请以完整 RTL 声明为准。",
        "回归历史保留原始日志和实际运行的用例、种子。"};
    static const QStringList links{"查看激励","查看关联用例","查看端口","查看指令首拍","运行与结果","审阅回写","查看端口","运行与结果"};
    if(page>=0 && info->text()!=hints.value(page)) {info->setText(hints.value(page)); follow->setText(links.value(page));}
    follow->setEnabled(current.isValid());
}

void Window::initEditing(QVBoxLayout* body) {
    history=new QUndoStack(this);
    history->setUndoLimit(80);
    if (topUndo) {
        connect(topUndo,&QPushButton::clicked,history,&QUndoStack::undo);
        connect(history,&QUndoStack::canUndoChanged,topUndo,&QWidget::setEnabled);
        topUndo->setEnabled(history->canUndo());
    }
    if (topRedo) {
        connect(topRedo,&QPushButton::clicked,history,&QUndoStack::redo);
        connect(history,&QUndoStack::canRedoChanged,topRedo,&QWidget::setEnabled);
        topRedo->setEnabled(history->canRedo());
    }
    delegate=new Delegate(table);
    table->setItemDelegate(delegate);
    auto tools=new QToolBar;
    tools->setObjectName("editorTools");
    body->insertWidget(3,tools);
    auto button=[&](QString title,QString name) {
        auto b=new QPushButton(title);
        b->setObjectName(name);
        tools->addWidget(b);
        return b;
    };
    add=button("新增","add");
    remove=button("删除","remove");
    auto copy=button("复制","copy");
    paste=button("粘贴","paste");
    edit=button("配置用例","editCase");
    initCaseControls();
    caseRunHandler=[this](const QStringList& names,bool regression){dispatchRun(names,regression);};
    auto batch=button("批量设置","batch");
    connect(batch,&QPushButton::clicked,this,[this,batch]{
        if(const auto reason=actionBlockedReason("input.drive");!reason.isEmpty())
            return report(reason+"。"+actionNextStep("input.drive"));
        const int page=currentPage();
        if (page!=Ports && page!=Stimulus) return;
        const auto project=root;
        const auto selected=table->selectionModel()->selectedRows();
        QSet<QString> keys;
        for (const auto& row:selected) keys.insert(row.data().toString());
        if (resolveStimulusEdit([this,batch,page,project,keys]{
            if (project!=root) return;
            if (currentPage()!=page) selectPage(page);
            QSet<QString> live;
            for (const auto& row:table->selectionModel()->selectedRows()) live.insert(row.data().toString());
            if (live!=keys) {report("所选对象已变化，请重新选择后进入批量设置。");return;}
            batch->click();
        })) return;
        if (selected.isEmpty()) return report("请先选择输入信号");
        auto data=document.value("gui")["stim"].toArray();
        QList<int> indices;
        if (page==Ports) {
            QSet<QString> allowed(delegate->inputs.begin(),delegate->inputs.end());
            QHash<QString,int> lookup;
            for (int i=0;i<data.size();++i) lookup.insert(data.at(i)["sig"].toString(),i);
            for (const auto& idx:selected) {
                const auto pin=idx.data().toString();
                if (!allowed.contains(pin)) return report("仅可为数据或控制输入设置约束");
                if (!lookup.contains(pin)) {
                    lookup.insert(pin,data.size());
                    data.append(QJsonObject{{"sig",pin}});
                }
                indices<<lookup.value(pin);
            }
        } else for (const auto& idx:selected) indices<<proxy->mapToSource(idx).row();
        QDialog dialog(this);
        dialog.setWindowTitle(QString("设置 %1 个信号的约束").arg(indices.size()));
        auto layout=new QFormLayout(&dialog);
        auto kind=new QComboBox;
        kind->setObjectName("constraintKind");
        kind->addItems({"rand","fixed","inside","dist"});
        kind->setCurrentText(data.at(indices.first())["typ"].toString());
        layout->addRow("约束类型",kind);
        auto value=new QLineEdit(data.at(indices.first())["val"].toString());
        value->setObjectName("constraintValue");
        layout->addRow("取值",value);
        value->setMinimumWidth(330);
        const auto dut=document.value("dut").toObject();
        const auto paramValues=parseParamValues(dut);
        QHash<QString,QString> declarations;
        for (QJsonValue port:dut["ports"].toArray())
            declarations.insert(port["name"].toString(),port["text"].toString());
        int width=-1;
        for (int i:indices) {
            int bits=packedWidth(QStringView(declarations.value(data.at(i)["sig"].toString())),paramValues);
            if (width>=0 && width!=bits) { width=0; break; }
            width=bits;
        }
        auto presets=new QComboBox;
        const auto values=[&]{
            QList<ValuePreset> result{{"置 0","fixed","0"},{"置 1","fixed","1"},
                                      {"全 0","fixed","'0"},{"随机","rand",""}};
            result.append(stimulusPresets(width));
            return result;
        }();
        presets->setObjectName("constraintPresets");
        presets->addItem("自定义");
        for (const auto& preset:values) presets->addItem(preset.title);
        layout->addRow("快捷设置",presets);
        auto constraintPreview=new QPlainTextEdit;
        constraintPreview->setObjectName("constraintPreview");
        constraintPreview->setAccessibleName("写回约束预览");
        constraintPreview->setReadOnly(true);
        constraintPreview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        constraintPreview->setMinimumHeight(72);
        constraintPreview->setMaximumHeight(116);
        layout->addRow("约束预览",constraintPreview);
        auto error=new QLabel;
        error->setObjectName("constraintError");
        error->setTextFormat(Qt::PlainText);
        error->setWordWrap(true);
        error->hide();
        layout->addRow(error);
        auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Ok)->setText("应用到选中行");
        layout->addRow(buttons);
        const QSet<QString> allowed(delegate->inputs.begin(),delegate->inputs.end());
        QStringList protectedPins;
        for (auto item:document.value("sync_meta")["stim_external"].toArray()) protectedPins<<item.toString();
        auto normalized=[&](int index){
            auto item=data.at(index).toObject();
            const auto pin=item["sig"].toString();
            if (!allowed.contains(pin)) throw std::runtime_error("请先选择有效的输入信号");
            if (protectedPins.contains(pin)) throw std::runtime_error("手写约束不可批量覆盖，请直接修改 SV");
            const auto type=kind->currentText();
            auto val=type=="rand"?QString():value->text().trimmed();
            if (type=="fixed" && val.startsWith("0x",Qt::CaseInsensitive)) {
                static const QRegularExpression hex("^0[xX][0-9a-fA-F]+$");
                if (!hex.match(val).hasMatch()) throw std::runtime_error("请检查十六进制取值");
                val="'h"+val.mid(2);
            }
            if (type=="fixed") {
                const auto bits=packedWidth(QStringView(declarations.value(pin)),paramValues);
                const auto formatted=portValue(val,bits);
                if (!formatted) throw std::runtime_error("指定值为空或超出信号位宽");
                val=*formatted;
            }
            const auto rendered=preview_stimulus(pin.toStdString(),type.toStdString(),val.toStdString());
            item["typ"]=type;
            item["val"]=val;
            return std::pair{item,QString::fromStdString(rendered)};
        };
        auto update=[&]{
            value->setEnabled(kind->currentText()!="rand");
            value->setPlaceholderText(QStringList{"","例如 16'h2a","例如 0,1,2","例如 0:90,1:10"}.at(kind->currentIndex()));
            QStringList lines;
            try {
                const auto limit=qMin(qsizetype(4),indices.size());
                for (qsizetype i=0;i<limit;++i) lines<<normalized(indices.at(i)).second;
                if (indices.size()>limit) lines<<QString("// 另有 %1 行，应用时逐项校验").arg(indices.size()-limit);
                constraintPreview->setPlainText(lines.join(u'\n'));
                error->hide();
                buttons->button(QDialogButtonBox::Ok)->setEnabled(true);
            } catch (const std::exception& e) {
                constraintPreview->clear();
                error->setText(QString::fromUtf8(e.what()));
                error->show();
                buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
            }
        };
        connect(kind,&QComboBox::currentIndexChanged,&dialog,update);
        connect(value,&QLineEdit::textChanged,&dialog,update);
        update();
        connect(presets,&QComboBox::activated,&dialog,[=](int n){
            if (n<1 || n>values.size()) return;
            const auto preset=values.at(n-1);
            kind->setCurrentText(preset.type);
            value->setText(preset.value);
        });
        connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
            auto next=data;
            try {
                for (int i:indices) next[i]=normalized(i).first;
            } catch (const std::exception& e) {
                error->setText(QString::fromUtf8(e.what()));
                error->show();
                return;
            }
            data=std::move(next);
            dialog.accept();
        });
        const auto stamp=actionContextStamp();
        if(dialog.exec()==QDialog::Accepted){
            if(stamp==actionContextStamp()&&actionBlockedReason("input.drive").isEmpty())change(Stimulus,"stim",data);
            else report("约束审阅期间工程、版本或选择已变化；未应用批量修改。");
        }
    });


    initStimulusPanel(body);
    tools->addSeparator();
    auto undo=history->createUndoAction(this,"撤销");
    auto redo=history->createRedoAction(this,"重做");
    undo->setShortcuts(QKeySequence::Undo);
    redo->setShortcuts(QKeySequence::Redo);
    undo->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    redo->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    table->addAction(undo);
    table->addAction(redo);
    editMenu->addAction(undo);
    editMenu->addAction(redo);
    tools->addSeparator();
    copyConfigAction=editMenu->addAction("复制当前配置",this,[this]{
        if (!root.isEmpty()) {
            QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(document).toJson()));
            report("工程配置已复制到剪贴板");
        }
    });
    copyConfigAction->setObjectName("copyConfig");
    copyConfigAction->setToolTip("复制完整 JSON 文档，便于在冲突时保留本地编辑");
    copyViewAction=editMenu->addAction("复制所选行",copy,&QPushButton::click);
    auto pasteAction=editMenu->addAction("粘贴表格配置",paste,&QPushButton::click);
    connect(editMenu,&QMenu::aboutToShow,this,[this,pasteAction]{
        const int p=currentPage();
        const bool hasTable=!root.isEmpty() && (p==Ports || p==Parameters || p==Instructions || p==Stimulus || p==Cases);
        copyConfigAction->setEnabled(!root.isEmpty() && !busy);
        copyViewAction->setEnabled(hasTable && !busy && table->currentIndex().isValid());
        pasteAction->setEnabled(hasTable && !busy && paste->isEnabled());
    });
    initConditionPanel(body);
    validation=label("validation");

    body->insertWidget(5,validation);

    // The stack emits cleanChanged during destruction, after the central
    // widget may be gone. Tie the callback to the status label's lifetime.
    connect(history,&QUndoStack::cleanChanged,status,[this](bool clean){
        setWindowModified(!clean || document.value("gui")["draft"].toBool());
        updateVersion();
        if (!clean) report("已自动暂存修改    Ctrl+Enter 审阅回写");
        else if (!document.value("gui")["draft"].toBool()) report("当前配置已与磁盘 SV 同步");
    });
    connect(add,&QPushButton::clicked,this,[this]{
        if (currentPage()==Stimulus && stimulusPanel) stimulusPanel->addSignal();
        else alterRows(false,false);
    });
    connect(remove,&QPushButton::clicked,this,[this]{ alterRows(true,false); });
    connect(paste,&QPushButton::clicked,this,[this]{ alterRows(false,true); });
    connect(copy,&QPushButton::clicked,this,&Window::copyRows);
    connect(edit,&QPushButton::clicked,this,&Window::caseEditor);
    auto shortcut=[this](const QKeySequence& key,QPushButton* button) {
        auto action=new QShortcut(key,table);
        action->setContext(Qt::WidgetShortcut);
        connect(action,&QShortcut::activated,button,&QPushButton::click);
    };
    shortcut(QKeySequence::Delete,remove);
    shortcut(QKeySequence(Qt::Key_Insert),add);
    shortcut(QKeySequence::Paste,paste);
    shortcut(QKeySequence::Copy,copy);

    rows->editable=[this](int row,int col) {
        const int page=currentPage(), i=row-offset();
        if (busy || root.isEmpty() || i<0 || col>=fields(page).size()) return false;
        if (page==Stimulus) return false;
        if (page!=Cases) return true;
        const QJsonValue item=document.value("gui")["cases"].toArray().at(i);
        const auto m=item["meta"].toObject();
        return col==0 && m["origin"]!="external";
    };
    rows->commit=[this](int r,int c,const QString& text){return editCell(r,c,text);};
    delegate->editProblem=[this](const QString& why){report(why);};
    // isRowSelected consults flags. For view-backed instruction checkboxes
    // determine the flag without calling the check-state callback again.
    rows->selectionCheckboxColumn=[this](int column){return currentPage()==Instructions && column==4;};
    rows->checkState=[this](const QModelIndex& source)->QVariant {
        if (currentPage()==Instructions && source.column()==4) {
            const auto index=proxy->mapFromSource(source);
            return index.isValid() && table->selectionModel()->isRowSelected(index.row(),{})?Qt::Checked:Qt::Unchecked;
        }
        if (currentPage()!=Cases || source.column()!=4) return {};
        const auto index=proxy->mapFromSource(source);
        const auto key=caseKey(index);
        if (!index.isValid() || key.isEmpty() || !caseRowRegistered(index)) return {};
        return checkedCases.contains(key)?Qt::Checked:Qt::Unchecked;
    };
    rows->changeCheck=[this](const QModelIndex& source,bool checked) {
        if (busy || caseFormBlocking() || currentPage()!=Cases || source.column()!=4) return false;
        const auto index=proxy->mapFromSource(source);
        const auto key=caseKey(index);
        if (key.isEmpty() || !caseRowRegistered(index)) return false;
        if (checked) checkedCases.insert(key); else checkedCases.remove(key);
        updateCaseControls();
        return true;
    };
    watcher=new QFileSystemWatcher(this);
    debounce=new QTimer(this);
    debounce->setSingleShot(true);
    auto schedule=[this]{ debounce->start(350); };
    connect(watcher,&QFileSystemWatcher::fileChanged,this,schedule);
    connect(watcher,&QFileSystemWatcher::directoryChanged,this,schedule);
    auto timer=new QTimer(this);
    timer->start(15000);
    for (auto t : {timer,debounce})
        connect(t,&QTimer::timeout,this,[this]{verifyReview();perform(Operation::Poll,root);});
    connect(watcher,&QFileSystemWatcher::fileChanged,this,[this]{if(trustHud)trustHud->invalidate();});
    connect(watcher,&QFileSystemWatcher::directoryChanged,this,[this]{if(trustHud)trustHud->invalidate();});
    // Lightweight context refresh catches unapplied field/text edits; no
    // filesystem hashing and no GUI-thread dependency scan here.
    auto* hudContext=new QTimer(this);
    connect(hudContext,&QTimer::timeout,this,[this]{refreshTrustHUD();});
    hudContext->start(150);
    refreshTrustHUD();
}

void Window::initConditionPanel(QVBoxLayout* body) {
    conditionPanel=new ConditionsPage;
    // The common configuration surface owns scrolling. A second scroll
    // area here would retain stale compact-height constraints on resize.
    sampleBox=conditionPanel;
    sample=conditionPanel->sampling();
    sampleBox->hide();
    body->insertWidget(4,sampleBox);
    conditionPanel->undoEdit=[this]{if(!busy && history->canUndo()) history->undo();};
    // The banner can undo only the condition edit just applied. Any later
    // document action (including menu undo/redo) invalidates that shortcut.
    connect(history,&QUndoStack::indexChanged,conditionPanel,[this]{conditionPanel->clearNotice();});
    conditionPanel->applyCondition=[this](const ConditionsPage::EditBase& base,const QString& next){
        if (busy || stale || root.isEmpty() || root!=base.project || currentPage()!=Instructions ||
            document.value("_revision")!=base.revision) return false;
        const auto gui=document.value("gui").toObject();
        if (base.instruction.isEmpty()) {
            if (gui.value("in_cond").toString()!=base.original) return false;
            change(Instructions,"in_cond",next);
            return true;
        }
        // The instruction name is unique for valid v4 edits, independent of
        // proxy ordering and column geometry. Never apply a draft to a
        // currently visible row unless its identity and original value agree.
        auto instructions=gui.value("instrs").toArray();
        int position=-1;
        for (int i=0;i<instructions.size();++i) {
            const auto item=instructions.at(i).toObject();
            if (item.value("name").toString()!=base.instruction) continue;
            if (position>=0 || item.value("cond").toString()!=base.original) return false;
            position=i;
        }
        if (position<0) return false;
        auto item=instructions.at(position).toObject();
        item["cond"]=next;
        instructions[position]=item;
        change(Instructions,"instrs",instructions,position);
        return true;
    };
    conditionPanel->selectedConditions=[this]{
        QList<QPair<QString,QString>> selected;
        if (currentPage()!=Instructions) return selected;
        auto indices=table->selectionModel()->selectedRows();
        std::stable_sort(indices.begin(),indices.end(),[this](const auto& a,const auto& b){
            return proxy->mapToSource(a).row()<proxy->mapToSource(b).row();
        });
        for (const auto& index:indices)
            selected.push_back({index.data().toString(),index.siblingAtColumn(3).data().toString()});
        return selected;
    };
}
void Window::syncConditionPanel() {
    updateConfigContext();
    if (conditionPanel && currentPage()==Instructions)
        conditionPanel->sync(root,document,table->selectionModel()->hasSelection()?
                             table->currentIndex().siblingAtColumn(3):QModelIndex{});
}
void Window::signalsMenu(bool firstBeat,const QStringList& fromPorts) {
    if (busy || root.isEmpty()) return;
    if (currentPage()!=Instructions) selectPage(Instructions);
    if (firstBeat && rmOpen) switchInstructionMode(false);
    syncConditionPanel();
    conditionPanel->focusEditor(firstBeat,fromPorts);
    if (auto* field=firstBeat?conditionPanel->findChild<QLineEdit*>("expression"):sample)
        ensureInstructionVisible(field);
}
void Window::sampleSelection() {
    if (currentPage()!=Ports || root.isEmpty() || busy) return;
    const auto inputs=portNames(document.value("dut").toObject(),true);
    QStringList selected;
    for (const auto& index:table->selectionModel()->selectedRows()) {
        const auto pin=index.data().toString();
        if (!inputs.contains(pin)) return report("请选择数据或控制输入，不含时钟和复位");
        selected<<pin;
    }
    if (selected.isEmpty()) return report("请先选择输入信号");
    signalsMenu(false,selected);
}

void Window::initStimulusPanel(QVBoxLayout* body) {
    stimulusPanel=new StimulusPage;
    stimulusPanel->hide();
    body->addWidget(stimulusPanel);
    stimulusPanel->enteredNew=[this]{
        if (currentPage()!=Stimulus) return;
        const QSignalBlocker blocked(table->selectionModel());
        table->selectionModel()->clear();
        stimulusSelectionRoot=root;
        stimulusSelectionPin.clear();
        updateActions();
    };
    stimulusPanel->apply=[this](int row,const QJsonObject& original,const QJsonObject& item){
        if (busy || stale || root.isEmpty() || currentPage()!=Stimulus ||
            stimulusPanel->sourceProject()!=root || stimulusPanel->sourceRevision()!=document.value("_revision")) {
            report("激励草稿对应的工程或版本已变化，未写入。");
            return false;
        }
        auto data=document.value("gui")["stim"].toArray();
        const auto protectedPins=document.value("sync_meta")["stim_external"].toArray();
        if (row>=0 && (row>=data.size() || data.at(row).toObject()!=original)) {
            report("激励配置已有变化，未写入；请核对当前编辑。");
            return false;
        }
        const auto name=item.value("sig").toString();
        if (!eligibleInput(document.value("dut").toObject(),name) || protectedPins.contains(name) ||
            (row>=0 && protectedPins.contains(original.value("sig")))) {
            report("只允许修改合法且未受保护的输入信号。");
            return false;
        }
        for (qsizetype i=0;i<data.size();++i) if (i!=row && data.at(i)["sig"]==name) {
            report("该信号已有配置。");
            return false;
        }
        const auto prior=restoringStimulusSelection;
        restoringStimulusSelection=true;
        if (row>=0) change(Stimulus,"stim",item,row);
        else {data.append(item);change(Stimulus,"stim",data);}
        for (int i=0;i<proxy->rowCount();++i) {
            const auto index=proxy->index(i,0);
            if (index.data().toString()!=name) continue;
            table->selectRow(i);
            table->scrollTo(index);
            break;
        }
        restoringStimulusSelection=prior;
        const auto project=root;
        QTimer::singleShot(0,this,[this,project]{
            if (root==project && currentPage()==Stimulus) {syncStimulusPanel();updateActions();}
        });
        report("已应用到工作区，尚未回写 SV。");
        return true;
    };
}
void Window::syncStimulusPanel() {
    if (!stimulusPanel || currentPage()!=Stimulus || restoringStimulusSelection) return;
    const auto current=table->currentIndex().siblingAtColumn(0);
    const auto target=current.data().toString();
    const auto row=proxy->mapToSource(current).row();
    if (stimulusPanel->sync(root,document,row)) {
        stimulusSelectionRoot=root;
        stimulusSelectionPin=target;
        return;
    }
    if (stimulusSelectionRoot!=root || target==stimulusSelectionPin) return;
    const auto project=root;
    auto selectSignal=[this](const QString& name) {
        if (!name.isEmpty()) for (int i=0;i<proxy->rowCount();++i) {
            const auto index=proxy->index(i,0);
            if (index.data().toString()!=name) continue;
            table->selectionModel()->setCurrentIndex(index,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
            table->scrollTo(index);
            return;
        }
        table->selectionModel()->clear();
    };
    const auto owner=stimulusPanel->sourceSignal();
    auto restoreOwner=[this,project,owner,selectSignal] {
        if (project!=root || currentPage()!=Stimulus || !stimulusPanel->editing() ||
            stimulusPanel->sourceSignal()!=owner) return;
        restoringStimulusSelection=true;
        {
            const QSignalBlocker blocked(table->selectionModel());
            selectSignal(owner);
        }
        restoringStimulusSelection=false;
        updateActions();
    };
    restoreOwner();
    // Qt can finish the original mouse selection after emitting currentRowChanged.
    // Reconcile the painted selected row after that event, not just currentIndex.
    QTimer::singleShot(0,this,restoreOwner);
    stimulusPanel->requestTransition([this,project,target,selectSignal]{
        if (project!=root || currentPage()!=Stimulus) return;
        selectSignal(target);
        syncStimulusPanel();
        updateActions();
    });
}
void Window::focusStimulusEditor() {
    if (stimulusPanel) stimulusPanel->focusEditor();
}
bool Window::resolveStimulusEdit(std::function<void()> continuation) {
    if(!stimulusPanel||!stimulusPanel->editing())return false;
    const auto sourceProject=root;
    const int originalPage=currentPage(),originalStage=taskWorkspace->stage();
    const auto panelBefore=advancedPanel;
    const int coverageTab=coverageTabs?coverageTabs->currentIndex():-1;
    if(originalPage!=Stimulus)selectPage(Stimulus);
    if(currentPage()!=Stimulus)return true; // invalid live table input still owns this Window
    stimulusPanel->requestTransition(std::move(continuation),[this,sourceProject,originalPage,originalStage,panelBefore,coverageTab]{
        if(root!=sourceProject||originalPage<0||originalPage==Stimulus)return;
        if(originalPage==Regression&&originalStage==5){
            selectWorkspaceStage(5);
            if(coverageTab>=0)showCoverageSurface(coverageTab);
        }else selectPage(originalPage);
        if(panelBefore)revealAdvancedPanel(panelBefore,originalPage);
        report("已取消切换，当前工程、选择与未应用的激励保持不变。");
    });
    return true;
}
void Window::configurePortStimulus(const QString& pin) {
    if (busy || root.isEmpty() || !eligibleInput(document.value("dut").toObject(),pin)) return;
    const auto project=root;
    if (resolveStimulusEdit([this,project,pin]{if (root==project) configurePortStimulus(pin);})) return;
    selectPage(Stimulus);
    syncStimulusPanel();
    for (int i=0;i<table->model()->rowCount();++i) {
        const auto index=table->model()->index(i,0);
        if (index.data().toString()==pin) {table->selectRow(i);table->scrollTo(index);break;}
    }
    if (!stimulusPanel->configureSignal(pin)) report("该输入有手写约束，请在原始 SV 中修改");
}
bool Window::configPanelEditing() const {
    return (conditionPanel && conditionPanel->editing()) || (stimulusPanel && stimulusPanel->editing());
}

int Window::offset() const {
    return currentPage()==Cases?document.value("sync_meta")["builtin_cases"].toArray().size():0;
}

void Window::updateActions() {
    if (filtering) return;
    const int page=currentPage();
    const bool active=!root.isEmpty();
    const bool canAdd=active && editableTable(page);
    add->setEnabled(canAdd);
    paste->setEnabled(canAdd && page!=Stimulus);
    const auto selection=canAdd?table->selectionModel()->selectedRows():QModelIndexList{};
    if (page==Instructions) syncConditionPanel();
    if (stimulusPanel) stimulusPanel->setEnabled(active && page==Stimulus);
    updateConfigContext();
    const auto block=deleteBlocker(selection);
    const bool deletable=block.isEmpty();
    bool configurable=false;
    if (page==Cases) {
        const auto cases=document.value("gui")["cases"].toArray();
        for (const auto& index : selection) {
            const int i=proxy->mapToSource(index).row()-offset();
            configurable=selection.size()==1 && i>=0 && i<cases.size();
        }
    }
    if (deleteSelection && deleteShortcut) {
        const QString text=QString("删除所选 (%1)").arg(selection.size());
        deleteSelection->setText(text);
        const bool pendingStimulus=page==Stimulus && stimulusPanel && stimulusPanel->editing();
        deleteSelection->setToolTip(!block.isEmpty()?block:pendingStimulus?
            QString("有未应用激励；先选择应用、放弃或留在当前项，再删除。"):
            QString("仅从草稿删除，可撤销；此操作不会直接删文件。"));
        deleteSelection->setEnabled(deletable);
        deleteShortcut->setVisible(editableTable(page));
        deleteShortcut->setEnabled(deletable);
        deleteShortcut->setText(text);
        deleteShortcut->setToolTip(deleteSelection->toolTip());
    }
    edit->setEnabled(configurable);
    updateCaseControls();
    remove->setEnabled(deletable);
    copyConfigAction->setEnabled(active && !busy);
    copyViewAction->setEnabled(active && table->currentIndex().isValid());
    if (page==Ports) {
        const auto selected=table->selectionModel()->selectedRows();
        const auto& eligible=rows->eligiblePorts;
        const bool allowed=active && !busy && !selected.isEmpty() &&
            std::all_of(selected.begin(),selected.end(),[&](const auto& row){return eligible.contains(row.data().toString());});
        for(const auto& [object,id]:QList<QPair<QString,QString>>{{"portSample","input.sample"},{"portStimulus","input.drive"}}){
            auto* button=findChild<QPushButton*>(object);
            const auto reason=actionBlockedReason(id);
            button->setEnabled(allowed&&reason.isEmpty());
            button->setToolTip(reason.isEmpty()?"使用当前选择":reason+"。"+actionNextStep(id));
        }
    }
    refreshActionRoutes();
    updateOverview();
}

void Window::updateValidation() {
    const auto message=validate(document.value("gui").toObject(),storedInputNames(document["dut"].toObject()));
    validation->setText(message);
    validation->setVisible(currentPage()!=Review && !message.isEmpty());
}

void Window::change(int page,const QString& key,const QJsonValue& next,int changedRow,const QString& restoredCase) {
    if(!document["auxiliary_config"].toObject().isEmpty()&&(key=="instrs"||key=="in_cond"||key=="stim"||key=="cases")){
        report("此工程的 CSR / 外设适配器由统一 IR 创建。请从审阅过的声明新建工程；暂不支持普通表格回写，防止覆盖独立验证逻辑。");return;
    }
    if(page==Instructions&&!document["elastic_protocol"].toObject().isEmpty()&&
       (key=="instrs"||key=="in_cond")){
        report("弹性握手的真实采样信号和时序契约由统一 IR 定义，不能使用固定延迟指令表修改。");
        return;
    }

    // A stimulus cell edit stores just the affected row in the undo stack.
    // Whole-page operations still own their complete before/after arrays.
    const bool single=page==Stimulus && changedRow>=0;
    const auto before=single?document.value("gui")[key].toArray().at(changedRow):document.value("gui")[key];
    if (before==next) return;
    const auto removal=caseRemovals.value(restoredCase);
    const bool diskAbsent=absentDiskCasesAtLoad.contains(restoredCase);
    history->push(new Change([this,page,key,before,next,changedRow,single,restoredCase,removal,diskAbsent](bool forward){
        if (!restoredCase.isEmpty()) {
            if (forward) {caseRemovals.remove(restoredCase);absentDiskCasesAtLoad.remove(restoredCase);}
            else {
                if (!removal.project.isEmpty()) caseRemovals.insert(restoredCase,removal);
                if (diskAbsent) absentDiskCasesAtLoad.insert(restoredCase);
            }
        }
        const auto value=forward?next:before;
        auto gui=document.take("gui").toObject();
        if (single) {
            // Release the document's reference before updating the array.
            // Qt still detaches if a worker or a batch edit owns a snapshot.
            auto data=gui.take(key).toArray();
            data[changedRow]=value;
            gui[key]=data;
        } else gui[key]=value;
        document["gui"]=gui;
        if (key=="in_cond") {
            if (currentPage()==Instructions) syncConditionPanel();
            else if (conditionPanel) conditionPanel->sync(root,document,{});
            if (currentPage()==Overview) {showPage(Overview);return;}
        } else if (currentPage()!=page) selectPage(page);
        else if (changedRow>=0) {
            const auto item=page==Regression || single?value.toObject():value.toArray().at(changedRow).toObject();
            QStringList cells;
            for (const auto& k : fields(page)) cells<<item[k].toString();
            // Appended visual columns are not persisted fields. Recreate
            // them on in-place row updates as well as whole-page loads.
            if (page==Instructions) cells<<QString{};
            else if (page==Stimulus) {
                const int bits=signalWidth(document["dut"].toObject(),item["sig"].toString());
                cells<<(bits?QString::number(bits):QString("—"));
            }
            rows->updateRow(changedRow+offset(),page==Cases?caseRow(item):Row{cells,{}});
            refreshDetails();
        } else {
            showPage(page);
            return;
        }
        // With a valid previous document, changing just the constraint on
        // an unchanged pin cannot affect uniqueness or the other pages.
        if (single && validation->text().isEmpty() && before["sig"]==next["sig"] &&
            validConstraint(value.toObject())) return;
        updateValidation();
    }));
}

bool Window::editCell(int row,int col,const QString& text) {
    const auto page=currentPage();
    if(delegate->page!=page||col<0||col>=fields(page).size())return false;
    const auto key=fieldKey(page),field=fields(page).at(col);
    if(page==Stimulus){focusStimulusEditor();return false;}
    const auto old=document.value("gui")[key];
    if (page==Regression) {
        auto data=old.toObject();
        data[field]=text;
        change(page,key,data,row);
        return document.value("gui")[key].toObject()[field].toString()==text;
    }else{
        const int i=row-offset();
        auto data=old.toArray();
        if(i<0||i>=data.size())return false;
        auto item=data.at(i).toObject();
        if (page==Instructions && field=="name") {
            // An inserted blank row is only a placeholder, not valid input.
            // Validate before equality/no-op checks; accepting an unchanged
            // empty name would discard the still-active editor on navigation.
            static const QRegularExpression legal("^[a-zA-Z_][a-zA-Z0-9_]*$");
            const auto newName=text.trimmed();
            if(!legal.match(newName).hasMatch()){
                report(QString("指令第 %1 行名称无效：需要以字母或下划线开头的标识符。").arg(i+1));return false;
            }
        }
        if (page==Instructions && field=="name" && item["name"].toString()!=text) {
            const auto oldName=item["name"].toString();
            const auto newName=text.trimmed();
            for (int n=0;n<data.size();++n) if (n!=i && data.at(n)["name"].toString().compare(newName,Qt::CaseInsensitive)==0)
                {report("指令名已使用。");return false;}
            if (pendingCaseInput() || configPanelEditing()) {report("请先应用或取消未完成的编辑。");return false;}
            const auto before=document.value("gui").toObject();
            auto after=before;
            auto cases=before.value("cases").toArray();
            for (int n=0;n<cases.size();++n) {
                auto tc=cases.at(n).toObject();
                if (tc["kind"].toString()!=oldName || oldName.isEmpty()) continue;
                if (tc.value("meta")["origin"]=="external" || tc.value("meta")["rm_shared"].toBool())
                    {report("指令仍关联手写或共享 RM 的用例 "+tc["name"].toString()+"；请先安全换绑。");return false;}
                tc["kind"]=newName;
                cases[n]=tc;
            }
            item[field]=newName;
            data[i]=item;
            after["instrs"]=data;
            after["cases"]=cases;
            history->push(new Change([this,before,after,i](bool forward){
                document["gui"]=forward?after:before;
                if (currentPage()!=Instructions) selectPage(Instructions);
                else {
                    const auto instrs=document.value("gui")["instrs"].toArray();
                    if (i>=0 && i<instrs.size() && rows->rowCount()==instrs.size()) {
                        const auto updated=instrs.at(i).toObject();
                        QStringList cells;
                        for (const auto& k : fields(Instructions)) cells<<updated[k].toString();
                        cells<<QString{};
                        rows->updateRow(i,Row{cells,{}});
                        delegate->kinds.clear();
                        for (const QJsonValue v : instrs) delegate->kinds<<v["name"].toString();
                        refreshDetails();
                        updateActions();
                        updateVersion();
                        updateValidation();
                    } else {
                        showPage(Instructions);
                    }
                }
                const auto mapped=proxy->mapFromSource(rows->index(i,0));
                if (mapped.isValid()) {
                    const auto* grid=dynamic_cast<Grid*>(table);
                    if (!grid || !grid->editing()) {
                        table->selectRow(mapped.row());
                        table->scrollTo(mapped);
                    }
                } else report("指令被筛选隐藏；清除筛选后查看。");
            }));
            return true;
        }
        if (page==Cases && field=="name") {
            const auto normalized=normalizedCaseName(text);
            static const QRegularExpression legal("^[a-z][a-z0-9_]*$");
            if (!legal.match(normalized).hasMatch() || normalized=="sanity" || normalized.startsWith("tc_"))
                {report("用例名无效或保留；请勿重复使用 tc_ 前缀。");return false;}
            const auto reg="tc_"+normalized;
            if (reg!=caseRegistration(item)) {
                if (hasScannedRegistration(caseIdentities,reg))
                    {report("此用例名已在工程中注册。");return false;}
                for (int n=0;n<data.size();++n)
                    if (n!=i && caseRegistration(data.at(n).toObject()).compare(reg,Qt::CaseInsensitive)==0)
                        {report("此用例名已在工程草稿中使用。");return false;}
            }
            item[field]=normalized;
        } else item[field]=text;
        data[i]=item;
        change(page,key,data,i);
        const auto current=document.value("gui")[key].toArray();
        return i<current.size()&&current.at(i).toObject()[field]==item[field];
    }
}

void Window::copyRows() {
    auto selection=table->selectionModel()->selectedRows();
    std::sort(selection.begin(),selection.end(),[](const auto& a,const auto& b){return a.row()<b.row();});
    QStringList lines;
    QJsonArray copies;
    const int page=currentPage();
    for (const auto& index : selection) {
        QStringList cells;
        const int n=page==Cases?2:proxy->columnCount();
        for (int c=0;c<n;++c) cells<<index.siblingAtColumn(c).data().toString();
        lines<<cells.join('\t');
        if (page==Cases) {
            const int i=proxy->mapToSource(index).row()-offset();
            if (i<0) continue;
            auto data=document.value("gui")["cases"].toArray().at(i).toObject();
            data.remove("meta");
            copies.append(data);
        }
    }
    if (lines.isEmpty()) return;
    auto mime=new QMimeData;
    mime->setText(lines.join('\n'));
    if (copies.size()==lines.size()) mime->setData("application/x-svut-cases",QJsonDocument(copies).toJson());
    QApplication::clipboard()->setMimeData(mime);
}

QString Window::deleteBlocker(const QModelIndexList& selection) const {
    const auto page=currentPage();
    if (root.isEmpty() || !editableTable(page)) return "此页没有可删除的记录。";
    if (busy) return "当前运行或读取尚未结束。";
    if (selection.isEmpty()) return "请先选择要删除的可见行。";
    if (pendingCaseInput() || (conditionPanel && conditionPanel->editing()) ||
        (page!=Stimulus && stimulusPanel && stimulusPanel->editing())) return "请先应用或取消未完成的编辑。";
    const auto data=document.value("gui")[fieldKey(page)].toArray();
    for (const auto& viewIndex:selection) {
        const auto source=proxy->mapToSource(viewIndex);
        const auto i=source.row()-offset();
        if (!source.isValid() || i<0 || i>=data.size()) return "所选包含内置或失效记录。";
        const auto item=data.at(i).toObject();
        if (item["meta"]["origin"]=="external") return "所选包含不可删除的手写记录。";
        if (page==Stimulus && document.value("sync_meta")["stim_external"].toArray().contains(item["sig"]))
            return "所选包含只读手写约束。";
        if (page==Instructions) {
            const auto name=item["name"].toString();
            QStringList references;
            for (const QJsonValue tc:document.value("gui")["cases"].toArray())
                if (tc["kind"].toString()==name && !name.isEmpty()) references<<tc["name"].toString();
            if (!references.isEmpty()) return "指令 "+name+" 仍关联 "+references.join("、")+"；请先在测试用例页换绑。";
        }
    }
    return {};
}

void Window::clearDeletion() {
    confirmDeletion={};
    if (deleteImpact) deleteImpact->hide();
}

void Window::requestDelete() {
    const auto selected=table->selectionModel()->selectedRows();
    const auto blocked=deleteBlocker(selected);
    if (!blocked.isEmpty()) return report(blocked);
    const auto page=currentPage();
    if (page==Stimulus) {
        const auto project=root;
        QSet<QString> keys;
        for (const auto& row:selected) keys.insert(row.data().toString());
        if (resolveStimulusEdit([this,project,keys]{
            if (root!=project || currentPage()!=Stimulus) return;
            QSet<QString> now;
            for (const auto& row:table->selectionModel()->selectedRows()) now.insert(row.data().toString());
            if (now!=keys) {report("所选对象已变化，请重新选择后删除。");return;}
            requestDelete();
        })) return;
    }
    const auto field=fieldKey(page);
    const auto original=document.value("gui")[field].toArray();
    const auto project=root;
    const auto revision=document.value("_revision");
    const auto originalGui=document.value("gui");
    QStringList names;
    QList<int> removeRows;
    QSet<QString> registrations;
    bool needsConfirmation=selected.size()>1 || !originalGui["draft"].toBool();
    for (const auto& index:selected) {
        const auto source=proxy->mapToSource(index).row()-offset();
        removeRows<<source;
        const auto item=original.at(source).toObject();
        const auto text=index.siblingAtColumn(0).data().toString();
        names<<(text.isEmpty()?QString("未命名行 %1").arg(source+1):text);
        if (page==Cases) {
            const auto reg=caseRegistration(item);
            if (!reg.isEmpty()) {
                registrations.insert(caseKey(index));
                needsConfirmation |= hasScannedRegistration(caseIdentities,reg);
            }
        }
    }
    std::sort(removeRows.begin(),removeRows.end(),std::greater<int>());
    auto apply=[this,page,field,project,revision,originalGui,original,removeRows,registrations]{
        const auto selected=table->selectionModel()->selectedRows();
        QList<int> current;
        for (const auto& index:selected) current<<proxy->mapToSource(index).row()-offset();
        std::sort(current.begin(),current.end(),std::greater<int>());
        if (current!=removeRows || !deleteBlocker(selected).isEmpty() || root!=project || currentPage()!=page || document.value("_revision")!=revision ||
            document.value("gui")!=originalGui || busy || stale || pendingCaseInput() || configPanelEditing()) {
            report("工程或草稿已变化，删除未执行；请重新选择。");
            return;
        }
        auto next=original;
        for (int i:removeRows) next.removeAt(i);
        const auto previousChecks=checkedCases;
        auto nextChecks=previousChecks;
        for (const auto& reg:registrations) nextChecks.remove(reg);
        const auto beforeRemovals=caseRemovals;
        auto afterRemovals=beforeRemovals;
        if (page==Cases) for (const int index:removeRows) {
            const auto row=original.at(index).toObject();
            const auto reg=caseRegistration(row);
            const auto id=scannedIdentity(caseIdentities,reg);
            if (id.value("managed_v4").toBool() && id.value("rebuild_safe").toBool())
                afterRemovals.insert(reg,{project,revision,id,row,index});
        }
        history->push(new Change([this,page,field,original,next,removeRows,previousChecks,nextChecks,beforeRemovals,afterRemovals](bool forward){
            if (page==Cases) caseRemovals=forward?afterRemovals:beforeRemovals;
            auto gui=document.value("gui").toObject();
            gui[field]=forward?next:original;
            document["gui"]=gui;
            if (page==Cases) checkedCases=forward?nextChecks:previousChecks;
            if (currentPage()!=page) selectPage(page);
            else showPage(page);
            if (!forward) {
                QItemSelection selection;
                for (int i:removeRows) {
                    const auto first=proxy->mapFromSource(rows->index(i+offset(),0));
                    if (first.isValid()) selection.select(first,first.siblingAtColumn(proxy->columnCount()-1));
                }
                table->selectionModel()->select(selection,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
            }
        }));
        report("已从草稿删除；原文件未修改，可以撤销。");
    };
    if (!needsConfirmation) {apply();return;}
    confirmDeletion=std::move(apply);
    deleteTargets->setText(QString("将从草稿移除 %1 项：%2。确认回写前不会修改源文件。")
                          .arg(removeRows.size()).arg(names.join("、")));
    deleteImpact->show();
}

void Window::alterRows(bool erase,bool fromClipboard) {
    if (erase) {
        if (deleteSelection && deleteSelection->isEnabled()) deleteSelection->trigger();
        else report(deleteBlocker(table->selectionModel()->selectedRows()));
        return;
    }
    const int page=currentPage();
    if (busy || root.isEmpty() || !editableTable(page)) return;
    if (page==Stimulus) {
        if (fromClipboard) report("激励列表只读；请在右侧配置或使用批量设置。");
        else if (stimulusPanel) stimulusPanel->addSignal();
        return;
    }
    const auto key=fieldKey(page);
    const auto keys=fields(page);
    if (page==Cases && !erase) {
        if (!fromClipboard) return beginCaseForm(true);
        const auto mime=QApplication::clipboard()->mimeData();
        if (!mime) return;
        const auto copied=QJsonDocument::fromJson(mime->data("application/x-svut-cases")).array();
        if (copied.size()>1) return report("请逐个粘贴用例，核对每个新用例的指令和信号。");
        QJsonObject safe;
        if (copied.size()==1) {
            const auto source=copied.first().toObject();
            // Do not accept the source identity, model, paths or permissions.
            safe={{"name",source["name"]},{"kind",source["kind"]},{"custom",source["custom"]}};
        } else {
            const auto lines=mime->text().trimmed().split(u'\n',Qt::SkipEmptyParts);
            if (lines.size()!=1) return report("请粘贴一行用例名和关联指令。");
            const auto fields=lines.first().split(u'\t');
            if (fields.size()>2) return report("用例粘贴仅接受名称和关联指令。");
            safe={{"name",fields.value(0).trimmed()},{"kind",fields.value(1).trimmed()}};
        }
        return beginCaseForm(true,safe);
    }
    auto data=document.value("gui")[key].toArray();
    const int target=data.size();
    if (fromClipboard) {
        const auto mime=QApplication::clipboard()->mimeData();
        if (!mime) return;
        for (const auto& line : mime->text().split('\n',Qt::SkipEmptyParts)) {
            if (line.trimmed().isEmpty()) continue;
            const auto parts=line.split('\t');
            if (parts.size()>keys.size()) { report("粘贴失败，请按表格列顺序使用制表符分隔"); return; }
            QJsonObject item;
            for (int i=0;i<keys.size();++i) item[keys[i]]=parts.value(i).trimmed();
            data.append(item);
        }
    } else {
        QJsonObject item;
        for (const auto& k : keys) item[k]="";
        if (page==Instructions) { item["beats"]="1"; item["lat"]="0"; }
        if (page==Stimulus) item["typ"]="rand";
        data.append(item);
    }
    if (target==data.size()) return;
    change(page,key,data);
    const auto index=proxy->mapFromSource(rows->index(target+offset(),0));
    if (!index.isValid()) {
        table->setCurrentIndex({});
        report("新增项被筛选隐藏；清除筛选后再定位编辑。");
        return;
    }
    table->setCurrentIndex(index);
    table->selectRow(index.row());
    table->scrollTo(index);
    if (!fromClipboard && page!=Stimulus) table->edit(index);
}

void Window::caseEditor() { beginCaseForm(false); }

void Window::showShortcutsDialog() {
    QDialog dialog(this);
    dialog.setObjectName("shortcutsDialog");
    dialog.setWindowTitle("快捷键速查");
    dialog.resize(520,380);
    auto layout=new QVBoxLayout(&dialog);
    layout->setContentsMargins(16,14,16,14);
    layout->setSpacing(10);
    auto title=new QLabel("SVUT Studio 常用快捷键");
    title->setObjectName("module");
    layout->addWidget(title);
    auto tree=new QTreeWidget;
    tree->setHeaderLabels({"快捷键","功能说明"});
    tree->setRootIsDecorated(false);
    tree->setAlternatingRowColors(true);
    tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree->header()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
    tree->header()->setStretchLastSection(true);
    const QList<QPair<QString,QString>> rows{
        {"Ctrl+K","打开全局命令面板（跳转页面、端口、指令、用例或直写文件）"},
        {"Ctrl+1–6","工作区：接入、协议、激励、运行、调试、覆盖"},
        {"Ctrl+S","在 rtl.f / Makefile 编辑器中直接保存落盘"},
        {"Ctrl+Enter","前往回写审阅并查看最新差异"},
        {"Ctrl+J","跳转到运行与结果页面"},
        {"Ctrl+Z / Ctrl+Y","在表格中撤销 / 重做修改（或点击顶栏 ↩ / ↪）"},
        {"Ctrl+B","折叠 / 展开左侧导航栏"},
        {"Ctrl+F","筛选当前表格或运行页实时输出"},
        {"Ctrl+Shift+D","切换标准 / 紧凑行高密度"},
        {"Enter","在输入采样条件或首拍条件输入框中直接应用当前修改"},
        {"F5","重新读取磁盘工程状态"},
        {"Esc","关闭当前弹窗或详情、清空筛选；从概览打开的结果返回概览"}
    };
    for (const auto& [k,desc]:rows) new QTreeWidgetItem(tree,{k,desc});
    layout->addWidget(tree,1);
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Close);
    if (auto b=buttons->button(QDialogButtonBox::Close)) b->setText("知道了");
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

static void focusSelectedHistoryFailure(QWidget* board){
    static_cast<RunHistoryBoard*>(board)->focusFirst();
}
#include "gui/window_actions.inc"

void Window::openCommandPalette() {
    QPointer<QWidget> previousFocus=QApplication::focusWidget();
    struct Entry {
        QString label, group, search;
        std::function<void()> run;
        const ActionRoute* route=nullptr;
    };
    QList<Entry> entries;
    // Stable task definitions come first in ranking, even in restricted
    // contexts. No second per-entry lambda can bypass dispatch permissions.
    for(const auto& route:actionRoutes())
        entries.push_back({route.label,route.primary,{},{},&route});
    for(int i=0;i<6;++i){
        const auto stage=TaskWorkspace::stageName(i);
        entries.push_back({"工作区 · "+stage,"六阶段工作区","工作区 "+stage,[this,i]{selectWorkspaceStage(i);}});
    }
    if(!root.isEmpty()&&!busy)
        entries.push_back({"配置覆盖率模式（不启动）","工作区","coverage 覆盖率 配置 模式",[this]{selectWorkspaceStage(5);configureWorkspaceCoverage();}});
    for(const auto& entry:navigationOrder){
        if(entry.stage==5)continue;
        const auto page=entry.page;
        const auto name=pages.at(page);
        // Same business action must not appear again as a legacy page
        // hit under the same old name. Other old page names and navigation
        // remain searchable for compatibility (UX02 migrates visual nav).
        if(page==Regression)continue;
        entries.push_back({name,"页面",(name+" "+pageKey(page)).toCaseFolded(),[this,page]{ selectPage(page); }});
    }
    entries.push_back({"快捷键速查","快捷操作","shortcuts help 快捷键 帮助",[this]{ showShortcutsDialog(); }});
    entries.push_back({"切换主题（浅色 / 深色 / 跟随系统）","快捷操作","theme dark light 主题 深色 浅色 系统",[this]{ themeButton->click(); }});
    if (auto* d=findChild<QPushButton*>("density"))
        entries.push_back({"切换表格行高密度","快捷操作","density compact 紧凑 标准 行高",[d]{ d->click(); }});
    entries.push_back({"当前运行页","页面","run",[this]{invokeAction("run.open");}});
    entries.push_back({"历史记录页","页面","history",[this]{selectPage(History);}});
    entries.push_back({"覆盖与波形","页面","coverage",[this]{selectWorkspaceStage(5);}});
    if (!root.isEmpty()) {
        const auto selectByName=[this](int page,const QString& target){
            selectPage(page);
            filter->clear();
            auto* m=table->model();
            for (int r=0;r<m->rowCount();++r) {
                const auto idx=m->index(r,0);
                if (idx.data().toString()==target) {
                    table->selectionModel()->select(idx,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
                    table->selectionModel()->setCurrentIndex(idx,QItemSelectionModel::NoUpdate);
                    table->scrollTo(idx);
                    return;
                }
            }
        };
        const auto gui=document["gui"].toObject();
        for (const auto& v:gui["instrs"].toArray()) {
            const auto name=v.toObject()["name"].toString();
            if (!name.isEmpty())
                entries.push_back({"指令 · "+name,"指令与采样",("instr "+name).toCaseFolded(),
                    [selectByName,name]{ selectByName(Instructions,name); }});
        }
        for (const auto& v:gui["cases"].toArray()) {
            const auto name=v.toObject()["name"].toString();
            if (!name.isEmpty())
                entries.push_back({"用例 · "+name,"测试用例",("case tc "+name).toCaseFolded(),
                    [selectByName,name]{ selectByName(Cases,name); }});
        }
        for (const auto& v:document["dut"].toObject()["ports"].toArray()) {
            const auto name=v.toObject()["name"].toString();
            if (!name.isEmpty())
                entries.push_back({"端口 · "+name,"DUT 端口",("port signal "+name).toCaseFolded(),
                    [selectByName,name]{ selectByName(Ports,name); }});
        }
    }

    QDialog dialog(this);
    dialog.setObjectName("commandPalette");
    dialog.setWindowTitle("命令面板");
    dialog.setWindowFlags(Qt::Dialog|Qt::FramelessWindowHint);
    dialog.resize(540,380);
    auto* lay=new QVBoxLayout(&dialog);
    lay->setContentsMargins(14,14,14,12);
    lay->setSpacing(10);
    auto* input=new QLineEdit(&dialog);
    input->setObjectName("commandPaletteInput");
    input->setPlaceholderText("输入页面、端口、指令、用例或快捷操作…");
    auto* list=new QListWidget(&dialog);
    list->setObjectName("commandPaletteList");
    list->setWordWrap(true);
    auto* hint=new QLabel("↑↓ 选择   ·   Enter 执行   ·   Esc 关闭",&dialog);
    lay->addWidget(input);
    lay->addWidget(list,1);
    lay->addWidget(hint);

    QList<int> shown;
    auto populate=[&](const QString& q){
        list->clear();
        shown.clear();
        const auto needle=normalizedRouteText(q);
        const auto stamp=actionContextStamp();
        QList<QPair<int,int>> ranked;
        for(int i=0;i<entries.size();++i){
            const auto& entry=entries[i];
            int rank=-1;
            if(entry.route){
                const auto score=routeMatch(*entry.route,q);
                if(score>=0)rank=score*2;
                // The old page name remains pure navigation. The new
                // history-aggregation task has a distinct full path/ID.
                if(entry.route->id=="result.history"&&needle=="回归历史")rank=3;
            }else{
                const auto name=normalizedRouteText(entry.label),words=normalizedRouteText(entry.search);
                if(needle.isEmpty())rank=6;
                else if(name==needle||words==needle)rank=1;
                else if(entry.group=="页面"&&words.split(' ').contains(needle))rank=1;
                else if(name.startsWith(needle)||words.startsWith(needle))rank=5;
                else if(name.contains(needle)||words.contains(needle))rank=7;
                // Exact old page names outrank substring hits in unrelated
                // task aliases; the exact registered task name/ID/path
                // still has the highest priority (rank 0).
            }
            if(rank>=0)ranked.push_back({rank,i});
        }
        std::stable_sort(ranked.begin(),ranked.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        for(const auto& [score,i]:ranked){
            Q_UNUSED(score);
            const auto& entry=entries[i];
            shown.push_back(i);
            const auto id=entry.route?entry.route->id:QString{};
            const auto reason=entry.route?actionBlockedReason(id):QString{};
            const auto next=entry.route?actionNextStep(id):QString{};
            QString text=entry.label+"    ["+entry.group+"]";
            if(!reason.isEmpty())text+="\n不可用："+reason+"。"+next;
            auto* item=new QListWidgetItem(text,list);
            item->setData(Qt::UserRole,i);
            item->setData(Qt::UserRole+1,id);
            item->setData(Qt::UserRole+2,reason.isEmpty());
            item->setData(Qt::UserRole+3,reason);
            item->setData(Qt::UserRole+4,next);
            item->setData(Qt::UserRole+5,stamp);
            item->setToolTip(reason.isEmpty()?entry.group:reason+"。"+next);
            item->setData(Qt::AccessibleDescriptionRole,item->toolTip());
        }
        if (list->count()) list->setCurrentRow(0);
    };
    populate({});
    connect(input,&QLineEdit::textChanged,&dialog,populate);
    int chosen=-1;
    QByteArray chosenStamp;
    auto runCurrent=[&]{
        auto* item=list->currentItem();
        if (!item) return;
        if(!item->data(Qt::UserRole+2).toBool()){
            hint->setText(item->data(Qt::UserRole+3).toString()+"。"+item->data(Qt::UserRole+4).toString());
            hint->setWordWrap(true);
            return;
        }
        chosen=item->data(Qt::UserRole).toInt();
        chosenStamp=item->data(Qt::UserRole+5).toByteArray();
        dialog.accept(); // do not navigate while the palette is still the modal focus owner
    };
    connect(list,&QListWidget::itemActivated,&dialog,[&](QListWidgetItem*){ runCurrent(); });
    connect(input,&QLineEdit::returnPressed,&dialog,runCurrent);
    struct NavFilter final : QObject {
        QListWidget* list;
        bool eventFilter(QObject*,QEvent* e) override {
            if (e->type()==QEvent::KeyPress) {
                const auto key=static_cast<QKeyEvent*>(e)->key();
                if ((key==Qt::Key_Down || key==Qt::Key_Up) && list->count()) {
                    const int next=qBound(0,list->currentRow()+(key==Qt::Key_Down?1:-1),list->count()-1);
                    list->setCurrentRow(next);
                    return true;
                }
            }
            return false;
        }
    };
    auto* navFilter=new NavFilter;
    navFilter->setParent(&dialog);
    navFilter->list=list;
    input->installEventFilter(navFilter);
    const auto center=geometry().center();
    dialog.move(center.x()-dialog.width()/2,geometry().top()+76);
    input->setFocus();
    const auto result=dialog.exec();
    if(result==QDialog::Accepted&&chosen>=0&&chosen<entries.size()){
        const auto& entry=entries[chosen];
        if(entry.route){
            if(chosenStamp==actionContextStamp())invokeAction(entry.route->id);
            else report("命令面板显示时的工程或选择已变化；请重新打开并选择当前对象。");
        }else if(entry.run)entry.run();
    }
    // A palette command may hide the old focused widget. Restore a
    // reachable focus on the actual main window after the modal has
    // unwound, so subsequent global keyboard commands remain usable.
    if(isVisible()&&!QApplication::activeModalWidget()){
        if(!isActiveWindow())activateWindow();
        if(result!=QDialog::Accepted&&previousFocus&&previousFocus->window()==this&&
           previousFocus->isVisibleTo(this)&&previousFocus->isEnabled())
            previousFocus->setFocus(Qt::ShortcutFocusReason);
        else{
            auto* focus=focusWidget();
            if(!focus||!focus->isVisible()||focus->window()!=this)restoreTaskFocus(Qt::ShortcutFocusReason);
        }
    }
}

#include "gui/window_view.inc"
#include "gui/pages/config_surface.inc"

} // namespace svut::desktop
