// U03 actual S13/S08 dialogue: frozen physical line, rectangular mouse
// selection, one atomic clipboard transaction against the real compiler.
#include "gui/scenario_editor.hpp"
#include "gui/bulk_table.hpp"
#include <QtWidgets>
#include <QtTest>
#define CHECK(x) do{if(!(x))qFatal("U03 GUI line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray raw(QPlainTextEdit* w){return w->document()->toRawText().replace(QChar::ParagraphSeparator,'\n').toUtf8();}
QByteArray read(const QString& path){QFile f(path);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
void write(const QString& path,const QByteArray& bytes){QFile f(path);CHECK(f.open(QIODevice::WriteOnly|QIODevice::NewOnly));CHECK(f.write(bytes)==bytes.size());}
bool wait(std::function<bool()> fn){for(int i=0;i<250;++i){if(fn())return true;QTest::qWait(20);}return false;}
int column(QAbstractItemModel* m,const QString& name){for(int i=0;i<m->columnCount();++i)if(m->headerData(i,Qt::Horizontal).toString()==name)return i;return -1;}
void clickCell(QTableView* table,int row,int col,Qt::KeyboardModifiers mods={}){
    const auto index=table->model()->index(row,col);
    CHECK(index.isValid());
    table->scrollTo(index,QAbstractItemView::EnsureVisible);QApplication::processEvents();
    const auto pt=table->visualRect(index).center();
    CHECK(table->viewport()->rect().contains(pt)&&table->indexAt(pt)==index);
    QTest::mouseClick(table->viewport(),Qt::LeftButton,mods,pt);
}
void paste(QTableView* table,const QString& value){
    QApplication::clipboard()->setText(value);QTest::keyClick(table,Qt::Key_V,Qt::ControlModifier);QTest::qWait(40);
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);
    CHECK(argc==2||argc==3);QTemporaryDir temp;CHECK(temp.isValid());
    // Reusable engine independently rejects nonrectangle, repeated targets,
    // stale/foreign indexes, read-only identity and ragged/out-of-range TSV.
    using namespace svut::desktop::bulk;
    QStandardItemModel model(3,3),foreign(1,1);
    for(int r=0;r<3;++r)for(int c=0;c<3;++c){
        auto item=new QStandardItem("0");item->setEditable(c!=0);model.setItem(r,c,item);
    }
    const auto matrix=parseTsv(" A \t\r\n\tB\r\n");
    CHECK(matrix.error.isEmpty()&&matrix.rows==QList<QStringList>({{" A ",""},{"","B"}}));
    CHECK(!parseTsv("1\t2\n1").error.isEmpty()&&!parseTsv("1\r2").error.isEmpty());
    CHECK(!planPaste(model,{model.index(0,1),model.index(0,1)},model.index(0,1),matrix).error.isEmpty());
    CHECK(!planPaste(model,{model.index(0,1),model.index(1,2)},model.index(0,1),matrix).error.isEmpty());
    CHECK(!planPaste(model,{foreign.index(0,0)},model.index(0,1),matrix).error.isEmpty());
    CHECK(!planPaste(model,{model.index(0,0)},model.index(0,0),matrix).error.isEmpty());
    CHECK(!planPaste(model,{model.index(2,2)},model.index(2,2),matrix).error.isEmpty());
    auto validPlan=planPaste(model,{model.index(0,1)},model.index(0,1),matrix);
    CHECK(validPlan.error.isEmpty()&&validPlan.cells.size()==4&&validPlan.cells[0].value==" A "&&validPlan.cells[1].value.isEmpty());
    const QString cli=app.arguments()[1],dut=temp.filePath("wide.sv"),root=temp.filePath("project");
    const QDir shots(argc==3?app.arguments()[2]:temp.path());CHECK(QDir().mkpath(shots.path()));
    write(dut,"module dut(input logic clk,rst_n,input logic[4:0] operation,input logic signed[64:0] x,input logic[128:0] y,output logic[128:0] result);assign result=y;endmodule\n");
    CHECK(QProcess::execute(cli,{"project-ir","create",dut,root,"--clk","clk","--rst","rst_n"})==0);
    QByteArray original,expected;
    QString invalid,valid;
    const QByteArray wide="0x100000000000000000000000000000001";
    for(int i=0;i<100;++i){
        const QByteArray comment="\t# 保留原注释 "+QByteArray::number(i+1)+"\n";
        const QByteArray row="  active=1 pin.operation=1\tpin.x=0\tpin.y=1 ";
        original+=row+comment;
        auto changed=row;changed.replace("pin.x=0","pin.x=-2");
        changed.replace("pin.y=1",i==0?"pin.y="+wide:QByteArray());
        expected+=changed+comment;
        valid+=" -2 \t"+(i==0?QString::fromLatin1(wide):QString())+'\n';
        invalid+=" -2 \t"+(i==99?QString("0x200000000000000000000000000000000"):QString("2"))+"\r\n";
    }
    const auto scene=temp.filePath("expected.stim"),cliOut=temp.filePath("expected");
    write(scene,expected);
    CHECK(QProcess::execute(cli,{"scenario",scene,"--project",root,"--seed","00042","-o",cliOut})==0);
    const auto expectedMemh=read(cliOut+"/scenario.memh");
    QWidget owner;bool done=false;
    QTimer::singleShot(35000,&app,[]{qFatal("U03 actual GUI timeout");});
    QTimer::singleShot(0,&owner,[&]{
        auto dialog=qobject_cast<QDialog*>(app.activeModalWidget());CHECK(dialog);
        auto source=dialog->findChild<QPlainTextEdit*>("scenarioSource");
        auto preview=dialog->findChild<QPlainTextEdit*>("scenarioPreview");
        auto validate=dialog->findChild<QPushButton*>("scenarioValidate");
        auto undo=dialog->findChild<QPushButton*>("scenarioUndo");
        auto redo=dialog->findChild<QPushButton*>("scenarioRedo");
        auto exporter=dialog->findChild<QPushButton*>("scenarioExport");
        auto status=dialog->findChild<QLabel*>("scenarioStatus");
        auto seed=dialog->findChild<QLineEdit*>("scenarioSeed");
        auto locate=dialog->findChild<QPushButton*>("scenarioBulkLocateError");
        CHECK(source&&preview&&validate&&undo&&redo&&exporter&&status&&seed&&locate);
        source->setPlainText(QString::fromUtf8(original));seed->setText("00042");
        QTest::mouseClick(validate,Qt::LeftButton);CHECK(exporter->isEnabled()&&!undo->isEnabled());
        const auto memh=preview->toPlainText().toLatin1();CHECK(memh.count('\n')==100);
        auto tabs=dialog->findChild<QTabWidget*>("scenarioEditorTabs");
        auto table=dialog->findChild<QTableView*>("scenarioBulkGrid");
        auto frozen=dialog->findChild<QTableView*>("scenarioBulkFrozen");
        // Real base-version failure: no rectangular/frozen typed table.
        CHECK(tabs&&table&&frozen);
        QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,{},tabs->tabBar()->tabRect(1).center());QTest::qWait(50);
        CHECK(table->isVisible()&&frozen->isVisible()&&table->model()==frozen->model());
        CHECK(table->isColumnHidden(0)&&!frozen->isColumnHidden(0));
        const int x=column(table->model(),"pin.x"),y=column(table->model(),"pin.y");
        CHECK(x>=1&&y==x+1&&table->model()->rowCount()>=100);
        CHECK(!(frozen->model()->index(0,0).flags()&Qt::ItemIsEditable));
        // Exact 100x2 mouse selection, including scroll off the first viewport.
        // Reverse rectangle: the current cell is intentionally not the
        // failing cell. An unchanged anchor must not pass error location.
        auto selectReverse=[&]{
            clickCell(table,99,y);clickCell(table,0,x,Qt::ShiftModifier);
            CHECK(table->selectionModel()->selectedIndexes().size()==200);
            CHECK(table->currentIndex()==table->model()->index(0,x));
        };
        auto located=[&](int row,int col){
            const auto expected=table->model()->index(row,col);
            const auto rect=table->viewport()->visibleRegion().intersected(table->visualRect(expected)).boundingRect();
            return table->currentIndex()==expected&&table->hasFocus()&&tabs->currentIndex()==1&&
                !rect.isEmpty()&&table->indexAt(rect.center())==expected&&
                QApplication::widgetAt(table->viewport()->mapToGlobal(rect.center()))==table->viewport();
        };
        auto badWide=[&](bool redoAvailable){
            paste(table,invalid);
            CHECK(raw(source)==original&&preview->toPlainText().toLatin1()==memh&&exporter->isEnabled()&&!undo->isEnabled());
            CHECK(redo->isEnabled()==redoAvailable);
            CHECK(status->text().contains("100")&&status->text().contains("pin.y")&&status->text().contains("允许范围")&&
                status->text().contains("0 至 0x1ffffffffffffffffffffffffffffffff"));
            CHECK(wait([&]{return located(99,y);}));
            CHECK(table->selectionModel()->selectedIndexes().size()==200&&locate->isVisible());
        };
        selectReverse();
        CHECK(frozen->verticalScrollBar()->value()==table->verticalScrollBar()->value());
        CHECK(frozen->viewport()->isVisible());const auto fixedRect=frozen->geometry();
        table->horizontalScrollBar()->setValue(table->horizontalScrollBar()->maximum());QTest::qWait(20);
        CHECK(frozen->geometry()==fixedRect&&frozen->columnViewportPosition(0)==0);
        CHECK(dialog->grab().save(shots.filePath("u03-selection.png")));
        badWide(false);
        CHECK(dialog->grab().save(shots.filePath("u03-invalid-rollback.png")));
        // Actual repair affordance returns to the precise field without
        // changing the rejected proposal, original bytes or task/tab.
        clickCell(table,0,x);
        CHECK(table->currentIndex()==table->model()->index(0,x));
        CHECK(QApplication::widgetAt(locate->mapToGlobal(locate->rect().center()))==locate);
        QTest::mouseClick(locate,Qt::LeftButton);
        CHECK(wait([&]{return located(99,y);}));
        CHECK(raw(source)==original&&!undo->isEnabled());
        selectReverse();
        paste(table,valid);
        CHECK(raw(source)==expected&&preview->toPlainText().toLatin1()==expectedMemh&&exporter->isEnabled()&&undo->isEnabled());
        CHECK(dialog->grab().save(shots.filePath("u03-valid-100.png")));
        QTest::mouseClick(undo,Qt::LeftButton);
        CHECK(wait([&]{return raw(source)==original&&preview->toPlainText().toLatin1()==memh&&exporter->isEnabled();}));
        CHECK(!undo->isEnabled()&&redo->isEnabled());
        // UX04-02: after a valid 100x2 edit and one undo, the bad same-shape
        // paste leaves source, preview, redo/undo and original export valid.
        selectReverse();badWide(true);
        CHECK(dialog->grab().save(shots.filePath("ux04-after-undo-invalid.png")));
        clickCell(table,0,x);paste(table,"18446744073709551616"); // signed 65-bit +2^64
        CHECK(raw(source)==original&&preview->toPlainText().toLatin1()==memh&&!undo->isEnabled()&&redo->isEnabled());
        CHECK(status->text().contains("pin.x")&&status->text().contains("有符号 65 位")&&
              status->text().contains("-0x10000000000000000 至 0xffffffffffffffff")&&
              status->text().contains("0x1ffffffffffffffff"));
        CHECK(wait([&]{return located(0,x);}));
        // Correcting the field to its already-valid original value also
        // clears the error affordance without an artificial undo entry.
        paste(table,"0");
        CHECK(raw(source)==original&&preview->toPlainText().toLatin1()==memh&&!undo->isEnabled()&&redo->isEnabled());
        CHECK(status->text().contains("原值校验通过")&&!locate->isVisible());
        const auto repeat=column(table->model(),"repeat");CHECK(repeat>0);
        clickCell(table,0,repeat);paste(table,"0");
        CHECK(raw(source)==original&&preview->toPlainText().toLatin1()==memh&&!undo->isEnabled()&&redo->isEnabled());
        CHECK(status->text().contains("repeat")&&status->text().contains("1 至 65536"));
        CHECK(wait([&]{return located(0,repeat);}));
        QTest::mouseClick(redo,Qt::LeftButton);
        CHECK(wait([&]{return raw(source)==expected&&preview->toPlainText().toLatin1()==expectedMemh&&exporter->isEnabled();}));
        clickCell(frozen,99,0);paste(frozen,"1\t2");
        CHECK(raw(source)==expected&&status->text().contains("只读")&&preview->toPlainText().toLatin1()==expectedMemh);
        clickCell(table,99,x);paste(table,"0\t1\n2"); // ragged
        CHECK(raw(source)==expected&&preview->toPlainText().toLatin1()==expectedMemh);
        clickCell(table,99,x);paste(table,"0\t1\n0\t1"); // physical row 101 trailing blank/read-only
        CHECK(raw(source)==expected&&preview->toPlainText().toLatin1()==expectedMemh);
        QTest::mouseClick(undo,Qt::LeftButton);CHECK(wait([&]{return raw(source)==original&&exporter->isEnabled();}));
        CHECK(!undo->isEnabled()); // none of the rejected pastes entered history
        // Duplicate source text is legitimate repeated stimulus, not a row
        // identity collision. Unknown/duplicate physical keys on a line
        // stay read-only and are never interpreted as an editable subset.
        source->setPlainText("active=1 pin.x=0 pin.y=1\nactive=1 pin.x=0 pin.y=1\nactive=1 pin.x=0 x=1\n");
        QTest::qWait(50);
        CHECK(table->model()->index(0,x).flags()&Qt::ItemIsEditable);
        CHECK(table->model()->index(1,x).flags()&Qt::ItemIsEditable);
        CHECK(!(table->model()->index(2,x).flags()&Qt::ItemIsEditable));
        const auto malformed=raw(source);
        clickCell(table,2,x);paste(table,"1");
        CHECK(raw(source)==malformed&&status->text().contains("只读"));
        // Both otherwise identical source rows get independent row ordinals.
        source->setPlainText("active=1 pin.x=0 pin.y=1\nactive=1 pin.x=0 pin.y=1\n");
        QTest::mouseClick(validate,Qt::LeftButton);CHECK(exporter->isEnabled());
        clickCell(table,1,x);paste(table,"-2");
        CHECK(raw(source)=="active=1 pin.x=0 pin.y=1\nactive=1 pin.x=-2 pin.y=1\n");
        QTest::mouseClick(undo,Qt::LeftButton);CHECK(wait([&]{return exporter->isEnabled();}));
        CHECK(raw(source)=="active=1 pin.x=0 pin.y=1\nactive=1 pin.x=0 pin.y=1\n"&&!undo->isEnabled());
        source->document()->setModified(false);dialog->reject();done=true;
    });
    svut::desktop::showScenarioEditor(&owner,root);CHECK(done);
    qInfo()<<"U03 actual 100x2 rectangular selection, initial invalid rollback, valid CLI byte parity, one undo/redo, frozen/read-only/bounds passed";
}
