#include "gui/window.hpp"
#include <QtWidgets>
#include <QTest>

#define CHECK(c) do { if (!(c)) { qCritical()<<__LINE__<<#c; return 1; } } while(false)

int main(int argc,char** argv) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    QTemporaryDir tmp;
    CHECK(tmp.isValid() && argc==2);
    const auto source=tmp.filePath("简易 DUT.sv");
    const auto root=tmp.filePath("ut 例子");
    CHECK(QFile::copy(argv[1],source));
    svut::desktop::Window window;
    window.show();
    auto menu=window.findChild<QPushButton*>("projectTools")->menu();
    auto find=[&](QString title)->QAction* {
        for (auto action:menu->actions()) if (action->text().contains(title)) return action;
        return nullptr;
    };
    CHECK(find("新建") && find("搜索") && find("Makefile"));
    // Drive the real file chooser and the production generation command.
    QTimer timer;
    int step=0;
    QObject::connect(&timer,&QTimer::timeout,&window,[&]{
        auto modal=app.activeModalWidget();
        if (!modal) return;
        if (!step) {
            auto chooser=qobject_cast<QFileDialog*>(modal);
            if (!chooser) return;
            ++step;
            chooser->setDirectory(tmp.path());
            auto input=chooser->findChild<QLineEdit*>("fileNameEdit");
            if (!input) return chooser->reject();
            input->setText(QFileInfo(source).fileName());
            QMetaObject::invokeMethod(chooser,"accept",Qt::QueuedConnection);
        } else if (step==1 && modal->windowTitle().contains("生成工程")) {
            auto paths=modal->findChildren<QLineEdit*>();
            if (paths.size()!=3) return;
            ++step;
            paths.last()->setText(root);
            modal->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        } else if (auto warning=qobject_cast<QMessageBox*>(modal)) {
            qWarning()<<warning->text();
            warning->reject();
        }
    });
    QTimer::singleShot(10000,&timer,[&]{
        if (timer.isActive()) {
            qWarning()<<"Generation failed at step"<<step;
            if (auto modal=app.activeModalWidget()) modal->close();
        }
    });
    timer.start(40);
    find("新建")->trigger();
    timer.stop();
    CHECK(step==2 && QTest::qWaitFor([&]{return !window.loading();},10000));
    CHECK(window.project()==root && QFileInfo::exists(root+"/.ut-state.json"));
    find("复制工程路径")->trigger();
    CHECK(QApplication::clipboard()->text()==root);
    find("复制生成命令")->trigger();
    CHECK(QApplication::clipboard()->text().contains("increment"));
    bool found=false;
    QTimer::singleShot(0,[&]{
        auto dialog=qobject_cast<QDialog*>(app.activeModalWidget());
        if (!dialog) return;
        auto query=dialog->findChild<QLineEdit*>();
        auto hits=dialog->findChild<QListWidget*>();
        query->setText("module increment");
        QTest::keyClick(query,Qt::Key_Return);
        found=QTest::qWaitFor([&]{return hits->count()>0;},5000);
        dialog->reject();
    });
    find("搜索")->trigger();
    CHECK(found);
    QTimer::singleShot(0,[&]{
        auto dialog=qobject_cast<QDialog*>(app.activeModalWidget());
        if (!dialog) return;
        dialog->findChild<QPlainTextEdit*>()->appendPlainText("# edited from studio");
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
    });
    find("Makefile")->trigger();
    QFile file(root+"/sim/Makefile");
    CHECK(file.open(QIODevice::ReadOnly) && file.readAll().contains("# edited from studio"));
    CHECK(window.close());
    return 0;
}
