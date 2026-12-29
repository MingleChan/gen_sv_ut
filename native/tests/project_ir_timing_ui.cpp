#include "gui/window.hpp"
#include "gui/studio.hpp"
#include <QtWidgets>
#include <QtTest>

int main(int argc,char** argv) {
    qputenv("QT_QPA_PLATFORM","offscreen");
    QApplication app(argc,argv);
    if(argc!=3){qCritical()<<"usage: project_ir_timing_ui PROJECT PNG";return 2;}
    svut::desktop::Window window;window.resize(1360,850);window.show();
    window.openProject(QString::fromUtf8(argv[1]));
    for(int i=0;i<300&&window.loading();++i)QTest::qWait(20);
    if(window.loading()||window.project().isEmpty()){qCritical()<<"project failed to open";return 1;}
    window.selectPageKey("instructions");
    QTest::qWait(60);
    QTableView* table=nullptr;QModelIndex row;
    for(auto candidate:window.findChildren<QTableView*>())if(candidate->isVisible()&&candidate->model())
        for(int r=0;r<candidate->model()->rowCount();++r){
            const auto i=candidate->model()->index(r,0);
            if(i.data().toString()=="EDGE"){table=candidate;row=i;break;}
        }
    if(!table||!row.isValid()){qCritical()<<"instruction row missing in real window";return 1;}
    table->scrollTo(row);app.processEvents();
    QTest::mouseClick(table->viewport(),Qt::LeftButton,Qt::NoModifier,table->visualRect(row).center());
    app.processEvents();
    // The workspace intentionally starts with the timing card collapsed.
    // Exercise the same public expand button as the designer, rather than
    // changing internal state or manufacturing a standalone TimingView.
    auto timing=dynamic_cast<svut::desktop::TimingView*>(window.findChild<QWidget*>("timingView"));
    auto expand=window.findChild<QPushButton*>("configAuxAction");
    if(!timing||!expand||!expand->isVisible()||!expand->isEnabled()){
        qCritical()<<"instruction timing expand action unavailable";return 1;
    }
    if(timing->isVisible()||!expand->text().contains("展开时序图")){
        qCritical()<<"initial timing collapse state wrong";return 1;
    }
    QTest::mouseClick(expand,Qt::LeftButton);
    QTest::qWait(60);
    app.processEvents();
    if(!timing->isVisible()||!expand->text().contains("收起时序图")){
        qCritical()<<"actual timing panel not visible after expand click";return 1;
    }
    const auto text=timing->accessibleDescription();
    if(!text.contains("EDGE")||!text.contains("下降沿")||text.contains("上升沿")){
        qCritical()<<"wrong sampled edge in actual UI"<<text;return 1;
    }
    QTest::mouseClick(timing,Qt::LeftButton,Qt::NoModifier,QPoint(110,44));
    QTest::keyClick(timing,Qt::Key_End);
    app.processEvents();
    if(!timing->accessibleDescription().contains("下降沿")){
        qCritical()<<"edge lost after interaction";return 1;
    }
    if(!window.grab().save(QString::fromUtf8(argv[2]))){qCritical()<<"screenshot failed";return 1;}
    qInfo().noquote()<<"Actual Qt instruction timing:"<<timing->accessibleDescription();
    return 0;
}
