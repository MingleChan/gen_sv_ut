// Drive the real panel, generated Makefile and native CLI. Only UVS is mocked.
#include "gui/simulation.hpp"
#include "core/project.hpp"
#include <QtWidgets>
#include <QTest>
#include <filesystem>

namespace {
void require(bool ok,const QString& message) {
    if (!ok) throw std::runtime_error(message.toStdString());
}

QByteArray read(const QString& path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly),path);
    return file.readAll();
}

void write(const QString& path,const QByteArray& data,bool executable=false) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(data)==data.size(),path);
    if (executable) require(file.setPermissions(QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner),path);
}

void replace(const QString& path,QByteArray from,QByteArray to) {
    const auto data=read(path);
    require(from.size()==to.size() && data.contains(from),path);
    const auto modified=std::filesystem::last_write_time(path.toStdString());
    write(path,QByteArray(data).replace(from,to));
    std::filesystem::last_write_time(path.toStdString(),modified);
}

void exercise(QDialog* panel, const QString& project,const QString& rtl) {
    const auto sim=project+"/sim/";
    auto start=panel->findChild<QPushButton*>("start"), stop=panel->findChild<QPushButton*>("cancel");
    auto state=panel->findChild<QLabel*>("runStatus");
    auto output=panel->findChild<QPlainTextEdit*>("console");
    auto target=panel->findChild<QComboBox*>("target"), mode=panel->findChild<QComboBox*>("mode");
    panel->findChild<QComboBox*>("testcase")->setCurrentText("tc_sanity");
    auto lines=[&](const QString& file) {return read(sim+file).count('\n');};
    auto wait=[&]{require(QTest::qWaitFor([&]{return start->isEnabled();},8000),"panel timeout");};
    int builds=0,runs=0;
    auto run=[&](QString action,bool compile,bool success=true) {
        target->setCurrentText(action);
        start->click();
        wait();
        builds+=compile;
        runs+=success && action!="comp";
        const auto console=output->toPlainText();
        qInfo().noquote()<<mode->currentText()<<action<<"builds"<<lines("builds")<<"runs"<<lines("runs")<<state->text();
        require(state->text().contains(success?"完成":"失败") &&
                lines("builds")==builds && lines("runs")==runs,console);
        if (success && action!="comp")
            require(console.contains(QString("executed=%1.").arg(builds)),console);
    };
    // Unknown binary on first open, then verified reuse across changes to runtime parameters.
    write(sim+"uvsim","#!/bin/sh\necho stale >> runs\n",true);
    run("sim",true);
    panel->findChild<QLineEdit*>("seed")->setText("47");
    run("sim",false);
    require(output->toPlainText().contains("$ make sim MODE=normal TC=tc_sanity SEED=47"),"runtime options");
    run("all",false);
    replace(rtl,"din +","din -");
    run("sim",true);
    run("comp",false); // unchanged inputs: comp reuses verified uvsim
    run("sim",false);
    replace(sim+"uvsim","executed=2.","executed=0.");
    run("sim",true);
    const auto env=project+"/tb/env/";
    write(env+"dut_txn.sv",read(env+"dut_txn.sv")+"\n"+char(96)+"include \"extra.svh\"\n");
    write(env+"extra.svh","// one\n");
    run("sim",true);
    replace(env+"extra.svh","one","two");
    run("sim",true);
    write(project+"/rtl/rtl.f",read(project+"/rtl/rtl.f")+"\n// revised list\n");
    run("sim",true);
    run("sim",false);
    const auto recipe=read(sim+"Makefile");
    write(sim+"Makefile",recipe+"\n# user build\n");
    run("sim",true);
    require(output->toPlainText().contains("$ make all "),"custom recipe reused");
    write(sim+"Makefile",recipe);
    run("sim",true);

    // Stop during the preflight. A delayed result must not launch another process.
    start->click();
    require(stop->isEnabled() && !start->isEnabled(),"not checking");
    stop->click();
    wait();
    require(state->text().contains("已停止"),"preflight cancel");
    run("sim",false); // inputs unchanged: comp verifies and reuses uvsim

    for (auto selected:{"fast","normal"}) {
        mode->setCurrentText(selected);
        run("sim",false);
        run("sim",false);
        replace(rtl,"din -","din +");
        run("sim",true);
        replace(rtl,"din +","din -");
        write(sim+"action","fail");
        run("sim",true,false);
        write(sim+"action","noop");
        run("sim",true,false);
        write(sim+"action","ok");
        run("sim",true);
        // Even a zero exit must not allow simulation if inputs changed mid-build.
        write(sim+"action","change");
        write(rtl,read(rtl)+"\n");
        run("sim",true,false);
        write(sim+"action","ok");
        run("sim",true);

        write(sim+"action","slow");
        write(rtl,read(rtl)+"\n");
        start->click();
        require(QTest::qWaitFor([&]{return output->toPlainText().contains("slow-compile");},6000),"not compiling");
        stop->click();
        wait();
        ++builds;
        require(state->text().contains("已停止") && lines("runs")==runs,"ran after cancellation");
        write(sim+"action","ok");
        run("sim",true);
        run("sim",false);
    }
    mode->setCurrentText("debug");
    run("sim",true);
    run("all",false); // debug mode reuses uvsim when sources/options/db are unchanged
    mode->setCurrentText("coverage");
    run("sim",true);
    run("all",false); // coverage mode reuses uvsim when sources/options/cdb are unchanged
    mode->setCurrentText("normal");
    run("sim",true);
    run("sim",false);
}
} // namespace

int main(int argc,char** argv) try {
    QApplication app(argc,argv);
    QTemporaryDir tmp;
    const auto rtl=tmp.filePath("increment.sv"), project=tmp.filePath("ut");
    require(argc==2 && tmp.isValid() && QFile::copy(app.arguments()[1],rtl),"test setup");
    const auto sample=tmp.filePath("digest");
    for (int size:{0,63,64,65,65535,65536,65537,131073}) {
        QByteArray data(size,'X');
        if (size) data.back()='Z';
        write(sample,data);
        require(svut::sha256_file(sample.toStdString())==
                QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex().toStdString(),"streaming digest");
    }
    QProcess generator;
    generator.start(app.applicationDirPath()+"/gen_sv_ut",{"-f",rtl,"-o",project});
    require(generator.waitForFinished(10000) && generator.exitCode()==0,"generation failed");
    write(tmp.filePath("uvs"),R"sh(#!/bin/sh
set -eu
echo build >> builds
n=$(wc -l <builds)
case "$(cat action)" in
    fail) exit 2 ;;
    noop) exit 0 ;;
    slow) echo slow-compile; sleep 30 ;;
    change) echo '// changed during build' >> "$DUT" ;;
esac
mkdir -p design.db cov/uvs.cdb
printf '#!/bin/sh\necho executed=%s.\necho run >> runs\n' "$n" > uvsim
chmod +x uvsim
)sh",true);
    write(project+"/sim/action","ok");
    write(project+"/sim/runs","");
    write(project+"/sim/builds","");
    qputenv("PATH",tmp.path().toUtf8()+":"+qgetenv("PATH"));
    qputenv("DUT",rtl.toUtf8());
    for (auto key:{"MAKEFLAGS","MFLAGS","GNUMAKEFLAGS","MAKEFILES","WAVE","COV","DEFINES"}) qunsetenv(key);
    bool ok=false;
    QTimer::singleShot(0,&app,[&]{
        auto panel=qobject_cast<QDialog*>(app.activeModalWidget());
        if (!panel) return;
        try { exercise(panel,project,rtl); ok=true; }
        catch (const std::exception& e) { qWarning().noquote()<<e.what(); }
        panel->done(0);
    });
    svut::desktop::simulate(nullptr,project,{},false);
    return ok?0:1;
} catch (const std::exception& e) {
    qWarning()<<e.what();
    return 1;
}
