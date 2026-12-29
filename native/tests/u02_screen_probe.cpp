// Small Qt-only probe: establish actual QPA geometry and fractional device
// pixel ratios before claiming a multi-DPI Studio matrix. No product model.
#include <QtWidgets>
#include <QtTest>
#include <QJsonDocument>
#include <QJsonArray>
#include <cmath>
#define CHECK(x) do{if(!(x)){qCritical()<<"U02 screen probe red"<<__LINE__<<#x;return 1;}}while(false)
QJsonObject box(const QRect& r){return {{"x",r.x()},{"y",r.y()},{"width",r.width()},{"height",r.height()}};}
int main(int argc,char** argv){
 QApplication app(argc,argv);
 const bool mixed=app.arguments().contains("--mixed");const auto screens=QGuiApplication::screens();
 CHECK(!screens.empty()&&(!mixed||screens.size()>=2));
 QWidget w;auto layout=new QVBoxLayout(&w);auto button=new QPushButton("DPI probe · actual hit");layout->addWidget(button);int clicks=0;
 QObject::connect(button,&QPushButton::clicked,&w,[&]{++clicks;});w.resize(240,120);w.show();
 CHECK(w.windowHandle());QJsonArray report;QSet<qreal> ratios;
 for(auto* screen:screens){
    w.windowHandle()->setScreen(screen);w.move(screen->availableGeometry().topLeft()+QPoint(12,12));
    CHECK(QTest::qWaitFor([&]{return w.windowHandle()->screen()==screen&&w.screen()==screen;},3000));QTest::qWait(40);
    const auto dpr=w.devicePixelRatioF(),expected=screen->devicePixelRatio();ratios.insert(dpr);
    qInfo()<<"U02 screen actual"<<screen->name()<<screen->geometry()<<screen->logicalDotsPerInch()<<"screen DPR"<<expected<<"window DPR"<<w.windowHandle()->devicePixelRatio()<<"widget DPR"<<dpr;
    CHECK(std::abs(dpr-expected)<0.02&&dpr>0);
    auto p=w.grab();CHECK(std::abs(p.devicePixelRatio()-dpr)<0.02&&std::abs(p.width()-w.width()*dpr)<=2&&std::abs(p.height()-w.height()*dpr)<=2);
    auto hit=button->rect().center();CHECK(button->visibleRegion().contains(hit)&&QApplication::widgetAt(button->mapToGlobal(hit))==button);
    QTest::mouseClick(button,Qt::LeftButton,{},hit);CHECK(clicks==report.size()+1);
    report.push_back(QJsonObject{{"screen",screen->name()},{"geometry",box(screen->geometry())},{"available",box(screen->availableGeometry())},
       {"logicalDpi",screen->logicalDotsPerInch()},{"screenDpr",expected},{"windowDpr",dpr},
       {"widgetWidth",w.width()},{"widgetHeight",w.height()},{"grabWidth",p.width()},{"grabHeight",p.height()},{"actualMouseClick",true}});
 }
 CHECK(!mixed||ratios.size()>=2);
 qInfo().noquote()<<QJsonDocument(QJsonObject{{"platform",QGuiApplication::platformName()},{"matrix",report},{"mixed",mixed},{"nativePhysicalMonitors",false}}).toJson(QJsonDocument::Compact);
}
