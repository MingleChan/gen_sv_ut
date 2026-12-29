#include "gui/event_evidence.hpp"
#include "gui/event_values.hpp"
#include "mini_wave_fixture.hpp"
#include "sim/mini_wave.hpp"
#include <QApplication>
#include <QComboBox>
#include <QFileInfo>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTest>
#include <QDebug>
#include <QElapsedTimer>
#include <QPaintEvent>
#include <QRegion>
#include <algorithm>
#include <cmath>
#include <functional>
#include <tuple>
#define CHECK(x) do{if(!(x))qFatal("D10 UI line %d: %s",__LINE__,#x);}while(false)
// Paint receipt measures actual completed Qt canvas paints, not the range
// property's synchronous update or a fixed waiting interval. The callback
// executes on the GUI event loop after paintEvent returns and only accepts
// a region containing the real marker freshly drawn for the requested view.
class PaintReceipt final:public QObject{
    QWidget* watched;
    QElapsedTimer timer;
    std::uint64_t generation=0;
    std::function<bool(const QRegion&)> match;
    std::optional<qint64> elapsed;
public:
    explicit PaintReceipt(QWidget* widget):watched(widget){watched->installEventFilter(this);}
    ~PaintReceipt()override{watched->removeEventFilter(this);}
    void arm(std::function<bool(const QRegion&)> predicate){
        ++generation;elapsed.reset();match=std::move(predicate);timer.start();
    }
    bool done()const{return elapsed.has_value();}
    double takeMs(){
        CHECK(elapsed);const auto result=*elapsed;match={};++generation;elapsed.reset();
        return result/1000000.;
    }
protected:
    bool eventFilter(QObject* object,QEvent* event)override{
        if(object==watched&&event->type()==QEvent::Paint&&match&&!elapsed){
            const auto serial=generation;const auto region=static_cast<QPaintEvent*>(event)->region();
            QMetaObject::invokeMethod(this,[this,serial,region]{
                if(generation==serial&&match&&!elapsed&&match(region))elapsed=timer.nsecsElapsed();
            },Qt::QueuedConnection);
        }
        return QObject::eventFilter(object,event);
    }
};
int main(int argc,char** argv){
    QApplication app(argc,argv);QTemporaryDir tmp;CHECK(tmp.isValid());
    auto root=svut::sv::path_from_utf8(tmp.path().toStdString()),log=root/svut::sv::path_from_utf8("中文 events.log"),wave=root/"actual.vcd";
    auto [text,seq]=mini_wave_fixture::events();mini_wave_fixture::put(log,text);mini_wave_fixture::put(wave,mini_wave_fixture::vcd());
    svut::mini_wave::Context ctx;ctx.wave=svut::mini_wave::WaveSource{svut::sv::utf8(wave),svut::sha256_file(wave),svut::sha256(text),"run-a","case_00042"};
    ctx.hints={{"clk","top.clk","时钟",true},{"rst_n","top.rst_n","复位",true},{"req_valid","top.req_valid","握手 valid",true},{"req_ready","top.req_ready","握手 ready",true},{"bus","top.bus","选中字段",false}};
    std::optional<svut::events::Event> selected;
    svut::desktop::EventEvidencePanel panel;panel.resize(1240,840);panel.show();
    panel.setSelectionHandler([&](const svut::events::Event* e){if(e)selected=*e;else selected.reset();});
    panel.load(QString::fromStdString(svut::sv::utf8(log)),"run-a","case_00042",QByteArray::fromHex(QByteArray::fromStdString(svut::sha256(text))));
    panel.setWaveSource(ctx);
    CHECK(QTest::qWaitFor([&]{return panel.property("eventState").toString()=="ready";},5000));
    auto button=[&](const char* id){auto p=panel.findChild<QPushButton*>(id);CHECK(p);return p;};
    auto click=[&](const char* id){auto b=button(id);CHECK(b->isVisible()&&b->isEnabled());QTest::mouseClick(b,Qt::LeftButton);};
    click("eventTimelineFirst");CHECK(selected&&selected->seq==seq);
    auto* wavePanel=panel.findChild<QWidget*>("miniWavePanel");CHECK(wavePanel);
    auto ready=[&](const char* level){return wavePanel->property("miniWaveState").toString()=="ready"&&wavePanel->property("miniWaveLevel").toString()==QString::fromLatin1(level);};
    auto canvas=panel.findChild<QWidget*>("miniWaveCanvas");auto limit=panel.findChild<QComboBox*>("miniWaveSignalLimit");
    auto delta=panel.findChild<QLabel*>("miniWaveDelta");auto source=panel.findChild<QLabel*>("miniWaveSource");
    auto scroll=panel.findChild<QScrollArea*>("miniWaveScroll");CHECK(canvas&&limit&&delta&&source&&scroll);
    auto originalMarker=[&](const QRegion& painted)->std::optional<QPoint>{
        // The original compare's ACTUAL marker must be inside both the
        // actual paint region and viewport, not a cached/free-floating hit.
        for(const auto& entry:canvas->property("miniWaveEventHits").toList()){
            const auto row=entry.toMap();
            if(row.value("seq").toULongLong()!=seq||row.value("kind").toString()!="actual")continue;
            const QPoint center(row.value("x").toInt(),row.value("y").toInt());
            if(painted.contains(center)&&scroll->viewport()->rect().contains(canvas->mapTo(scroll->viewport(),center)))
                return center;
        }
        return {};
    };
    auto exactCompare=[&]{
        return selected&&selected->seq==seq&&selected->kind=="COMPARE"&&selected->field=="bus"&&
            selected->expected=="x101"&&selected->actual=="z100"&&selected->run=="run-a"&&
            selected->task=="case_00042"&&selected->domain=="clk"&&selected->epoch==1&&selected->tick==40;
    };
    PaintReceipt paint(canvas);
    paint.arm([&](const QRegion& region){return ready("waveform")&&exactCompare()&&originalMarker(region).has_value();});
    click("eventMiniWaveToggle");
    CHECK(QTest::qWaitFor([&]{return ready("waveform");},5000));
    CHECK(QTest::qWaitFor([&]{return paint.done();},5000));
    qInfo()<<"D10 GUI COLD toggle-to-first-verified-marker-paint ms"<<paint.takeMs()<<"event seq"<<seq;
    CHECK(canvas->isVisible()&&source->text().contains("VCD"));
    CHECK(wavePanel->property("miniWaveFirstTick").toULongLong()==8&&wavePanel->property("miniWaveLastTick").toULongLong()==72);
    click("miniWaveCursorA");QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,QPoint(canvas->width()/2,10));
    click("miniWaveCursorB");QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,QPoint(3*canvas->width()/4,10));
    CHECK(delta->text().contains("拍差")&&delta->text().contains("fs")&&!delta->text().contains("未采集"));
    auto prior=wavePanel->property("miniWaveLastTick").toULongLong()-wavePanel->property("miniWaveFirstTick").toULongLong();
    click("miniWaveZoomIn");
    CHECK(wavePanel->property("miniWaveLastTick").toULongLong()-wavePanel->property("miniWaveFirstTick").toULongLong()<prior);
    click("miniWavePanRight");click("miniWavePanLeft");click("miniWaveZoomOut");
    auto bar=scroll->verticalScrollBar();CHECK(bar);
    auto scrollInfo=[&](const char* stage){
        qInfo()<<stage<<"canvas size/min/max"<<canvas->size()<<canvas->minimumSize()<<canvas->maximumSize()
               <<"viewport"<<scroll->viewport()->size()<<"scroll range/value"<<bar->minimum()<<bar->maximum()<<bar->value();
    };
    // Qt can post a second viewport resize after scrollbars become visible.
    // Wait for consecutive unchanged real geometries, not just a nonzero
    // provisional range, before simulating a user's End/Home.
    auto settleScrollGeometry=[&]{
        auto geometry=[&]{return std::tuple(canvas->size(),scroll->viewport()->size(),bar->minimum(),bar->maximum());};
        auto previous=geometry();int stable=0;
        for(int poll=0;poll<120&&stable<3;++poll){
            QTest::qWait(25);
            auto next=geometry();stable=next==previous?stable+1:0;previous=next;
        }
        CHECK(stable==3);
    };
    auto endAt=[&](int rowY,const char* stage){
        settleScrollGeometry();
        const auto before=bar->maximum();
        QTest::keyClick(bar,Qt::Key_End);settleScrollGeometry();
        // A delayed actual range growth may occur even after the first
        // stable pass; only in that observed case operate End again.
        if(bar->maximum()!=before&&bar->value()!=bar->maximum()){
            qInfo()<<"D10 actual scrollbar range changed after End"<<before<<"->"<<bar->maximum();
            QTest::keyClick(bar,Qt::Key_End);settleScrollGeometry();
        }
        scrollInfo(stage);
        CHECK(QTest::qWaitFor([&]{return bar->value()==bar->maximum()&&
            scroll->viewport()->rect().contains(canvas->mapTo(scroll->viewport(),
                QPoint(canvas->width()/2,rowY)));},3000));
    };
    auto verifyScrollable=[&](int tier){
        CHECK(limit->currentData().toInt()==tier&&wavePanel->property("miniWaveExtraTracks").toInt()==tier);
        const auto tracks=canvas->property("miniWaveTrackRows").toList();CHECK(tracks.size()>=tier);
        const auto lastY=tracks.back().toMap().value("y").toInt();
        scrollInfo("D10 tier before scroll");
        CHECK(QTest::qWaitFor([&]{return canvas->height()>lastY&&bar->maximum()>0&&bar->isVisible();},3000));
        // The actual scrollbar must reach the last track, not merely report
        // a large signal count while clipping the rows below the viewport.
        endAt(lastY,"D10 tier End");
        QTest::keyClick(bar,Qt::Key_Home);settleScrollGeometry();
        CHECK(bar->value()==bar->minimum());
    };
    auto benchmarkWarm=[&](int tier){
        // Warm actions operate the same verified source and selected raw
        // event. Each real pan click alternates two distinct bounded views.
        // Index rebuild/cold waveform load is wholly separate above.
        auto step=[&](const char* id,std::uint64_t lo,std::uint64_t hi){
            std::optional<QPoint> marker;
            paint.arm([&](const QRegion& region){
                if(!ready("waveform")||!exactCompare()||
                    wavePanel->property("miniWaveFirstTick").toULongLong()!=lo||
                    wavePanel->property("miniWaveLastTick").toULongLong()!=hi||
                    wavePanel->property("miniWaveExtraTracks").toInt()!=tier)return false;
                marker=originalMarker(region);return marker.has_value();
            });
            click(id);
            CHECK(QTest::qWaitFor([&]{return paint.done();},3000));
            CHECK(marker&&exactCompare()&&bar->value()==bar->minimum());
            return std::pair(paint.takeMs(),*marker);
        };
        settleScrollGeometry();
        const auto fullLo=wavePanel->property("miniWaveFirstTick").toULongLong();
        const auto fullHi=wavePanel->property("miniWaveLastTick").toULongLong();
        CHECK(fullLo==8&&fullHi==72);
        auto previous=step("miniWaveZoomIn",24,56).second;
        QList<double> raw;std::vector<double> sorted;
        for(int i=0;i<16;++i){
            const bool right=i%2==0;
            auto [ms,marker]=right?step("miniWavePanRight",34,66):step("miniWavePanLeft",24,56);
            // Distinct actual marker positions prove the painted data view
            // moved rather than an unrelated repaint satisfying the timer.
            CHECK(right?marker.x()<previous.x():marker.x()>previous.x());
            previous=marker;raw.push_back(ms);sorted.push_back(ms);
        }
        std::sort(sorted.begin(),sorted.end());
        const auto p95=sorted[static_cast<std::size_t>(std::ceil(.95*sorted.size()))-1];
        qInfo()<<"D10 GUI WARM paint tier"<<tier<<"raw ms"<<raw<<"P95 ms"<<p95
               <<"verified seq"<<seq<<"last marker"<<previous<<"windows [24,56] <-> [34,66]";
        CHECK(p95<=200.&&exactCompare());
        step("miniWaveZoomOut",8,72); // Leave the original full view for the old assertions.
        // Solidified 65-tick full-window warm zoom-out P95 across 20 cycles per tier.
        QList<double> fullRaw;std::vector<double> fullSorted;
        for(int i=0;i<20;++i){
            (void)step("miniWaveZoomIn",24,56);
            auto [ms,marker]=step("miniWaveZoomOut",8,72);
            (void)marker;
            fullRaw.push_back(ms);fullSorted.push_back(ms);
        }
        std::sort(fullSorted.begin(),fullSorted.end());
        const auto fullP95=fullSorted[static_cast<std::size_t>(std::ceil(.95*fullSorted.size()))-1];
        qInfo()<<"D10 GUI WARM 65-tick zoom-out tier"<<tier<<"raw ms"<<fullRaw<<"P95 ms"<<fullP95;
        CHECK(fullP95<=200.&&exactCompare());
    };
    verifyScrollable(16);benchmarkWarm(16);
    QTest::mouseClick(limit,Qt::LeftButton);QTest::keyClick(limit,Qt::Key_End);QTest::keyClick(limit,Qt::Key_Up);QTest::keyClick(limit,Qt::Key_Return);
    verifyScrollable(64);benchmarkWarm(64);
    QTest::mouseClick(limit,Qt::LeftButton);QTest::keyClick(limit,Qt::Key_End);QTest::keyClick(limit,Qt::Key_Return);
    verifyScrollable(128);benchmarkWarm(128);
    if(auto shot=qEnvironmentVariable("SVUT_MINI_WAVE_SHOT");!shot.isEmpty()){QTest::qWait(50);CHECK(panel.grab().save(shot));}
    // Actual source replacement while an already-rendered tile exists must
    // invalidate prior wave, never draw retained old VCD as today's original.
    mini_wave_fixture::put(wave,mini_wave_fixture::vcd()+"$comment changed $end\n");
    click("miniWaveZoomIn");CHECK(QTest::qWaitFor([&]{return ready("samples");},5000));
    CHECK(source->text().contains("不可用")&&source->text().contains("SAMPLE"));
    // Scroll to the actual painted sample row instead of assuming that the
    // first viewport after the 128-signal waveform contains this fallback row.
    const auto rows=canvas->property("miniWaveTrackRows").toList();
    int sampleY=-1;
    for(const auto& row:rows){const auto data=row.toMap();
        if(data.value("kind").toString()=="sample"&&data.value("name").toString()=="sig000"){
            sampleY=data.value("y").toInt();break;
        }}
    CHECK(sampleY>0);
    scrollInfo("D10 fallback before scroll");
    CHECK(QTest::qWaitFor([&]{return canvas->height()>sampleY&&bar->maximum()>0&&bar->isVisible();},3000));
    // Actually operate the vertical scrollbar. At the final (sample) row,
    // its center must move into the viewport before any click is attempted.
    endAt(sampleY,"D10 fallback End");
    canvas->update();QTest::qWait(50);
    // The actual painted hit rectangles expose exact event_seq. Select a
    // different SAMPLE center in the viewport, even when adjacent markers
    // overlap in X; the product must identify the nearest unique raw event.
    const auto hits=canvas->property("miniWaveEventHits").toList();
    bool clicked=false;
    qInfo()<<"D10 fallback rows"<<rows.size()<<"sampleY"<<sampleY<<"viewport"<<scroll->viewport()->rect()
           <<"sample viewport position"<<canvas->mapTo(scroll->viewport(),QPoint(canvas->width()/2,sampleY))
           <<"painted hits"<<hits.size();
    for(const auto& v:hits){
        const auto hit=v.toMap();const auto seqToClick=hit.value("seq").toULongLong();
        if(seqToClick==seq||!seqToClick||hit.value("kind").toString()!="sample")continue;
        const auto pos=QPoint(hit.value("x").toInt(),hit.value("y").toInt());
        const auto viewportPos=canvas->mapTo(scroll->viewport(),pos);
        if(!canvas->rect().contains(pos)||!scroll->viewport()->rect().contains(viewportPos))continue;
        qInfo()<<"D10 actual mouse hit seq"<<seqToClick<<"at"<<pos<<"marker"<<hit.value("rect").toRect();
        QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,pos);
        qInfo()<<"D10 selected seq"<<(selected?selected->seq:0);
        CHECK(selected&&selected->seq==seqToClick&&selected->kind=="SAMPLE"&&selected->field=="sig000");
        CHECK(selected->run=="run-a"&&selected->task=="case_00042"&&selected->domain=="clk"&&selected->epoch==1);
        clicked=true;break;
    }
    CHECK(clicked);
    panel.reset();CHECK(!selected&&wavePanel->property("miniWaveState").toString()=="idle");
    qInfo()<<"D10 actual EventEvidencePanel source, waveform, dual cursors, zoom/pan, 128 signals, replaced-wave fallback and exact mouse event link PASS";
}
