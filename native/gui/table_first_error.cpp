#include "gui/table_first_error.hpp"
#include "gui/table_retest.hpp"
#include "gui/mini_wave.hpp"
#include "gui/event_values.hpp"
#include "sim/table_check.hpp"
#include "core/project_ir.hpp"
#include <QtWidgets>

namespace svut::desktop {
namespace {
QString str(const std::string& value){return QString::fromStdString(value);}
QString inputs(const TableReceipt& receipt,int cycle) {
    const auto& table=receipt.table;
    const auto& rows=table.at("rows");
    const auto index=cycle-table.at("latency").get<int>();
    if(index<0||index>=int(rows.size()))return "空拍或排空期间 · 无对应输入";
    QStringList signalsIn;
    for(const auto& [name,value]:rows.at(index).items())
        if(!table.at("masks").contains(name))signalsIn<<str(name)+"="+str(value);
    return QString("输入拍 %1   ·   ").arg(index)+signalsIn.join("   ");
}
QLabel* label(QLayout* layout,const QString& id,const QString& text) {
    auto* view=new QLabel;
    view->setObjectName(id);
    view->setTextFormat(Qt::PlainText);
    view->setWordWrap(true);
    view->setTextInteractionFlags(Qt::TextSelectableByMouse);
    view->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
    view->setText(text);
    layout->addWidget(view);
    return view;
}

class FailureDialog final: public QDialog {
public:
    using QDialog::QDialog;
    TableRetest* retry=nullptr;
    void reject() override {
        if(!retry||!retry->running())QDialog::reject();
    }
};

QString value(const event_values::Analysis& result,event_values::Operand key,bool sign){
    using namespace event_values;
    const auto decimal=format(result,key,sign?Format::signed_decimal:Format::unsigned_decimal);
    if(decimal.state==FormatState::available)return str(decimal.text);
    const auto bits=format(result,key,Format::binary);
    return bits.state==FormatState::available?str(bits.text):QString("—");
}

void timeline(QVBoxLayout* layout,const TableReceipt& original,const TableInputs& frozen,
              QLabel* issue,QLabel* input,int cycle){
    if(original.seed.isEmpty()){
        label(layout,"on05TableLegacy","旧记录未采集可核验的物理采样时间，保留原始事务。");
        return;
    }
    const auto path=QFileInfo(original.path).absolutePath()+"/simulation.log";
    const auto& result=original.result;
    const auto& first=result.at("audit").at("first_issue");
    const auto& identity=result.at("event_identity");
    const auto src=path.toStdString();
    const events::SourceStamp expected{events::file_identity(src),result.at("log_sha256")};
    auto index=std::make_shared<events::Index>(events::index_file(src,events::deep_limit,{},expected));
    if(!index->summary.complete()||identity.at("run_id")!=index->summary.run||
       identity.at("task_id")!=index->summary.task||index->deep.empty())
        throw std::runtime_error("实测事件与原始运行不一致");
    const auto doc=ir::parse(frozen.irBytes,"project.json");
    const auto spec=table_check::layout(doc);
    int target=-1;
    QSet<QString> signedFields;
    for(const auto& col:spec.columns)if(col.is_signed)signedFields<<str(col.name);
    for(const auto& event:index->deep){
        if(!event.tick||!event.time_fs||*event.tick>2050||!event.seq||event.seq>index->deep.size())
            throw std::runtime_error("缺少可核对的事件时间");
        if(int(*event.tick)==cycle&&first.at("field")==event.field)target=int(event.seq)-1;
    }
    // A bounded/legacy stream lacking an exact field match must retain
    // the actual V1 failure, not silently substitute the nearest sample.
    if(target<0){
        label(layout,"on05TableLimited","原日志未保留该字段的逐位采样，保留原判。请核对原始波形。");
        return;
    }
    auto* table=new QTableWidget(int(index->deep.size()),7);
    table->setObjectName("on05TableEvents");
    table->setHorizontalHeaderLabels({"事务","采样拍","字段","期望","实测","类别","时间 (fs)"});
    table->setAccessibleName("采样时间轴，选择行联动输入、字段和波形");
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->horizontalHeader()->setMinimumSectionSize(84);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(27);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setFixedHeight(table->horizontalHeader()->sizeHint().height()+
                          table->verticalHeader()->defaultSectionSize()*5+2*table->frameWidth());
    layout->addWidget(table);
    for(const auto& event:index->deep){
        const auto analyzed=event_values::analyze(event);
        const auto sign=signedFields.contains(str(event.field));
        const QStringList cells{
            event.input_seq?QString::number(*event.input_seq):QString("—"),
            QString::number(*event.tick),str(event.field),
            value(analyzed,event_values::Operand::expected,sign),
            value(analyzed,event_values::Operand::actual,sign),
            event.kind=="SAMPLE"?QString("有效信号"):str(event.result),QString::number(*event.time_fs)};
        for(int i=0;i<cells.size();++i){
            auto* cell=new QTableWidgetItem(cells[i]);
            cell->setToolTip(cells[i].toHtmlEscaped());
            table->setItem(int(event.seq)-1,i,cell);
        }
    }
    mini_wave::Context context;
    if(!original.wavePath.isEmpty()&&QFileInfo(original.wavePath).size()<=16*1024*1024)
        context.wave=mini_wave::WaveSource{original.wavePath.toStdString(),result.at("exported_evidence").at("quick.vcd"),
                                          index->source.digest,index->summary.run,index->summary.task};
    else context.reason=original.wavePath.isEmpty()?"本次没有 VCD":"VCD 超过 16 MiB，请用外部查看器打开原件";
    auto hint=[&](const std::string& pin,const char* role){
        context.hints.push_back({pin,"svut_quick_top.q_"+pin,role,true});
    };
    hint(result.at("project").at("clock"),"时钟");
    hint(result.at("project").at("reset"),"复位");
    hint(original.table.at("input_valid"),"输入 valid");
    hint(original.table.at("output_valid"),"输出 valid");
    auto* tabs=new QTabWidget;
    tabs->setObjectName("on05TableDetail");
    layout->addWidget(tabs,1);
    auto* wave=new MiniWavePanel;
    auto* bits=new EventValuePanel;
    tabs->addTab(wave,"微波形");
    auto* scroll=new QScrollArea;
    scroll->setWidgetResizable(true);scroll->setWidget(bits);
    tabs->addTab(scroll,"字段值与差异位");
    wave->setEventSelector([table](std::uint64_t seq){
        if(seq>0&&seq<=std::uint64_t(table->rowCount()))table->setCurrentCell(int(seq)-1,2);
    });
    wave->setActive(true);
    QObject::connect(table,&QTableWidget::currentCellChanged,table,[=](int row,int,int old,int){
        if(row==old||row<0)return;
        const auto& event=index->deep.at(row);
        const auto at=[&](int col){return table->item(row,col)->text();};
        issue->setText(row==target?original.firstIssue:
            QString("事务 %1 · 拍 %2 · %3 · %4 · 期望 %5，实测 %6").arg(at(0),at(1),at(2),at(5),at(3),at(4)));
        input->setText(inputs(original,int(*event.tick))+"   ·   采样 "+at(6)+" fs");
        auto current=context;
        current.hints.insert(current.hints.begin(),{event.field,"svut_quick_top.q_"+event.field,"选中字段",true});
        for(const auto& col:spec.columns)if(col.input&&original.table.at("input_valid")!=col.name&&current.hints.size()<10)
            current.hints.push_back({col.name,"svut_quick_top.q_"+col.name,"输入",true});
        wave->bind(index,event.seq,std::move(current),path);
        bits->setEvent(event);
    });
    table->setCurrentCell(target,2);
    table->scrollToItem(table->item(target,2),QAbstractItemView::PositionAtCenter);
    table->setFocus(Qt::OtherFocusReason);
}
}

bool isTableFailure(const TableReceipt& receipt) {
    return receipt.id.startsWith("table-")&&receipt.verified()&&receipt.audit=="FAIL"&&
           !receipt.firstIssue.isEmpty()&&receipt.result.contains("table");
}

void showTableFailure(QWidget* parent,const QString& root,const QString& id,
                      bool focusRetest,TableFailureActions actions) {
    TableInputs frozen;
    const auto original=inspectTableReceipt(root,id,frozen);
    if(!isTableFailure(original)){
        QMessageBox::warning(parent,"表格首错","原判已无法核验，请恢复原始证据后刷新。");
        return;
    }
    auto* dialog=new FailureDialog(parent);
    dialog->setObjectName("on05TableDialog");
    dialog->setWindowTitle("表格首错与波形");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* frame=new QVBoxLayout(dialog);
    auto* body=new QWidget;
    auto* layout=new QVBoxLayout(body);
    layout->setContentsMargins(4,4,4,4);layout->setSpacing(4);
    auto* scroll=new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);scroll->setWidget(body);
    frame->addWidget(scroll,1);
    const auto seed=original.seed.isEmpty()?QString("未采集"):original.seed;
    auto* title=label(layout,"on05TableParent",QFileInfo(root).fileName()+" · 固定 seed "+seed+" · 父失败 "+id);
    title->setToolTip(id.toHtmlEscaped());
    auto* issue=label(layout,"on05TableIssue",original.firstIssue);
    auto bold=issue->font();bold.setBold(true);issue->setFont(bold);
    bool ok=false;
    const auto cycle=str(original.result.at("audit").at("first_issue").at("cycle")).toInt(&ok);
    auto* input=label(layout,"on05TableInputs",ok?inputs(original,cycle):QString("输入拍未采集"));
    try{if(ok)timeline(layout,original,frozen,issue,input,cycle);}
    catch(const std::exception& e){label(layout,"on05TableLimited","波形无法核验 · "+QString::fromUtf8(e.what()));}
    dialog->retry=new TableRetest(dialog,root,original,focusRetest,std::move(actions));
    frame->addWidget(dialog->retry);
    auto* close=new QDialogButtonBox(QDialogButtonBox::Close);
    close->button(QDialogButtonBox::Close)->setText("返回结果");
    QObject::connect(close,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    frame->addWidget(close);
    const auto area=parent->screen()->availableGeometry().size();
    dialog->resize(QSize(1100,900).boundedTo(area-QSize(50,65)));
    dialog->open();
}
}
