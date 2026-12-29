#include "gui/window.hpp"
#include <QtWidgets>
#include <QtTest>
#include <cstdio>
using namespace svut::desktop;
int main(int argc,char**argv){
    QTemporaryDir tmp;if(!tmp.isValid()||argc!=3)return 2;
    qputenv("HOME",QFile::encodeName(tmp.path()));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("cfg")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
    QApplication app(argc,argv);
    Window w;w.resize(1600,930);w.show();if(!QTest::qWaitForWindowExposed(&w))return 2;
    QFile routes(argv[2]);if(!routes.open(QIODevice::ReadOnly))return 2;
    const auto rows=QString::fromUtf8(routes.readAll()).trimmed().split('\n').mid(1);
    int bad=0,total=0;
    QTimer::singleShot(80,&w,[&]{
        auto* p=w.findChild<QDialog*>("commandPalette");
        if(!p){++bad;return;}
        auto* input=p->findChild<QLineEdit*>("commandPaletteInput");auto* list=p->findChild<QListWidget*>("commandPaletteList");
        if(!input||!list){++bad;p->reject();return;}
        for(int i=0;i<14;++i){
            const auto parts=rows.at(i).split('|');const auto wanted=parts.at(1);
            const QStringList queries={parts.at(0),parts.at(2)};
            for(const auto& query:queries){
                input->setFocus();QTest::keyClick(input,Qt::Key_A,Qt::ControlModifier);
                QApplication::clipboard()->setText(query);QTest::keyClick(input,Qt::Key_V,Qt::ControlModifier);
                auto* first=list->count()?list->item(0):nullptr;
                QString id=first?first->data(Qt::UserRole+1).toString():"";
                const bool ok=first&&id==wanted&&input->text()==query;
                ++total;bad+=!ok;
                const auto msg=QStringList{wanted,query,QString::number(list->count()),first?first->text():"(absent)",ok?"match":"miss"}.join('\t').toUtf8();
                puts(msg.constData());
            }
        }
        QTest::keyClick(input,Qt::Key_Escape);
    });
    w.activateWindow();QTest::qWait(50);QTest::keyClick(&w,Qt::Key_K,Qt::ControlModifier);
    fprintf(stdout,"queries=%d misses=%d\n",total,bad);return bad||total!=28?1:0;
}
