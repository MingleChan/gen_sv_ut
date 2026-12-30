#include "gui/event_timeline.hpp"
#include <QAbstractTableModel>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableView>
#include <QVBoxLayout>
#include <algorithm>
#include <optional>

namespace svut::desktop {
namespace {
QString text(std::string_view s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
QString name(std::string_view s){return s.empty()?QString("未采集"):text(s);}
QString num(std::uint64_t n){return QString::number(qulonglong(n));}
QString number(const std::optional<std::uint64_t>& n){return n?num(*n):QString("未采集");}
QString fieldValue(const std::optional<std::string>& v){
    if(!v||v->empty())return "未采集";
    if(v->size()>64)return QString("已采集 %1 位").arg(v->size());
    const auto bits=QString::fromStdString(*v);
    // Do not infer signedness or turn X/Z into a numerical value.
    if(v->size()%4||v->find_first_not_of("01")!=std::string::npos)return "0b"+bits;
    return "0x"+QString::number(bits.toULongLong(nullptr,2),16).rightJustified(bits.size()/4,'0');
}
QString brief(const events::Event& e){
    return QString("run %1 · task %2 · domain %3 · epoch %4 · channel %5 · input %6 · beat %7 · field %8")
        .arg(name(e.run),name(e.task),name(e.domain),number(e.epoch),name(e.channel),
             number(e.input_seq),number(e.beat),name(e.field));
}
}
class TimelineTableModel final:public QAbstractTableModel {
    std::optional<timeline::Model> data_;
    std::optional<std::uint64_t> filterSeq;
    std::vector<std::size_t> visible;
public:
    explicit TimelineTableModel(QObject* parent):QAbstractTableModel(parent){}
    void assign(std::shared_ptr<const events::Index> source,timeline::Scope scope=timeline::Scope::window){
        std::optional<timeline::Model> next;
        if(source)next.emplace(std::move(source),scope);
        beginResetModel();filterSeq.reset();visible.clear();data_=std::move(next);endResetModel();
    }
    const timeline::Model* dataModel()const{return data_?&*data_:nullptr;}
    bool filtered()const{return filterSeq.has_value();}
    void filter(std::optional<std::uint64_t> seq){
        beginResetModel();filterSeq=seq;visible.clear();
        if(seq&&data_)if(auto at=data_->find(*seq))visible=data_->group(*at);
        endResetModel();
    }
    const events::Event* eventAt(int n)const{
        if(!data_||n<0)return nullptr;
        auto row=static_cast<std::size_t>(n);
        if(filterSeq){if(row>=visible.size())return nullptr;row=visible[row];}
        return data_->at(row);
    }
    int rowFor(std::uint64_t seq)const{
        if(!data_)return -1;
        auto row=data_->find(seq);if(!row)return -1;
        if(!filterSeq)return static_cast<int>(*row);
        auto pos=std::find(visible.begin(),visible.end(),*row);
        return pos==visible.end()?-1:static_cast<int>(pos-visible.begin());
    }
    int rowCount(const QModelIndex& p={})const override{
        return p.isValid()||!data_?0:static_cast<int>(filterSeq?visible.size():data_->size());
    }
    int columnCount(const QModelIndex& p={})const override{return p.isValid()?0:12;}
    QVariant headerData(int section,Qt::Orientation orientation,int role)const override{
        static const QStringList headers={"事件序号","时钟域","复位 epoch","采样/记录拍","通道","输入序号","beat","计划 / 期望","实测","取消","检查 / 结果","字段"};
        if(role==Qt::DisplayRole&&orientation==Qt::Horizontal&&section>=0&&section<headers.size())return headers[section];
        return QAbstractTableModel::headerData(section,orientation,role);
    }
    QVariant data(const QModelIndex& idx,int role=Qt::DisplayRole)const override{
        const auto e=idx.isValid()?eventAt(idx.row()):nullptr;if(!e)return {};
        if(role==Qt::UserRole)return QVariant::fromValue(qulonglong(e->seq));
        const bool numeric=idx.column()==0||idx.column()==2||idx.column()==3||idx.column()==5||idx.column()==6;
        if(numeric&&role==Qt::TextAlignmentRole)return int(Qt::AlignRight|Qt::AlignVCenter);
        if(numeric&&role==Qt::FontRole)return QFontDatabase::systemFont(QFontDatabase::FixedFont);
        if(role==Qt::ToolTipRole){
            return brief(*e)+"\n"+QString("记录时间 fs：%1 · 区域：%2").arg(number(e->time_fs),name(e->region));
        }
        if(role!=Qt::DisplayRole)return {};
        const auto m=timeline::marks(*e);const bool first=data_->source().summary.first&&data_->source().summary.first->seq==e->seq;
        switch(idx.column()){
            case 0:return num(e->seq)+(first?" · 首错":"");
            case 1:return name(e->domain);
            case 2:return number(e->epoch);
            case 3:return e->tick?(number(e->tick)+(m.plan?"（记录拍）":"")):QString("未采集");
            case 4:return name(e->channel);
            case 5:return number(e->input_seq)+(timeline::identity(*e).linked()?QString():"（未关联）");
            case 6:return number(e->beat);
            case 7:
                if(m.plan)return "EXPECT · 计划时刻未采集"+(m.expected?" · "+fieldValue(e->expected):QString());
                return m.expected?"期望值 "+fieldValue(e->expected):QString("未采集");
            case 8:
                if(m.observation)return text(e->kind)+(m.actual?" · "+fieldValue(e->actual):QString())+
                    (timeline::sample_time(*e)?QString():" · 采样时间未采集");
                return QString("未采集");
            case 9:return m.cancellation?QString("CANCEL · %1").arg(name(e->field)):QString("—");
            case 10:return m.check?text(e->kind)+" · "+text(e->result):text(e->result);
            case 11:return name(e->field);
        }
        return {};
    }
};

EventTimelinePanel::EventTimelinePanel(QWidget* parent):QWidget(parent){
    setObjectName("eventTimelinePanel");
    auto layout=new QVBoxLayout(this);layout->setContentsMargins(0,4,0,2);layout->setSpacing(4);
    coverage=new QLabel;coverage->setTextFormat(Qt::PlainText);coverage->setWordWrap(true);
    coverage->setObjectName("eventTimelineCoverage");coverage->setAccessibleName("事务时间轴采集范围与完整计数");
    coverage->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);layout->addWidget(coverage);
    auto bar=new QHBoxLayout;filter=new QPushButton("仅选中事务 / beat");filter->setObjectName("eventTimelineGroup");
    filter->setAutoDefault(false);filter->setToolTip("只按真实 run、task、domain、epoch、channel、input_seq、beat 隔离；不将缺失 beat 当作 0。");
    bar->addStretch();bar->addWidget(filter);layout->addLayout(bar);
    table=new QTableView;table->setObjectName("eventTimelineTable");table->setAccessibleName("有界事务时间轴，按域、复位与记录拍，同行按事件序号");
    table->setSelectionBehavior(QAbstractItemView::SelectRows);table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->setSortingEnabled(false);
    table->setAlternatingRowColors(true);table->setWordWrap(false);table->setMinimumHeight(156);table->setMaximumHeight(244);
    table->verticalHeader()->hide();table->verticalHeader()->setDefaultSectionSize(25);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    model=new TimelineTableModel(table);table->setModel(model);
    const int widths[]={104,89,74,100,82,96,64,175,145,108,140,108};
    for(int i=0;i<12;++i)table->setColumnWidth(i,widths[i]);layout->addWidget(table,1);
    detail=new QLabel;detail->setObjectName("eventTimelineDetail");detail->setTextFormat(Qt::PlainText);
    detail->setWordWrap(true);detail->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);layout->addWidget(detail);
    record=new QPlainTextEdit;record->setObjectName("eventTimelineRecord");record->setAccessibleName("选中事件原始 V2 JSON 记录");
    record->setReadOnly(true);record->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    record->setMinimumHeight(62);record->setMaximumHeight(100);
    record->setPlaceholderText("选择真实事件，查看原始记录（不会重构缺失字段）。");layout->addWidget(record);
    connect(table->selectionModel(),&QItemSelectionModel::currentChanged,this,[this](const QModelIndex& next,const QModelIndex&){
        showSelection(next.isValid()?model->eventAt(next.row()):nullptr);
    });
    connect(filter,&QPushButton::clicked,this,[this]{
        const auto seq=selected?std::optional<std::uint64_t>(selected->seq):std::nullopt;
        if(model->filtered()){model->filter({});if(seq)selectSeq(*seq);}
        else if(seq){model->filter(seq);selectSeq(*seq);}
        updateFilter();updateCoverage();
    });
    clear();
}
void EventTimelinePanel::setSelectionHandler(Selection callback){
    handler=std::move(callback);if(handler)handler(selected);
}
void EventTimelinePanel::showSelection(const events::Event* e){
    // Clear the child D03 before releasing/replacing any old source pointer.
    if(!e){selected=nullptr;detail->clear();record->clear();if(handler)handler(nullptr);}
    else{
        selected=e;
        auto timing=QString("记录拍 %1 · fs %2 · 采样区 %3")
            .arg(number(e->tick),number(e->time_fs),name(e->region));
        if(e->kind=="EXPECT")timing+=" · 仅期望记录，未来计划时刻未采集";
        else if(!timeline::sample_time(*e))timing+=" · 采样时间未采集";
        detail->setText(brief(*e)+"\n"+timing);
        record->setPlainText(text(e->wire));
        if(handler)handler(e);
    }
    updateFilter();
}
void EventTimelinePanel::clear(){
    showSelection(nullptr);model->assign({});coverage->clear();updateFilter();
}
void EventTimelinePanel::setIndex(std::shared_ptr<const events::Index> source,timeline::Scope scope){
    clear();model->assign(std::move(source),scope);updateCoverage();updateFilter();
}
bool EventTimelinePanel::hasFirst()const{
    auto m=model->dataModel();return m&&m->first_row().has_value();
}
void EventTimelinePanel::selectSeq(std::uint64_t seq){
    auto row=model->rowFor(seq);if(row<0)return;
    auto ix=model->index(row,0);table->scrollTo(ix,QAbstractItemView::PositionAtCenter);
    const bool already=table->selectionModel()->currentIndex()==ix;
    table->selectionModel()->setCurrentIndex(ix,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
    table->setFocus();if(already)showSelection(model->eventAt(row));
}
void EventTimelinePanel::selectFirst(){
    auto m=model->dataModel();if(!m)return;auto row=m->first_row();if(!row)return;
    const auto seq=m->at(*row)->seq;if(model->filtered())model->filter({});
    selectSeq(seq);updateCoverage();updateFilter();
}
bool EventTimelinePanel::selectEventSeq(std::uint64_t seq){
    auto m=model->dataModel();if(!m||!m->find(seq))return false;
    if(model->filtered())model->filter({});
    selectSeq(seq);updateCoverage();updateFilter();return true;
}
void EventTimelinePanel::updateFilter(){
    filter->setText(model->filtered()?"显示全部已保留事件":"仅选中事务 / beat");
    filter->setEnabled(model->filtered()||selected!=nullptr);
}
void EventTimelinePanel::updateCoverage(){
    const auto m=model->dataModel();if(!m){coverage->clear();return;}
    const auto& i=m->source();
    QString message=m->scope()==timeline::Scope::window?
        "首错同域同 epoch ±32 拍（最多 65 拍）":
        "深追踪：最多 32 MiB 前段记录与首错窗口并集";
    message+=QString(" · 已保留 %1 / 全局 %2 · 未显示 %3 · 当前表 %4 行")
        .arg(num(m->size()),num(m->total()),num(m->omitted()),QString::number(model->rowCount()));
    if(!i.window_reason.empty())message+=i.summary.first?
        " · 首错采样时间未采集（保留原始首错）；未采集不等于没有事件":
        " · 无首错采样窗口；可显式加载深追踪，未显示不等于无事件";
    if(i.window_truncated||i.deep_truncated||m->omitted())message+=" · 范围/容量限制，不代表全局事务缺失";
    if(!i.summary.complete())message+=" · 原日志未完整结束";
    if(m->scope()==timeline::Scope::deep&&!m->limited())message+=" · 已覆盖所采集全部记录";
    coverage->setText(message);
}
}
