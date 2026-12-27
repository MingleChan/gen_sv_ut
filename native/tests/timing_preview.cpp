#include "gui/studio.hpp"
#include <QApplication>
#include <QDir>
#include <QTest>

using svut::desktop::TimingView;
#define CHECK(expr) do { if (!(expr)) { qCritical() << __LINE__ << #expr; return 1; } } while (false)

namespace {
// Literal monitor samples. A number is an out_lat index, never a delay.
struct Expected {
    QString acceptance, input;
    QList<int> outputs, nba;
    bool early=false;
};

bool trace(TimingView& view,const QString& name,const QString& beats,const QString& lat,
           std::initializer_list<Expected> expected,const QString& head={}) {
    view.configure(name,beats,lat,head);
    int t=0;
    for (const auto& ref:expected) {
        if (t) QTest::keyClick(&view,Qt::Key_Right);
        const auto actual=view.sampleAt(t);
        const auto text=view.accessibleDescription();
        if (actual.acceptance!=ref.acceptance || actual.input!=ref.input ||
            actual.outputs!=ref.outputs || actual.nbaExample!=ref.nba || actual.early!=ref.early ||
            !text.contains(QString("T%1  ").arg(t)) || !text.contains(ref.input) ||
            !text.contains(ref.acceptance) || text.count("计划输出 #")!=ref.outputs.size() ||
            text.count("NBA 示例更新 #")!=ref.nba.size()) {
            qCritical()<<"Mismatch"<<name<<"T"<<t<<text<<"expected"<<ref.acceptance<<ref.input
                       <<ref.outputs<<ref.nba<<ref.early<<"got"<<actual.acceptance<<actual.input
                       <<actual.outputs<<actual.nbaExample<<actual.early;
            return false;
        }
        ++t;
    }
    qInfo().noquote()<<name<<t<<"points OK";
    return true;
}

bool capture(TimingView& view,const QString& name) {
    QApplication::processEvents();
    const auto image=view.grab();
    if (image.isNull()) return false;
    const auto path=qEnvironmentVariable("SVUT_TIMING_SHOTS");
    return path.isEmpty() || (QDir().mkpath(path) && image.save(QDir(path).filePath(name+".png")));
}
}

int main(int argc,char** argv) {
    qputenv("QT_QPA_PLATFORM","offscreen");
    QApplication app(argc,argv);
    TimingView view;
    view.setMinimumHeight(135); // workspace.cpp compact screen
    view.resize(720,185);
    view.show();
    view.setFocus(Qt::TabFocusReason);
    app.processEvents();
    CHECK(view.hasFocus() && view.focusPolicy()==Qt::StrongFocus);
    auto key=[&](Qt::Key k) { QTest::keyClick(&view,k); };
    auto shows=[&](const QString& s) { return view.accessibleDescription().contains(s); };
    CHECK(trace(view,"COMB","1","0",{
        {"默认接受","首尾拍",{0},{}}, {}, {}
    }));
    key(Qt::Key_Home);
    CHECK(shows("组合 0") && shows("#1step") && shows("沿后 NBA"));
    CHECK(capture(view,"comb"));
    CHECK(trace(view,"PIPE","1","2",{
        {"默认接受","首尾拍",{},{}}, {"","",{},{0}}, {"","",{0},{}}, {}
    }));
    key(Qt::Key_End);
    CHECK(shows("T2") && shows("计划输出 #0") && shows("延迟 2"));
    CHECK(capture(view,"pipe"));
    CHECK(trace(view,"MULTI","3","2 4",{
        {"默认接受","首拍",{},{}}, {"","中间拍",{},{0}}, {"","尾拍",{0},{}},
        {"","",{},{1}}, {"","",{1},{}}, {}, {}
    }));
    key(Qt::Key_Home);
    key(Qt::Key_Left);
    CHECK(shows("T0") && shows("2 4"));
    key(Qt::Key_Right);
    key(Qt::Key_Right);
    CHECK(shows("T2") && shows("尾拍") && shows("计划输出 #0"));
    CHECK(capture(view,"multi"));
    view.resize(320,135);
    view.setProperty("studioDark",true);
    key(Qt::Key_End);
    CHECK(shows("T4") && shows("计划输出 #1"));
    CHECK(capture(view,"narrow"));
    QTest::mouseClick(&view,Qt::LeftButton,Qt::NoModifier,{80,64});
    CHECK(shows("T0  ") && shows("默认接受"));
    key(Qt::Key_End);
    QTest::mouseClick(&view,Qt::LeftButton,Qt::NoModifier,{270,10});
    CHECK(shows("T3") && shows("NBA 示例更新 #1"));
    QTest::mouseClick(&view,Qt::LeftButton,Qt::NoModifier,{300,10});
    CHECK(shows("T4"));

    CHECK(trace(view,"ONE_TO_MANY","1","2, 4",{
        {"默认接受","首尾拍",{},{}}, {"","",{},{0}}, {"","",{0},{}},
        {"","",{},{1}}, {"","",{1},{}}, {}
    }));
    CHECK(trace(view,"REORDER","1","4 2,2",{
        {"默认接受","首尾拍",{},{}}, {"","",{},{1,2}}, {"","",{1,2},{}},
        {"","",{},{0}}, {"","",{0},{}}, {}
    }));
    CHECK(trace(view,"CUSTOM","3","0 1 2",{
        {"另判","首拍",{0},{1},true}, {"","中间拍",{1},{2},true}, {"","尾拍",{2},{}}, {}
    },"beat.start"));
    key(Qt::Key_Home);
    CHECK(shows("另判") && shows("早于输入收齐"));
    CHECK(capture(view,"early"));
    CHECK(trace(view,"LEGACY","0","2",{
        {"默认接受","首拍",{},{}}, {"","",{},{0}}, {"","",{0},{}}, {}
    }));
    CHECK(shows("尾拍由 RM 决定"));
    CHECK(trace(view,"DEFAULT","","",{
        {"默认接受","首尾拍",{0},{}}, {}
    }));

    // workbench::latency treats commas like whitespace, including at both ends.
    for (const QString lat:{",2 4","2 4,",",,2, ,\t4,, "}) {
        view.configure("SEPARATORS","1",lat);
        CHECK(shows("多输出 2 / 4") && view.sampleAt(0).outputs.isEmpty());
        CHECK(view.sampleAt(2).outputs==QList<int>{0} && view.sampleAt(4).outputs==QList<int>{1});
    }
    for (const QString lat:{",",",,,"," \t, ,\n,"}) {
        view.configure("EMPTY_LIST","1",lat);
        CHECK(shows("输出延迟 0") && shows("组合 0") && view.sampleAt(0).outputs==QList<int>{0});
        CHECK(view.sampleAt(0).nbaExample.isEmpty() && view.sampleAt(1).outputs.isEmpty());
    }
    view.configure("BAD_TOKEN","1",",2,,x,");
    CHECK(shows("请检查输出延迟") && view.sampleAt(2).outputs.isEmpty());
    qInfo()<<"P01 latency separators OK";

    for (const QString bad:{"-1","+2","1.5","x","2147483648"}) {
        view.configure("BAD","3","2 "+bad);
        CHECK(shows("请检查输出延迟") && view.sampleAt(0).input.isEmpty()
              && view.sampleAt(1).nbaExample.isEmpty() && view.sampleAt(2).outputs.isEmpty());
        view.configure("BAD",bad,"0");
        CHECK(shows("请检查输入拍数") && view.sampleAt(0).outputs.isEmpty());
    }
    view.configure("","1","2");
    CHECK(shows("选择一条指令") && view.sampleAt(0).acceptance.isEmpty());

    view.configure("LIMIT","2147483647","2147483647");
    key(Qt::Key_End);
    key(Qt::Key_Right);
    CHECK(shows("T2147483647") && shows("计划输出 #0"));
    CHECK(capture(view,"limit"));
    key(Qt::Key_Left);
    CHECK(shows("T2147483646") && shows("尾拍") && shows("NBA 示例更新 #0"));
    key(Qt::Key_Home);
    key(Qt::Key_PageDown);
    CHECK(!shows("T0  "));
    key(Qt::Key_PageUp);
    CHECK(shows("T0  "));
    view.configure("READ_ONLY","2","1 3 5");
    key(Qt::Key_Right);
    CHECK(shows("1 3 5") && shows("尾拍"));
    QTest::mousePress(&view,Qt::LeftButton,Qt::NoModifier,{80,64});
    QTest::mouseMove(&view,{280,64});
    QTest::mouseRelease(&view,Qt::LeftButton,Qt::NoModifier,{280,64});
    CHECK(shows("T0  ") && shows("1 3 5") && view.sampleAt(1).outputs==QList<int>{0});
    qInfo()<<"P01 boundaries and navigation OK";
    return 0;
}
