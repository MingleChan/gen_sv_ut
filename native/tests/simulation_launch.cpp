#include "ux03_visible_paths.hpp"
#include "ux02_visible_routes.hpp"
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
    for (const QString scene:{"standard","edited makefile","direct regress","disk changed","case shortcut","tool exit"}) {
        const auto dir=tmp.filePath(scene=="edited makefile"?QString("project with spaces"):scene);
        if (QProcess::execute(cli,{"-f",rtl,"-o",dir})) return 2;
        const auto sim=dir+"/sim";
        const auto log=sim+"/launch.trace";
        const QByteArray r1="# mock-visible\nall:\n\t@echo visible-recipe >>run.trace\ncomp:\n\t@exit 7\nregress:\n\t@echo direct-regression >>run.trace\n";
        const QByteArray r2="# mock-changed\nall:\n\t@echo changed-recipe >>run.trace\n";
        if ((scene=="edited makefile" || scene=="direct regress" || scene=="tool exit") && !write(sim+"/Makefile",r1)) return 2;
        svut::desktop::Window w;
        if(!open(w,dir)) return 2;
        if (scene=="case shortcut") {
            w.selectPage(svut::desktop::Cases);
            auto* table=w.findChild<QTableView*>();
            table->selectRow(0);
            if(!mouse(w.findChild<QPushButton*>("runCurrentCase"))) return 2;
        } else if(!ux02_routes::nav(w,svut::desktop::Regression,3)) return 2;
        auto* page=w.findChild<QWidget*>("runPage");
        auto* start=page?page->findChild<QPushButton*>("start"):nullptr;
        auto* target=page?page->findChild<QComboBox*>("target"):nullptr;
        auto* tc=page?page->findChild<QComboBox*>("testcase"):nullptr;
        auto* seed=page?page->findChild<QLineEdit*>("seed"):nullptr;
        if(!start || !target || !tc || !seed) return 2;
        if (scene=="case shortcut") {
            (void)QTest::qWaitFor([&]{return !read(log).isEmpty() && start->isEnabled();},2000);
            check(scene,!read(log).isEmpty() && page->isVisible() && !start->text().contains("自定义 Makefile") &&
                !page->findChild<QCheckBox*>("confirmMakefile"));
            continue;
        }
        tc->setCurrentText("tc_sanity");
        seed->setText("0314");
        if (scene=="edited makefile" && !write(sim+"/Makefile",r2)) return 2;
        if (scene=="disk changed" && !write(dir+"/tb/env/dut_rm.sv","// new SV revision\n"+read(dir+"/tb/env/dut_rm.sv"))) return 2;
        if (scene=="direct regress") {
            if(!ux03_routes::runMode(page,"regress")||w.loading()||QFileInfo::exists(log))return 2;
            page->findChild<QLineEdit*>("cases")->setText("tc_sanity");
            page->findChild<QLineEdit*>("seeds")->setText("101");
            QApplication::processEvents();
        }
        if (scene=="tool exit") { if(!ux03_routes::runMode(page,"comp")||w.loading()||QFileInfo::exists(log))return 2; QApplication::processEvents(); }
        const auto beforeStatus=page->findChild<QLabel*>("runStatus")->text();
        const auto beforeVisible=start->isVisible(),beforeEnabled=start->isEnabled();
        const auto beforeRect=start->geometry();
        const auto beforeTarget=target->currentText();
        const auto beforeHit=QApplication::widgetAt(start->mapToGlobal(start->rect().center()));
        const auto beforeHitName=beforeHit?beforeHit->objectName():QString("null");
        const auto beforeParent=start->parentWidget()?start->parentWidget()->objectName():QString("null");
        check(scene+" immediately available primary action",beforeVisible&&beforeEnabled&&!beforeRect.isEmpty());
        const bool clicked=mouse(start);
        const bool expected=scene!="disk changed";
        if (expected) (void)QTest::qWaitFor([&]{return !read(log).isEmpty() && start->isEnabled();},2000);
        else QTest::qWait(300);
        const auto args=read(log);
        const auto* execution=page->findChild<QLabel*>("runExecutionSummary");
        const auto outcome=execution?execution->text():QString{};
        qInfo().noquote()<<"launch diagnostics"<<scene<<"clicked"<<clicked<<"before visible/enabled"<<beforeVisible<<beforeEnabled
            <<"rect"<<beforeRect<<"hit"<<beforeHitName<<"parent"<<beforeParent<<"target"<<beforeTarget
            <<"before status"<<beforeStatus<<"after status"<<page->findChild<QLabel*>("runStatus")->text()
            <<"start enabled"<<start->isEnabled()<<"execution visible"<<(execution&&execution->isVisible())<<"outcome"<<outcome<<"args"<<args;

        if (scene=="tool exit") {
            check(scene,clicked && args.count(QFile::encodeName(sim)+"\n")==1 && args.contains("[comp]") &&
                execution && execution->isVisible() && outcome.contains("实际命令 make comp") &&
                outcome.contains("耗时 ") && outcome.contains("退出码 2") && outcome.contains("执行失败"));
            continue;
        }
        if (scene=="direct regress") {
            const auto okReg=clicked && args.count(QFile::encodeName(sim)+"\n")==1 &&
                args.contains("[regress]\n") && read(sim+"/run.trace")=="direct-regression\n";
            if (!okReg) qWarning()<<"direct regress debug:"<<"clicked"<<clicked<<"status"<<page->findChild<QLabel*>("runStatus")->text()<<"args"<<args<<"trace"<<read(sim+"/run.trace");
            check(scene,okReg);
            continue;
        }
        if (expected) {
            check(scene+" frozen identity",execution && execution->isVisible() && outcome.contains("TC tc_sanity") &&
                outcome.contains("seed 0314") && outcome.contains("实际命令 make all") && outcome.contains("开始 ") &&
                outcome.contains("耗时 ") && outcome.contains("未确认仿真通过"));
            QTest::qWait(260);
            check(scene+" frozen elapsed",execution && execution->text()==outcome);
            const auto recipe=read(sim+"/recipe.trace");
            check(scene,clicked && args.count(QFile::encodeName(sim)+"\n")==1 &&
                args.contains("[all]\n") && args.contains("[TC=tc_sanity]\n") && args.contains("[SEED=0314]\n") &&
                recipe=="Makefile\n" &&
                (scene!="edited makefile" || read(sim+"/run.trace")=="changed-recipe\n") &&
                !page->findChild<QCheckBox*>("confirmMakefile"));
        } else {
            const auto status=page->findChild<QLabel*>("runStatus")->text();
            check(scene,args.isEmpty() && status.contains("磁盘版本已变化"));
        }
    }
    return failures?1:0;
}
