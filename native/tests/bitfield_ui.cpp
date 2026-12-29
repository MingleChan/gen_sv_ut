#include "gui/event_values.hpp"
#include "sim/trust_identity.hpp"
#include "core/project_ir.hpp"
#include "event_value_fixture.hpp"
#include <QtWidgets>
#include <QtTest>
#include <QClipboard>
#define CHECK(x) do{if(!(x)){qCritical()<<__LINE__<<#x;return 1;}}while(false)
namespace {
bool write(const QString& path,const QByteArray& bytes){
    QSaveFile file(path);return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit();
}
bool click(QScrollArea& scroll,QWidget* w){
    if(!w||!w->isEnabled()||!w->isVisible())return false;
    scroll.ensureWidgetVisible(w,12,12);QApplication::processEvents();QTest::mouseClick(w,Qt::LeftButton);return true;
}
void choose(QScrollArea& scroll,QComboBox* combo,int index){
    scroll.ensureWidgetVisible(combo,12,12);combo->setFocus();QTest::keyClick(combo,Qt::Key_Home);
    for(int i=0;i<index;++i)QTest::keyClick(combo,Qt::Key_Down);
}
int rowNamed(QTableWidget* table,const QString& path){
    for(int i=0;i<table->rowCount();++i)if(table->item(i,0)->text()==path)return i;return -1;
}
bool fieldClick(QScrollArea& scroll,QTableWidget* table,int row){
    if(row<0)return false;
    scroll.ensureWidgetVisible(table,12,12);table->scrollToItem(table->item(row,0),QAbstractItemView::PositionAtCenter);
    QApplication::processEvents();auto rect=table->visualItemRect(table->item(row,0));
    if(rect.isEmpty())return false;QTest::mouseClick(table->viewport(),Qt::LeftButton,Qt::NoModifier,rect.center());return true;
}
bool screenshot(QWidget& w,const QString& name){
    const auto dir=qEnvironmentVariable("SVUT_D09_SCREENSHOT_DIR");
    return dir.isEmpty()||(QDir().mkpath(dir)&&w.grab().save(QDir(dir).filePath(name+".png")));
}
const QByteArray types=R"sv(package fields;
parameter int N=9;
typedef enum logic [1:0] { IDLE=2'b00, BUSY=2'b01 } opcode_t;
typedef logic signed [N-1:0] crc_t;
typedef struct packed {
 opcode_t op;
 crc_t crc;
 logic [0:4] asc;
} header_t;
typedef struct packed {
 logic [31:0] payload;
 header_t hdr;
 logic signed [15:0] tail;
} packet64;
typedef struct packed {
 packet64 upper;
 packet64 lower;
} packet128;
endpackage
)sv";
}
int main(int argc,char** argv){
    QApplication app(argc,argv);CHECK(argc==3);
    QTemporaryDir tmp;CHECK(tmp.isValid());
    const QString cli=QFileInfo(QString::fromUtf8(argv[1])).absoluteFilePath();
    const QString typePath=tmp.filePath("fields.sv"),rtl=tmp.filePath("top.sv"),list=tmp.filePath("rtl.f"),root=tmp.filePath("project");
    CHECK(write(typePath,types));
    CHECK(write(rtl,R"sv(module d09_dut #(parameter int N=9)(
 input logic clk,rst_n,valid_i,input logic [127:0] in_data,
 output logic [127:0] data_o,output logic valid_o);
 typedef logic [127:0] bus_t;
 always_ff @(posedge clk or negedge rst_n)
  if(!rst_n) begin data_o<=0;valid_o<=0;end
  else begin data_o<=in_data;valid_o<=valid_i;end
endmodule
)sv"));
    CHECK(write(list,"fields.sv\ntop.sv\n"));
    CHECK(QProcess::execute(cli,{"project-ir","create",list,root,"-m","d09_dut"})==0);
    auto doc=svut::ir::load(std::filesystem::path(root.toStdString()));
    // Actual E06 project/source identity capture. Controlled fixture tool
    // identity, deliberately no commercial simulator/build qualification.
    svut::trust::Request req;req.project=std::filesystem::path(root.toStdString());req.cli=cli.toStdString();req.make=cli.toStdString();
    req.observeBuild=false;req.compileArgs={cli.toStdString(),"-sv","-top","tb_top","-timescale","1ns/1ps","-filelist","../rtl/rtl.f","-filelist","../tb/tb.f","-logfile","log/comp.log"};
    auto identity=svut::trust::capture(req).identity;
    if(!identity.at("problems").empty())qCritical()<<QString::fromStdString(identity.dump(2));
    CHECK(svut::trust::valid(identity)&&identity.at("problems").empty());
    std::string exp(128,'0'),act=exp,mask(128,'1');
    act[127-93]='1';act[127-88]='x';exp[127-87]='z';mask[127-88]='0';mask[127-87]='0';act[127-21]='1';act[127-79]='1';
    auto event=d03_fixture::event(128,exp,act,mask,"DIFF");
    auto proof=svut::trust::run_proof(event.run,identity,identity);
    CHECK(svut::trust::valid_run(proof,event.run)&&!proof.at("verified").get<bool>());
    QScrollArea view;view.setWidgetResizable(true);
    auto* p=new svut::desktop::EventValuePanel;view.setWidget(p);view.resize(1450,960);view.show();
    p->setDecodeContext(root,proof,QString::fromStdString(event.run));p->setEvent(event);
    auto* toggle=p->findChild<QPushButton*>("bitfieldToggle");
    auto* pane=p->findChild<QWidget*>("bitfieldPanel");
    auto* source=p->findChild<QPlainTextEdit*>("bitfieldSource");
    auto* mode=p->findChild<QComboBox*>("bitfieldMode");
    auto* projectFile=p->findChild<QComboBox*>("bitfieldProjectSource");
    auto* load=p->findChild<QPushButton*>("bitfieldLoadProjectSource");
    auto* candidates=p->findChild<QComboBox*>("bitfieldTypeCandidates");
    auto* type=p->findChild<QLineEdit*>("bitfieldType");
    auto* discover=p->findChild<QPushButton*>("bitfieldDiscoverTypes");
    auto* span=p->findChild<QCheckBox*>("bitfieldSourceSpan");
    auto* params=p->findChild<QLineEdit*>("bitfieldParameters");
    auto* apply=p->findChild<QPushButton*>("bitfieldApply");
    auto* importButton=p->findChild<QPushButton*>("bitfieldImport");
    auto* exportButton=p->findChild<QPushButton*>("bitfieldExport");
    auto* exchange=p->findChild<QPlainTextEdit*>("bitfieldDescriptor");
    auto* fields=p->findChild<QTableWidget*>("bitfieldFields");
    auto* status=p->findChild<QLabel*>("bitfieldStatus");
    auto* numeric=p->findChild<QLabel*>("bitfieldSelectedValue");
    auto* scope=p->findChild<QLabel*>("bitfieldScope");
    auto* bus=p->findChild<QTableView*>("eventValueBitTable");
    CHECK(toggle&&pane&&source&&mode&&projectFile&&load&&candidates&&type&&discover&&span&&params&&apply&&importButton&&exportButton&&exchange&&fields&&status&&scope&&bus&&numeric);
    QTest::qWait(20);CHECK(click(view,toggle));
    int packageIndex=-1,topIndex=-1;
    for(int i=0;i<projectFile->count();++i){
        if(QFileInfo(projectFile->itemData(i).toString()).fileName()=="fields.sv")packageIndex=i;
        if(QFileInfo(projectFile->itemData(i).toString()).fileName()=="top.sv")topIndex=i;
    }
    CHECK(packageIndex>0&&topIndex>0);
    choose(view,projectFile,packageIndex);CHECK(projectFile->currentIndex()==packageIndex&&click(view,load));
    CHECK(source->toPlainText()==QString::fromUtf8(types)&&candidates->count()>=6);
    auto target=candidates->findText("fields::packet128");CHECK(target>0);
    choose(view,candidates,target);CHECK(type->text()=="fields::packet128"&&click(view,apply));
    if(pane->property("bitfieldState").toString()!="ready")qCritical()<<status->text()<<scope->text();
    CHECK(pane->property("bitfieldState").toString()=="ready"&&fields->rowCount()==10);
    CHECK(scope->text().contains("原运行 E06 参数/IR 已核对"));
    const auto crc=rowNamed(fields,"upper.hdr.crc");
    CHECK(crc>=0&&fields->item(crc,1)->text()=="[93:85]"&&fields->item(crc,2)->text()=="[8:0]");
    CHECK(fields->item(crc,4)->text()=="0b000000z00"&&fields->item(crc,5)->text()=="0b10000x000"&&
          fields->item(crc,6)->text()=="0b111110011"&&fields->item(crc,7)->text().contains("已知差异 1"));
    const auto tail=rowNamed(fields,"upper.tail");
    CHECK(fieldClick(view,fields,tail)&&fields->currentRow()==tail&&numeric->text().contains("有符号十进制")&&numeric->text().contains("-32768"));
    CHECK(fieldClick(view,fields,crc));
    CHECK(fields->currentRow()==crc&&fields->selectionModel()->selectedRows().size()==1&&fields->selectionModel()->selectedRows().first().row()==crc);
    CHECK(numeric->text().contains("含 X/Z，数值未知"));
    CHECK(bus->property("bitfieldSelectedName").toString()=="upper.hdr.crc"&&bus->property("bitfieldMsb").toInt()==93&&bus->property("bitfieldLsb").toInt()==85);
    CHECK(bus->currentIndex().data(Qt::UserRole).toInt()==93);
    const auto x=bus->model()->index(127-88,2),xm=bus->model()->index(127-88,3);
    CHECK(x.data().toString()=="x"&&xm.data().toString()=="0"&&xm.data(Qt::UserRole+1).toBool()&&xm.data(Qt::FontRole).value<QFont>().bold());
    CHECK(!bus->model()->index(127-84,3).data(Qt::UserRole+1).toBool());
    CHECK(screenshot(*p,"D09-nested-crc-mask"));
    const auto low=bus->model()->index(127-21,0);view.ensureWidgetVisible(bus,12,12);bus->scrollTo(low,QAbstractItemView::PositionAtCenter);
    QApplication::processEvents();CHECK(bus->visualRect(low).isValid());
    QTest::mouseClick(bus->viewport(),Qt::LeftButton,Qt::NoModifier,bus->visualRect(low).center());
    CHECK(fields->property("selectedField").toString()=="lower.hdr.crc"&&bus->currentIndex().data(Qt::UserRole).toInt()==21);
    const auto lower=rowNamed(fields,"lower.hdr.crc");
    CHECK(fields->currentRow()==lower&&fields->selectionModel()->selectedRows().size()==1&&fields->selectionModel()->selectedRows().first().row()==lower);
    CHECK(numeric->text().contains("实际 1"));
    CHECK(click(view,exportButton));const auto exported=exchange->toPlainText();CHECK(!exported.isEmpty()&&QApplication::clipboard()->text()==exported);
    CHECK(click(view,importButton)&&pane->property("bitfieldState").toString()=="ready");
    // A copied identical canonical document is not the producing project.
    const auto copied=tmp.filePath("copy");CHECK(QDir().mkpath(copied));
    for(const auto n:{QString("svut.project.json"),QString(".ut-state.json")})
        CHECK(QFile::copy(QDir(root).filePath(n),QDir(copied).filePath(n)));
    p->setDecodeContext(copied,proof,QString::fromStdString(event.run));
    CHECK(click(view,importButton)&&pane->property("bitfieldState").toString()=="invalid"&&scope->text().contains("project path differs"));
    p->setDecodeContext(root,proof,QString::fromStdString(event.run));
    CHECK(click(view,importButton)&&pane->property("bitfieldState").toString()=="ready");

    // Unsupported whole RTL keeps exact raw text. Select the package
    // again and deliberately change the actual canonical parameter set.
    choose(view,projectFile,topIndex);CHECK(click(view,load));
    CHECK(source->toPlainText().contains("module d09_dut")&&fields->rowCount()==0&&status->text().contains("原文保留"));
    // Explicitly select the supported typedef within the otherwise
    // unsupported full module, using the actual text editor keyboard.
    CHECK(click(view,span));view.ensureWidgetVisible(source,12,12);source->setFocus();
    QTest::keyClick(source,Qt::Key_Home,Qt::ControlModifier);
    for(int i=0;i<3;++i)QTest::keyClick(source,Qt::Key_Down);
    QTest::keyClick(source,Qt::Key_Home);QTest::keyClick(source,Qt::Key_End,Qt::ShiftModifier);
    CHECK(source->textCursor().selectedText().contains("typedef logic [127:0] bus_t;"));
    CHECK(click(view,discover)&&candidates->findText("bus_t")>0);
    choose(view,candidates,candidates->findText("bus_t"));
    CHECK(click(view,apply)&&pane->property("bitfieldState").toString()=="ready"&&fields->rowCount()==1&&scope->text().contains("原文 SHA"));
    CHECK(click(view,exportButton)&&click(view,importButton)&&pane->property("bitfieldState").toString()=="ready");
    CHECK(screenshot(*p,"D09-explicit-span"));
    choose(view,projectFile,packageIndex);CHECK(click(view,load));
    target=candidates->findText("fields::packet128");CHECK(target>0);choose(view,candidates,target);
    CHECK(click(view,apply)&&pane->property("bitfieldState").toString()=="ready");
    exchange->setPlainText(exported);
    doc["parameter_sets"][0]["values"]["N"]="10";
    CHECK(write(QDir(root).filePath(QString::fromLatin1(svut::ir::filename)),QByteArray::fromStdString(doc.dump(2))));
    CHECK(QTest::qWaitFor([&]{return pane->property("bitfieldState").toString()!="ready";},3000));
    CHECK(fields->rowCount()==0&&!bus->property("bitfieldSelectedName").isValid());
    CHECK(click(view,importButton));CHECK(pane->property("bitfieldState").toString()=="invalid"&&fields->rowCount()==0);
    CHECK(status->text().contains("parameter identity")&&scope->text().contains("仅本任务用户解释"));
    CHECK(source->toPlainText()==QString::fromUtf8(types));CHECK(screenshot(*p,"D09-stale-parameter"));
    choose(view,mode,1);source->setPlainText("head,127,64,unsigned\nbody,63,0,signed");
    CHECK(click(view,apply)&&pane->property("bitfieldState").toString()=="ready"&&fields->rowCount()==2);
    CHECK(scope->text().contains("用户解释"));
    CHECK(click(view,exportButton));const auto manual=exchange->toPlainText();
    source->setPlainText("head,127,63,unsigned\nbody,63,0,signed");
    CHECK(click(view,apply)&&pane->property("bitfieldState").toString()=="invalid"&&status->text().contains("overlapping"));
    source->setPlainText("head,127,65,unsigned\nbody,63,0,signed");
    CHECK(click(view,apply)&&pane->property("bitfieldState").toString()=="invalid"&&status->text().contains("hole"));
    exchange->setPlainText(manual);CHECK(click(view,importButton)&&pane->property("bitfieldState").toString()=="ready");
    params->setText("N=11");CHECK(pane->property("bitfieldState").toString()=="unbound"&&fields->rowCount()==0);
    CHECK(click(view,importButton)&&pane->property("bitfieldState").toString()=="invalid");

    const auto real=d03_fixture::real_event(argv[2]);p->setEvent(real);
    CHECK(fields->rowCount()==0&&exchange->toPlainText().isEmpty());
    choose(view,mode,1);source->setPlainText("hi,7,4,unsigned\nlo,3,0,unsigned");
    CHECK(click(view,apply)&&fields->rowCount()==2&&fields->item(0,5)->text()=="0b0101");
    CHECK(fieldClick(view,fields,0)&&bus->property("bitfieldMsb").toInt()==7);
    CHECK(screenshot(*p,"D09-real-e03"));
    p->reset();CHECK(fields->rowCount()==0&&!exportButton->isEnabled()&&!bus->property("bitfieldSelectedName").isValid());
    qInfo()<<"D09 actual E06 source/type discovery, raw 128-bit CRC/mask mouse linkage, stale parameter/path/type import, real backend event and reset";
}
