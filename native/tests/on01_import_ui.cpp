#include "on01_review_path.hpp"
#include "gui/window.hpp"
#include <QtWidgets>
#include <QCryptographicHash>
#include <QScopedValueRollback>
#include <QtTest>
#include <functional>
#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

// ON01: inspect editable and actual on-disk state, never drive a hidden
// implementation, generate the DUT project with the CLI, or invent a result.
namespace {
using svut::desktop::Window;
#define CHECK(x) do { if(!(x)) qFatal("ON01 actual import line %d: %s",__LINE__,#x); } while(false)
QString evidence;

QByteArray read(const QString& path){
    QFile f(path);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();
}
void write(const QString& path,const QByteArray& data){
    QFile f(path);CHECK(f.open(QIODevice::WriteOnly|QIODevice::Truncate));CHECK(f.write(data)==data.size());CHECK(f.flush());
}
QMap<QString,QByteArray> fingerprint(const QString& root){
    QMap<QString,QByteArray> result;
    QDirIterator files(root,QDir::Files|QDir::Hidden|QDir::NoSymLinks,QDirIterator::Subdirectories);
    while(files.hasNext()){
        const auto file=files.next();
        result.insert(QDir(root).relativeFilePath(file),QCryptographicHash::hash(read(file),QCryptographicHash::Sha256).toHex());
    }
    return result;
}
void save(const QString& name,QWidget* surface){
    if(evidence.isEmpty())return;
    CHECK(surface&&surface->isVisible());
    CHECK(surface->grab().save(QDir(evidence).filePath(name+".png")));
}
void saveJson(const QString& name,const QJsonObject& doc){
    if(!evidence.isEmpty())write(QDir(evidence).filePath(name+".json"),QJsonDocument(doc).toJson(QJsonDocument::Indented));
}
template<class T>T* field(QWidget* parent,const char* id){
    auto* found=parent->findChild<T*>(id);CHECK(found);return found;
}
void click(QWidget* control){CHECK(ux02_routes::mouse(control));}
void text(QLineEdit* input,const QString& value){
    CHECK(input&&!input->isReadOnly());click(input);
    QTest::keyClick(input,Qt::Key_A,Qt::ControlModifier);
    QApplication::clipboard()->setText(value);
    QTest::keyClick(input,Qt::Key_V,Qt::ControlModifier);CHECK(input->text()==value);
}
QString status(QWidget* form){
    QStringList text;
    for(const auto& key:{"newProjectStatus","newProjectImportSummary"})
        if(auto* label=form->findChild<QLabel*>(key);label&&label->isVisible())text<<label->text();
    return text.join("\n");
}
bool reason(QWidget* form,const QStringList& words){
    const auto value=status(form);
    for(const auto& word:words)if(value.contains(word,Qt::CaseInsensitive))return true;
    return false;
}
QAbstractButton* create(QWidget* form){
    auto* buttons=form->findChild<QDialogButtonBox*>();CHECK(buttons);
    return buttons->button(QDialogButtonBox::Ok);
}
QJsonObject visibleReport(QWidget* form){
    auto* summary=field<QLabel>(form,"newProjectImportSummary");CHECK(summary->isVisible());
    auto* more=field<QToolButton>(form,"newProjectImportDetailsToggle");
    auto* details=field<QPlainTextEdit>(form,"newProjectImportDetails");
    if(!details->isVisible())click(more);
    CHECK(QTest::qWaitFor([&]{return details->isVisible()&&details->isReadOnly()&&!details->toPlainText().isEmpty();},10000));
    // Verify the actual visible information, not a hidden copy of the
    // inspect result in QWidget dynamic properties or test-only adapters.
    for(auto* p=details->parentWidget();p;p=p->parentWidget())if(auto* scroll=qobject_cast<QScrollArea*>(p))scroll->ensureWidgetVisible(details);
    QTest::qWait(60);CHECK(!details->visibleRegion().isEmpty());
    QJsonParseError parse;const auto doc=QJsonDocument::fromJson(details->toPlainText().toUtf8(),&parse);
    CHECK(parse.error==QJsonParseError::NoError&&doc.isObject());
    CHECK(doc.object().value("schema")=="svut.import.v1");return doc.object();
}
void waitReport(QWidget* form,bool ready,const QString& output={}){
    const bool observed=QTest::qWaitFor([&]{
        auto* details=form->findChild<QPlainTextEdit*>("newProjectImportDetails");
        if(!details)return false;
        auto j=QJsonDocument::fromJson(details->toPlainText().toUtf8()).object();
        return j.value("schema")=="svut.import.v1"&&j.value("ready").isBool()&&j.value("ready").toBool()==ready&&
            (output.isEmpty()||j["output"].toObject()["path"].toString()==output);
    },15000);
    if(!observed){
        qCritical()<<"ON01 expected visible-review data unavailable"<<status(form)<<"wanted ready"<<ready<<output;
        save("ON01-review-wait-failed",form);
    }
    CHECK(observed);
}
void readableStatus(QDialog* form,const QString& name,const QStringList& required){
    auto* label=field<QLabel>(form,"newProjectStatus");
    auto* buttons=form->findChild<QDialogButtonBox*>();CHECK(buttons&&label->isVisible());
    CHECK(QTest::qWaitFor([&]{
        const auto content=label->contentsRect();
        const int textHeight=label->heightForWidth(label->width());
        const QRect visible=label->visibleRegion().boundingRect();
        return textHeight>0&&content.height()>=textHeight&&visible.contains(content)&&
            !QRect(label->mapToGlobal(content.topLeft()),content.size()).intersects(
                QRect(buttons->mapToGlobal(QPoint(0,0)),buttons->size()));
    },1000)||([&]{
        qCritical()<<"ON01 actual error rendering clipped"<<label->text()<<label->size()
                   <<label->heightForWidth(label->width())<<label->visibleRegion().boundingRect();
        save(name+"-clipped",form);return false;
    }()));
    for(const auto& value:required)CHECK(label->text().contains(value));
    save(name,form);
}
void recheck(QWidget* form){
    click(field<QPushButton>(form,"newProjectRecheck"));
}
void foldOpen(QWidget* form){
    auto* toggle=field<QToolButton>(form,"newProjectAdvancedToggle");
    if(!toggle->isChecked())click(toggle);
    CHECK(toggle->isChecked()&&field<QLineEdit>(form,"newProjectClock")->isVisible());
}
void confirmBlocked(QDialog* form,const QString& destination,const QStringList& why){
    auto* ok=create(form);CHECK(ok);
    if(ok->isEnabled())click(ok);
    CHECK(QTest::qWaitFor([&]{return form->isVisible()&&!QFileInfo::exists(destination)&&reason(form,why);},12000));
}
void confirmReady(QDialog* form){
    auto* ok=create(form);CHECK(ok&&QTest::qWaitFor([&]{return ok->isVisible()&&ok->isEnabled();},15000));
    click(ok);
}

// Add one genuinely referenced helper unit in the two-layer copy, without
// changing the saturated datapath. This makes compilation order observable
// across two RTL sources, not trivial from a singleton "source_order".
struct Fixture{
    const QString dir,rootList,leaf,helper,rtl;
    Fixture(const QString& base,const QString& fixture,bool dual=false,bool missing=false):
        dir(base),rootList(dir+"/top.f"),leaf(dir+"/rtl/inputs.f"),
        helper(dir+"/rtl/on01_helper.sv"),rtl(dir+"/rtl/sat_add13.sv"){
        CHECK(QDir().mkpath(dir+"/rtl"));
        const auto list=read(fixture+"/top.f");CHECK(list.trimmed()=="-f rtl/inputs.f");write(rootList,list);
        const auto old=read(fixture+"/rtl/inputs.f");CHECK(old.trimmed()=="rtl/sat_add13.sv");
        write(leaf,"rtl/on01_helper.sv\n"+QByteArray(missing?"rtl/missing.sv\n":"rtl/sat_add13.sv\n"));
        write(helper,"module on01_helper; endmodule\n");
        auto dut=read(fixture+"/rtl/sat_add13.sv");
        CHECK(dut.count("endmodule")==1);
        dut.replace("endmodule","    on01_helper helper_inst();\nendmodule");
        if(dual){
            CHECK(dut.count("input logic clk,")==1&&dut.count("posedge clk or negedge rst_n")==1);
            dut.replace("input logic clk,","input logic clk_a, clk_b,");
            dut.replace("posedge clk or negedge rst_n","negedge clk_b or negedge rst_n");
        }
        write(rtl,dut);
    }
    QString repairMissing() const {
        const auto corrected=dir+"/rtl/missing.sv";CHECK(!QFileInfo::exists(corrected)&&QFile::copy(rtl,corrected));return corrected;
    }
};
void checkVisibleBindings(const QJsonObject& report,const Fixture& fixture,const QString& actualDut){
    CHECK(report.value("ready").toBool()&&report["review_digest"].toString().size()==64);
    const auto top=report["top"].toObject();CHECK(top["selected"]=="sat_add13"&&!top["requires_confirmation"].toBool());
    CHECK(report["source_order"].toArray()==QJsonArray({QFileInfo(fixture.helper).canonicalFilePath(),QFileInfo(actualDut).canonicalFilePath()}));
    QMap<QString,QJsonObject> sources;
    for(const auto& row:report["inputs"].toArray())sources.insert(row.toObject()["path"].toString(),row.toObject());
    for(const auto& path:{fixture.rootList,fixture.leaf,fixture.helper,actualDut})
        CHECK(sources[QFileInfo(path).canonicalFilePath()]["sha256"].toString().size()==64);
    const auto fromRoot=sources[QFileInfo(fixture.leaf).canonicalFilePath()]["origin"].toObject();
    const auto helperOrigin=sources[QFileInfo(fixture.helper).canonicalFilePath()]["origin"].toObject();
    const auto dutOrigin=sources[QFileInfo(actualDut).canonicalFilePath()]["origin"].toObject();
    CHECK(fromRoot["file"]==QFileInfo(fixture.rootList).canonicalFilePath()&&fromRoot["line"]==1);
    CHECK(helperOrigin["file"]==QFileInfo(fixture.leaf).canonicalFilePath()&&helperOrigin["line"]==1);
    CHECK(dutOrigin["file"]==QFileInfo(fixture.leaf).canonicalFilePath()&&dutOrigin["line"]==2);
    const auto binding=report["binding"].toObject();
    CHECK(binding["report"]=="svut.bind.v1");
    const auto clock=binding["clock"].toObject(),reset=binding["reset"].toObject();
    CHECK(!clock["requires_confirmation"].toBool()&&!reset["requires_confirmation"].toBool());
    CHECK(reset["selected"].toObject()["port"]=="rst_n"&&reset["selected"].toObject()["polarity"]=="low");
    QMap<QString,QJsonObject> pins;
    for(const auto& p:binding["ports"].toArray())pins.insert(p.toObject()["name"].toString(),p.toObject());
    CHECK(pins["a"]["width"]==13&&pins["b"]["width"]==13&&pins["result"]["width"]==13);
    CHECK(pins["a"]["direction"]=="input"&&pins["result"]["direction"]=="output");
    CHECK(pins["in_valid"]["role"]=="valid"&&pins["in_valid"]["channel"]=="in");
    CHECK(pins["out_valid"]["role"]=="valid"&&pins["out_valid"]["channel"]=="out");
}
QJsonObject checkDisk(const QString& project,const Fixture& source,const QString& actualDut,const QString& clock="clk",const QString& edge="posedge"){
    const auto ir=QJsonDocument::fromJson(read(project+"/svut.project.json")).object();
    CHECK(ir["schema"]=="svut.project.v1"&&ir["dut"].toObject()["module"]=="sat_add13");
    const auto clocks=ir["clock_domains"].toArray(),resets=ir["resets"].toArray();
    CHECK(clocks.size()==1&&resets.size()==1);
    const auto c=clocks[0].toObject(),r=resets[0].toObject();
    CHECK(c["name"]==clock&&c["edge"]==edge&&c["virtual"]==false&&r["name"]=="rst_n"&&r["polarity"]=="low"&&r["virtual"]==false);
    QMap<QString,QJsonObject> pins;
    for(const auto& p:ir["ports"].toArray())pins.insert(p.toObject()["name"].toString(),p.toObject());
    CHECK(c["port_id"]==pins[clock]["id"]&&r["port_id"]==pins["rst_n"]["id"]);
    for(auto key:{"a","b","result"}){
        auto width=pins[key]["width"].toObject();CHECK(width["state"]=="RESOLVED"&&width["bits"]==13);
        CHECK(pins[key]["declaration"].toString().contains("signed"));
    }
    QMap<QString,QString> paths;QSet<QString> fileLists;
    for(const auto& p:ir["sources"].toArray()){
        const auto o=p.toObject();const auto path=QFileInfo(o["path"].toString()).canonicalFilePath();
        paths.insert(o["id"].toString(),path);
        if(o["kind"]=="rtl"||o["kind"]=="filelist"){
            CHECK(ir["ownership"].toObject()[o["id"].toString()].toObject()["kind"]=="external");
            CHECK(QCryptographicHash::hash(read(path),QCryptographicHash::Sha256).toHex()==o["sha256"].toString().toLatin1());
            if(o["kind"]=="filelist")fileLists.insert(path);
        }
    }
    const auto order=ir["dut"].toObject()["source_order"].toArray();
    CHECK(order.size()==2&&paths[order[0].toString()]==QFileInfo(source.helper).canonicalFilePath()&&
        paths[order[1].toString()]==QFileInfo(actualDut).canonicalFilePath());
    CHECK(fileLists.contains(QFileInfo(source.rootList).canonicalFilePath())&&fileLists.contains(QFileInfo(source.leaf).canonicalFilePath()));
    CHECK(read(project+"/rtl/rtl.f").contains("on01_helper.sv")&&read(project+"/rtl/rtl.f").contains(QFileInfo(actualDut).fileName().toUtf8()));
    CHECK(QFileInfo::exists(project+"/.ut-state.json"));return ir;
}

void driveImport(Window& window,const QString& source,const QString& target,const std::function<void(QDialog*)>& operations){
    window.resize(1360,900);window.show();CHECK(QTest::qWaitForWindowExposed(&window));
    bool chooser=false,form=false,driving=false;
    QTimer timer;timer.setInterval(35);QElapsedTimer elapsed;elapsed.start();
    QObject::connect(&timer,&QTimer::timeout,&window,[&]{
        if(driving)return;
        QScopedValueRollback<bool> guard(driving,true);
        auto* modal=QApplication::activeModalWidget();
        if(elapsed.elapsed()>35000)qFatal("ON01 timed out import %s",qPrintable(source));
        if(!chooser){
            if(auto* picker=qobject_cast<QFileDialog*>(modal);picker&&picker->isVisible()){
                text(field<QLineEdit>(picker,"fileNameEdit"),source);chooser=true;QTest::keyClick(picker->findChild<QLineEdit*>("fileNameEdit"),Qt::Key_Return);
            }return;
        }
        if(!form&&modal&&modal->objectName()=="newProjectSetup"){
            form=true;auto* dialog=qobject_cast<QDialog*>(modal);CHECK(dialog);CHECK(QTest::qWaitForWindowExposed(dialog));
            operations(dialog);return;
        }
        if(auto* warning=qobject_cast<QMessageBox*>(modal))
            qFatal("ON01 unexpected modal instead of preserving input: %s",qPrintable(warning->text()));
    });
    timer.start();click(field<QPushButton>(&window,"overviewCreate"));
    CHECK(chooser&&form);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==target;},18000));
    timer.stop();
}
void reopen(const QString& target,const QByteArray& before,const QString& shot){
    Window window;window.resize(1360,900);window.show();CHECK(QTest::qWaitForWindowExposed(&window));
    bool selected=false;QTimer timer;timer.setInterval(30);QElapsedTimer elapsed;elapsed.start();
    QObject::connect(&timer,&QTimer::timeout,&window,[&]{
        if(elapsed.elapsed()>30000)qFatal("ON01 actual reopen timeout");
        if(selected)return;
        if(auto* d=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());d&&d->isVisible()){
            text(field<QLineEdit>(d,"fileNameEdit"),target);selected=true;QTest::keyClick(d->findChild<QLineEdit*>("fileNameEdit"),Qt::Key_Return);
        }
    });
    timer.start();click(field<QPushButton>(&window,"overviewOpen"));
    CHECK(selected&&QTest::qWaitFor([&]{return !window.loading()&&window.project()==target;},15000));timer.stop();
    CHECK(read(target+"/svut.project.json")==before);
    save(shot,&window);
}
void normal(const QString& base,const QString& templateDir){
    Fixture f(base+"/normal",templateDir);const auto before=fingerprint(f.dir);
    const auto target=base+"/normal-out";
    {
        Window window;
        driveImport(window,f.rootList,target,[&](QDialog* form){
            // Automatic first preflight is visible without filling binding fields.
            waitReport(form,true);auto inferred=visibleReport(form);checkVisibleBindings(inferred,f,f.rtl);
            text(field<QLineEdit>(form,"newProjectPath"),target);recheck(form);
            waitReport(form,true,target);auto report=visibleReport(form);
            checkVisibleBindings(report,f,f.rtl);
            CHECK(report["binding"].toObject()["clock"].toObject()["selected"].toObject()["port"]=="clk");
            CHECK(status(form).contains("未检查")||status(form).contains("未验证")||status(form).contains("不作正式签核"));
            save("ON01-normal-review",form);saveJson("ON01-normal-review",report);
            confirmReady(form);
        });
        auto doc=checkDisk(target,f,f.rtl);saveJson("ON01-normal-ir",doc);save("ON01-normal-created",&window);
    }
    reopen(target,read(target+"/svut.project.json"),"ON01-normal-reopened");
    CHECK(fingerprint(f.dir)==before);qInfo()<<"ON01 actual F2 two-layer/two-source create and reopen PASS";
}
void ambiguous(const QString& base,const QString& templateDir){
    Fixture f(base+"/dual",templateDir,true);const auto before=fingerprint(f.dir);const auto target=base+"/dual-out";
    {
        Window window;
        driveImport(window,f.rootList,target,[&](QDialog* form){
            text(field<QLineEdit>(form,"newProjectPath"),target);recheck(form);
            waitReport(form,false,target);auto report=visibleReport(form);
            auto clock=report["binding"].toObject()["clock"].toObject();
            CHECK(clock["status"]=="ambiguous"&&clock["requires_confirmation"]==true&&clock["selected"].isNull());
            QSet<QString> candidates;
            for(const auto& c:clock["candidates"].toArray())candidates.insert(c.toObject()["port"].toString());
            CHECK(candidates.contains("clk_a")&&candidates.contains("clk_b"));
            confirmBlocked(form,target,{"确认","多候选","歧义","选择","ambiguous"});
            save("ON01-dual-blocked",form);saveJson("ON01-dual-blocked",report);
            foldOpen(form);
            CHECK(on01_routes::chooseCandidate(field<QComboBox>(form,"newProjectClockCandidates"),"clk_b"));
            CHECK(field<QLineEdit>(form,"newProjectClock")->text()=="clk_b");
            auto* edge=field<QComboBox>(form,"newProjectEdge");
            CHECK(on01_routes::chooseCandidate(edge,"negedge",false)&&edge->currentText()=="negedge");
            recheck(form);waitReport(form,true,target);auto selected=visibleReport(form);
            CHECK(selected["binding"].toObject()["clock"].toObject()["selected"].toObject()["port"]=="clk_b");
            confirmReady(form);
        });
        saveJson("ON01-dual-ir",checkDisk(target,f,f.rtl,"clk_b","negedge"));
    }
    reopen(target,read(target+"/svut.project.json"),"ON01-dual-reopened");
    CHECK(fingerprint(f.dir)==before);qInfo()<<"ON01 actual dual-clock explicit binding PASS";
}
void missing(const QString& base,const QString& templateDir){
    // Real offline projects can have deeply nested RTL trees. Repeated
    // absolute-filelist provenance must not truncate the actionable leaf.
    QString deep=base+"/missing";
    for(int i=0;i<8;++i)deep+=QString("/long_execution_project_dir_%1_abcdefghijklmnopqrstuvwxyz").arg(i);
    Fixture f(deep,templateDir,false,true);QString corrected;QMap<QString,QByteArray> before;
    const auto original=fingerprint(f.dir);const auto target=base+"/missing-out";
    Window window;
    driveImport(window,f.rootList,target,[&](QDialog* form){
        text(field<QLineEdit>(form,"newProjectPath"),target);
        CHECK(QTest::qWaitFor([&]{return status(form).contains("inputs.f:2")&&status(form).contains("missing.sv");},15000)||
            ([&]{save("ON01-missing-provenance-truncated",form);qCritical()<<status(form);return false;}()));
        confirmBlocked(form,target,{"missing.sv"});
        CHECK(fingerprint(f.dir)==original&&field<QLineEdit>(form,"newProjectPath")->text()==target);
        readableStatus(form,"ON01-missing-with-line",{"inputs.f:2","missing.sv"});
        form->resize(620,330);QTest::qWait(100);
        readableStatus(form,"ON01-missing-compact",{"inputs.f:2","missing.sv"});
        auto* toggle=field<QToolButton>(form,"newProjectImportDetailsToggle");
        auto* details=field<QPlainTextEdit>(form,"newProjectImportDetails");
        if(!details->isVisible())click(toggle);
        CHECK(details->isVisible()&&details->isReadOnly()&&
              details->toPlainText().contains(f.leaf+":2")&&details->toPlainText().contains(f.dir+"/rtl/missing.sv"));
        CHECK(details->viewport()->visibleRegion().boundingRect().height()>80);
        save("ON01-missing-full-path-details",form);
        // The complete diagnostic is not merely a tooltip or hidden string:
        // the designer can scroll to the exact missing target and read it.
        auto* bar=details->verticalScrollBar();CHECK(bar&&bar->isVisible()&&bar->maximum()>bar->minimum());
        click(details->viewport());QTest::keyClick(details,Qt::Key_End,Qt::ControlModifier);
        CHECK(QTest::qWaitFor([&]{return bar->value()==bar->maximum()&&
            details->textCursor().position()==details->document()->characterCount()-1&&
            details->viewport()->rect().contains(details->cursorRect().center());},2000));
        save("ON01-missing-keyboard-details-tail",form);
        QTest::keyClick(details,Qt::Key_Home,Qt::ControlModifier);
        CHECK(QTest::qWaitFor([&]{return bar->value()==bar->minimum()&&details->textCursor().position()==0;},2000));
        const QPoint scrollDown(bar->width()/2,bar->height()-4);CHECK(ux02_routes::hit(bar,scrollDown));
        for(int i=0;i<40&&bar->value()<bar->maximum();++i){
            QTest::mouseClick(bar,Qt::LeftButton,{},scrollDown);QTest::qWait(30);
        }
        QTextCursor end(details->document());end.movePosition(QTextCursor::End);
        CHECK(bar->value()==bar->maximum()&&details->viewport()->rect().contains(details->cursorRect(end).center()));
        save("ON01-missing-full-path-details-tail",form);
        form->resize(720,620);QTest::qWait(70);
        corrected=f.repairMissing();before=fingerprint(f.dir);recheck(form);waitReport(form,true,target);
        checkVisibleBindings(visibleReport(form),f,corrected);confirmReady(form);
    });
    CHECK(!corrected.isEmpty()&&fingerprint(f.dir)==before);saveJson("ON01-missing-repaired-ir",checkDisk(target,f,corrected));
    qInfo()<<"ON01 actual nested source:line missing/recheck no partial product PASS";
}
void duplicate(const QString& base,const QString& templateDir){
    Fixture f(base+"/duplicate",templateDir);const auto original=read(f.helper);
    write(f.helper,original+"\nmodule sat_add13; endmodule\n");
    const auto bad=fingerprint(f.dir);const auto target=base+"/duplicate-out";QMap<QString,QByteArray> repaired;
    Window window;
    driveImport(window,f.rootList,target,[&](QDialog* form){
        text(field<QLineEdit>(form,"newProjectPath"),target);
        CHECK(QTest::qWaitFor([&]{return reason(form,{"duplicate","重复"})&&status(form).contains("sat_add13");},15000));
        confirmBlocked(form,target,{"duplicate","重复"});
        CHECK(fingerprint(f.dir)==bad);readableStatus(form,"ON01-duplicate-blocked",{"sat_add13"});
        form->resize(620,330);QTest::qWait(100);readableStatus(form,"ON01-duplicate-compact",{"sat_add13"});
        form->resize(720,440);QTest::qWait(70);
        write(f.helper,original);repaired=fingerprint(f.dir);recheck(form);waitReport(form,true,target);
        checkVisibleBindings(visibleReport(form),f,f.rtl);confirmReady(form);
    });
    CHECK(fingerprint(f.dir)==repaired);saveJson("ON01-duplicate-repaired-ir",checkDisk(target,f,f.rtl));
    qInfo()<<"ON01 duplicate module rejected, explicit repair/recheck PASS";
}
void drift(const QString& base,const QString& templateDir){
    Fixture f(base+"/drift",templateDir);QMap<QString,QByteArray> before;const auto target=base+"/drift-out";
    Window window;
    driveImport(window,f.rootList,target,[&](QDialog* form){
        text(field<QLineEdit>(form,"newProjectPath"),target);recheck(form);waitReport(form,true,target);const auto review=visibleReport(form);
        auto contents=read(f.rtl);contents+="\n// Changed after the reviewed source graph.\n";write(f.rtl,contents);before=fingerprint(f.dir);
        confirmBlocked(form,target,{"已变化","已改变","变更","重新审阅","changed","drift","stale"});
        CHECK(fingerprint(f.dir)==before&&field<QLineEdit>(form,"newProjectPath")->text()==target);
        save("ON01-drift-blocked",form);
        recheck(form);waitReport(form,true,target);const auto current=visibleReport(form);
        CHECK(current["review_digest"].toString().size()==64&&review["review_digest"]!=current["review_digest"]);
        confirmReady(form);
    });
    CHECK(fingerprint(f.dir)==before);saveJson("ON01-drift-rechecked-ir",checkDisk(target,f,f.rtl));
    qInfo()<<"ON01 source drift rejected until explicit recheck PASS";
}
#ifdef Q_OS_UNIX
struct ReadOnly{
    QMap<QString,QFileDevice::Permissions> saved;
    void file(const QString& path,bool dir){
        saved.insert(path,QFile::permissions(path));
        auto permissions=QFileDevice::ReadOwner|QFileDevice::ReadGroup|QFileDevice::ReadOther;
        if(dir)permissions|=QFileDevice::ExeOwner|QFileDevice::ExeGroup|QFileDevice::ExeOther;
        CHECK(QFile::setPermissions(path,permissions)&&!QFileInfo(path).isWritable());
    }
    ~ReadOnly(){for(auto i=saved.constBegin();i!=saved.constEnd();++i)QFile::setPermissions(i.key(),i.value());}
};
void readonly(const QString& base,const QString& templateDir){
    Fixture f(base+"/readonly-source",templateDir);ReadOnly mode;
    mode.file(f.rootList,false);mode.file(f.leaf,false);mode.file(f.helper,false);mode.file(f.rtl,false);
    mode.file(f.dir+"/rtl",true);mode.file(f.dir,true);
    const auto before=fingerprint(f.dir);
    const auto parent=base+"/readonly-target";CHECK(QDir().mkpath(parent));mode.file(parent,true);
    const auto bad=parent+"/ut",target=base+"/alternate-output";
    Window window;
    driveImport(window,f.rootList,target,[&](QDialog* form){
        text(field<QLineEdit>(form,"newProjectPath"),bad);recheck(form);
        CHECK(QTest::qWaitFor([&]{return reason(form,{"不可写","只读","not writable","permission","read-only"});},15000));
        confirmBlocked(form,bad,{"不可写","只读","not writable","permission","read-only"});
        CHECK(field<QLineEdit>(form,"newProjectPath")->text()==bad&&QDir(parent).entryList(QDir::NoDotAndDotDot|QDir::AllEntries|QDir::Hidden).isEmpty());
        save("ON01-readonly-output-blocked",form);
        text(field<QLineEdit>(form,"newProjectPath"),target);recheck(form);waitReport(form,true,target);
        checkVisibleBindings(visibleReport(form),f,f.rtl);confirmReady(form);
    });
    CHECK(!QFileInfo::exists(bad)&&fingerprint(f.dir)==before);saveJson("ON01-readonly-source-ir",checkDisk(target,f,f.rtl));
    qInfo()<<"ON01 actual chmod read-only output blocked; read-only source + alternate output PASS";
}
#endif
}
int main(int argc,char** argv){
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QTemporaryDir tmp;CHECK(tmp.isValid()&&(argc==3||argc==4));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.filePath("prefs"));
    QApplication app(argc,argv);
    const QString fixtures=QString::fromLocal8Bit(argv[1]);evidence=QString::fromLocal8Bit(argv[2]);
    CHECK(QDir(fixtures).exists());if(!evidence.isEmpty())CHECK(QDir().mkpath(evidence));
    if(argc==4&&QString::fromLatin1(argv[3])=="--readonly"){
#ifdef Q_OS_UNIX
        if(geteuid()==0){qWarning()<<"ON01 read-only acceptance not run as root";return 77;}
        readonly(tmp.path(),fixtures);return 0;
#else
        qWarning()<<"ON01 POSIX chmod read-only acceptance not run on Windows";return 77;
#endif
    }
    CHECK(argc==3);
    normal(tmp.path(),fixtures);ambiguous(tmp.path(),fixtures);missing(tmp.path(),fixtures);duplicate(tmp.path(),fixtures);drift(tmp.path(),fixtures);
    return 0;
}
