#include "gui/elastic_form.hpp"
#include <QtWidgets>
#include <QTest>
#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>
using svut::desktop::ElasticForm;
namespace {
void check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
template<class T>T* find(QWidget& host,const char* name){
    auto* p=host.findChild<T*>(QString::fromLatin1(name));
    if(!p)throw std::runtime_error(std::string("missing real form control: ")+name);
    return p;
}
void reveal(QWidget& form,QWidget* w,const QPoint& local){
    if(auto* scroll=form.findChild<QScrollArea*>();scroll&&scroll->isAncestorOf(w)){
        scroll->ensureWidgetVisible(w,8,8);
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        auto* viewport=scroll->viewport();
        // Qt ensureWidgetVisible may leave only a few pixels of a wide
        // newly-expanded widget showing. Move the real scrollbar by the
        // exact viewport-relative center delta before the visible click.
        auto point=viewport->mapFromGlobal(w->mapToGlobal(local));
        auto v=viewport->rect();
        if(point.y()<v.top()||point.y()>v.bottom()){
            auto* bar=scroll->verticalScrollBar();
            if(!bar->isEnabled()||bar->maximum()<=bar->minimum())
                qWarning()<<"P06 vertical target outside actual viewport"<<w->objectName()<<point<<v<<w->visibleRegion();
            check(bar->isEnabled()&&bar->maximum()>bar->minimum(),"clipped control has no reachable vertical scroll");
            bar->setValue(bar->value()+point.y()-v.center().y());
        }
        point=viewport->mapFromGlobal(w->mapToGlobal(local));
        // The indicator can legitimately sit near the left edge with
        // no horizontal scrolling. Only an actually outside point needs
        // adjustment; the subsequent true visibleRegion/widgetAt gate is
        // still mandatory.
        if(point.x()<v.left()||point.x()>v.right()){
            auto* bar=scroll->horizontalScrollBar();
            if(!bar->isEnabled()||bar->maximum()<=bar->minimum())
                qWarning()<<"P06 horizontal target outside actual viewport"<<w->objectName()<<point<<v<<w->visibleRegion();
            check(bar->isEnabled()&&bar->maximum()>bar->minimum(),"clipped control has no reachable horizontal scroll");
            bar->setValue(bar->value()+point.x()-v.center().x());
        }
    }
    QTest::qWait(25);
}
void hit(QWidget& form,QWidget* w){
    reveal(form,w,w->rect().center());
    check(w->isVisible()&&w->isEnabled()&&w->visibleRegion().contains(w->rect().center()),"real control center hidden/disabled");
    const auto at=w->mapToGlobal(w->rect().center());const auto* hit=QApplication::widgetAt(at);
    if(!hit||(hit!=w&&!w->isAncestorOf(hit))){
        qWarning()<<"P06 form hit failure"<<w->objectName()<<w->metaObject()->className()
                  <<"rect"<<w->rect()<<"global_center"<<at<<"visible_region"<<w->visibleRegion()
                  <<"actual_hit"<<(hit?hit->objectName():QString("<none>"))
                  <<"hit_class"<<(hit?hit->metaObject()->className():"<none>")
                  <<"form_rect"<<form.geometry()<<"screen"<<QApplication::primaryScreen()->availableGeometry();
        if(auto* scroll=form.findChild<QScrollArea*>())qWarning()<<"viewport"<<scroll->viewport()->geometry()
           <<"viewport_global"<<scroll->viewport()->mapToGlobal(QPoint(0,0))
           <<"hbar"<<scroll->horizontalScrollBar()->value()<<scroll->horizontalScrollBar()->maximum()
           <<"vbar"<<scroll->verticalScrollBar()->value()<<scroll->verticalScrollBar()->maximum();
        if(qEnvironmentVariableIsSet("SVUT_P06_SHOT"))form.grab().save(qEnvironmentVariable("SVUT_P06_SHOT")+".failure.png");
    }
    check(hit&&(hit==w||w->isAncestorOf(hit)),"real control mouse point obstructed");
    QTest::mouseClick(w,Qt::LeftButton);
}
void toggle(QWidget& form,QCheckBox* checkBox){
    QStyleOptionButton option;option.initFrom(checkBox);
    const auto point=checkBox->style()->subElementRect(QStyle::SE_CheckBoxIndicator,&option,checkBox).center();
    reveal(form,checkBox,point);
    auto* target=QApplication::widgetAt(checkBox->mapToGlobal(point));
    check(checkBox->isVisible()&&checkBox->isEnabled()&&checkBox->visibleRegion().contains(point)&&
          target&&(target==checkBox||checkBox->isAncestorOf(target)),"real witness checkbox indicator obstructed");
    const bool before=checkBox->isChecked();QTest::mouseClick(checkBox,Qt::LeftButton,Qt::NoModifier,point);
    check(checkBox->isChecked()!=before,"actual visible indicator click did not toggle witness");
}
void choose(QWidget& form,QComboBox* box,const QString& item){
    const auto i=box->findData(item);check(i>=0,"missing ID-order mode/policy");
    reveal(form,box,box->rect().center());
    check(box->isVisible()&&box->isEnabled()&&box->visibleRegion().contains(box->rect().center()),"combo center not reachable");
    box->setFocus(Qt::TabFocusReason);QTest::keyClick(box,Qt::Key_Home);
    for(int k=0;k<i;++k)QTest::keyClick(box,Qt::Key_Down);
    check(box->currentData().toString()==item,"real combo keyboard selection failed");
}
void fill(QWidget& form,const char* name,const char* value){
    auto* p=find<QLineEdit>(form,name);hit(form,p);QTest::keyClick(p,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(p,value);check(p->text()==QString::fromLatin1(value),"form value entry failed");
}
void write(const QString& path,const QByteArray& data){
    QFile f(path);check(f.open(QIODevice::WriteOnly)&&f.write(data)==data.size(),"fixture write failed");
}
QJsonObject create(const QString& cli,const QString& rtl,const QString& project,const QString& conf){
    QProcess p;p.setProgram(cli);p.setArguments({"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n","--elastic",conf});
    p.start();check(p.waitForFinished(15000),"actual canonical CLI timeout");
    if(p.exitCode()!=0)std::cerr<<p.readAllStandardError().toStdString();
    check(p.exitCode()==0&&p.exitStatus()==QProcess::NormalExit,"actual canonical CLI refused valid form declaration");
    const auto doc=QJsonDocument::fromJson(p.readAllStandardOutput()).object();check(!doc.isEmpty(),"actual canonical JSON missing");return doc;
}
}
int main(int argc,char** argv)try{
    QApplication app(argc,argv);check(argc==2,"absolute CLI argument required");
    QTemporaryDir temp;check(temp.isValid(),"temp storage unavailable");
    const QString cli=QFileInfo(QString::fromLocal8Bit(argv[1])).absoluteFilePath();
    ElasticForm form;const auto area=QApplication::primaryScreen()->availableGeometry();
    form.move(area.topLeft()+QPoint(10,10));form.resize(std::min(730,area.width()-20),std::min(650,area.height()-35));form.show();
    QTest::qWait(50);
    auto* mode=find<QComboBox>(form,"newProjectProtocolMode");
    check(mode->currentData().toString()=="fixed_latency","legacy default changed");
    choose(form,mode,"id_ordered");QTest::qWait(50);
    const QString project=temp.filePath("project");
    check(!form.problem().isEmpty()&&!QFileInfo::exists(project),"unbound ID mode not blocked");
    fill(form,"p08_request_valid","req_valid");fill(form,"p08_request_ready","req_ready");
    fill(form,"p08_response_valid","rsp_valid");fill(form,"p08_response_ready","rsp_ready");
    fill(form,"p08_request_payload","req_data");fill(form,"p08_response_payload","rsp_data");
    check(!form.problem().isEmpty(),"ID-only missing physical IDs accepted");
    fill(form,"p06_request_id","req_id");fill(form,"p06_response_id","rsp_id");fill(form,"p08_flush","flush");
    auto* witness=find<QCheckBox>(form,"p06_witness");auto* policy=find<QComboBox>(form,"p06_reuse");
    auto* depth=find<QSpinBox>(form,"p06_same_id_depth");auto* note=find<QLabel>(form,"p08_identity_note");
    check(!witness->isChecked()&&form.problem().isEmpty(),"ID-only configuration unavailable");
    check(note->text().contains("相同")&&note->text().contains("不能"),"ID-only equal-payload limitation hidden");
    check(!find<QLineEdit>(form,"p08_request_seq")->isVisible(),"witness fields exposed in ID-only mode");
    const auto idOnly=form.declaration();
    check(idOnly["mode"]=="id_ordered"&&idOnly["request_id"]=="req_id"&&idOnly["response_id"]=="rsp_id"&&
          !idOnly.contains("request_seq"),"ID-only declaration silently invented witness");
    toggle(form,witness);
    check(witness->isChecked()&&!form.problem().isEmpty(),"enabled unbound witness accepted");
    // Even a bypassed UI readiness guard cannot downgrade explicit
    // incomplete witness to a valid ID-only canonical declaration.
    auto incomplete=form.declaration();
    check(incomplete.contains("request_seq")&&incomplete["request_seq"].toString().isEmpty()&&
          incomplete.contains("response_epoch"),"partial witness could silently downgrade to ID-only");
    fill(form,"p08_request_epoch","req_epoch");fill(form,"p08_request_seq","req_seq");
    fill(form,"p08_response_epoch","rsp_epoch");
    check(!form.problem().isEmpty(),"partly populated physical witness accepted");
    fill(form,"p08_response_seq","rsp_seq");check(form.problem().isEmpty(),"four explicit witness fields refused");
    choose(form,policy,"exclusive");
    check(depth->value()==1&&!depth->isEnabled(),"exclusive ID policy must lock depth one");
    choose(form,policy,"ordered_reuse");
    check(depth->isEnabled(),"ordered reuse depth not editable");
    depth->setValue(2);
    const auto actual=form.declaration();
    check(actual["reuse"]=="ordered_reuse"&&actual["same_id_depth"].toInt()==2&&actual["request_seq"]=="req_seq"&&
          actual["response_epoch"]=="rsp_epoch"&&!actual.contains("kill"),"actual ID witness policy declaration incorrect");
    auto conf=temp.filePath("protocol.json"),rtl=temp.filePath("id_echo.sv");
    write(conf,QJsonDocument(actual).toJson());
    write(rtl,R"sv(module id_echo(input logic clk,rst_n,flush,req_valid,rsp_ready,output logic req_ready,rsp_valid,
 input logic[1:0] req_id,output logic[1:0] rsp_id,input logic[7:0] req_data,output logic[7:0] rsp_data,
 input logic[63:0] req_epoch,req_seq,output logic[63:0] rsp_epoch,rsp_seq);
 assign req_ready=rsp_ready;assign rsp_valid=req_valid;assign rsp_data=req_data;assign rsp_id=req_id;
 assign rsp_epoch=req_epoch;assign rsp_seq=req_seq;
endmodule
)sv");
    const auto doc=create(cli,rtl,project,conf);
    const auto channels=doc["channels"].toArray();check(channels.size()==1,"form created multiple managed channels");
    const auto c=channels[0].toObject(),protocol=c["protocol"].toObject();
    QMap<QString,QString> ids;for(const auto& x:doc["ports"].toArray()){
        const auto pin=x.toObject();ids[pin["name"].toString()]=pin["id"].toString();
    }
    for(const auto& key:{"request_id","response_id","request_epoch","request_seq","response_epoch","response_seq"})
        check(protocol[key]==ids[actual[key].toString()],"actual form/CLI physical identity differs");
    check(protocol["same_id_depth"]==actual["same_id_depth"]&&protocol["reuse"]==actual["reuse"],"actual form/CLI policy differs");
    check(doc["obligations"].toArray().size()==1,"ID role polluted independent response obligation denominator");
    if(qEnvironmentVariableIsSet("SVUT_P06_SHOT"))form.grab().save(qEnvironmentVariable("SVUT_P06_SHOT"));
    toggle(form,witness);check(!witness->isChecked()&&!form.declaration().contains("request_epoch"),"hidden witness retained in ID-only declaration");
    choose(form,mode,"ordered_untagged");
    const auto old=form.declaration();check(!old.contains("request_id")&&!old.contains("reuse")&&!old.contains("same_id_depth"),"new ID keys leaked to legacy mode");
    std::cout<<"P06 actual nonmodal form, ID-only limit, four-wire witness, exclusive depth, real canonical CLI parity PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
