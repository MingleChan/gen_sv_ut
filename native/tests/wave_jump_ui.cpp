#include "gui/event_evidence.hpp"
#include "gui/wave_jump.hpp"
#include "sim/wave_jump.hpp"
#include "mini_wave_fixture.hpp"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QDebug>
#include <fstream>
#define CHECK(x) do{if(!(x))qFatal("D05 UI line %d: %s",__LINE__,#x);}while(false)
int main(int argc,char** argv){
    // Deliberately controlled child executable, NOT a UVD/Verdi/GTKWave
    // implementation. Prove actual detached argv and group bytes without
    // claiming a commercial viewer or graphical marker was exercised.
    if(argc>=6&&std::string_view(argv[1])=="--controlled-wave-probe"){
        auto out=svut::sv::path_from_utf8(argv[2]);auto tmp=out;tmp+=".pending";
        std::vector<std::string> args;for(int i=3;i<argc;++i)args.emplace_back(argv[i]);
        std::ifstream input(svut::sv::path_from_utf8(argv[argc-1]),std::ios::binary);
        if(!input)return 2;
        std::string group((std::istreambuf_iterator<char>(input)),std::istreambuf_iterator<char>());
        mini_wave_fixture::put(tmp,nlohmann::json{{"argv",args},{"group",group}}.dump());
        std::filesystem::rename(tmp,out);return 0;
    }
    QApplication app(argc,argv);QTemporaryDir tmp;CHECK(tmp.isValid());
    auto root=svut::sv::path_from_utf8(tmp.path().toStdString())/svut::sv::path_from_utf8("中文 工程");
    const std::string directory="run-11111111-2222-4333-8444-555555555555";
    auto log=root/"sim"/"log"/directory/"sim_case_00042.log",wave=root/"sim"/"wave"/directory/"wave_case_00042.vcd";
    std::filesystem::create_directories(log.parent_path());std::filesystem::create_directories(wave.parent_path());
    auto [raw,first]=mini_wave_fixture::events();mini_wave_fixture::put(log,raw);mini_wave_fixture::put(wave,mini_wave_fixture::vcd());
    svut::wave_jump::Source source{"run-a","case_00042",directory,svut::sha256(raw),svut::wave_jump::capture_artifact(svut::sv::utf8(wave)),{},{}};
    svut::wave_jump::Context context{source,{{"clk","top.clk","时钟",true},{"bus","top.bus","字段",false}},{}};
    svut::desktop::EventEvidencePanel panel;panel.resize(1100,740);panel.show();
    panel.load(QString::fromStdString(svut::sv::utf8(log)),"run-a","case_00042",QByteArray::fromHex(QByteArray::fromStdString(svut::sha256(raw))));
    panel.setWaveJumpSource(context);
    CHECK(QTest::qWaitFor([&]{return panel.property("eventState").toString()=="ready";},5000));
    auto button=[&](const char* name){auto b=panel.findChild<QPushButton*>(name);CHECK(b&&b->isVisible()&&b->isEnabled());return b;};
    QTest::mouseClick(button("eventTimelineFirst"),Qt::LeftButton);QTest::mouseClick(button("eventWaveJumpToggle"),Qt::LeftButton);
    auto jump=static_cast<svut::desktop::WaveJumpPanel*>(panel.findChild<QWidget*>("waveJumpPanel"));auto text=panel.findChild<QPlainTextEdit*>("waveJumpManual");
    auto status=panel.findChild<QLabel*>("waveJumpStatus");CHECK(jump&&text&&status);
    CHECK(QTest::qWaitFor([&]{return jump->property("waveJumpState").toString()=="ready"&&jump->property("waveJumpVerified").toBool();},5000));
    CHECK(jump->property("waveJumpSeq").toULongLong()==first);
    CHECK(text->toPlainText().contains("405000000 fs")&&text->toPlainText().contains("top.bus[3:0]"));
    QTest::mouseClick(button("waveJumpCopy"),Qt::LeftButton);
    CHECK(QTest::qWaitFor([&]{return jump->property("waveJumpState").toString()=="ready"&&!text->toPlainText().isEmpty()&&QApplication::clipboard()->text()==text->toPlainText();},5000));
    // Real direct QProcess argv over three explicitly-qualified controlled
    // profiles; fixture child writes exact arguments and group file bytes.
    const auto exe=svut::sv::utf8(std::filesystem::canonical(svut::sv::path_from_utf8(QCoreApplication::applicationFilePath().toUtf8().toStdString())));
    const auto exeSha=svut::sha256_file(svut::sv::path_from_utf8(exe));
    using V=svut::wave_jump::Viewer;
    auto ready=[&]{return jump->property("waveJumpState").toString()=="ready"&&jump->property("waveJumpVerified").toBool();};
    auto launchProbe=[&](V viewer,const svut::wave_jump::Source& original,const std::string& label,bool database){
        auto contextForProbe=context;contextForProbe.source=original;panel.setWaveJumpSource(contextForProbe);
        CHECK(QTest::qWaitFor(ready,5000));
        auto receipt=root/svut::sv::path_from_utf8(label+" 中文 argv.json");
        std::vector<std::string> argvTemplate={"--controlled-wave-probe",svut::sv::utf8(receipt),"@wave@"};
        if(database)argvTemplate.push_back("@database@");
        argvTemplate.push_back("@time@");argvTemplate.push_back("@signals@");
        jump->setProfile({viewer,exe,exeSha,"controlled argv fixture 1.0",
            "controlled executable only; no vendor qualification","qualified_argv",1000,argvTemplate});
        QTest::mouseClick(button("waveJumpLaunch"),Qt::LeftButton);
        CHECK(QTest::qWaitFor([&]{return jump->property("waveJumpMode").toString()=="jump_requested"&&
            std::filesystem::is_regular_file(receipt);},10000));
        std::ifstream input(receipt);nlohmann::json actual;input>>actual;
        const auto args=actual.at("argv").get<std::vector<std::string>>();
        CHECK(args.size()==(database?4:3)&&args.front()==original.wave.path);
        if(database)CHECK(original.database&&args[1]==original.database->path);
        CHECK(args[args.size()-2]=="405000");
        const auto expectedGroup=viewer==V::gtkwave?"top.clk\ntop.bus[3:0]\n":"top.clk\ntop.bus\n";
        CHECK(actual.at("group")==expectedGroup&&jump->property("waveJumpPid").toLongLong()>0&&
            jump->property("waveJumpReceipt").toString()!="exact");
        qInfo()<<"D05 actual detached controlled argv"<<QString::fromStdString(label)<<QString::fromStdString(actual.dump());
    };
    launchProbe(V::gtkwave,source,"GTKWave",false);
    auto db=root/"sim"/svut::sv::path_from_utf8("原始 design.db");std::filesystem::create_directory(db);mini_wave_fixture::put(db/"data","original design bytes");
    auto usdb=wave.parent_path()/"wave_case_00042.usdb";mini_wave_fixture::put(usdb,"original controlled USDB");
    auto commercial=source;commercial.wave=svut::wave_jump::capture_artifact(svut::sv::utf8(usdb));
    commercial.database=svut::wave_jump::capture_artifact(svut::sv::utf8(db));commercial.precision_fs=1000;
    launchProbe(V::uvd,commercial,"UVD",true);
    auto fsdb=wave.parent_path()/"wave_case_00042.fsdb";mini_wave_fixture::put(fsdb,"original controlled FSDB");
    commercial.wave=svut::wave_jump::capture_artifact(svut::sv::utf8(fsdb));commercial.database.reset();
    launchProbe(V::verdi,commercial,"Verdi",false);
    panel.setWaveJumpSource(context);CHECK(QTest::qWaitFor(ready,5000));
    // Same length and restored mtime: a fresh explicit verify action cannot
    // keep previously verified UI/launch state (no latest-wave guessing).
    auto before=mini_wave_fixture::vcd(),after=before;auto at=after.find("0clk");CHECK(at!=after.npos);after[at]='1';
    auto stamp=std::filesystem::last_write_time(wave);mini_wave_fixture::put(wave,after);std::filesystem::last_write_time(wave,stamp);
    QTest::mouseClick(button("waveJumpVerify"),Qt::LeftButton);
    CHECK(QTest::qWaitFor([&]{return jump->property("waveJumpState").toString()=="manual"&&!jump->property("waveJumpVerified").toBool();},5000));
    CHECK(text->toPlainText().contains("405000000 fs")&&text->toPlainText().contains("未核对"));
    auto launch=panel.findChild<QPushButton*>("waveJumpLaunch");CHECK(launch&&!launch->isEnabled());
    panel.reset();CHECK(jump->property("waveJumpState").toString()=="idle"&&text->toPlainText().isEmpty());
    qInfo()<<"D05 actual D04 selection, nonmodal manual exact fs and hierarchical clipboard, same-mtime stale rejection and reset PASS";
}
