#include "on04_f2_ui_driver.hpp"

using namespace on04_f2;

namespace {
const QString golden = "1\t1\t2\t3\n1\t4095\t1\t4095\n1\t-4096\t-1\t-4096\n1\t-3\t2\t-1";

QString capture(const Fixture& fixture,Evidence& evidence,const QString& name) {
    const auto id=fixture.records().last();
    const QDir dir(fixture.archive().filePath(id));
    for(const auto& file:dir.entryList(QDir::Files))write(evidence.path(name+"/"+file),read(dir.filePath(file)));
    const auto manifest=read(dir.filePath("receipt.json"));
    ON04_CHECK(id.endsWith(sha(manifest))&&json(manifest)["result_sha256"]==sha(read(dir.filePath("result.json"))));
    ON04_CHECK(read(dir.filePath("inputs.json"))==read(fixture.table));
    evidence.event("record",{{"case",name},{"id",id},{"manifest",json(manifest)}});
    return id;
}

QString initial(Window& window,const Fixture& fixture,Evidence& evidence){
    nav(window,Cases);
    click(field<QPushButton>(window,"tableCheckOpen"));
    QPointer<QDialog> dialog=field<QDialog>(window,"tableCheckDialog");
    ON04_CHECK(QTest::qWaitForWindowExposed(dialog));
    auto* grid=field<QTableWidget>(*dialog,"tableVectors");
    clickCell(grid,1,column(grid,"in_valid"));
    QApplication::clipboard()->setText(golden);
    QTest::keyClick(grid,Qt::Key_V,Qt::ControlModifier);
    click(field<QPushButton>(*dialog,"tableSave"));
    click(field<QPushButton>(*dialog,"tableRun"));
    auto* status=field<QLabel>(*dialog,"tableStatus");
    ON04_CHECK(QTest::qWaitFor([&]{return fixture.records().size()==1&&status->text().contains("期望 4095，实测 -4096");},60000));
    evidence.capture(*dialog,"wraparound");
    const auto id=capture(fixture,evidence,"parent");
    QTest::keyClick(dialog,Qt::Key_Escape);
    ON04_CHECK(QTest::qWaitFor([&]{return dialog.isNull();},4000));
    nav(window,History);
    return id;
}

QDialog* openFailure(Window& window,const QString& id,Evidence& evidence) {
    ON04_CHECK(QTest::qWaitFor([&]{
        return field<QComboBox>(window,"on04ResultSelection")->currentData()==id&&
            field<QLabel>(window,"on04ResultNext")->text().contains("事务 2 · 拍 3 · result");
    },6000));
    auto* first=window.findChild<QPushButton*>("on05TableFirst");
    evidence.capture(window,QFileInfo::exists(evidence.path("failure-summary.png"))?"original-summary":"failure-summary");
    evidence.event("open-failure",{{"id",id},{"visible",isExposed(first)}});
    ON04_CHECK(isExposed(first)&&first->isEnabled());
    click(first);
    auto* dialog=field<QDialog>(window,"on05TableDialog");
    ON04_CHECK(QTest::qWaitForWindowExposed(dialog));
    const auto selected=visibleLabel(*dialog,"on05TableIssue");
    ON04_CHECK(selected.contains("事务 2")&&selected.contains("拍 3")&&selected.contains("result")&&
               selected.contains("4095")&&selected.contains("-4096")&&selected.contains("DIFF"));
    const auto input=visibleLabel(*dialog,"on05TableInputs");
    ON04_CHECK(input.contains("a=4095")&&input.contains("b=1"));
    evidence.event("selected",{{"issue",selected},{"input",input},{"clicks",1}});
    return dialog;
}

void checkWave(QDialog& dialog,Evidence& evidence){
    auto* table=field<QTableWidget>(dialog,"on05TableEvents");
    ON04_CHECK(table->rowCount()==12&&table->item(table->currentRow(),2)->text()=="result");
    auto* delta=field<QLabel>(dialog,"miniWaveDelta");
    auto* source=field<QLabel>(dialog,"miniWaveSource");
    const auto wait=[&](const QString& time){
        ON04_CHECK(QTest::qWaitFor([&]{return isExposed(source)&&isExposed(delta)&&source->text().contains("真实 VCD")&&
             delta->text().contains(time);},7500));
    };
    wait("A 3 / 56000000 fs");
    evidence.capture(dialog,"first-wave");
    int other=-1;
    for(int row=0;row<table->rowCount();++row)
        if(table->item(row,0)->text()=="3"&&table->item(row,2)->text()=="result")other=row;
    ON04_CHECK(other>=0);
    clickCell(table,other,2);
    wait("A 4 / 66000000 fs");
    const auto issue=visibleLabel(dialog,"on05TableIssue");
    const auto input=visibleLabel(dialog,"on05TableInputs");
    ON04_CHECK(issue.contains("事务 3")&&issue.contains("期望 -4096，实测 4095")&&input.contains("b=-1"));
    auto* tabs=field<QTabWidget>(dialog,"on05TableDetail");
    auto* bar=tabs->tabBar();
    const auto switchTo=[&](int tab){
        const auto point=bar->tabRect(tab).center();
        ON04_CHECK(ux02_routes::hit(bar,point));
        QTest::mouseClick(bar,Qt::LeftButton,{},point);
        ON04_CHECK(tabs->currentIndex()==tab);
    };
    switchTo(1);
    evidence.capture(dialog,"field-bits");
    switchTo(0);
    wait("A 4 / 66000000 fs");
    evidence.capture(dialog,"switched-wave");
    evidence.event("transaction-3",{{"input",input},{"issue",issue},{"cursor",delta->text()},{"source",source->text()}});
}

// Studio opens the imported DUT read-only. Exercise the permitted external
// editor workflow in an independent top-level text editor. All edits and
// Save go through visible controls and ordinary Qt keyboard events.
void repairInEditor(const QString& path,const QByteArray& contents,QElapsedTimer& saved,Evidence& evidence){
    QMainWindow window;
    window.setWindowTitle("文本编辑器 · "+QFileInfo(path).fileName());
    window.resize(960,780);
    auto* body=new QWidget;
    window.setCentralWidget(body);
    auto* stack=new QVBoxLayout(body);
    auto* file=new QLabel(path);
    file->setTextFormat(Qt::PlainText);file->setWordWrap(true);stack->addWidget(file);
    auto* editor=new QPlainTextEdit;
    editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    const auto original=read(path);
    editor->setPlainText(QString::fromUtf8(original));
    stack->addWidget(editor,1);
    auto* status=new QLabel("已打开 · Ctrl+S 保存");
    stack->addWidget(status);
    auto* save=window.menuBar()->addAction("保存");
    save->setShortcut(QKeySequence::Save);
    QObject::connect(editor,&QPlainTextEdit::textChanged,status,[&]{status->setText("已修改 · 尚未保存");});
    QObject::connect(save,&QAction::triggered,&window,[&]{
        ON04_CHECK(read(path)==original);
        write(path,editor->toPlainText().toUtf8());
        saved.start();
        editor->document()->setModified(false);
        status->setText("已保存 · "+QFileInfo(path).fileName());
    });
    window.show();window.raise();window.activateWindow();
    ON04_CHECK(QTest::qWaitForWindowExposed(&window));
    click(editor->viewport());
    ON04_CHECK(editor->hasFocus()&&window.isActiveWindow()&&isExposed(editor));
    const QByteArray expression="`ON04_SATURATE_(sum)";
    ON04_CHECK(original.count(expression)==1);
    const auto line=original.left(original.indexOf(expression)).count('\n');
    QTest::keyClick(editor,Qt::Key_Home,Qt::ControlModifier);
    for(int i=0;i<line;++i)QTest::keyClick(editor,Qt::Key_Down);
    QTest::keyClick(editor,Qt::Key_End);
    QTest::keyClick(editor,Qt::Key_Left);
    for(int i=0;i<expression.size();++i)QTest::keyClick(editor,Qt::Key_Left,Qt::ShiftModifier);
    ON04_CHECK(editor->textCursor().selectedText()==QString::fromUtf8(expression));
    evidence.capture(window,"editor-before");
    QTest::keyClicks(editor,"sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum");
    ON04_CHECK(editor->document()->isModified()&&editor->toPlainText().toUtf8()==contents&&read(path)==original);
    evidence.capture(window,"editor-pending");
    QTest::keyClick(editor,Qt::Key_S,Qt::ControlModifier);
    ON04_CHECK(saved.isValid()&&!editor->document()->isModified()&&read(path)==contents&&isExposed(status)&&
               status->text().contains("已保存")&&isExposed(file));
    evidence.capture(window,"editor-saved");
    evidence.event("editor-repair",{{"file",file->text()},{"before",sha(original)},{"after",sha(read(path))},
        {"save","Ctrl+S"},{"status",status->text()},{"line",line+1}});
    window.close();
}

struct Session {
    Fixture& fixture;
    Evidence& evidence;
    QDialog& dialog;
    QString parent;
    const QByteArray originalIr=read(fixture.ir),table=read(fixture.table);
    const QString rtl=QFileInfo(fixture.source).absolutePath()+"/rtl/sat_add13.sv";
    const QByteArray fault=read(rtl);
    const QByteArray fixed=QByteArray(fault).replace("`ON04_SATURATE_(sum)","sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum");
    QLabel* status=field<QLabel>(dialog,"on05TableStatus");
    QLabel* child=field<QLabel>(dialog,"on05TableChild");
    QPushButton* exact=field<QPushButton>(dialog,"on05TableExact");
    QPushButton* current=field<QPushButton>(dialog,"on05TableCurrent");
    QPushButton* cancel=field<QPushButton>(dialog,"on05TableCancel");
    QPushButton* review=field<QPushButton>(dialog,"on05TableReview");
    QProcess* process=dialog.findChild<QProcess*>();

    bool ready(bool unchanged) const{
        return current->isEnabled()&&isExposed(current)&&exact->isEnabled()==unchanged&&
            (unchanged?status->text().contains("原样重放"):status->text().contains("已感知保存"));
    }
    void waitReady(bool unchanged){
        if(!QTest::qWaitFor([&]{return ready(unchanged);},6000))
            qFatal("Not ready for table rerun: %s",qPrintable(status->text()));
    }
    void checkParent() const{
        const QDir disk(fixture.archive().filePath(parent));
        ON04_CHECK(read(fixture.ir)==originalIr&&read(fixture.table)==table);
        for(const auto& file:QDir(evidence.path("parent")).entryList(QDir::Files))
            ON04_CHECK(read(evidence.path("parent/"+file))==read(disk.filePath(file)));
    }
    void refuse(const QString& name,const QString& file,const QByteArray& bytes,const QString& reason,bool toReview){
        const auto before=fixture.records();
        const auto saved=read(file);
        write(file,bytes);
        ON04_CHECK(QTest::qWaitFor([&]{return !current->isEnabled()&&!exact->isEnabled()&&
            isExposed(status)&&status->text().contains(reason)&&review->isVisible()==toReview;},5500));
        evidence.event("refused",{{"case",name},{"reason",status->text()},{"review",toReview},{"count",before.size()}});
        evidence.capture(dialog,name);
        ON04_CHECK(before==fixture.records()&&process->state()==QProcess::NotRunning);
        write(file,saved);
        waitReady(true);checkParent();
    }
    QString execute(const QString& name,bool replay,int sample=-1,qint64 sense=-1){
        const auto before=fixture.records();
        QByteArray raw;
        int starts=0;
        QObject observer;
        QObject::connect(process,&QProcess::readyReadStandardOutput,&observer,[&]{raw=process->peek(process->bytesAvailable());});
        QObject::connect(process,&QProcess::started,&observer,[&]{++starts;});
        QElapsedTimer clock;clock.start();
        click(replay?exact:current);
        const bool refreshed=QTest::qWaitFor([&]{return starts==1&&process->state()==QProcess::NotRunning&&
            isExposed(child)&&child->text().contains("子记录");},60000);
        const auto elapsed=clock.nsecsElapsed();
        evidence.event("refresh",{{"sample",sample},{"name",name},{"save-sense-ns",sense},{"launch-refresh-ns",elapsed},
                       {"status",status->text()},{"result",child->text()},{"starts",starts},{"refreshed",refreshed}});
        if(!refreshed)qFatal("Missing table child %s / %s",qPrintable(child->text()),qPrintable(status->text()));
        ON04_CHECK(starts==1&&fixture.records().size()==before.size()+1);
        const auto id=capture(fixture,evidence,name);
        write(evidence.path(name+"/child.stdout.json"),raw);
        ON04_CHECK(!before.contains(id)&&!raw.isEmpty()&&raw==read(evidence.path(name+"/result.json")));
        const auto record=json(read(evidence.path(name+"/receipt.json")));
        const auto retest=record["retest"].toObject();
        const auto report=json(raw);
        const auto summary=report["judgment"].toObject();
        ON04_CHECK(record["parent_id"]==parent&&record["table_sha256"]==sha(table)&&
                   record["project_key"]==json(read(evidence.path("parent/receipt.json")))["project_key"]);
        ON04_CHECK(report["project"].toObject()["id"]==json(originalIr)["project_id"]&&
                   retest["base_ir_sha256"]==sha(originalIr)&&retest["mode"]==(replay?"exact":"current"));
        ON04_CHECK(report["table"].toObject()["seed"]=="1"&&report["table"].toObject()["seed_observed"]==true&&
                   summary["qualification"]=="LIMITED"&&summary["formal_pass"]==false);
        const auto changes=retest["changes"].toArray();
        const auto obligation=report["audit"].toObject()["obligations"].toArray().first().toObject();
        ON04_CHECK(obligation["required"]==4&&obligation["checked"]==4&&obligation["missed"]==0);
        if(replay){
            ON04_CHECK(changes.isEmpty()&&summary["audit"]=="FAIL"&&obligation["diff"]==2&&
                       report["audit"].toObject()["first_issue"]==json(read(evidence.path("parent/result.json")))["audit"].toObject()["first_issue"]);
        }else{
            ON04_CHECK(changes.size()==1&&changes.first().toObject()["path"]==rtl&&
                       changes.first().toObject()["from"]==sha(fault)&&changes.first().toObject()["to"]==sha(read(rtl)));
            ON04_CHECK(summary["smoke_pass"]==true&&summary["audit"]=="COMPLETE"&&obligation["diff"]==0&&
                       child->text().contains("应检 4，已检 4")&&!child->text().contains("过期"));
        }
        checkParent();
        return id;
    }
    void stopped(){
        const auto before=fixture.records();
        // Stall after the reset drive. Use a physical zero-time DUT loop
        // under Icarus's actual deadline; the test injects no fake log.
        const auto hangs=QByteArray("`timescale 1ns/1ps\n")+QByteArray(fault).replace("endmodule","reg stalled; initial begin #4; forever begin #0; stalled = ~stalled; end end\nendmodule");
        write(evidence.path("stalled.sv"),hangs);
        write(rtl,hangs);waitReady(false);
        click(current);
        ON04_CHECK(QTest::qWaitFor([&]{return isExposed(cancel)&&process->state()==QProcess::Running;},3000));
        QTest::qWait(250);
        click(cancel);
        ON04_CHECK(QTest::qWaitFor([&]{return child->text().contains("已取消")&&process->state()==QProcess::NotRunning;},5000));
        ON04_CHECK(before==fixture.records());
        evidence.event("cancelled",{{"child",child->text()},{"count",before.size()}});
        waitReady(false);checkParent();
        QElapsedTimer deadline;deadline.start();
        click(current);
        ON04_CHECK(QTest::qWaitFor([&]{return child->text().contains("TIMEOUT")&&process->state()==QProcess::NotRunning;},60000));
        const auto elapsed=deadline.nsecsElapsed();
        evidence.event("deadline",{{"elapsed-ns",elapsed},{"visible-child",visibleLabel(dialog,"on05TableChild")}});
        ON04_CHECK(elapsed>=25000000000ll);
        const auto id=capture(fixture,evidence,"timeout");
        const auto result=json(read(evidence.path("timeout/result.json")));
        ON04_CHECK(!before.contains(id)&&result["judgment"].toObject()["execution"]=="TIMEOUT"&&
                   result["judgment"].toObject()["smoke_pass"]==false);
        checkParent();
        evidence.capture(dialog,"timeout-original-held");
        write(rtl,fault);waitReady(true);
    }
    QString measure(){
        ON04_CHECK(fault!=fixed);
        QString latest;
        bool passed=true;
        QList<qint64> saves,refreshes;
        for(int i=0;i<=10;++i){
            const auto name=i?QString("run-%1").arg(i):QString("warm");
            const auto edited=i?fixed+"\n// atomic editor save "+QByteArray::number(i)+"\n":fixed;
            QElapsedTimer timer;
            if(!i){
                repairInEditor(rtl,edited,timer,evidence);
                dialog.raise();dialog.activateWindow();
            }else{
                write(rtl,edited);
                timer.start();
            }
            const auto digest=sha(edited).left(10);
            ON04_CHECK(QTest::qWaitFor([&]{return ready(false)&&status->text().contains(digest);},7000));
            const auto sensed=timer.nsecsElapsed();
            evidence.event("stable-save",{{"sample",i},{"name",name},{"digest",sha(edited)},
                {"notice",visibleLabel(dialog,"on05TableStatus")},{"elapsed-ns",sensed}});
            write(evidence.path(name+"/sat_add13.sv"),edited);
            if(!i)evidence.capture(dialog,"implementation-save");
            latest=execute(name,false,i,sensed);
            if(!i)evidence.capture(dialog,"child-refreshed");
            waitReady(false);
            if(i)saves<<sensed;
        }
        QFile log(evidence.path("actions.jsonl"));
        ON04_CHECK(log.open(QIODevice::ReadOnly));
        while(!log.atEnd()){
            const auto row=json(log.readLine());
            if(row["action"]=="refresh"&&row["sample"].toInt()>0)refreshes<<row["launch-refresh-ns"].toInteger();
        }
        ON04_CHECK(saves.size()==10&&refreshes.size()==10);
        for(auto* list:{&saves,&refreshes}){
            std::sort(list->begin(),list->end());
            passed=passed&&list->last()<=(list==&saves?1000000000ll:10000000000ll);
            evidence.event("timing",{{"kind",list==&saves?"save":"refresh"},
                           {"median-ns",(list->at(4)+list->at(5))/2},{"max-ns",list->last()}});
        }
        ON04_CHECK(passed);
        return latest;
    }
};

}

int main(int argc,char** argv) {
    QTemporaryDir temp;
    ON04_CHECK(temp.isValid()&&argc==5&&QElapsedTimer::isMonotonic());
    initialize(temp);
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    const auto args=app.arguments();
    const auto path=QFileInfo(args[2]).absolutePath()+QDir::listSeparator()+
                    QFileInfo(args[3]).absolutePath()+QDir::listSeparator()+qEnvironmentVariable("PATH");
    ON04_CHECK(qputenv("PATH",QFile::encodeName(path))&&QFileInfo(args[1]).canonicalFilePath()==
               QFileInfo(QCoreApplication::applicationDirPath()+"/svut").canonicalFilePath());
    Evidence evidence(qEnvironmentVariable("SVUT_ON05_TABLE_EVIDENCE",QDir::current().filePath("on05-table-evidence")));
    Fixture fixture(temp.filePath("f2"),args[4],true);
    Window window;
    importProject(window,fixture,evidence,"f2");
    evidence.event("environment",{{"qt",qVersion()},{"platform",QGuiApplication::platformName()},
        {"cpu",QSysInfo::currentCpuArchitecture()},{"os",QSysInfo::prettyProductName()},
        {"clock",int(QElapsedTimer::clockType())},{"monotonic",QElapsedTimer::isMonotonic()},
        {"window-width",window.width()},{"window-height",window.height()},{"dpr",window.devicePixelRatioF()}});
    const auto id=initial(window,fixture,evidence);
    const auto parentReport=json(read(evidence.path("parent/result.json")));
    ON04_CHECK(parentReport["table"].toObject()["seed"]=="1"&&parentReport["table"].toObject()["seed_observed"]==true);
    ON04_CHECK(parentReport["backend"].toObject()["compiler"].toObject()["sha256"]==sha(read(args[2]))&&
               parentReport["backend"].toObject()["runtime"].toObject()["sha256"]==sha(read(args[3])));
    auto* dialog=openFailure(window,id,evidence);
    checkWave(*dialog,evidence);
    Session session{fixture,evidence,*dialog,id};
    auto* selection=field<QComboBox>(window,"on04ResultSelection");
    write(evidence.path("sat_add13.original.sv"),session.fault);
    ON04_CHECK(session.process);
    session.waitReady(true);
    session.execute("replay",true);
    session.waitReady(true);
    session.refuse("input",fixture.table,QByteArray(session.table).replace("4095","4094"),"输入场景",false);
    session.refuse("macro",fixture.source,"+define+FEATURE_NEW\n"+read(fixture.source),"宏",true);
    session.refuse("interface",session.rtl,QByteArray(session.fault).replace("[12:0] result","[13:0] result"),"接口",true);
    session.stopped();
    const auto latest=session.measure();
    QPointer<QDialog> held=dialog;
    QTest::keyClick(dialog,Qt::Key_Escape);
    ON04_CHECK(QTest::qWaitFor([&]{return !held&&selection->currentData()==latest&&
        field<QLabel>(window,"on04ResultCounts")->text().contains("SMOKE_PASS");},7000));
    const auto result=visibleLabel(window,"on04ResultApplicability");
    ON04_CHECK(!result.contains("过期")&&visibleLabel(window,"on04ResultCounts").contains("已检 4"));
    auto* changes=field<QPlainTextEdit>(window,"on05TableLineage");
    ON04_CHECK(QTest::qWaitFor([&]{
        QTextCursor last(changes->document());
        last.movePosition(QTextCursor::End);
        return isExposed(changes)&&changes->isReadOnly()&&changes->verticalScrollBar()->maximum()==0&&
               changes->viewport()->visibleRegion().contains(changes->cursorRect(last).center());
    },3500));
    evidence.capture(window,"latest-child");
    const auto lineage=changes->toPlainText();
    ON04_CHECK(lineage.contains(id)&&lineage.contains("当前复测")&&lineage.contains("sat_add13.sv")&&
               lineage.contains(sha(session.fault).left(10))&&lineage.contains(sha(read(session.rtl)).left(10)));
    evidence.event("lineage",{{"visible",lineage},{"parent",id},{"child",latest}});
    click(field<QPushButton>(window,"on05TableParentRecord"));
    dialog=openFailure(window,id,evidence);
    ON04_CHECK(QTest::qWaitFor([&]{return field<QLabel>(*dialog,"on05TableStatus")->text().contains("已感知保存");},5500));
    evidence.capture(*dialog,"original-after-repair");
    const auto before=fixture.records();
    write(session.rtl,QByteArray(session.fault).replace("[12:0] result","[13:0] result"));
    auto* review=field<QPushButton>(*dialog,"on05TableReview");
    ON04_CHECK(QTest::qWaitFor([&]{return isExposed(review);},5500));
    click(review);
    ON04_CHECK(QTest::qWaitFor([&]{return !QApplication::activeModalWidget()&&window.currentPage()==Review;},6000));
    ON04_CHECK(before==fixture.records());
    evidence.capture(window,"review");
    return 0;
}
