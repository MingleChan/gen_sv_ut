#include "gui/window.hpp"
#include "gui/editor.hpp"
#include <QtTest>
#include <QtWidgets>

int main(int argc,char** argv) {
    QTemporaryDir tmp;
    if(!tmp.isValid() || argc!=3) return 2;
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.path()));
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.path()));
    QApplication app(argc,argv);
    auto write=[](const QString& path,const QByteArray& data) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data)==data.size();
    };
    auto read=[](const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray{};
    };
    int failures=0;
    auto check=[&](const QString& scenario,bool pass) {
        qInfo().noquote()<<(pass?"PASS":"FAIL")<<scenario;
        failures+=!pass;
    };
    auto mouse=[](QWidget* widget) {
        if (!widget || !widget->isVisible() || !widget->isEnabled()) return false;
        QTest::mouseClick(widget,Qt::LeftButton);
        return true;
    };
    const auto bin=tmp.filePath("bin");
    if(!QDir().mkpath(bin)) return 2;
    qputenv("PATH",QFile::encodeName(bin)+":"+qgetenv("PATH"));
    const auto systemMake=QStandardPaths::findExecutable("make");
    if (systemMake.isEmpty()) return 2;
    qputenv("SVUT_TEST_REAL_MAKE",QFile::encodeName(systemMake));
    const auto make=bin+"/make";
    if(!write(make,R"sh(#!/bin/sh
{
  printf '%s\n' "$PWD"
  printf '[%s]\n' "$@"
  printf '\n'
} >>launch.trace
for arg do
  case "$arg" in
  -f|--file) use_next=1 ;;
  *) if [ "$use_next" = 1 ]; then explicit="$arg"; use_next=0; fi ;;
  esac
done
if [ ! -f "$explicit" ]; then
  for file in GNUmakefile makefile Makefile; do
    if [ -f "$file" ]; then explicit="$file"; break; fi
  done
fi
printf '%s\n' "$explicit" >>recipe.trace
if grep -Eq '^# mock-' "$explicit"; then exec "$SVUT_TEST_REAL_MAKE" "$@"; fi
echo '  tc_sanity SEED=0314 : PASS'
)sh") || !QFile::setPermissions(make,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner)) return 2;
    const QString cli=QString::fromLocal8Bit(argv[1]), rtl=QString::fromLocal8Bit(argv[2]);
    const auto open=[&](svut::desktop::Window& window,const QString& directory) {
        window.resize(1320,780);window.show();window.openProject(directory);
        return QTest::qWaitFor([&]{return !window.loading() && window.project()==directory;},10000);
    };
    for (const QString scene:{"standard","custom","hash changed","path changed","disk changed","unknown protocol","case shortcut","tool exit"}) {
        const auto dir=tmp.filePath(scene=="custom"?QString("custom project with spaces"):scene);
        if (QProcess::execute(cli,{"-f",rtl,"-o",dir})) return 2;
        const auto sim=dir+"/sim";
        const auto log=sim+"/launch.trace";
        const QByteArray r1="# mock-visible\nall:\n\t@echo visible-recipe >>run.trace\ncomp:\n\t@exit 7\nregress:\n\t@echo unexpected-regression >>run.trace\n";
        const QByteArray r2="# mock-changed\nall:\n\t@echo changed-recipe >>run.trace\n";
        if (scene!="standard" && scene!="disk changed" && !write(sim+"/makefile",r1)) return 2;
        if (scene=="custom" && !write(sim+"/GNUmakefile",r1)) return 2;
        svut::desktop::Window w;
        if(!open(w,dir)) return 2;
        if (scene=="case shortcut") {
            w.selectPage(svut::desktop::Cases);
            auto* table=w.findChild<QTableView*>();
            table->selectRow(0);
            if(!mouse(w.findChild<QPushButton*>("runCurrentCase"))) return 2;
        } else if(!mouse(w.findChild<QPushButton*>("simulate"))) return 2;
        auto* page=w.findChild<QWidget*>("runPage");
        auto* start=page?page->findChild<QPushButton*>("start"):nullptr;
        auto* target=page?page->findChild<QComboBox*>("target"):nullptr;
        auto* tc=page?page->findChild<QComboBox*>("testcase"):nullptr;
        auto* seed=page?page->findChild<QLineEdit*>("seed"):nullptr;
        if(!start || !target || !tc || !seed) return 2;
        tc->setCurrentText("tc_sanity");
        seed->setText("0314");
        if (scene=="case shortcut") {
            QTest::qWait(300);
            qInfo().noquote()<<scene<<"launches"<<read(log).count(QFile::encodeName(sim)+"\n")<<"button:"<<start->text()
                <<"trust"<<bool(page->findChild<QCheckBox*>("confirmMakefile"));
            check(scene,read(log).isEmpty() && page->isVisible() && start->text().contains("运行此自定义 Makefile") &&
                !page->findChild<QCheckBox*>("confirmMakefile"));
            continue;
        }
        if (scene=="hash changed" && !write(sim+"/makefile",r2)) return 2;
        if (scene=="path changed" && !write(sim+"/GNUmakefile",r2)) return 2;
        if (scene=="disk changed" && !write(dir+"/tb/env/dut_rm.sv","// new SV revision\n"+read(dir+"/tb/env/dut_rm.sv"))) return 2;
        if (scene=="unknown protocol") target->setCurrentText("regress");
        if (scene=="tool exit") target->setCurrentText("comp");
        auto* summary=page->findChild<QLabel*>("runRecipeSummary");
        const auto displayed=summary?summary->text():QString{};
        auto* expand=page->findChild<QPushButton*>("runRecipeExpand");
        auto* parameters=page->findChild<QPlainTextEdit*>("runRecipeArgs");
        QString full;
        QStringList displayedArgv;
        if (scene=="custom") {
            if (!mouse(expand) || !parameters || !parameters->isVisible()) return 2;
            full=parameters->toPlainText();
            const auto tokens=QJsonDocument::fromJson(full.section('\n',1).toUtf8()).array();
            for (const QJsonValue token:tokens) displayedArgv<<token.toString();
            const auto evidence=qEnvironmentVariable("SVUT_LAUNCH_SCREENSHOTS");
            if (!evidence.isEmpty()) {
                if (!QDir().mkpath(evidence) || !w.grab().save(QDir(evidence).filePath("S8-custom-command-preview.png"))) return 2;
            }
        }
        const bool clicked=mouse(start);
        const bool expected=scene=="standard" || scene=="custom" || scene=="tool exit";
        if (expected) (void)QTest::qWaitFor([&]{return !read(log).isEmpty() && start->isEnabled();},1000);
        else QTest::qWait(300);
        const auto args=read(log);
        qInfo().noquote()<<scene<<"launches"<<args.count(QFile::encodeName(sim)+"\n")<<"button:"<<start->text()
             <<"trust"<<bool(page->findChild<QCheckBox*>("confirmMakefile"))
             <<"trace:"<<QString::fromUtf8(args).split('\n',Qt::SkipEmptyParts).join(" → ");
        const auto* execution=page->findChild<QLabel*>("runExecutionSummary");
        const auto outcome=execution?execution->text():QString{};
        if (scene=="tool exit") {
            // GNU make returns 2 after the recipe's command exits 7.
            check(scene,clicked && args.count(QFile::encodeName(sim)+"\n")==1 && args.contains("[comp]") &&
                execution && execution->isVisible() && outcome.contains("实际命令 make comp") &&
                outcome.contains("耗时 ") && outcome.contains("退出码 2") && outcome.contains("执行失败"));
            continue;
        }
        if (expected) {
            check(scene+" frozen identity",execution && execution->isVisible() && outcome.contains("TC tc_sanity") &&
                outcome.contains("seed 0314") && outcome.contains("实际命令 make all") && outcome.contains("开始 ") &&
                outcome.contains("耗时 ") && outcome.contains("未确认仿真通过"));
            QTest::qWait(260);
            check(scene+" frozen elapsed",execution && execution->text()==outcome);
            const auto recipe=read(sim+"/recipe.trace");
            QStringList actualArgv;
            for (const auto& line:QString::fromUtf8(args).split('\n',Qt::SkipEmptyParts))
                if (line.startsWith('[') && line.endsWith(']')) actualArgv<<line.mid(1,line.size()-2);
            check(scene,clicked && args.count(QFile::encodeName(sim)+"\n")==1 &&
                args.contains("[all]\n") && args.contains("[TC=tc_sanity]\n") && args.contains("[SEED=0314]\n") &&
                (scene=="standard"?recipe=="Makefile\n":recipe.endsWith("GNUmakefile\n") && read(sim+"/run.trace")=="visible-recipe\n" &&
                 displayed.contains(sim+"/GNUmakefile") && actualArgv==displayedArgv &&
                 full.contains(QDir(sim).filePath("GNUmakefile")) && full.contains("SEED=0314")) &&
                !page->findChild<QCheckBox*>("confirmMakefile"));
        } else {
            const auto status=page->findChild<QLabel*>("runStatus")->text();
            check(scene,args.isEmpty() && read(sim+"/run.trace").isEmpty() &&
                !page->findChild<QCheckBox*>("confirmMakefile") &&
                (scene!="unknown protocol" || (!start->isEnabled() && displayed.contains("回归接口未核实"))) &&
                ((scene!="hash changed" && scene!="path changed") || status.contains("Makefile 路径或内容已变化")) &&
                (scene!="disk changed" || status.contains("磁盘版本已变化")));
        }
    }
    return failures?1:0;
}
