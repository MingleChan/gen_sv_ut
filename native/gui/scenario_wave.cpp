#include "gui/scenario_wave.hpp"
#include <QAbstractScrollArea>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <optional>

namespace svut::desktop {
namespace {
namespace sw=scenarios::wave;
using Kind=sw::Kind;
QString q(const std::string& s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
QString kindText(const sw::Track& t){
    if(t.kind==Kind::Clock)return "时钟域";
    if(t.kind==Kind::Output)return "DUT 输出 · 只读";
    if(t.kind==Kind::Reset)return "复位引脚";
    if(t.kind==Kind::Active)return "TB 活动控制";
    if(t.response_ready)return "TB ready · 反压";
    return t.held_request?"请求输入":"TB 输入";
}
class Canvas final:public QAbstractScrollArea {
    static constexpr int header=126,top=32,rowHeight=42,maxTile=256;
    const sw::View* view=nullptr;
    unsigned segment=0,selected=0;
    int cell=18;
    std::vector<unsigned> order;
    struct Drag {unsigned track,first,last;bool high;};
    std::optional<Drag> dragging;
    std::function<void(unsigned,unsigned,unsigned,bool)> draw;
    std::function<void(const QString&)> notice;
    unsigned extent()const{return view?view->extent(segment):0;}
    int visibleSlots()const{return qMax(1,(viewport()->width()-header+cell-1)/cell);}
    unsigned firstSlot()const{return unsigned(horizontalScrollBar()->value());}
    int trackAt(int y)const{
        if(y<top)return -1;const auto row=unsigned(verticalScrollBar()->value()+(y-top)/rowHeight);
        return row<order.size()?int(order[row]):-1;
    }
    std::optional<unsigned> at(int x)const{
        if(x<header||!extent())return std::nullopt;
        auto n=firstSlot()+unsigned((x-header)/cell);
        if(n>=extent())return std::nullopt;return n;
    }
    void bars(){
        horizontalScrollBar()->setPageStep(visibleSlots());
        horizontalScrollBar()->setRange(0,qMax(0,int(extent())-visibleSlots()));
        auto rows=qMax(1,(viewport()->height()-top)/rowHeight);
        verticalScrollBar()->setPageStep(rows);verticalScrollBar()->setRange(0,qMax(0,int(order.size())-rows));
        viewport()->update();
    }
    void clearProperties(){
        setProperty("wavePaintedSlots",0);setProperty("waveLastPaintedSlot",-1);
        setProperty("waveFirstSlot",int(firstSlot()));setProperty("waveSlotWidth",cell);
        setProperty("waveHeaderWidth",header);setProperty("waveHeaderHeight",top);
        setProperty("waveRowHeight",rowHeight);
    }
protected:
    void resizeEvent(QResizeEvent* e)override{QAbstractScrollArea::resizeEvent(e);bars();}
    void scrollContentsBy(int,int)override{viewport()->update();}
    void paintEvent(QPaintEvent*)override{
        QPainter p(viewport());const auto rect=viewport()->rect();const auto colors=palette();
        p.fillRect(rect,colors.base());p.setFont(font());
        clearProperties();
        p.fillRect(0,0,rect.width(),top,colors.alternateBase());
        p.setPen(colors.text().color());
        p.drawText(QRect(8,0,header-16,top),Qt::AlignVCenter,"信号 / 归属");
        if(!view){p.drawText(rect,Qt::AlignCenter,"等待当前场景校验；不显示旧向量");return;}
        if(!extent()){
            auto text=view->dynamic?"当前为符号操作，实际时刻未知。选择 delay 查看局部采样拍。":"没有可绘制的场景拍。";
            p.drawText(QRect(header+12,top+8,qMax(20,rect.width()-header-24),rect.height()-top-16),Qt::AlignTop|Qt::TextWordWrap,text);
        }
        const unsigned first=firstSlot(),last=std::min(extent(),first+unsigned(qMin(maxTile,visibleSlots()+1)));
        setProperty("waveFirstSlot",int(first));setProperty("wavePaintedSlots",int(last-first));
        setProperty("waveLastPaintedSlot",last>first?int(last-1):-1);
        // At most a visible 256-slot tile is visited per visible track. No
        // per-slot QWidget, full scene pixmap or duplicate packed memory.
        p.save();p.setClipRect(header,0,qMax(0,rect.width()-header),top);
        const unsigned labelStep=cell>=48?1:cell>=24?2:5;
        for(unsigned n=first;n<last;++n){
            const int x=header+int(n-first)*cell;
            if(n%labelStep==0||n==first){p.setPen(colors.text().color());p.drawText(x+2,20,QString::number(n));}
            p.setPen(colors.mid().color());p.drawLine(x,top-5,x,top);
        }
        p.restore();
        auto textColor=colors.text().color(),lineColor=colors.color(QPalette::Highlight);
        if(lineColor.lightness()<100&&colors.base().color().lightness()<80)lineColor=lineColor.lighter(175);
        for(unsigned r=unsigned(verticalScrollBar()->value());r<order.size();++r){
            const int y=top+int(r-unsigned(verticalScrollBar()->value()))*rowHeight;if(y>=rect.height())break;
            const auto ti=order[r];const auto& t=view->tracks[ti];
            p.fillRect(0,y,rect.width(),rowHeight,r%2?colors.alternateBase():colors.base());
            p.setPen(textColor);
            p.drawText(QRect(6,y+2,header-12,20),Qt::AlignLeft|Qt::AlignVCenter,
                p.fontMetrics().elidedText(q(t.name),Qt::ElideRight,header-12));
            p.setPen(colors.color(QPalette::PlaceholderText));
            p.drawText(QRect(6,y+21,header-12,18),Qt::AlignLeft|Qt::AlignVCenter,
                p.fontMetrics().elidedText(kindText(t),Qt::ElideRight,header-12));
            p.save();p.setClipRect(header,y,qMax(0,rect.width()-header),rowHeight);
            std::optional<QString> before;
            for(unsigned n=first;n<last;++n){
                const int x=header+int(n-first)*cell;
                auto raw=view->level(ti,n,segment);
                if(!view->dynamic&&view->wait(n)){
                    QColor warning(216,132,42,64);p.fillRect(QRect(x,y,cell,rowHeight),QBrush(warning,Qt::BDiagPattern));
                }
                p.setPen(QPen(colors.mid().color(),1,Qt::DotLine));p.drawLine(x,y,x,y+rowHeight);
                if(!raw){
                    p.setPen(QPen(colors.color(QPalette::PlaceholderText),1,Qt::DashLine));p.drawLine(x,y+rowHeight/2,x+cell,y+rowHeight/2);
                }else if(t.width==1){
                    auto value=q(*raw);int high=y+9,low=y+rowHeight-10,level=value=="1"?high:low;
                    p.setPen(QPen(lineColor,2));p.drawLine(x,level,x+cell,level);
                    if(before&&*before!=value)p.drawLine(x,high,x,low);
                    before=value;
                }else{
                    p.setPen(QPen(lineColor,1));const int high=y+8,low=y+rowHeight-8;
                    p.drawLine(x,high,x+cell,high);p.drawLine(x,low,x+cell,low);
                    if(!before||*before!=q(*raw)){p.drawLine(x,high,x+3,low);p.drawLine(x,low,x+3,high);}
                    if(cell>=38)p.drawText(QRect(x+3,high,cell-6,low-high),Qt::AlignCenter,p.fontMetrics().elidedText(q(*raw),Qt::ElideMiddle,cell-6));
                    before=q(*raw);
                }
                if(dragging&&dragging->track==ti&&n>=std::min(dragging->first,dragging->last)&&n<=std::max(dragging->first,dragging->last)){
                    QColor select=lineColor;select.setAlpha(65);p.fillRect(x,y,cell,rowHeight,select);
                }
            }
            if(t.kind==Kind::Output||t.kind==Kind::Clock||(!view->level(ti,first,segment)&&first<last)){
                p.setPen(colors.color(QPalette::PlaceholderText));p.drawText(QRect(header+8,y+3,rect.width()-header-16,18),Qt::AlignLeft,
                    t.kind==Kind::Clock?"已管理采样边沿，不画物理电平":t.kind==Kind::Output?"未采集 · 不驱动":"当前符号区间无已知电平");
            }
            p.restore();
            p.setPen(colors.mid().color());p.drawLine(header,y,header,y+rowHeight);
        }
    }
    void mousePressEvent(QMouseEvent* e)override{
        if(e->button()!=Qt::LeftButton||!view)return;
        auto pos=e->position().toPoint();auto t=trackAt(pos.y());auto n=at(pos.x());
        if(t<0||!n)return;
        const auto& track=view->tracks[t];
        if(track.kind==Kind::Clock||track.kind==Kind::Output){notice("DUT 输出/时钟只读，未修改；输出波形须查看实际仿真证据。");return;}
        if(view->dynamic&&(!track.response_ready||segment>=view->segments.size()||!view->segments[segment].editable)){
            notice("只允许在已知 TB-owned ready 的确定性 delay 内绘制。握手等待/其他信号不赋予虚构时刻。");return;
        }
        dragging=Drag{unsigned(t),*n,*n,((pos.y()-top)%rowHeight)<rowHeight/2};
        viewport()->update();
    }
    void mouseMoveEvent(QMouseEvent* e)override{
        auto pos=e->position().toPoint();
        if(dragging){
            if(auto n=at(pos.x()))dragging->last=*n;
            viewport()->update();return;
        }
        auto t=trackAt(pos.y());auto n=at(pos.x());
        if(t<0||!n||!view)return;
        auto level=view->level(unsigned(t),*n,segment);
        QString text=q(view->tracks[t].name)+" · "+(view->dynamic?"局部采样 ":"向量槽 ")+QString::number(*n)+" · "+(level?q(*level):QString("未采集"));
        if(auto wait=view->wait(*n))text+=" · 握手最多等待 "+QString::number(wait)+" 拍，非真实时刻";
        QToolTip::showText(e->globalPosition().toPoint(),text,viewport());
    }
    void mouseReleaseEvent(QMouseEvent* e)override{
        if(e->button()!=Qt::LeftButton||!dragging)return;
        auto d=*dragging;dragging.reset();auto n=at(e->position().toPoint().x());
        if(!n){viewport()->update();return;}
        d.last=*n;viewport()->update();
        draw(d.track,std::min(d.first,d.last),std::max(d.first,d.last),d.high);
    }
public:
    Canvas(std::function<void(unsigned,unsigned,unsigned,bool)> action,std::function<void(const QString&)> message,QWidget* parent):
        QAbstractScrollArea(parent),draw(std::move(action)),notice(std::move(message)){
        setObjectName("scenarioWaveCanvas");viewport()->setObjectName("scenarioWaveViewport");
        setFocusPolicy(Qt::StrongFocus);viewport()->setMouseTracking(true);
        setMinimumHeight(160);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        horizontalScrollBar()->setSingleStep(1);verticalScrollBar()->setSingleStep(1);clearProperties();
    }
    void setView(const sw::View* v,unsigned track,unsigned part,bool keepScroll){
        dragging.reset();view=v;selected=track;segment=part;
        order.clear();if(v&&!v->tracks.empty()){if(track<v->tracks.size())order.push_back(track);for(unsigned i=0;i<v->tracks.size();++i)if(i!=track)order.push_back(i);}
        if(!keepScroll)horizontalScrollBar()->setValue(0);
        verticalScrollBar()->setValue(0);bars();
    }
    void setCell(int width){cell=width;bars();}
};
}
class ScenarioWavePanel::Impl {
public:
    ScenarioWavePanel* owner;
    std::filesystem::path root;
    Commit commit;Pending pending;Notice notice;
    Canvas* canvas;
    QComboBox* tracks=new QComboBox;QComboBox* segments=new QComboBox;
    QLineEdit* value=new QLineEdit; QLabel* hint=new QLabel;
    QWidget* review=new QWidget;
    QLabel* reviewText=new QLabel;
    QPushButton* approve=new QPushButton("确认展开并应用"),*cancel=new QPushButton("取消");
    std::optional<sw::View> view;
    std::optional<sw::Edit> draft;
    std::shared_ptr<const scenarios::Bundle> draftBase;
    std::string preferredTrack;
    int preferredSegment=0;
    bool populating=false;
    explicit Impl(ScenarioWavePanel* w,const std::filesystem::path& p,Commit c,Pending pend,Notice n):
      owner(w),root(p),commit(std::move(c)),pending(std::move(pend)),notice(std::move(n)){
        auto layout=new QVBoxLayout(w);layout->setContentsMargins(3,3,3,3);
        hint->setWordWrap(true);hint->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(hint);
        auto toolbar=new QHBoxLayout;
        tracks->setObjectName("scenarioWaveTrack");tracks->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);tracks->setMinimumContentsLength(11);
        segments->setObjectName("scenarioWaveSegment");segments->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);segments->setMinimumContentsLength(10);
        value->setObjectName("scenarioWaveValue");value->setPlaceholderText("总线值 0x…");value->setMaxLength(260);value->setMinimumWidth(70);
        value->setToolTip("总线输入精确字面值（支持有符号、0x/0b），先输入再拖选拍。标量使用上/下半格。");
        auto zoom=new QSpinBox;zoom->setObjectName("scenarioWaveZoom");zoom->setRange(12,100);zoom->setValue(18);zoom->setSuffix(" px");zoom->setToolTip("每个向量槽显示宽度");
        toolbar->addWidget(tracks,1);toolbar->addWidget(value,1);toolbar->addWidget(zoom);
        layout->addLayout(toolbar);layout->addWidget(segments);
        auto rv=new QVBoxLayout(review);rv->setContentsMargins(4,4,4,4);reviewText->setWordWrap(true);
        rv->addWidget(reviewText);auto buttons=new QHBoxLayout;buttons->addStretch();approve->setObjectName("scenarioWaveMaterialize");cancel->setObjectName("scenarioWaveCancel");
        approve->setAutoDefault(false);cancel->setAutoDefault(false);buttons->addWidget(cancel);buttons->addWidget(approve);rv->addLayout(buttons);
        layout->addWidget(review);review->hide();
        canvas=new Canvas([this](unsigned t,unsigned a,unsigned b,bool high){draw(t,a,b,high);},notice,w);layout->addWidget(canvas,1);
        QObject::connect(tracks,&QComboBox::currentIndexChanged,w,[this](int i){if(populating||!view||i<0)return;preferredTrack=view->tracks.at(i).id;refresh(false);});
        QObject::connect(segments,&QComboBox::currentIndexChanged,w,[this](int i){if(populating||!view||i<0)return;preferredSegment=i;refresh(false);});
        QObject::connect(zoom,&QSpinBox::valueChanged,w,[this](int i){canvas->setCell(i);});
        QObject::connect(cancel,&QPushButton::clicked,w,[this]{discard(true);});
        QObject::connect(approve,&QPushButton::clicked,w,[this]{
            if(!draft||!draftBase)return;
            auto candidate=std::move(*draft);auto base=std::move(draftBase);discard(false);
            if(!commit(base,candidate))pending(false);
        });
        reset();
    }
    void discard(bool report){
        if(!draft)return;
        draft.reset();draftBase.reset();review->hide();canvas->setEnabled(true);tracks->setEnabled(bool(view));segments->setEnabled(bool(view));value->setEnabled(bool(view));
        if(report){pending(false);notice("展开已取消；未修改场景。");}
    }
    void reset(){
        discard(false);canvas->setView(nullptr,0,0,false);view.reset();
        populating=true;tracks->clear();segments->clear();populating=false;
        tracks->setEnabled(false);segments->hide();value->setEnabled(false);hint->setText("等待当前场景编译；无有效波形。");
    }
    void refresh(bool keep){
        if(!view||tracks->currentIndex()<0)return;
        unsigned t=unsigned(tracks->currentIndex()),part=unsigned(qMax(0,segments->currentIndex()));
        const auto& track=view->tracks[t];
        value->setEnabled(!view->dynamic&&track.kind==Kind::Input&&track.width>1);
        canvas->setView(&*view,t,part,keep);
        if(view->dynamic){
            auto extent=view->extent(part);QString desc="动态操作 / 各 lane 独立。send/await 实际时刻未知；";
            if(extent&&view->segments[part].editable)desc+="当前 delay "+QString::number(extent)+" 个局部采样拍，仅可绘 TB ready。";
            else desc+="选择已知 TB-owned ready 的 delay 后绘制反压。";
            hint->setText(desc);
        }else hint->setText(QString("%1 向量槽 · 按格上/下半绘 1/0；总线先输值再拖。斜纹 = 有界握手等待，不代表实际周期。")
                              .arg(view->slot_count));
    }
    void bind(std::shared_ptr<const scenarios::Bundle> product){
        if(!product){reset();return;}
        discard(false);canvas->setView(nullptr,0,0,false);view=sw::project(std::move(product));
        populating=true;tracks->clear();segments->clear();int sel=0;
        for(unsigned i=0;i<view->tracks.size();++i){const auto& t=view->tracks[i];tracks->addItem(q(t.name));if(t.id==preferredTrack)sel=int(i);}
        tracks->setCurrentIndex(sel);tracks->setEnabled(true);
        if(view->dynamic){
            for(const auto& s:view->segments){const auto& op=s.instruction;const auto name=scenarios::event_plan::name(op.op);
                segments->addItem(QString("行 %1 · %2%3").arg(op.line).arg(QString::fromLatin1(name.data(),qsizetype(name.size()))).arg(op.bound?QString(" · %1").arg(op.bound):QString()));
            }
            segments->setCurrentIndex(qBound(0,preferredSegment,qMax(0,segments->count()-1)));segments->show();segments->setEnabled(true);
        }else segments->hide();
        populating=false;refresh(false);
    }
    void draw(unsigned t,unsigned first,unsigned last,bool high){
        if(!view||draft)return;
        const auto& track=view->tracks.at(t);QString text;
        if(track.width==1)text=high?"1":"0";
        else{
            if(int(t)!=tracks->currentIndex()||value->text().isEmpty()){notice("请先选择总线并输入精确字面值，再拖选向量槽。");return;}
            text=value->text();
        }
        try{
            auto base=view->product;
            auto candidate=sw::draw(root,*view,t,unsigned(qMax(0,segments->currentIndex())),first,last,text.toUtf8().toStdString());
            if(candidate.source==base->source)return;
            if(!candidate.confirmation.empty()){
                reviewText->setText(q(candidate.confirmation));draft=std::move(candidate);draftBase=std::move(base);
                review->show();canvas->setEnabled(false);tracks->setEnabled(false);segments->setEnabled(false);value->setEnabled(false);
                pending(true);return;
            }
            commit(base,candidate);
        }catch(const std::exception& e){notice("波形未修改 · "+QString::fromUtf8(e.what()));}
    }
};
ScenarioWavePanel::ScenarioWavePanel(const std::filesystem::path& p,Commit c,Pending pending,Notice n,QWidget* parent):
    QWidget(parent),d(new Impl(this,p,std::move(c),std::move(pending),std::move(n))){}
ScenarioWavePanel::~ScenarioWavePanel(){delete d;}
void ScenarioWavePanel::setProduct(std::shared_ptr<const scenarios::Bundle> product){
    try{d->bind(std::move(product));}catch(const std::exception& e){d->reset();d->notice("波形不可用 · "+QString::fromUtf8(e.what()));}
}
void ScenarioWavePanel::clear(){d->reset();}
}
