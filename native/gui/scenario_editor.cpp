#include "gui/scenario_editor.hpp"
#include "gui/studio.hpp"
#include "gui/bulk_table.hpp"
#include "gui/scenario_wave.hpp"
#include "core/scenario.hpp"
#include "core/generic_scenario.hpp"
#include "core/scenario_events.hpp"
#include "core/sv_text.hpp"
#include <QScrollArea>
#include <optional>

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTextBlock>
#include <QTimer>
#include <QTabWidget>

#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <utility>

namespace svut::desktop {
namespace {
// Keep the demo usable in an installed Studio without a project or source tree.
constexpr auto demo=R"(# 复位、连续 ADD / XOR 与空拍
reset=1 repeat=2
opcode=0 a=ones b=1
opcode=1 a=alt5 b=alta
valid=0 a=ones b=ones
idle=2

# 复位取消在途 ADD
a=signed_max b=1
reset=1 valid=1 a=ones
opcode=0 a=signed_min b=signed_min idle=1

# 逐位移动与随机输入
repeat=4 opcode=1 a=walk1 b=walk0 idle=1
repeat=5 opcode=rand a=rand b=rand
opcode=1 a=ones b=ones
)";

// One block per physical line, so CLI diagnostics and cycle numbers stay aligned.
class Lines final : public QPlainTextEdit {
    QWidget* gutter=new QWidget(this);
    void placeGutter() {
        const int width=fontMetrics().horizontalAdvance(QString::number(qMax(99,blockCount())))+16;
        if (viewportMargins().left()!=width) setViewportMargins(width,0,0,0);
        const auto area=viewport()->geometry();
        gutter->setGeometry(area.x()-width,area.y(),width,area.height());
    }
    void resizeEvent(QResizeEvent* event) override {
        QPlainTextEdit::resizeEvent(event);
        placeGutter();
    }
    bool eventFilter(QObject* watched,QEvent* event) override {
        if (watched!=gutter || event->type()!=QEvent::Paint)
            return QPlainTextEdit::eventFilter(watched,event);
        QPainter painter(gutter);
        painter.fillRect(gutter->rect(),palette().alternateBase());
        painter.setPen(palette().color(QPalette::PlaceholderText));
        painter.setFont(font());
        for (auto block=firstVisibleBlock();block.isValid();block=block.next()) {
            if (isReadOnly() && block.length()==1) continue;
            const auto y=blockBoundingGeometry(block).translated(contentOffset()).top();
            if (y>=gutter->height()) break;
            const auto number=QString::number(block.blockNumber()+1);
            painter.drawText(gutter->width()-8-fontMetrics().horizontalAdvance(number),
                             qRound(y)+fontMetrics().ascent(),number);
        }
        return true;
    }
public:
    explicit Lines(const char* name) {
        setObjectName(name);
        setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        setLineWrapMode(NoWrap);
        gutter->installEventFilter(this);
        connect(this,&QPlainTextEdit::blockCountChanged,this,[this]{placeGutter();});
        connect(this,&QPlainTextEdit::updateRequest,gutter,[this]{gutter->update();});
        placeGutter();
    }
};

class ScenarioEditor final : public QDialog {
    static constexpr int inputLimit=1<<20;
    QString path,projectRoot;
    bool canonical=false;
    std::shared_ptr<const scenarios::Bundle> boundProduct;
    QStringList boundFields;
    bool crlf=false;
    int errorLine=0;
    Lines* source=new Lines("scenarioSource");
    Lines* preview=new Lines("scenarioPreview");
    QSpinBox* width=new QSpinBox;
    QLineEdit* seed=new QLineEdit("1");
    QLabel* status=new QLabel;
    QPushButton* bulkLocateError=nullptr;
    struct BulkIssue {unsigned row=0;QString key,snapshot,seed,description;};
    std::optional<BulkIssue> bulkIssue;
    QLabel* packedTitle=nullptr;
    QPushButton* exportButton;
    QTimer debounce;
    QTabWidget* editorTabs=nullptr;
    bulk::ScenarioTable* tableEditor=nullptr;
    ScenarioWavePanel* waveEditor=nullptr;
    bool waveReview=false;
    QWidget* fieldPanel=nullptr;

    QString sourceText() const {
        return source->document()->toRawText().replace(QChar::ParagraphSeparator,'\n');
    }
    bool tableMode() const {return editorTabs&&editorTabs->currentIndex()==1;}
    void textMode(){if(editorTabs)editorTabs->setCurrentIndex(0);}
    static QString hexMaximum(unsigned bits) {
        if(!bits)return "0x0";
        const auto first=(1u<<((bits-1)%4+1))-1;
        return "0x"+QString::number(first,16)+QString(int((bits-1)/4),QChar('f'));
    }
    static QString hexPower(unsigned exponent) {
        return "0x"+QString::number(1u<<(exponent%4),16)+QString(int(exponent/4),QChar('0'));
    }
    void clearBulkIssue() {
        bulkIssue.reset();
        if(tableEditor)tableEditor->clearError();
        if(bulkLocateError)bulkLocateError->hide();
        status->setWordWrap(false);
        status->setToolTip({});
        status->setAccessibleDescription({});
    }
    void locateBulkIssue() {
        if(!bulkIssue||!tableMode()||pending||waveReview||!tableEditor||
           bulkIssue->snapshot!=sourceText()||bulkIssue->seed!=seed->text())return;
        // A nested file chooser (or task-palette popup) may return to this
        // still-visible modal with its native window no longer active.
        // The user's paste/locator gesture must restore the actual keyboard
        // focus, not merely set a current QModelIndex in an inactive window.
        if(QApplication::activeModalWidget()==this&&!QApplication::activePopupWidget()&&!isActiveWindow())activateWindow();
        tableEditor->focusCell(bulkIssue->row,bulkIssue->key);
    }
    void showBulkIssue(const scenarios::FieldLiteralError& e,const QString& snapshot) {
        const auto name=QString::fromStdString(e.field.name);
        const auto key=e.field.role=="control"?name:"pin."+name;
        const auto column=tableEditor?tableEditor->fieldColumn(key):-1;
        QString range;
        if(e.decimalMaximum)range=QString("十进制 %1 至 %2").arg(key=="repeat"?1:0).arg(qulonglong(*e.decimalMaximum));
        else if(e.field.width){
            const auto w=e.field.width;
            if(e.field.signed_value)range=QString("有符号 %1 位，数值 -%2 至 %3；非负十六/二进制位型 0 至 %4")
                .arg(w).arg(hexPower(w-1),hexMaximum(w-1),hexMaximum(w));
            else range=QString("无符号 %1 位，0 至 %2").arg(w).arg(hexMaximum(w));
        }
        auto description=QString("整批未修改 · 第 %1 行 · 字段 %2").arg(e.line).arg(key);
        if(column>0)description+=QString("（第 %1 列）").arg(column+1);
        description+=" · 值不合法";
        if(!range.isEmpty())description+="\n允许范围："+range;
        bulkIssue=BulkIssue{e.line,key,snapshot,seed->text(),description};
        status->setWordWrap(true);
        status->setText(description);
        status->setToolTip(description+"\n"+QString::fromUtf8(e.what()));
        status->setAccessibleDescription(status->toolTip());
        if(bulkLocateError)bulkLocateError->setVisible(tableMode()&&column>0&&e.line);
        // Resolve the footer's new wrapping/locator geometry before scrolling
        // the real table. No source or undo stack mutation occurs here.
        if(layout())layout()->activate();
        locateBulkIssue();
    }
    void syncBulk() {
        if(!tableEditor)return;
        // The static grid never rewrites physical event programs.
        const bool writable=!pending&&!waveReview&&!dynamicSource();
        tableEditor->setWritable(writable);
        if(editorTabs){
            if(!writable&&tableMode())textMode();
            editorTabs->setTabEnabled(1,writable);
        }
        if(tableMode())tableEditor->setSource(sourceText());
        if(bulkLocateError)bulkLocateError->setVisible(writable&&tableMode()&&bulkIssue&&bulkIssue->row&&
            tableEditor->fieldColumn(bulkIssue->key)>0&&bulkIssue->snapshot==sourceText()&&bulkIssue->seed==seed->text());
    }
    bool commitBulk(const QString& snapshot,const QString& candidate) {
        clearBulkIssue();
        if(!canonical||pending||waveReview||dynamicSource()||!tableMode()||snapshot!=sourceText()){
            status->setText("场景或选区已变化；整批未修改，请重新选择。");return false;
        }
        auto data=candidate.toUtf8();
        if(crlf)data.replace("\n","\r\n");
        if(data.size()>inputLimit){status->setText("整批场景超过 1 MiB；未修改。");return false;}
        // Compile the *entire* proposed source using the actual canonical
        // project, current physical widths and exact current seed. Keep the
        // existing source, preview, bundle and QTextDocument history intact
        // on any exception, including a failure on the hundredth row.
        std::shared_ptr<scenarios::Bundle> compiled;
        try {
            compiled=std::make_shared<scenarios::Bundle>(scenarios::compile(sv::path_from_utf8(projectRoot.toUtf8().toStdString()),
                data.toStdString(),seed->text().toUtf8().toStdString()));
        }catch(const scenarios::FieldLiteralError& e){
            showBulkIssue(e,snapshot);return false;
        }catch(const std::exception& e){
            status->setText("整批未修改  ·  "+QString::fromUtf8(e.what()));return false;
        }
        if(candidate!=snapshot){
            QTextCursor edit(source->document());
            edit.beginEditBlock();edit.select(QTextCursor::Document);edit.insertText(candidate);edit.endEditBlock();
        }
        // textChanged synchronizes both projections and invalidates prior
        // compilation. Publish the already-checked candidate in this event,
        // rather than compiling a second, possibly different snapshot.
        debounce.stop();errorLine=0;
        showPacked(compiled->memh);
        status->setText(QString(candidate==snapshot?"原值校验通过 · %1 拍 · 每拍 %2 位 · 未新增撤销":
            "整批已应用  ·  %1 拍  ·  每拍 %2 位  ·  一次撤销")
            .arg(compiled->layout.at("total_cycles").get<unsigned>())
            .arg(compiled->layout.at("word_bits").get<unsigned>()));
        boundProduct=std::move(compiled);if(waveEditor)waveEditor->setProduct(boundProduct);exportButton->setEnabled(true);
        return true;
    }

    QByteArray showPacked(const std::string& data) {
        if(packedTitle)packedTitle->setText(dynamicSource()?"编译负载/掩码 HEX（非物理时序）":"向量槽 HEX（wait 可能延长实际拍）");
        // Large vector artifacts remain complete; only the secondary textual
        // view is clipped. The waveform scrolls the same immutable bytes.
        constexpr std::size_t limit=256u<<10;
        auto n=data.size();
        if(n>limit){auto end=data.rfind('\n',limit);n=end==std::string::npos?limit:end+1;}
        auto visible=QByteArray(data.data(),qsizetype(n));
        preview->setPlainText(QString::fromLatin1(visible)+(n<data.size()?QString("\n… 仅显示开头；完整向量由校验后的场景导出，波形可滚动全部拍。"):QString{}));
        return visible;
    }
    void setWaveReview(bool value) {
        waveReview=value;
        controls->setEnabled(!pending&&!value);
        source->setEnabled(!pending&&!value);
        if(editorTabs){editorTabs->setTabEnabled(0,!value);editorTabs->setTabEnabled(1,!value&&!pending&&!dynamicSource());}
        if(value){debounce.stop();exportButton->setEnabled(false);}
        else exportButton->setEnabled(!pending&&bool(boundProduct));
    }
    bool commitWave(const std::shared_ptr<const scenarios::Bundle>& base,const scenarios::wave::Edit& edit) {
        if(!canonical||pending||!base||!edit.product||boundProduct!=base||
            bytes().toStdString()!=base->source||seed->text().toUtf8().toStdString()!=base->layout.at("seed").get<std::string>()){
            setWaveReview(false);invalidate();status->setText("场景/种子已变化；波形编辑未应用。");return false;
        }
        try{
            // Recheck current disk/IR after the user has reviewed a proposed
            // materialization; do not commit a previously valid stale bundle.
            auto current=scenarios::binding(sv::path_from_utf8(projectRoot.toUtf8().toStdString()));
            for(auto key:{"ir_sha256","compile_identity","parameter_identity","source_inventory_sha256"})
                if(current.layout.at(key)!=base->layout.at(key))throw std::invalid_argument("IR/parameter/source identity changed");
        }catch(const std::exception& e){
            setWaveReview(false);invalidate();debounce.stop();status->setText("波形未修改 · "+QString::fromUtf8(e.what()));return false;
        }
        auto candidate=QString::fromUtf8(edit.source.data(),qsizetype(edit.source.size()));
        if(crlf)candidate.replace("\r\n","\n");
        setWaveReview(false);
        QTextCursor cursor(source->document());cursor.beginEditBlock();
        cursor.select(QTextCursor::Document);cursor.insertText(candidate);cursor.endEditBlock();
        debounce.stop();errorLine=0;boundProduct=edit.product;
        showPacked(boundProduct->memh);waveEditor->setProduct(boundProduct);syncBulk();
        exportButton->setEnabled(true);
        status->setText("波形已应用 · 文本、表格及编译向量已同步 · 一次撤销");
        return true;
    }

    // Only locate tokens here. The CLI compiler remains the authority for
    // patterns, ranges, defaults, combinations, and the entire cycle budget.
    struct Field {
        QString key;
        QLineEdit* edit;
        int start=-1;
        int length=0;
        int keyLength=0;
    };
    QList<Field> fields;
    QLabel* lineHint=new QLabel;
    QPushButton* apply=new QPushButton("应用到当前行");
    QPushButton* discard=new QPushButton("放弃修改");
    QWidget* controls=new QWidget;
    bool pending=false;

    void setPending(bool dirty) {
        pending=dirty;
        apply->setEnabled(dirty);
        discard->setEnabled(dirty);
        controls->setEnabled(!dirty);
        source->setEnabled(!dirty);
        if(editorTabs){editorTabs->setTabEnabled(1,!dirty&&!waveReview);if(waveEditor)editorTabs->setTabEnabled(2,!dirty);}
        syncBulk();
        if(dirty&&waveEditor){waveEditor->clear();boundProduct.reset();exportButton->setEnabled(false);}
        if (dirty) {
            clearBulkIssue();
            debounce.stop();
            preview->clear();
            status->setText("字段尚未应用，请应用到当前行或放弃修改");
        }
    }
    void highlightRow(bool locate=false) {
        QTextEdit::ExtraSelection selection;
        selection.cursor=errorLine ?
            QTextCursor(source->document()->findBlockByNumber(errorLine-1)) : source->textCursor();
        if (selection.cursor.isNull()) return;
        selection.cursor.clearSelection();
        auto color=source->palette().color(QPalette::Highlight);
        color.setAlpha(35);
        selection.format.setBackground(errorLine ? QColor(230,78,51,60) : color);
        selection.format.setProperty(QTextFormat::FullWidthSelection,true);
        source->setExtraSelections({selection});
        if (locate) {
            textMode();
            source->setTextCursor(selection.cursor);
            source->centerCursor();
            source->setFocus();
        }
    }
    bool dynamicSource() const {
        const auto text=bytes();
        return canonical&&scenarios::event_plan::selected(std::string_view(text.constData(),text.size()));
    }
    void loadFields() {
        if (pending) return;
        const auto block=source->textCursor().block();
        const QString row=block.text().section('#',0,0);
        for (auto& field:fields) field.start=-1;
        bool editable=row.size()<=inputLimit&&!dynamicSource();
        static const QRegularExpression token("[^ \\t\\r\\n\\f\\x0b]+");
        auto matches=token.globalMatch(row);
        while (editable && matches.hasNext()) {
            const auto match=matches.next();
            const auto word=match.captured();
            const int eq=word.indexOf('=');
            auto it=std::find_if(fields.begin(),fields.end(),[&](const Field& f){
                return f.key==word.left(eq)||(canonical&&f.key.startsWith("pin.")&&f.key.mid(4)==word.left(eq));
            });
            if (eq<=0 || eq==word.size()-1 || word.lastIndexOf('=')!=eq ||
                it==fields.end() || it->start!=-1) {
                editable=false;
                break;
            }
            it->start=match.capturedStart();
            it->length=match.capturedLength();
            it->keyLength=eq;
        }
        for (const auto& f:std::as_const(fields)) {
            const QSignalBlocker blocker(f.edit);
            f.edit->setEnabled(editable);
            const int prefix=f.keyLength+1;
            f.edit->setText(editable && f.start>=0 ? row.mid(f.start+prefix,f.length-prefix) : QString());
        }
        lineHint->setText(QString("第 %1 行  ·  ").arg(block.blockNumber()+1)+(editable ?
            (canonical?"留空置默认值，实际 DUT 端口和位宽来自已审 IR；pin.* 表示物理输入":"留空省略该字段，按高位到低位打包 {reset, valid, opcode, a, b}") :
            dynamicSource()?QString("动态握手计划：请直接编辑源文本，不能按绝对拍的静态字段改写。"):
            QString("无法分列，请检查原文中的未知字段、重复键、键值格式或长度")));
    }
    void applyFields() {
        if(dynamicSource()){status->setText("动态握手计划禁止静态行写回。");return;}
        auto cursor=source->textCursor();
        const auto original=cursor.block().text();
        QString row=original;
        // Patch from right to left to keep original offsets, tabs, order and comments.
        QList<Field> present;
        QStringList extra;
        static const QRegularExpression invalid("[\\s=#]");
        for (const auto& f:std::as_const(fields)) {
            const QString value=f.edit->text();
            if (value.contains(invalid)) {
                status->setText(f.key+" 只接受单个值，不能含空白、= 或 #");
                f.edit->setFocus();
                return;
            }
            if (f.start>=0) present.append(f);
            else if (!value.isEmpty()) extra.append(f.key+"="+value);
        }
        std::sort(present.begin(),present.end(),[](const Field& a,const Field& b){return a.start>b.start;});
        if (!extra.isEmpty()) {
            const int pos=present.isEmpty()?row.section('#',0,0).size():present.first().start+present.first().length;
            QString add=extra.join(' ');
            if (!present.isEmpty()) add.prepend(' ');
            if (row.mid(pos).startsWith('#')) add.append(' ');
            row.insert(pos,add);
        }
        for (const auto& f:std::as_const(present)) {
            const QString value=f.edit->text();
            row.replace(f.start,f.length,value.isEmpty()?QString():f.key+"="+value);
        }
        setPending(false);
        if (row!=original) {
            cursor.setPosition(cursor.block().position());
            cursor.movePosition(QTextCursor::EndOfBlock,QTextCursor::KeepAnchor);
            cursor.beginEditBlock();
            if (row.isEmpty()) cursor.removeSelectedText();
            else cursor.insertText(row);
            cursor.endEditBlock();
            source->setTextCursor(cursor);
        }
        source->setFocus();
        loadFields();
        validate(true);
    }
    void buildFields(QVBoxLayout* layout) {
        layout->addWidget(lineHint);
        auto grid=new QGridLayout;
        if(canonical){
            auto body=new QWidget;body->setLayout(grid);
            auto scroll=new QScrollArea;
            scroll->setObjectName("scenarioBoundFields");
            scroll->setWidgetResizable(true);scroll->setWidget(body);
            scroll->setMaximumHeight(154);layout->addWidget(scroll);
        }else layout->addLayout(grid);
        const auto keys=canonical?boundFields:QStringList{"reset","valid","opcode","a","b","repeat","idle"};
        const int columns=canonical?6:std::max(1,int(keys.size()));
        for (const QString& key:keys) {
            auto edit=new QLineEdit;
            edit->setObjectName("scenarioField_"+key);
            edit->setMaxLength(inputLimit);
            edit->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            const bool operand=key=="a" || key=="b" || key.startsWith("pin.");
            if (operand) edit->setToolTip(canonical?"实际声明位宽：十进制、0x/0b、zero/ones、signed_min/max、walk1/0、rand":"无符号整数、0x、0b、zero、ones、signed_min、signed_max、alt5、alta、walk1、walk0 或 rand");
            else if (key=="opcode") edit->setToolTip("0 为 ADD，1 为 XOR，rand 随机选择");
            else if (key=="repeat") edit->setToolTip("重复事务的次数");
            else if (key=="wait") edit->setToolTip("弹性请求等待上限，绝对拍填 0");
            else if (key=="idle") edit->setToolTip("每次事务后插入的空拍数，单独使用时只插入空拍");
            else edit->setToolTip("0 或 1");
            auto label=new QLabel(key);
            label->setBuddy(edit);
            const int col=fields.size()%columns;
            const int row=(fields.size()/columns)*2;
            grid->addWidget(label,row,col);
            grid->addWidget(edit,row+1,col);
            grid->setColumnStretch(col,operand?2:1);
            fields.append({key,edit});
            connect(edit,&QLineEdit::textChanged,this,[this]{setPending(true);});
        }
        apply->setObjectName("scenarioApply");
        discard->setObjectName("scenarioDiscard");
        apply->setAutoDefault(false);
        discard->setAutoDefault(false);
        if(canonical){
            auto actions=new QHBoxLayout;actions->addStretch();
            actions->addWidget(discard);actions->addWidget(apply);layout->addLayout(actions);
        }else{
            grid->addWidget(discard,0,fields.size());
            grid->addWidget(apply,1,fields.size());
        }
        connect(apply,&QPushButton::clicked,this,&ScenarioEditor::applyFields);
        connect(discard,&QPushButton::clicked,this,[this]{
            setPending(false);
            loadFields();
            source->setFocus();
            validate(false);
        });
        connect(source,&QPlainTextEdit::cursorPositionChanged,this,[this]{
            highlightRow();
            loadFields();
        });
        connect(source,&QPlainTextEdit::textChanged,this,&ScenarioEditor::loadFields);
        setPending(false);
    }

    bool confirmDiscard() {
        return (!pending && !waveReview && !source->document()->isModified()) ||
            QMessageBox::question(this,"场景尚未保存","放弃对场景语句的修改？",
                QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Discard;
    }
    void reject() override {
        if (confirmDiscard()) QDialog::reject();
    }

    // QTextDocument::toPlainText would also turn non-breaking spaces into
    // ASCII spaces, potentially accepting input that the CLI rejects.
    QByteArray bytes() const {
        auto data=sourceText().toUtf8();
        if (crlf) data.replace("\n","\r\n");
        return data;
    }
    void loadSource(const QString& text) {
        source->setPlainText(text);
        for (auto block=source->document()->begin();block.isValid();block=block.next()) {
            if (block.text().section('#',0,0).trimmed().isEmpty()) continue;
            source->setTextCursor(QTextCursor(block));
            break;
        }
        loadFields();
    }
    void openSource() {
        const auto file=QFileDialog::getOpenFileName(this,"打开场景",path,"场景 (*.stim);;所有文件 (*)");
        if (file.isEmpty()) return;
        QFile in(file);
        if (!QFileInfo(file).isFile() || !in.open(QIODevice::ReadOnly))
            return status->setText("打开失败，请选择可读的普通文件");
        auto data=in.read(inputLimit+1);
        if (in.error()!=QFileDevice::NoError) return status->setText("读取失败  "+in.errorString());
        if (data.size()>inputLimit) return status->setText("读取失败，场景超过 1 MiB");
        const bool windows=data.contains("\r\n") && data.count('\n')==data.count("\r\n");
        data.replace("\r\n","\n");
        const QString text=QString::fromUtf8(data);
        if (text.toUtf8()!=data || data.contains('\0') || data.contains('\r') ||
            text.contains(QChar::ParagraphSeparator) || text.contains(QChar::LineSeparator))
            return status->setText("请选择 UTF-8 无 BOM 文本，使用 LF 或 CRLF 换行，不含 NUL");
        if (!confirmDiscard()) return;
        crlf=windows;
        path=file;
        setWindowTitle("场景编辑器  ·  "+file+"[*]");
        loadSource(text);
        validate(true);
    }
    void saveSource() {
        const auto data=bytes();
        if (data.size()>inputLimit || data.contains('\0'))
            return status->setText("无法保存，场景不能超过 1 MiB 或含有 NUL");
        const auto file=QFileDialog::getSaveFileName(this,"另存场景",path,"场景 (*.stim)");
        if (file.isEmpty()) return;
        QSaveFile out(file);
        if (!out.open(QIODevice::WriteOnly) || out.write(data)!=data.size() || !out.commit())
            return status->setText("保存失败  "+out.errorString());
        path=file;
        setWindowTitle("场景编辑器  ·  "+file+"[*]");
        source->document()->setModified(false);
        status->setText("已保存场景  "+file);
    }
    void exportMemh() {
        if(pending||waveReview)return;
        if(canonical){
            const auto file=QFileDialog::getSaveFileName(this,"导出新场景回放目录",
                QDir(projectRoot).filePath("scenario-replay"),"回放目录 (*)",nullptr,QFileDialog::DontConfirmOverwrite);
            if(file.isEmpty())return;
            if(validate(true).isEmpty()||!boundProduct)return;
            try{
                scenarios::publish(sv::path_from_utf8(file.toUtf8().toStdString()),*boundProduct);
                status->setText((boundProduct->layout.value("schema_minor",0u)==1?QString("已导出动态事件源、payload MEMH、布局及程序  ·  "):QString("已导出场景、MEMH、布局  ·  "))+file);
            }catch(const std::exception& e){status->setText("导出失败，不覆盖已有目录  "+QString::fromUtf8(e.what()));}
            return;
        }
        const QFileInfo info(path);
        const auto dest=info.dir().filePath(info.completeBaseName()+".memh");
        const auto file=QFileDialog::getSaveFileName(this,"导出新向量文件",dest,
            "回放向量 (*.memh)",nullptr,QFileDialog::DontConfirmOverwrite);
        if (file.isEmpty()) return;
        const auto data=validate(true);
        if (data.isEmpty()) return;
        QFile out(file);
        if (!out.open(QIODevice::WriteOnly|QIODevice::NewOnly))
            return status->setText("无法新建向量文件，不覆盖已有文件  "+out.errorString());
        if (out.write(data)!=data.size() || !out.flush()) {
            const auto error=out.errorString();
            out.remove();
            return status->setText("导出失败  "+error);
        }
        out.close();
        status->setText("已导出 "+QString::number(data.count('\n'))+" 拍  ·  "+file);
    }
    void invalidate() {
        clearBulkIssue();
        boundProduct.reset();if(waveEditor)waveEditor->clear();
        if(waveReview)setWaveReview(false);
        exportButton->setEnabled(false);
        errorLine=0;
        highlightRow();
        preview->clear();
        status->setText("等待校验…");
        debounce.start();
    }
    QByteArray validate(bool locate) {
        if(pending||waveReview)return {};
        if(locate)clearBulkIssue();
        boundProduct.reset();if(waveEditor)waveEditor->clear();
        debounce.stop();
        exportButton->setEnabled(false);
        errorLine=0;
        highlightRow();
        const auto raw=seed->text().toUtf8();
        const auto end=raw.constData()+raw.size();
        std::uint64_t value=0;
        const auto parsed=std::from_chars(raw.constData(),end,value);
        if (parsed.ec!=std::errc{} || parsed.ptr!=end) {
            preview->clear();
            status->setText("种子须为 0 至 18446744073709551615 的十进制整数");
            if (locate) seed->setFocus();
            return {};
        }
        try {
            if(canonical){
                auto result=std::make_shared<scenarios::Bundle>(scenarios::compile(sv::path_from_utf8(projectRoot.toUtf8().toStdString()),bytes().toStdString(),raw.toStdString()));
                const auto data=showPacked(result->memh);
                if(result->layout.value("schema_minor",0u)==1)
                    status->setText(QString("动态握手计划已校验 · %1 次声明发送 · 最多 %2 实际采样拍 · payload 行不是绝对时序")
                        .arg(result->layout.at("program").at("planned_sends").get<unsigned>())
                        .arg(result->layout.at("maximum_runtime_ticks").get<unsigned>()));
                else status->setText(QString("校验通过  ·  %1 拍  ·  每拍 %2 位  ·  实际 IR 独占激励")
                    .arg(result->layout.at("total_cycles").get<unsigned>()).arg(result->layout.at("word_bits").get<unsigned>()));
                boundProduct=std::move(result);if(waveEditor)waveEditor->setProduct(boundProduct);exportButton->setEnabled(true);return data;
            }
            const auto result=scenario::compile(bytes().toStdString(),width->value(),value);
            const auto data=QByteArray::fromStdString(result.memh);
            preview->setPlainText(QString::fromLatin1(data));
            status->setText(QString("校验通过  ·  %1 拍  ·  每拍 %2 位").arg(result.cycles).arg(2*width->value()+3));
            exportButton->setEnabled(true);
            return data;
        } catch (const std::exception& e) {
            preview->clear();
            const QString reason=QString::fromUtf8(e.what());
            static const QRegularExpression line("^line ([0-9]+)(?:, column ([0-9]+))?: ");
            const auto match=line.match(reason);
            status->setText("校验失败  ·  "+reason);
            if (match.hasMatch()) {
                errorLine=match.captured(1).toInt();
                highlightRow(locate);
                if(locate&&!match.captured(2).isEmpty()){
                    auto block=source->document()->findBlockByNumber(errorLine-1);
                    if(block.isValid()){
                        QTextCursor cursor(block);
                        cursor.setPosition(block.position()+qBound(0,match.captured(2).toInt()-1,block.length()-1));
                        source->setTextCursor(cursor);
                    }
                }
            }
            return {};
        }
    }
    void addLine() {
        textMode();
        auto cursor=source->textCursor();
        cursor.movePosition(QTextCursor::EndOfBlock);
        cursor.beginEditBlock();
        if (!cursor.block().text().isEmpty()) cursor.insertBlock();
        cursor.insertText(dynamicSource()?"delay ticks=1":canonical?"active=1":"opcode=0 a=0 b=0");
        cursor.endEditBlock();
        cursor.select(QTextCursor::LineUnderCursor);
        source->setTextCursor(cursor);
        source->setFocus();
    }
    void deleteLine() {
        textMode();
        auto cursor=source->textCursor();
        cursor.beginEditBlock();
        cursor.select(QTextCursor::LineUnderCursor);
        cursor.removeSelectedText();
        if (cursor.atEnd()) cursor.deletePreviousChar();
        else cursor.deleteChar();
        cursor.endEditBlock();
        source->setTextCursor(cursor);
        source->setFocus();
    }

public:
    ScenarioEditor(QWidget* owner,const QString& root)
        : QDialog(owner),path(QDir(root.isEmpty()?QDir::homePath():root).filePath("demo_alu.stim")),projectRoot(root) {
        canonical=!root.isEmpty()&&QFileInfo(QDir(root).filePath("svut.project.json")).isFile();
        QString initial=QString::fromUtf8(demo);
        if(canonical){
            path=QDir(root).filePath("scenario.stim");
            boundFields={"reset","active","repeat","idle","wait"};
            initial="# 实际 DUT 场景：复位、恢复空拍、独占输入\nreset=1 repeat=2\nidle=1\nactive=1";
            try{
                const auto b=scenarios::binding(sv::path_from_utf8(root.toUtf8().toStdString()));
                for(const auto& field:b.inputs){const auto key="pin."+QString::fromStdString(field.name);boundFields<<key;initial+=" "+key+"=0";}
            }catch(const std::exception&){/* validate displays the exact binding failure; never silently use demo_alu */}
            initial+="\n";
        }
        setObjectName("scenarioEditorDialog");
        setWindowTitle(canonical?"场景编辑器  ·  当前工程 IR[*]":"场景编辑器  ·  demo_alu 示例[*]");
        sizeForScreen(*this,1040,720);
        auto layout=new QVBoxLayout(this);
        auto bar=new QHBoxLayout;
        auto tools=new QHBoxLayout;
        auto footer=new QHBoxLayout;
        auto button=[this](QHBoxLayout* row,const char* name,const QString& label,auto action){
            auto b=new QPushButton(label);
            b->setObjectName(name);
            b->setAutoDefault(false);
            connect(b,&QPushButton::clicked,this,action);
            row->addWidget(b);
            return b;
        };
        layout->addWidget(controls);
        auto rows=new QVBoxLayout(controls);
        rows->setContentsMargins(0,0,0,0);
        rows->addLayout(bar);
        button(bar,"scenarioOpen","打开场景…",&ScenarioEditor::openSource)->setShortcut(QKeySequence::Open);
        button(bar,"scenarioSave","另存场景…",&ScenarioEditor::saveSource)->setShortcut(QKeySequence::Save);
        bar->addStretch();
        width->setObjectName("scenarioWidth");
        width->setRange(1,scenario::max_width);
        width->setValue(16);
        if(canonical){
            bar->addWidget(new QLabel("端口位宽：实际 IR"));
            // This legacy-width widget never appears in the canonical layout,
            // but still needs a parent so destruction and introspection are safe.
            width->setParent(controls);width->hide();
        }
        else{bar->addWidget(new QLabel("位宽 W"));bar->addWidget(width);}
        seed->setObjectName("scenarioSeed");
        seed->setMaximumWidth(seed->fontMetrics().horizontalAdvance(QString(20,'0'))+28);
        bar->addWidget(new QLabel("种子"));
        bar->addWidget(seed);
        rows->addLayout(tools);
        button(tools,"scenarioAdd","新增行",&ScenarioEditor::addLine);
        button(tools,"scenarioDelete","删除行",&ScenarioEditor::deleteLine);
        button(tools,"scenarioPaste","粘贴",[this]{if(tableMode())tableEditor->paste();else{source->setFocus();source->paste();}});
        auto undo=button(tools,"scenarioUndo","撤销",[this]{source->undo();});
        auto redo=button(tools,"scenarioRedo","重做",[this]{source->redo();});
        undo->setEnabled(false);
        redo->setEnabled(false);
        connect(source,&QPlainTextEdit::undoAvailable,undo,&QPushButton::setEnabled);
        connect(source,&QPlainTextEdit::redoAvailable,redo,&QPushButton::setEnabled);
        tools->addStretch();
        button(tools,"scenarioValidate","校验并定位",[this]{validate(true);});
        exportButton=button(tools,"scenarioExport",canonical?"导出场景回放目录…":"导出向量…",&ScenarioEditor::exportMemh);

        auto split=new QSplitter;
        split->setChildrenCollapsible(false);
        auto pane=[split](QWidget* editor,const QString& title){
            auto area=new QWidget;
            auto column=new QVBoxLayout(area);
            column->setContentsMargins(0,0,0,0);
            auto label=new QLabel(title);
            auto heading=label->font();
            heading.setBold(true);
            label->setFont(heading);
            label->setBuddy(editor);
            column->addWidget(label);
            editor->setAccessibleName(title);
            column->addWidget(editor);
            split->addWidget(area);
            return label;
        };
        if(canonical){
            editorTabs=new QTabWidget;
            editorTabs->setObjectName("scenarioEditorTabs");
            editorTabs->addTab(source,"场景文本");
            tableEditor=new bulk::ScenarioTable(boundFields,
                [this](const QString& snapshot,const QString& candidate){return commitBulk(snapshot,candidate);},
                [this](const QString& issue){clearBulkIssue();status->setText(issue);},
                [this]{source->undo();},[this]{source->redo();},editorTabs);
            editorTabs->addTab(tableEditor,"表格批量编辑");
            waveEditor=new ScenarioWavePanel(sv::path_from_utf8(root.toUtf8().toStdString()),
                [this](const auto& base,const auto& edit){return commitWave(base,edit);},
                [this](bool waiting){setWaveReview(waiting);if(!waiting)validate(false);},
                [this](const QString& message){status->setText(message);},editorTabs);
            editorTabs->addTab(waveEditor,"波形编辑");
            pane(editorTabs,"场景语句  ·  文本 / 表格 / 波形共享源");
            connect(editorTabs,&QTabWidget::currentChanged,this,[this](int page){
                if(fieldPanel)fieldPanel->setVisible(page==0);
                syncBulk();
            });
            connect(source,&QPlainTextEdit::textChanged,this,&ScenarioEditor::syncBulk);
        }else pane(source,"场景语句  ·  每行一条，# 后为注释");
        packedTitle=pane(preview,canonical?"向量槽 HEX（wait 可能延长实际拍）":"打包预览  ·  每拍一行 HEX");
        if(!canonical)packedTitle=nullptr;else packedTitle->setObjectName("scenarioPackedTitle");
        split->setSizes({760,240});
        layout->addWidget(split,1);
        source->setPlaceholderText(canonical?"例如 repeat=4 pin.data=walk1 idle=1":"例如 repeat=4 opcode=rand a=walk1 b=rand idle=1");
        preview->setReadOnly(true);
        preview->setPlaceholderText("校验通过后显示向量");
        fieldPanel=new QWidget;
        auto fieldLayout=new QVBoxLayout(fieldPanel);fieldLayout->setContentsMargins(0,0,0,0);
        buildFields(fieldLayout);layout->addWidget(fieldPanel);
        layout->addLayout(footer);
        status->setObjectName("scenarioStatus");
        status->setTextFormat(Qt::PlainText);
        status->setTextInteractionFlags(Qt::TextSelectableByMouse);
        status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        footer->addWidget(status,1);
        bulkLocateError=button(footer,"scenarioBulkLocateError","定位错误字段",[this]{locateBulkIssue();});
        bulkLocateError->setVisible(false);
        button(footer,"scenarioClose","关闭",&ScenarioEditor::reject);
        debounce.setSingleShot(true);
        debounce.setInterval(180);
        connect(&debounce,&QTimer::timeout,this,[this]{
            validate(false);
            // A validation of the original source may have been queued
            // before the rejected paste. Keep the rejected proposal's
            // precise diagnostic visible while refreshing its old preview.
            if(bulkIssue)status->setText(bulkIssue->description);
        });
        connect(source->document(),&QTextDocument::modificationChanged,this,&QWidget::setWindowModified);
        connect(source,&QPlainTextEdit::textChanged,this,&ScenarioEditor::invalidate);
        connect(width,&QSpinBox::valueChanged,this,&ScenarioEditor::invalidate);
        connect(seed,&QLineEdit::textChanged,this,&ScenarioEditor::invalidate);
        loadSource(initial);
        source->setFocus();
        validate(false);
    }
};
} // namespace

void showScenarioEditor(QWidget* owner,const QString& root) {
    ScenarioEditor dialog(owner,root);
    dialog.exec();
}
} // namespace svut::desktop
