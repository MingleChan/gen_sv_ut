#include "gui/event_values.hpp"
#include "gui/bitfield.hpp"
#include <QtWidgets>
#include <QClipboard>
#include <QScopedValueRollback>
#include <algorithm>

namespace svut::desktop {
namespace {
using namespace event_values;
QString text(const std::string& value){return QString::fromStdString(value);}
QString number(const std::optional<std::uint64_t>& n){return n?QString::number(qulonglong(*n)):QString("未采集");}
QString known(const std::string& s){return s.empty()?QString("未采集"):text(s);}
QString raw(std::optional<char> c){return c?QString(QChar::fromLatin1(*c)):QString("—");}
enum class Filter {all,differences,unknowns,masked,missing};
QString bitState(const BitDetail& bit){
    QString state;
    switch(bit.state){
    case BitState::known_equal:state="已知相同";break;
    case BitState::known_difference:state="已知差异";break;
    case BitState::unknown:state="X/Z 未知";break;
    case BitState::masked:state="掩码排除";break;
    case BitState::mask_missing:state="掩码未采集";break;
    case BitState::operand_missing:state="值未采集";break;
    }
    if(bit.raw_unknown&&bit.state!=BitState::unknown)state+=" · 原始 X/Z";
    if(bit.raw_missing&&bit.state!=BitState::operand_missing)state+=" · 原始值缺失";
    if(bit.raw_known_difference&&bit.state!=BitState::known_difference)state+=" · 原始差异（未比较）";
    return state;
}
QString formatState(FormatState s) {
    switch(s){
    case FormatState::available:return "available";
    case FormatState::missing:return "missing";
    case FormatState::unknown_value:return "unknown";
    case FormatState::unsupported:return "unsupported";
    case FormatState::invalid:return "invalid";
    }
    return "invalid";
}
QString displayText(const Formatted& f) {
    switch(f.state){
    case FormatState::available:return text(f.text);
    case FormatState::missing:return "— 未采集";
    case FormatState::unknown_value:return "— 含 X/Z，数值未知";
    case FormatState::unsupported:return "— 位宽超出 1024 位显示范围";
    case FormatState::invalid:return "— 无效证据或格式";
    }
    return "—";
}
QPlainTextEdit* valueEdit(const char* name,const QString& title){
    auto* edit=new QPlainTextEdit;
    edit->setObjectName(name);
    edit->setAccessibleName(title);
    edit->setReadOnly(true);edit->setLineWrapMode(QPlainTextEdit::NoWrap);
    edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    edit->setMaximumBlockCount(1);
    const int line=edit->fontMetrics().height();
    edit->setMinimumHeight(line+32);edit->setMaximumHeight(line+40);
    edit->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    return edit;
}
void setValue(QPlainTextEdit* edit,const Formatted& f) {
    const auto display=displayText(f);
    edit->setPlainText(display);
    edit->setProperty("valueState",formatState(f.state));
    edit->setProperty("valueWidth",f.width?QVariant::fromValue(qulonglong(*f.width)):QVariant());
    edit->setProperty("valuePadding",f.left_padding);
    edit->setProperty("valueUnknown",f.has_unknown);
    const auto note=f.width?QString("原始位宽 %1 位").arg(qulonglong(*f.width)):QString("原始位宽未采集");
    edit->setAccessibleDescription(note+" · "+display);
    edit->setToolTip(note+(f.left_padding?QString(" · HEX 显示高端补 %1 位，非原始位").arg(f.left_padding):QString{}));
    edit->moveCursor(QTextCursor::Start);
}
}

class EventValuePanel::BitModel final : public QAbstractTableModel {
    const Analysis* current=nullptr;
    std::vector<std::size_t> rows;
    std::optional<BitfieldPanel::Range> range;
public:
    explicit BitModel(QObject* parent):QAbstractTableModel(parent){}
    void reload(const Analysis& view,Filter f){
        beginResetModel();
        current=&view;rows.clear();
        // The top row is always the highest real bit. No padding row.
        for(std::size_t i=view.bits.size();i>0;--i){
            const auto& b=view.bits[i-1];
            const bool include=f==Filter::all||
                (f==Filter::differences&&b.state==BitState::known_difference)||
                (f==Filter::unknowns&&b.raw_unknown)||
                (f==Filter::masked&&b.state==BitState::masked)||
                (f==Filter::missing&&(b.raw_missing||!b.mask));
            if(include)rows.push_back(i-1);
        }
        endResetModel();
    }
    void highlight(std::optional<BitfieldPanel::Range> next){
        range=std::move(next);
        if(rowCount())emit dataChanged(index(0,0),index(rowCount()-1,4));
    }
    int rowFor(unsigned position) const {
        if(!current)return -1;
        auto it=std::find(rows.begin(),rows.end(),static_cast<std::size_t>(position));
        return it==rows.end()?-1:static_cast<int>(it-rows.begin());
    }
    int rowCount(const QModelIndex& parent={}) const override{return parent.isValid()?0:static_cast<int>(rows.size());}
    int columnCount(const QModelIndex& parent={})const override{return parent.isValid()?0:5;}
    QVariant headerData(int col,Qt::Orientation o,int role)const override {
        if(o==Qt::Horizontal&&role==Qt::DisplayRole&&col>=0&&col<5)
            return QStringList{"物理位（LSB=0）","期望","实际","掩码","判定"}[col];
        return {};
    }
    QVariant data(const QModelIndex& ix,int role)const override{
        if(!current||!ix.isValid()||ix.row()<0||ix.row()>=rowCount()||ix.column()<0||ix.column()>=5)return {};
        const auto physical=rows[static_cast<std::size_t>(ix.row())];
        if(physical>=current->bits.size())return {}; // during an event/reset model transition
        const auto& b=current->bits[physical];
        const bool highlighted=range&&b.position>=range->lsb&&b.position<=range->msb;
        const auto fieldNote=highlighted?QString(" · 位域 ")+range->name:QString{};
        if(role==Qt::DisplayRole) switch(ix.column()){
            case 0:return int(b.position);
            case 1:return raw(b.expected);
            case 2:return raw(b.actual);
            case 3:return raw(b.mask);
            case 4:return bitState(b)+fieldNote;
        }
        if(role==Qt::UserRole)return int(b.position);
        if(role==Qt::UserRole+1)return highlighted;
        if(role==Qt::FontRole&&highlighted){QFont bold;bold.setBold(true);return bold;}
        if(role==Qt::ToolTipRole||role==Qt::AccessibleTextRole||role==Qt::AccessibleDescriptionRole)
            return QString("物理位 %1，期望 %2，实际 %3，掩码 %4，%5").arg(b.position)
                .arg(raw(b.expected),raw(b.actual),raw(b.mask),bitState(b)+fieldNote);
        if(role==Qt::TextAlignmentRole&&ix.column()!=4)return int(Qt::AlignCenter);
        return {};
    }
};

EventValuePanel::EventValuePanel(QWidget* parent):QWidget(parent) {
    setObjectName("eventValuePanel");
    setAccessibleName("原始四态值与差异位");
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(6);

    auto* heading=new QHBoxLayout;
    identity=new QLabel;identity->setObjectName("eventValueIdentity");
    identity->setAccessibleName("事件字段与身份");
    identity->setTextFormat(Qt::PlainText);identity->setWordWrap(true);
    identity->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
    copy=new QPushButton("复制原始事件");copy->setObjectName("eventValueCopyRaw");
    copy->setAutoDefault(false);copy->setAccessibleName("复制完整原始 V2 事件和身份");
    copy->setToolTip("复制原始 V2 记录的四态值、掩码、字段和身份，不复制推断值。");
    heading->addWidget(identity,1);heading->addWidget(copy);
    layout->addLayout(heading);

    auto* controls=new QHBoxLayout;
    controls->addWidget(new QLabel("值显示"));
    formatControl=new QComboBox;formatControl->setObjectName("eventValueFormat");
    formatControl->setAccessibleName("值显示格式");
    formatControl->addItem("HEX",int(Format::hex));
    formatControl->addItem("BIN",int(Format::binary));
    formatControl->addItem("无符号十进制",int(Format::unsigned_decimal));
    formatControl->addItem("有符号十进制",int(Format::signed_decimal));
    formatControl->addItem("有符号 Q",int(Format::signed_q));
    controls->addWidget(formatControl);
    controls->addWidget(new QLabel("分数位 F"));
    fraction=new QSpinBox;fraction->setObjectName("eventValueFraction");
    fraction->setAccessibleName("有符号 Q 格式的小数位数");
    fraction->setToolTip("显式有符号二补码整数 ÷ 2^F；不推断 RTL 的物理 Q 格式。");
    fraction->setRange(0,0);controls->addWidget(fraction);
    controls->addStretch();layout->addLayout(controls);

    state=new QLabel;state->setObjectName("eventValueState");
    state->setAccessibleName("原始位宽与显示填充");
    state->setWordWrap(true);state->setTextFormat(Qt::PlainText);layout->addWidget(state);
    auto* values=new QGridLayout;
    expected=valueEdit("eventValueExpected","原始期望值（当前显示格式）");
    actual=valueEdit("eventValueActual","原始实际值（当前显示格式）");
    mask=valueEdit("eventValueMask","原始比较掩码");
    values->addWidget(new QLabel("期望"),0,0);values->addWidget(expected,0,1);
    values->addWidget(new QLabel("实际"),1,0);values->addWidget(actual,1,1);
    values->addWidget(new QLabel("掩码"),2,0);values->addWidget(mask,2,1);
    values->setColumnStretch(1,1);layout->addLayout(values);

    summary=new QLabel;summary->setObjectName("eventValueSummary");
    summary->setAccessibleName("位差异、未知、屏蔽与缺失计数");
    summary->setWordWrap(true);summary->setTextFormat(Qt::PlainText);
    summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(summary);
    bitfieldToggle=new QPushButton("具名位域 / Packed Struct");
    bitfieldToggle->setObjectName("bitfieldToggle");bitfieldToggle->setCheckable(true);bitfieldToggle->setAutoDefault(false);
    bitfieldToggle->setAccessibleName("展开具名位域和自定义映射");
    layout->addWidget(bitfieldToggle,0,Qt::AlignLeft);
    bitfields=new BitfieldPanel(this);layout->addWidget(bitfields);bitfields->hide();

    auto* navigation=new QHBoxLayout;
    filter=new QComboBox;filter->setObjectName("eventValueFilter");
    filter->setAccessibleName("筛选物理位");
    filter->addItem("全部真实位",int(Filter::all));
    filter->addItem("已比较的已知差异",int(Filter::differences));
    filter->addItem("全部原始 X/Z",int(Filter::unknowns));
    filter->addItem("掩码排除",int(Filter::masked));
    filter->addItem("证据缺失",int(Filter::missing));
    navigation->addWidget(filter,1);
    navigation->addWidget(new QLabel("位号"));
    bit=new QSpinBox;bit->setObjectName("eventValueBit");bit->setRange(0,0);
    bit->setAccessibleName("真实物理位号，最低位0");
    navigation->addWidget(bit);
    jump=new QPushButton("定位");jump->setAutoDefault(false);
    jump->setObjectName("eventValueJump");jump->setAccessibleName("定位真实物理位");
    jump->setToolTip("若目标位被筛选隐藏，恢复全部真实位后定位。");
    navigation->addWidget(jump);layout->addLayout(navigation);

    table=new QTableView;table->setObjectName("eventValueBitTable");
    table->setAccessibleName("原始位和比较判据");
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAlternatingRowColors(true);table->setMinimumHeight(130);
    model=new BitModel(table);table->setModel(model);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(4,QHeaderView::ResizeToContents);
    table->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    layout->addWidget(table,1);

    connect(formatControl,&QComboBox::currentIndexChanged,this,[this]{if(!updating){refreshEnabled();refreshValues();}});
    connect(fraction,qOverload<int>(&QSpinBox::valueChanged),this,[this]{if(!updating)refreshValues();});
    connect(filter,&QComboBox::currentIndexChanged,this,[this]{if(!updating)refreshRows();});
    connect(jump,&QPushButton::clicked,this,[this]{jumpToBit();});
    connect(bitfieldToggle,&QPushButton::toggled,this,[this](bool open){bitfields->setVisible(open);});
    bitfields->setHighlight([this](std::optional<BitfieldPanel::Range> range,bool jumpField){
        model->highlight(range);
        table->setProperty("bitfieldMsb",range?QVariant(range->msb):QVariant());
        table->setProperty("bitfieldLsb",range?QVariant(range->lsb):QVariant());
        table->setProperty("bitfieldSelectedName",range?QVariant(range->name):QVariant());
        if(range&&jumpField&&current.state==State::ready){
            // Do not move focus or bounce a bus-selection callback back
            // into the field view while its mouse/keyboard selection is
            // still being finalized by Qt. Navigate the bus independently.
            QScopedValueRollback<bool> guard(updating,true);
            filter->setCurrentIndex(0);bit->setValue(int(range->msb));
            refreshRows();
            const auto row=model->rowFor(range->msb);
            if(row>=0){
                const auto ix=model->index(row,0);
                table->setCurrentIndex(ix);table->selectRow(row);
                table->scrollTo(ix,QAbstractItemView::PositionAtCenter);
            }
        }
    });
    connect(table->selectionModel(),&QItemSelectionModel::currentRowChanged,this,[this](const QModelIndex& row){
        if(!updating&&row.isValid()){
            QSignalBlocker quiet(bit);
            bit->setValue(row.data(Qt::UserRole).toInt());
            bitfields->selectBit(unsigned(bit->value()));
        }
    });
    connect(copy,&QPushButton::clicked,this,[this]{
        if(!rawEvent.isEmpty())QApplication::clipboard()->setText(rawEvent);
    });
    reset();
}
void EventValuePanel::refreshEnabled(){
    const bool available=current.state==State::ready;
    formatControl->setEnabled(available);
    const auto f=static_cast<Format>(formatControl->currentData().toInt());
    fraction->setEnabled(available&&f==Format::signed_q);
    filter->setEnabled(available);bit->setEnabled(available);jump->setEnabled(available);
    copy->setEnabled(!rawEvent.isEmpty());
    bitfieldToggle->setEnabled(available);
}
void EventValuePanel::refreshValues(){
    const auto f=static_cast<Format>(formatControl->currentData().toInt());
    const auto expectedValue=format(current,Operand::expected,f,unsigned(fraction->value()));
    const auto actualValue=format(current,Operand::actual,f,unsigned(fraction->value()));
    // A mask is a bit selection record, not a signed numeric operand.
    const auto maskValue=format(current,Operand::mask,f==Format::hex?Format::hex:Format::binary);
    setValue(expected,expectedValue);setValue(actual,actualValue);setValue(mask,maskValue);

    if(current.state==State::ready){
        QString labels=QString("原始位宽 %1 位 · 位号 LSB=0").arg(qulonglong(*current.width));
        if(f==Format::hex){
            const auto pad=(4-*current.width%4)%4;
            labels+=QString(" · HEX 高端显示补 %1 位（不参与比对）；[四态位] 为混合半字节").arg(qulonglong(pad));
        }
        if(f==Format::signed_q)labels+=QString(" · 原始有符号二补码整数 ÷ 2^%1（显式选择）").arg(fraction->value());
        if(f==Format::signed_decimal)labels+=" · 原宽二补码";
        if(f==Format::unsigned_decimal)labels+=" · 原宽无符号";
        if(!current.mask)labels+=" · 比较掩码未采集，不假定全选";
        state->setText(labels);
    }else if(current.state==State::unsupported_width)
        state->setText(QString("记录原始位宽 %1 位；本视图支持 1–1024 位。保留原始事件，不截断或推断。").arg(qulonglong(current.width.value_or(0))));
    else if(current.state==State::invalid)state->setText("原始位或掩码证据无效；不作数值解释。");
    else state->setText("原始位宽或值未采集；无法构造位差异。");
}
void EventValuePanel::refreshRows(){
    QScopedValueRollback<bool> scoped(updating,true);
    model->reload(current,static_cast<Filter>(filter->currentData().toInt()));
    const auto row=model->rowFor(unsigned(bit->value()));
    if(row>=0)table->setCurrentIndex(model->index(row,0));
    else table->clearSelection();
}
void EventValuePanel::jumpToBit(){
    if(updating||current.state!=State::ready)return;
    auto row=model->rowFor(unsigned(bit->value()));
    if(row<0){
        filter->setCurrentIndex(0);
        row=model->rowFor(unsigned(bit->value()));
    }
    if(row<0)return;
    const auto index=model->index(row,0);
    table->setCurrentIndex(index);table->selectRow(row);
    table->scrollTo(index,QAbstractItemView::PositionAtCenter);
    table->setFocus();
}
void EventValuePanel::setEvent(const events::Event& event){
    QScopedValueRollback<bool> scoped(updating,true);
    model->highlight({}); // old model rows are still valid here
    current=analyze(event);
    rawEvent.clear();
    // Only copy the genuine E03 wire record, not reconstructed JSON or
    // data from a caller-modified Event with a stale wire field.
    if(!event.wire.empty()&&event.wire.size()+events::row_tag.size()<=events::max_line){
        std::string original=std::string(events::row_tag)+event.wire;
        if(auto parsed=events::parse(original);parsed&&*parsed==event)rawEvent=text(original);
    }
    const auto& source=current.source;
    identity->setText("字段 "+known(source.field)+" · 事件 #"+QString::number(qulonglong(source.seq))+
        " · "+known(source.kind)+" / "+known(source.result)+"\n"+
        "运行 "+known(source.run)+" · 任务 "+known(source.task)+" · 域 "+known(source.domain)+
        " · epoch "+number(source.epoch)+" · tick "+number(source.tick)+" · fs "+number(source.time_fs)+
        " · 通道 "+known(source.channel)+" · 输入 "+number(source.input_seq)+" · 拍 "+number(source.beat));
    setProperty("eventValueRunId",known(source.run));setProperty("eventValueTaskId",known(source.task));
    setProperty("eventValueSeq",QVariant::fromValue(qulonglong(source.seq)));
    const auto available=current.state==State::ready;
    const auto width=available?int(*current.width):0;
    fraction->setMaximum(width);bit->setRange(0,std::max(0,width-1));
    bit->setValue(std::max(0,width-1));filter->setCurrentIndex(0);
    if(available){
        const auto& c=current.counts;
        summary->setText(QString("应比较 %1 · 已知相同 %2 · 已知差异 %3 · X/Z 未知 %4 · 值缺失 %5 · 屏蔽 %6 · 掩码缺失 %7\n原始已知差异 %8（其中屏蔽 %9） · 原始 X/Z %10（其中屏蔽 %11） · 原始值缺失 %12")
            .arg(c.selected).arg(c.known_equal).arg(c.known_difference).arg(c.unknown).arg(c.missing)
            .arg(c.masked).arg(c.mask_missing).arg(c.raw_known_difference).arg(c.masked_known_difference)
            .arg(c.raw_unknown).arg(c.masked_unknown).arg(c.raw_missing));
    }else summary->setText("无可用逐位比较；未从旧日志或其他事件补值。");
    refreshEnabled();refreshValues();refreshRows();
    if(available&&model->rowCount())table->scrollToTop();
    bitfields->setAnalysis(current);
}
void EventValuePanel::setDecodeContext(const QString& projectRoot,const nlohmann::json& runProof,const QString& expectedRun){
    bitfields->setContext(projectRoot,runProof,expectedRun);
}
void EventValuePanel::reset(const QString& reason){
    QScopedValueRollback<bool> scoped(updating,true);
    bitfields->reset();bitfieldToggle->setChecked(false); // invalidate old range before replacing its data
    current={};rawEvent.clear();
    identity->setText("未选择 V2 值事件");
    setProperty("eventValueRunId",QVariant());setProperty("eventValueTaskId",QVariant());
    setProperty("eventValueSeq",QVariant());
    fraction->setRange(0,0);bit->setRange(0,0);filter->setCurrentIndex(0);
    summary->setText("无可用逐位比较。");
    refreshEnabled();refreshValues();refreshRows();
    if(!reason.isEmpty())state->setText(reason);
}
}
