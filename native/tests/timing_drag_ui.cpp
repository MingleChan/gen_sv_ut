#include "ux02_visible_routes.hpp"
#include "gui/window.hpp"
#include "gui/studio.hpp"
#include <QtWidgets>
#include <QtTest>
#define CHECK(x) do { if (!(x)) { qCritical()<<__LINE__<<#x; return 1; } } while(false)
using svut::desktop::TimingView;
using svut::desktop::Window;

namespace {
bool wait(const std::function<bool()>& predicate) {
    for(int i=0;i<350;++i) { if(predicate()) return true; QTest::qWait(20); }
    return false;
}
QByteArray bytes(const QString& path) {
    QFile f(path); if(!f.open(QIODevice::ReadOnly)) return {}; return f.readAll();
}
bool click(QWidget* w) {
    if(!w||!w->isVisible()||!w->isEnabled()||!w->visibleRegion().contains(w->rect().center()))return false;
    QTest::mouseClick(w,Qt::LeftButton);return true;
}
// Independent calculation of the painted output cells from screen/font, not
// an injected edit callback. Wide enough for both markers to be distinct.
QPoint marker(TimingView* timing,int tick,int slot=0,int slotCount=1) {
    const int bar=qBound(21,timing->height()/6,36);
    auto font=timing->font();
    font.setPixelSize(qBound(11,qMin((timing->height()-2*bar)/5-6,QFontInfo(font).pixelSize()),16));
    font.setBold(true);QFontMetrics metric(font);
    const int left=qMax(metric.horizontalAdvance("输入接受"),metric.horizontalAdvance("NBA 示例"))+16;
    const int cell=qMax(metric.horizontalAdvance("首尾拍")+12,metric.horizontalAdvance("T14")+12);
    const int columns=qBound(1,(timing->width()-left-8)/cell,6);
    const int span=timing->width()-8-left;
    const int start=left+span*tick/columns,end=left+span*(tick+1)/columns;
    return {start+(2*slot+1)*(end-start)/(2*slotCount),bar+3*(timing->height()-2*bar)/5+(timing->height()-2*bar)/10};
}
}
int main(int argc,char** argv) {
    qputenv("QT_QPA_PLATFORM","offscreen"); QApplication app(argc,argv);
    CHECK(argc==3||argc==4);
    const bool readonly=argc==4&&QString::fromUtf8(argv[3])=="readonly";
    const QDir project(QString::fromUtf8(argv[1])),shots(QString::fromUtf8(argv[2]));
    const auto ir=project.filePath("svut.project.json"),proto=project.filePath("tb/env/dut_protocol.sv");
    const auto oldIr=bytes(ir),oldProto=bytes(proto);
    Window window;window.resize(1460,850);window.show();window.openProject(project.path());
    CHECK(wait([&]{return !window.loading()&&!window.project().isEmpty();}));
    window.selectPageKey("instructions");QTest::qWait(60);
    QTableView* table=nullptr;QModelIndex row;
    for(auto t:window.findChildren<QTableView*>()) if(t->isVisible()&&t->model())
        for(int r=0;r<t->model()->rowCount();++r)if(t->model()->index(r,0).data().toString()=="PACKET"){
            table=t;row=t->model()->index(r,0);break;
        }
    CHECK(table&&row.isValid());table->scrollTo(row);app.processEvents();
    QTest::mouseClick(table->viewport(),Qt::LeftButton,{},table->visualRect(row).center());
    auto timing=dynamic_cast<TimingView*>(window.findChild<QWidget*>("timingView"));
    auto expand=window.findChild<QPushButton*>("configAuxAction");
    CHECK(timing&&expand&&click(expand));QTest::qWait(60);
    CHECK(timing->isVisible()&&timing->sampleAt(2).outputs==QList<int>({1,2}));
    QTest::keyClick(timing,Qt::Key_Home);
    CHECK(window.grab().save(shots.filePath(readonly?"p02-readonly.png":"p02-before.png")));
    const auto start=marker(timing,2,0,2),zero=marker(timing,0);
    const auto oldLat=row.siblingAtColumn(2).data().toString();
    CHECK(oldLat=="4 2 2");
    QTest::mousePress(timing,Qt::LeftButton,{},start);
    QTest::mouseMove(timing,zero,30);
    CHECK(row.siblingAtColumn(2).data().toString()==oldLat);
    CHECK(bytes(ir)==oldIr&&bytes(proto)==oldProto);
    if(!readonly)CHECK(window.grab().save(shots.filePath("p02-drag-preview.png")));
    QTest::mouseRelease(timing,Qt::LeftButton,{},zero);
    QTest::qWait(50);
    if(readonly){
        CHECK(row.siblingAtColumn(2).data().toString()==oldLat);
        CHECK(bytes(ir)==oldIr&&bytes(proto)==oldProto);
        CHECK(!window.findChild<QPushButton*>("topUndo")->isEnabled());
        qInfo()<<"P02 actual read-only legacy/opaque Window drag rejected";
        return 0;
    }
    CHECK(row.siblingAtColumn(2).data().toString()=="4 0 2");
    CHECK(timing->sampleAt(0).outputs==QList<int>({1})&&timing->sampleAt(2).outputs==QList<int>({2})&&timing->sampleAt(4).outputs==QList<int>({0}));
    CHECK(bytes(ir)==oldIr&&bytes(proto)==oldProto);
    auto undo=window.findChild<QPushButton*>("topUndo");auto redo=window.findChild<QPushButton*>("topRedo");
    CHECK(click(undo));CHECK(row.siblingAtColumn(2).data().toString()==oldLat);
    CHECK(!undo->isEnabled()&&click(redo));CHECK(row.siblingAtColumn(2).data().toString()=="4 0 2");
    QTest::keyClick(timing,Qt::Key_Home);
    QTest::mousePress(timing,Qt::LeftButton,{},marker(timing,0));
    QTest::mouseMove(timing,{1,marker(timing,0).y()},20);
    QTest::mouseRelease(timing,Qt::LeftButton,{},QPoint(1,marker(timing,0).y()));
    CHECK(row.siblingAtColumn(2).data().toString()=="4 0 2");
    // A second invalid operation (Escape during a valid preview).
    QTest::mousePress(timing,Qt::LeftButton,{},marker(timing,0));
    QTest::mouseMove(timing,marker(timing,1),20);
    QTest::keyClick(timing,Qt::Key_Escape);
    QTest::mouseRelease(timing,Qt::LeftButton,{},marker(timing,1));
    CHECK(row.siblingAtColumn(2).data().toString()=="4 0 2");
    CHECK(window.grab().save(shots.filePath("p02-draft.png")));
    CHECK(ux02_routes::review(window));
    auto pane=window.findChild<QWidget*>("reviewPage");
    auto apply=pane->findChild<QPushButton*>("apply");
    auto scope=pane->findChild<QTableWidget*>("reviewTable");
    auto diff=pane->findChild<QPlainTextEdit*>("diff");
    CHECK(wait([&]{return pane->isVisible()&&scope&&scope->rowCount()>0&&diff&&diff->toPlainText().contains("dut_protocol.sv");}));
    CHECK(diff->toPlainText().contains("svut.project.json"));
    CHECK(bytes(ir)==oldIr&&bytes(proto)==oldProto);
    CHECK(window.grab().save(shots.filePath("p02-reviewed-diff.png")));
    if(!apply->isEnabled()){
        auto confirm=pane->findChild<QCheckBox*>("confirmImpact");
        CHECK(click(confirm));CHECK(wait([&]{return apply->isEnabled();}));
    }
    CHECK(click(apply));CHECK(wait([&]{return bytes(ir)!=oldIr&&bytes(proto)!=oldProto&&!window.loading();}));
    // Supplement the actual Window workflow with a narrow marker strip that
    // cannot display every coincident beat. An explicit menu selection must
    // distinguish the chosen ID; no silent first-ordinal drag is permitted.
    TimingView narrow;
    narrow.resize(350,165);narrow.show();
    narrow.configure("NARROW","1","2 2 2 2 2 2 2 2 2 2");
    int selected=-1,origin=-1,target=-1,calls=0;
    narrow.setDragHandler([&](int id,int from,int to){
        selected=id;origin=from;target=to;++calls;return true;
    });
    QTest::qWait(50);
    CHECK(narrow.grab().save(shots.filePath("p02-narrow-collapsed.png")));
    const auto pick=marker(&narrow,2);
    bool menuSeen=false;
    QTimer::singleShot(100,&narrow,[&]{
        auto menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if(!menu)return;
        menuSeen=menu->actions().size()==10&&menu->actions().at(6)->text().contains("#6");
        if(menuSeen){
            QTest::keyClick(menu,Qt::Key_Home);
            // Real keyboard navigation, no triggering an internal action.
            for(int n=0;n<10&&menu->activeAction()!=menu->actions().at(6);++n)
                QTest::keyClick(menu,Qt::Key_Down);
            menuSeen=menu->activeAction()==menu->actions().at(6);
            QTest::keyClick(menu,menuSeen?Qt::Key_Return:Qt::Key_Escape);
        }else QTest::keyClick(menu,Qt::Key_Escape);
    });
    // Safety timeout suppresses a stuck popup if the platform doesn't make
    // its activePopupWidget available. This is a test failure, not a pass.
    QTimer::singleShot(1500,&narrow,[]{if(auto w=QApplication::activePopupWidget())w->close();});
    QTest::mouseClick(&narrow,Qt::LeftButton,{},pick);
    CHECK(wait([&]{return menuSeen&&calls==0&&narrow.accessibleDescription().contains("已选择输出 #6");}));
    QTest::mousePress(&narrow,Qt::LeftButton,{},pick);
    QTest::mouseMove(&narrow,marker(&narrow,0),40);
    QTest::mouseRelease(&narrow,Qt::LeftButton,{},marker(&narrow,0));
    CHECK(calls==1&&selected==6&&origin==2&&target==0);
    qInfo()<<"P02 actual Window marker mouse drag, duplicate identity, undo/redo, invalid/Esc and reviewed apply; explicit narrow #6 selection passed";
    return 0;
}
