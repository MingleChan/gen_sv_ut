#include "gui/mini_wave.hpp"
#include <QButtonGroup>
#include <QComboBox>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QSizePolicy>
#include <QToolTip>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <limits>

namespace svut::desktop {
namespace {
QString qtext(std::string_view s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
QString n(std::uint64_t v){return QString::number(qulonglong(v));}
QString known(const std::optional<std::uint64_t>& v){return v?n(*v):QString("未采集");}
struct Loaded{std::shared_ptr<const mini_wave::Model> model;QString error;};
constexpr int left=180,header=34,rowHeight=30;
QString levelKey(mini_wave::Level level){
    switch(level){case mini_wave::Level::waveform:return "waveform";case mini_wave::Level::samples:return "samples";
        case mini_wave::Level::transactions:return "transactions";default:return "none";}
}
QString levelText(mini_wave::Level level){
    switch(level){case mini_wave::Level::waveform:return "真实 VCD 波形切片";case mini_wave::Level::samples:return "真实连续采样片段（非连续电平）";
        case mini_wave::Level::transactions:return "事务轨迹（无连续电平）";default:return "未采集";}
}
}
class MiniWaveCanvas final:public QWidget{
    struct HitChoice{const events::Event* event=nullptr;bool ambiguous=false;};
    std::shared_ptr<const mini_wave::Model> model;
    mini_wave::HotSlice slice;
    int contentHeight=90;
    std::optional<std::uint64_t> a,b;
    bool physical()const{return model&&model->level==mini_wave::Level::waveform&&slice.from_fs&&slice.to_fs&&*slice.from_fs<=*slice.to_fs;}
    int plotWidth()const{return std::max(20,width()-left-12);}
    qreal timeX(std::uint64_t fs)const{
        if(!slice.from_fs||!slice.to_fs||*slice.from_fs==*slice.to_fs)return left+plotWidth()/2.;
        const auto from=*slice.from_fs,to=*slice.to_fs;fs=std::clamp(fs,from,to);
        return left+plotWidth()*static_cast<long double>(fs-from)/static_cast<long double>(to-from);
    }
    qreal tickX(std::uint64_t tick)const{
        if(slice.first_tick==slice.last_tick)return left+plotWidth()/2.;
        return left+plotWidth()*static_cast<long double>(tick-slice.first_tick)/static_cast<long double>(slice.last_tick-slice.first_tick);
    }
    std::optional<qreal> position(std::uint64_t tick)const{
        if(!model||tick<slice.first_tick||tick>slice.last_tick)return {};
        if(!physical())return tickX(tick);
        auto s=model->at(tick);if(!s||!s->time_fs)return {};return timeX(*s->time_fs);
    }
    std::optional<qreal> eventX(const events::Event& e)const{
        if(!e.tick)return {};
        if(!physical())return position(*e.tick);
        auto slot=model->at(*e.tick);
        if(!slot||!slot->time_fs||slot->time_fs!=e.time_fs)return {};
        return position(*e.tick);
    }
    // Draw and hit-test the same point geometry. A local repaint may omit
    // other still-visible rows; never keep a stale/missing hit cache from it.
    const std::optional<std::string>* pointValue(const mini_wave::Track& t,const events::Event& e)const{
        using K=mini_wave::TrackKind;
        if(t.kind==K::expected)return &e.expected;
        if(t.kind==K::actual||t.kind==K::sample)return &e.actual;
        return nullptr;
    }
    std::optional<QRectF> pointRect(const mini_wave::Track& t,const events::Event& e,int row)const{
        const auto x=eventX(e);const auto val=pointValue(t,e);
        if(!x||(val&&!*val))return {};
        const auto w=val?20.:32.;
        return QRectF(*x-w/2.,header+row*rowHeight+5,w,rowHeight-10);
    }
    HitChoice hitAt(const QPointF& pos)const{
        if(!model||pos.y()<header)return {};
        const auto row=(int(pos.y())-header)/rowHeight;
        if(row<0||row>=static_cast<int>(slice.visible.size()))return {};
        const auto& clip=slice.visible[row];
        HitChoice result;auto distance=std::numeric_limits<qreal>::max();
        for(auto e:clip.points){
            const auto r=pointRect(*clip.track,*e,row);
            if(!r||!r->contains(pos))continue;
            const auto d=std::abs(r->center().x()-pos.x());
            if(d<distance-0.001){result={e,false};distance=d;}
            else if(std::abs(d-distance)<0.001&&result.event&&result.event->seq!=e->seq)
                result.ambiguous=true; // Coincident/equidistant records require exact timeline selection.
        }
        return result;
    }
    QString pointTooltip(const mini_wave::Track& t,const events::Event& e)const{
        QString tooltip="事件 #"+n(e.seq)+" · "+qtext(e.kind)+" / "+qtext(e.result)+
            " · ch "+qtext(e.channel)+" · input "+known(e.input_seq)+" · beat "+known(e.beat)+" · fs "+known(e.time_fs);
        if(auto val=pointValue(t,e);val&&*val)tooltip+="\n原始位串 "+qtext(**val);
        if(e.mask)tooltip+="\n掩码 "+qtext(*e.mask)+"（0 未参与比较）";
        return tooltip;
    }
    static QString kindKey(mini_wave::TrackKind kind){
        using K=mini_wave::TrackKind;
        switch(kind){
            case K::wave:return "wave";case K::sample:return "sample";
            case K::expected:return "expected";case K::actual:return "actual";
            case K::lifecycle:return "lifecycle";default:return "unavailable";
        }
    }
    QString label(const mini_wave::Track& t)const{
        QString prefix;
        using K=mini_wave::TrackKind;
        switch(t.kind){
            case K::expected:prefix="期望：";break;case K::actual:prefix="实测：";break;
            case K::sample:prefix=t.continuous?"采样片段：":"采样点：";break;
            case K::lifecycle:prefix="事务：";break;case K::wave:prefix="VCD：";break;
            case K::unavailable:prefix="未采集：";break;
        }
        return prefix+qtext(t.role.empty()?(t.path.empty()?t.name:t.path):t.role+" · "+t.name);
    }
    void hatch(QPainter& p,const QRectF& rect,std::string_view value,const QColor& color){
        const bool x=value.find('x')!=value.npos,z=value.find('z')!=value.npos;
        if(!x&&!z)return;
        QBrush brush(color,x&&z?Qt::DiagCrossPattern:x?Qt::BDiagPattern:Qt::FDiagPattern);
        p.fillRect(rect,brush);
    }
    QString valueText(std::string_view raw)const{
        return raw.size()<=18?qtext(raw):qtext(raw.substr(0,14))+"…";
    }
public:
    std::function<void(std::uint64_t)> onCursor,onEvent;
    explicit MiniWaveCanvas(QWidget* parent=nullptr):QWidget(parent){
        setObjectName("miniWaveCanvas");setAccessibleName("微波形，真实信号变化和离散采样/事务点，双游标");
        // QScrollArea's resizable widget uses size hints and size policy.
        // The canvas has no child layout to derive a height from: explicitly
        // constrain its full row content, never allow the viewport height to
        // replace that height (which clips bottom tracks and hides the bar).
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        setMinimumWidth(680);setFixedHeight(contentHeight);setMouseTracking(true);
    }
    QSize sizeHint()const override{return {680,contentHeight};}
    QSize minimumSizeHint()const override{return {680,contentHeight};}
    void assign(std::shared_ptr<const mini_wave::Model> next,std::uint64_t lo,std::uint64_t hi,unsigned count){
        model=std::move(next);slice={};setProperty("miniWaveEventHits",QVariantList{});
        if(model)slice=model->hot(lo,hi,count);
        QVariantList rows;
        for(int i=0;i<static_cast<int>(slice.visible.size());++i){
            const auto& t=*slice.visible[i].track;
            rows.push_back(QVariantMap{{"kind",kindKey(t.kind)},{"name",qtext(t.name)},{"y",header+i*rowHeight+rowHeight/2}});
        }
        setProperty("miniWaveTrackRows",rows);
        contentHeight=std::max(90,header+rowHeight*static_cast<int>(slice.visible.size())+8);
        setFixedHeight(contentHeight);
        // Publish the new size hint/range on 16/64/128 and asynchronous
        // waveform fallback, including when the new content is shorter.
        updateGeometry();update();
    }
    void cursors(std::optional<std::uint64_t> first,std::optional<std::uint64_t> second){a=first;b=second;update();}
protected:
    void paintEvent(QPaintEvent* event)override{
        QPainter p(this);const auto pal=palette();const auto fg=pal.color(QPalette::Text);
        const auto blue=pal.color(QPalette::Link),green=QColor("#26826e"),muted=pal.color(QPalette::PlaceholderText);
        p.fillRect(event->rect(),pal.color(QPalette::Base));QVariantList hitMetadata;
        if(!model){p.setPen(muted);p.drawText(rect(),Qt::AlignCenter,"未选择可用事件");setProperty("miniWaveEventHits",hitMetadata);return;}
        const auto bottom=header+rowHeight*static_cast<int>(slice.visible.size());
        p.setFont(font());p.setPen(fg);
        p.drawText(QRect(6,0,left-8,header),Qt::AlignVCenter,physical()?"真实时间 fs / tick":"独立域采样拍");
        p.setPen(QPen(muted,1,Qt::DotLine));
        int previousLabel=-100;std::vector<qreal> grid;
        for(const auto& slot:model->sampleSlots){
            if(slot.tick<slice.first_tick||slot.tick>slice.last_tick)continue;
            auto x=position(slot.tick);if(!x)continue;
            if(*x-previousLabel<35&&slot.tick!=model->center->tick.value_or(0))continue;
            grid.push_back(*x);previousLabel=static_cast<int>(*x);
            p.setPen(fg);p.drawText(QRectF(*x-32,0,64,header),Qt::AlignHCenter|Qt::AlignVCenter,n(slot.tick));
            p.setPen(QPen(muted,1,Qt::DotLine));
        }
        const auto firstRow=std::max(0,(event->rect().top()-header)/rowHeight);
        const auto lastRow=std::min(static_cast<int>(slice.visible.size()),(event->rect().bottom()-header)/rowHeight+1);
        for(int i=firstRow;i<lastRow;++i){
            const auto& clip=slice.visible[i];const auto& t=*clip.track;
            const int y=header+i*rowHeight;
            if(i%2)p.fillRect(QRect(0,y,width(),rowHeight),pal.color(QPalette::AlternateBase));
            p.setPen(QPen(muted,1,Qt::DotLine));for(auto x:grid)p.drawLine(QPointF(x,y),QPointF(x,y+rowHeight));
            p.setPen(QPen(muted,1));p.drawLine(0,y+rowHeight-1,width(),y+rowHeight-1);
            p.setPen(fg);p.drawText(QRect(6,y,left-12,rowHeight),Qt::AlignVCenter,
                fontMetrics().elidedText(label(t),Qt::ElideRight,left-16));
            bool rendered=false;
            if(physical()&&t.kind==mini_wave::TrackKind::wave){
                const mini_wave::Span* prev=nullptr;
                for(const auto& s:clip.spans){
                    const auto from=std::max(*slice.from_fs,s.from_fs),to=std::min(*slice.to_fs,s.to_fs);
                    if(from>to)continue;
                    auto x1=timeX(from),x2=timeX(to);rendered=true;
                    p.setPen(QPen(green,1.8));
                    const bool scalar=s.value.size()==1&&(s.value=="0"||s.value=="1");
                    if(scalar){
                        const qreal yy=y+(s.value=="1"?7:rowHeight-7);
                        p.drawLine(QPointF(x1,yy),QPointF(std::max(x1+1.,x2),yy));
                        if(prev&&prev->to_fs==s.from_fs&&prev->value!=s.value&&
                            (prev->value=="0"||prev->value=="1")&&s.from_fs>=*slice.from_fs){
                            auto oldY=y+(prev->value=="1"?7:rowHeight-7);
                            p.drawLine(QPointF(x1,oldY),QPointF(x1,yy));
                        }
                    }else{
                        QRectF r(x1,y+5,std::max(2.,x2-x1),rowHeight-10);
                        p.drawRect(r);hatch(p,r,s.value,muted);
                        if(r.width()>14)p.drawText(r,Qt::AlignCenter,fontMetrics().elidedText(valueText(s.value),Qt::ElideRight,int(r.width())));
                    }
                    prev=&s;
                }
            }
            int unplaced=static_cast<int>(clip.untimed.size());
            for(auto e:clip.points){
                const auto geometry=pointRect(t,*e,i);if(!geometry){++unplaced;continue;}
                using K=mini_wave::TrackKind;
                const auto val=pointValue(t,*e);
                QString content=val?valueText(**val):qtext(e->kind);
                const auto& r=*geometry;
                // Mask-out styling is independent of X/Z. Keep raw value
                // available via the actual selected Event and tooltip.
                auto color=t.kind==K::expected?blue:fg;
                const bool masked=e->mask&&e->mask->find('0')!=std::string::npos;
                if(e->mask&&e->mask->find('1')==std::string::npos)color.setAlpha(105);
                p.setPen(QPen(color,1.4));p.setBrush(Qt::NoBrush);p.drawRect(r);
                if(val)hatch(p,r,**val,muted);
                p.drawText(r,Qt::AlignCenter,fontMetrics().elidedText(content,Qt::ElideRight,int(r.width())));
                if(masked){
                    auto zeros=std::count(e->mask->begin(),e->mask->end(),'0');
                    auto w=r.width()*static_cast<qreal>(zeros)/e->mask->size();
                    QColor pale=muted;pale.setAlpha(105);p.fillRect(QRectF(r.x(),r.bottom()-3,w,3),pale);
                }
                rendered=true;
                hitMetadata.push_back(QVariantMap{{"seq",QVariant::fromValue(qulonglong(e->seq))},
                    {"kind",kindKey(t.kind)},{"x",qRound(r.center().x())},{"y",qRound(r.center().y())},
                    {"rect",r.toAlignedRect()}});
            }
            if(!rendered){
                p.setPen(muted);p.drawText(QRect(left+4,y,plotWidth()-8,rowHeight),Qt::AlignVCenter,
                    unplaced?QString("未采集时刻/值 · %1 条原始记录").arg(unplaced):"未采集");
            }else if(unplaced||t.truncated){
                p.setPen(muted);p.drawText(QRect(width()-96,y,90,rowHeight),Qt::AlignRight|Qt::AlignVCenter,
                    t.truncated?"明细有界":QString("%1 未定位").arg(unplaced));
            }
        }
        auto drawCursor=[&](const std::optional<std::uint64_t>& t,const QColor& color,const char* tag){
            if(!t)return;auto x=position(*t);if(!x)return;
            p.setPen(QPen(color,2));p.drawLine(QPointF(*x,header-7),QPointF(*x,bottom));
            p.drawText(QPointF(*x+3,header-3),QString::fromLatin1(tag));
        };
        drawCursor(a,QColor("#d68331"),"A");drawCursor(b,blue,"B");
        setProperty("miniWaveEventHits",hitMetadata);
    }
    void mouseMoveEvent(QMouseEvent* event)override{
        const auto pos=event->position();QString tip;
        const auto hit=hitAt(pos);
        if(hit.ambiguous)tip="同位置有多条真实事件，请在时间轴选择精确记录";
        else if(hit.event){const auto row=(int(pos.y())-header)/rowHeight;
            tip=pointTooltip(*slice.visible[row].track,*hit.event);}
        if(tip.isEmpty()&&event->position().y()>=header){
            const auto row=(int(event->position().y())-header)/rowHeight;
            if(row>=0&&row<static_cast<int>(slice.visible.size())){
                const auto& t=*slice.visible[row].track;tip=label(t)+"\n"+qtext(t.identity);
            }
        }
        setToolTip(tip);QWidget::mouseMoveEvent(event);
    }
    void mousePressEvent(QMouseEvent* event)override{
        if(!model||event->button()!=Qt::LeftButton)return;
        auto pos=event->position().toPoint();const auto hit=hitAt(event->position());
        if(!hit.ambiguous&&hit.event&&onEvent){onEvent(hit.event->seq);return;}
        if(hit.ambiguous){QToolTip::showText(event->globalPosition().toPoint(),"同位置多条事件，请在事务时间轴选择",this);return;}
        if(pos.x()<left||model->sampleSlots.empty())return;
        std::optional<std::uint64_t> best;auto distance=std::numeric_limits<qreal>::max();
        for(const auto& slot:model->sampleSlots)if(auto x=position(slot.tick)){
            auto d=std::abs(*x-pos.x());if(d<distance){best=slot.tick;distance=d;}
        }
        if(best&&onCursor)onCursor(*best);
    }
};

MiniWavePanel::MiniWavePanel(QWidget* parent):QWidget(parent){
    setObjectName("miniWavePanel");
    auto layout=new QVBoxLayout(this);layout->setContentsMargins(0,2,0,2);layout->setSpacing(4);
    status=new QLabel;status->setObjectName("miniWaveStatus");status->setWordWrap(true);status->setTextFormat(Qt::PlainText);layout->addWidget(status);
    sourceLabel=new QLabel;sourceLabel->setObjectName("miniWaveSource");sourceLabel->setWordWrap(true);sourceLabel->setTextFormat(Qt::PlainText);layout->addWidget(sourceLabel);
    auto toolbar=new QHBoxLayout;toolbar->setSpacing(4);
    auto button=[&](const char* id,const QString& text){auto b=new QPushButton(text);b->setObjectName(id);b->setAutoDefault(false);toolbar->addWidget(b);return b;};
    signalPicker=new QComboBox;signalPicker->setObjectName("miniWaveSignalLimit");for(int n:{16,64,128})signalPicker->addItem(QString("%1 信号").arg(n),n);toolbar->addWidget(signalPicker);
    zoomIn=button("miniWaveZoomIn","放大");zoomOut=button("miniWaveZoomOut","缩小");
    panLeft=button("miniWavePanLeft","向左");panRight=button("miniWavePanRight","向右");
    cursorAButton=button("miniWaveCursorA","游标 A");cursorBButton=button("miniWaveCursorB","游标 B");
    auto cursors=new QButtonGroup(this);cursors->setExclusive(true);for(auto b:{cursorAButton,cursorBButton}){b->setCheckable(true);cursors->addButton(b);}cursorAButton->setChecked(true);
    cancel=button("miniWaveCancel","取消加载");
    auto cursorBar=new QHBoxLayout;
    for(auto b:{cursorAButton,cursorBButton,cancel}){toolbar->removeWidget(b);cursorBar->addWidget(b);}
    toolbar->addStretch();cursorBar->addStretch();layout->addLayout(toolbar);layout->addLayout(cursorBar);
    deltaLabel=new QLabel;deltaLabel->setObjectName("miniWaveDelta");deltaLabel->setWordWrap(true);layout->addWidget(deltaLabel);
    auto legend=new QLabel("实线：原 VCD 电平　点：真实样本/事件　X/Z：纹样　掩码外：淡化/底纹　空白：未采集");
    legend->setObjectName("miniWaveLegend");legend->setWordWrap(true);layout->addWidget(legend);
    scroll=new QScrollArea;scroll->setObjectName("miniWaveScroll");scroll->setWidgetResizable(true);scroll->setAlignment(Qt::AlignLeft|Qt::AlignTop);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);scroll->setMinimumHeight(170);scroll->setMaximumHeight(300);
    canvas=new MiniWaveCanvas;scroll->setWidget(canvas);layout->addWidget(scroll);
    canvas->onCursor=[this](std::uint64_t t){cursor(t);};
    canvas->onEvent=[this](std::uint64_t seq){if(verifyHot()&&selector)selector(seq);};
    connect(signalPicker,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int){if(verifyHot())refresh();});
    connect(zoomIn,&QPushButton::clicked,this,[this]{range(0);});
    connect(zoomOut,&QPushButton::clicked,this,[this]{range(1);});
    connect(panLeft,&QPushButton::clicked,this,[this]{range(2);});
    connect(panRight,&QPushButton::clicked,this,[this]{range(3);});
    connect(cancel,&QPushButton::clicked,this,[this]{stop();clearView();state("cancelled","微波形加载已取消");});
    reset();
}
MiniWavePanel::~MiniWavePanel(){stop();}
void MiniWavePanel::setEventSelector(std::function<void(std::uint64_t)> handler){selector=std::move(handler);}
void MiniWavePanel::setWindowHandler(std::function<void(std::optional<std::uint64_t>,std::optional<std::uint64_t>)> handler){windowHandler=std::move(handler);}
std::optional<std::uint64_t> MiniWavePanel::windowFromFs() const {return curFromFs;}
std::optional<std::uint64_t> MiniWavePanel::windowToFs() const {return curToFs;}
void MiniWavePanel::stop(){++generation;if(token)token->store(true,std::memory_order_relaxed);token.reset();}
void MiniWavePanel::state(const QString& value,const QString& message){
    setProperty("miniWaveState",value);status->setText(message);cancel->setVisible(value=="loading");
    const bool good=value=="ready"&&bool(view);
    for(auto b:{zoomIn,zoomOut,panLeft,panRight,cursorAButton,cursorBButton})b->setEnabled(good&&!view->sampleSlots.empty());
    signalPicker->setEnabled(good);
}
void MiniWavePanel::clearView(){
    view.reset();a.reset();b.reset();curFromFs.reset();curToFs.reset();canvas->assign({},0,0,0);canvas->cursors({},{});sourceLabel->clear();deltaLabel->clear();
    setProperty("miniWaveLevel",QString());setProperty("miniWaveFirstTick",QVariant());setProperty("miniWaveLastTick",QVariant());setProperty("miniWaveFromFs",QVariant());setProperty("miniWaveToFs",QVariant());setProperty("miniWaveExtraTracks",0);
}
void MiniWavePanel::reset(){
    stop();clearView();index.reset();centerSeq=0;context={};logPath.clear();active=false;state("idle",{});
}
void MiniWavePanel::bind(std::shared_ptr<const events::Index> source,std::uint64_t seq,
                          mini_wave::Context next,const QString& originalLog){
    stop();clearView();index=std::move(source);centerSeq=seq;context=std::move(next);logPath=originalLog;
    if(active&&index&&seq)start();else state("idle","选择微波形以加载真实证据");
}
void MiniWavePanel::setActive(bool enabled){
    if(active==enabled)return;active=enabled;
    if(!active){stop();return;}
    if(index&&centerSeq&&!view)start();
}
void MiniWavePanel::start(){
    stop();clearView();
    if(!index||!centerSeq||logPath.isEmpty()){state("error","没有可绑定的原始 V2 事件");return;}
    state("loading","正在后台索引所选事件的微波形…");
    auto flag=std::make_shared<std::atomic_bool>(false);token=flag;const auto request=generation;
    auto* watcher=new QFutureWatcher<std::shared_ptr<Loaded>>(this);
    auto source=index;auto ref=context;auto path=logPath;auto seq=centerSeq;
    connect(watcher,&QFutureWatcher<std::shared_ptr<Loaded>>::finished,this,[this,watcher,flag,request,path,source]{
        auto result=watcher->result();watcher->deleteLater();
        if(request!=generation||flag->load(std::memory_order_relaxed))return;token.reset();
        if(!result->model){state("error","微波形不可用："+result->error);return;}
        try{
            if(events::file_identity(path.toStdString())!=source->source.identity||
                (!result->model->wave_path.empty()&&events::file_identity(result->model->wave_path)!=result->model->wave_identity))
                throw std::runtime_error("原始证据在索引后变化");
        }catch(const std::exception& e){clearView();state("error",QString::fromUtf8(e.what()));return;}
        view=std::move(result->model);lo=view->first_tick;hi=view->last_tick;
        if(!view->sampleSlots.empty()){a=view->center->tick;b=view->center->tick;}
        setProperty("miniWaveLevel",levelKey(view->level));
        sourceLabel->setText(levelText(view->level)+" · "+qtext(view->reason)+
            (view->limited?" · 有界/部分未采集":"")+
            " · "+qtext(view->center->run)+" / "+qtext(view->center->task)+" / "+
            qtext(view->center->domain)+" epoch "+known(view->center->epoch));
        state("ready","首错 / 所选真实事件 #"+n(view->center->seq)+" · ±32 拍，最多 65 拍");refresh();
    });
    watcher->setFuture(QtConcurrent::run([source,seq,ref,path,flag]{
        auto result=std::make_shared<Loaded>();
        try{
            if(QFileInfo(path).canonicalFilePath()!=path||events::file_identity(path.toStdString())!=source->source.identity)
                throw std::runtime_error("原事件日志已变化");
            result->model=mini_wave::build(source,seq,ref,[flag]{return flag->load(std::memory_order_relaxed);});
            if(events::file_identity(path.toStdString())!=source->source.identity)throw std::runtime_error("原事件日志在索引期间变化");
        }catch(const std::exception& e){result->model.reset();result->error=QString::fromUtf8(e.what());}
        return result;
    }));
}
bool MiniWavePanel::verifyHot(){
    if(!view)return false;
    try {
        if(!index||QFileInfo(logPath).canonicalFilePath()!=logPath||events::file_identity(logPath.toStdString())!=index->source.identity)
            throw std::runtime_error("原始事件日志已替换");
        if(!view->wave_path.empty()&&events::file_identity(view->wave_path)!=view->wave_identity){start();return false;}
    }catch(const std::exception& e){
        // A missing replaced VCD can downgrade using the same original log;
        // an invalid original log cannot produce any retained display.
        try{if(index&&events::file_identity(logPath.toStdString())==index->source.identity&&!view->wave_path.empty()){start();return false;}}
        catch(const std::exception&){}
        stop();clearView();state("error",QString::fromUtf8(e.what()));return false;
    }
    return true;
}
void MiniWavePanel::refresh(){
    if(!view)return;
    const auto count=signalPicker->currentData().toUInt();canvas->assign(view,lo,hi,count);canvas->cursors(a,b);
    const auto clipped=view->hot(lo,hi,count);int extra=0;for(auto t:clipped.tracks)if(!t->fixed)++extra;
    curFromFs=clipped.from_fs;curToFs=clipped.to_fs;
    setProperty("miniWaveFirstTick",QVariant::fromValue(qulonglong(lo)));setProperty("miniWaveLastTick",QVariant::fromValue(qulonglong(hi)));
    setProperty("miniWaveFromFs",curFromFs?QVariant::fromValue(qulonglong(*curFromFs)):QVariant());
    setProperty("miniWaveToFs",curToFs?QVariant::fromValue(qulonglong(*curToFs)):QVariant());
    setProperty("miniWaveExtraTracks",extra);
    if(windowHandler)windowHandler(curFromFs,curToFs);
    const auto full=view->last_tick-view->first_tick,span=hi-lo;
    zoomIn->setEnabled(!view->sampleSlots.empty()&&span>1);zoomOut->setEnabled(span<full);
    panLeft->setEnabled(lo>view->first_tick);panRight->setEnabled(hi<view->last_tick);
    auto fs=[&](const std::optional<std::uint64_t>& t){auto slot=t?view->at(*t):nullptr;return slot?known(slot->time_fs):QString("未采集");};
    QString difference="拍差 未采集 · 时间差 未采集";
    if(a&&b){auto d=view->delta(*a,*b);difference="拍差 "+n(d.ticks)+" · 时间差 "+known(d.time_fs)+(d.time_fs?" fs":"");}
    deltaLabel->setText("游标 A "+known(a)+" / "+fs(a)+" fs · B "+known(b)+" / "+fs(b)+" fs · "+difference);
}
void MiniWavePanel::range(int action){
    if(!verifyHot()||view->sampleSlots.empty())return;auto len=hi-lo;
    if(action==0&&len>1){auto n=std::max<std::uint64_t>(1,len/2);auto mid=lo+len/2;lo=std::max(view->first_tick,mid-n/2);hi=std::min(view->last_tick,lo+n);}
    else if(action==1&&len<view->last_tick-view->first_tick){auto n=std::min<std::uint64_t>(view->last_tick-view->first_tick,std::max<std::uint64_t>(1,len*2+1));auto mid=lo+len/2;lo=mid-view->first_tick<n/2?view->first_tick:mid-n/2;hi=lo+std::min(n,view->last_tick-lo);}
    else if(action==2){auto step=std::max<std::uint64_t>(1,len/3);auto amount=std::min(step,lo-view->first_tick);lo-=amount;hi-=amount;}
    else if(action==3){auto step=std::max<std::uint64_t>(1,len/3);auto amount=std::min(step,view->last_tick-hi);lo+=amount;hi+=amount;}
    refresh();
}
void MiniWavePanel::cursor(std::uint64_t tick){
    if(!verifyHot())return;
    if(cursorAButton->isChecked())a=tick;else b=tick;refresh();
}
}
