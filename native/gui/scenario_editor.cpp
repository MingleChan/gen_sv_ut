#include "gui/scenario_editor.hpp"
#include "gui/studio.hpp"
#include "core/scenario.hpp"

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
    QString path;
    bool crlf=false;
    int errorLine=0;
    Lines* source=new Lines("scenarioSource");
    Lines* preview=new Lines("scenarioPreview");
    QSpinBox* width=new QSpinBox;
    QLineEdit* seed=new QLineEdit("1");
    QLabel* status=new QLabel;
    QPushButton* exportButton;
    QTimer debounce;

    // Only locate tokens here. The CLI compiler remains the authority for
    // patterns, ranges, defaults, combinations, and the entire cycle budget.
    struct Field {
        QString key;
        QLineEdit* edit;
        int start=-1;
        int length=0;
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
        if (dirty) {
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
            source->setTextCursor(selection.cursor);
            source->centerCursor();
            source->setFocus();
        }
    }
    void loadFields() {
        if (pending) return;
        const auto block=source->textCursor().block();
        const QString row=block.text().section('#',0,0);
        for (auto& field:fields) field.start=-1;
        bool editable=row.size()<=inputLimit;
        static const QRegularExpression token("[^ \\t\\r\\n\\f\\x0b]+");
        auto matches=token.globalMatch(row);
        while (editable && matches.hasNext()) {
            const auto match=matches.next();
            const auto word=match.captured();
            const int eq=word.indexOf('=');
            auto it=std::find_if(fields.begin(),fields.end(),[&](const Field& f){
                return f.key==word.left(eq);
            });
            if (eq<=0 || eq==word.size()-1 || word.lastIndexOf('=')!=eq ||
                it==fields.end() || it->start!=-1) {
                editable=false;
                break;
            }
            it->start=match.capturedStart();
            it->length=match.capturedLength();
        }
        for (const auto& f:std::as_const(fields)) {
            const QSignalBlocker blocker(f.edit);
            f.edit->setEnabled(editable);
            const int prefix=f.key.size()+1;
            f.edit->setText(editable && f.start>=0 ? row.mid(f.start+prefix,f.length-prefix) : QString());
        }
        lineHint->setText(QString("第 %1 行  ·  ").arg(block.blockNumber()+1)+(editable ?
            "留空省略该字段，按高位到低位打包 {reset, valid, opcode, a, b}" :
            "无法分列，请检查原文中的未知字段、重复键、键值格式或长度"));
    }
    void applyFields() {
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
        layout->addLayout(grid);
        for (const QString& key:QStringList{"reset","valid","opcode","a","b","repeat","idle"}) {
            auto edit=new QLineEdit;
            edit->setObjectName("scenarioField_"+key);
            edit->setMaxLength(inputLimit);
            edit->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            const bool operand=key=="a" || key=="b";
            if (operand) edit->setToolTip("无符号整数、0x、0b、zero、ones、signed_min、signed_max、alt5、alta、walk1、walk0 或 rand");
            else if (key=="opcode") edit->setToolTip("0 为 ADD，1 为 XOR，rand 随机选择");
            else if (key=="repeat") edit->setToolTip("重复事务的次数");
            else if (key=="idle") edit->setToolTip("每次事务后插入的空拍数，单独使用时只插入空拍");
            else edit->setToolTip("0 或 1");
            auto label=new QLabel(key);
            label->setBuddy(edit);
            const int col=fields.size();
            grid->addWidget(label,0,col);
            grid->addWidget(edit,1,col);
            grid->setColumnStretch(col,operand?2:1);
            fields.append({key,edit});
            connect(edit,&QLineEdit::textChanged,this,[this]{setPending(true);});
        }
        apply->setObjectName("scenarioApply");
        discard->setObjectName("scenarioDiscard");
        apply->setAutoDefault(false);
        discard->setAutoDefault(false);
        grid->addWidget(discard,0,fields.size());
        grid->addWidget(apply,1,fields.size());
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
        return (!pending && !source->document()->isModified()) ||
            QMessageBox::question(this,"场景尚未保存","放弃对场景语句的修改？",
                QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Discard;
    }
    void reject() override {
        if (confirmDiscard()) QDialog::reject();
    }

    // QTextDocument::toPlainText would also turn non-breaking spaces into
    // ASCII spaces, potentially accepting input that the CLI rejects.
    QByteArray bytes() const {
        auto data=source->document()->toRawText().replace(QChar::ParagraphSeparator,'\n').toUtf8();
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
        exportButton->setEnabled(false);
        errorLine=0;
        highlightRow();
        preview->clear();
        status->setText("等待校验…");
        debounce.start();
    }
    QByteArray validate(bool locate) {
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
            const auto result=scenario::compile(bytes().toStdString(),width->value(),value);
            const auto data=QByteArray::fromStdString(result.memh);
            preview->setPlainText(QString::fromLatin1(data));
            status->setText(QString("校验通过  ·  %1 拍  ·  每拍 %2 位").arg(result.cycles).arg(2*width->value()+3));
            exportButton->setEnabled(true);
            return data;
        } catch (const std::invalid_argument& e) {
            preview->clear();
            const QString reason=QString::fromUtf8(e.what());
            static const QRegularExpression line("^line ([0-9]+): ");
            const auto match=line.match(reason);
            status->setText("校验失败  ·  "+reason);
            if (match.hasMatch()) {
                errorLine=match.captured(1).toInt();
                highlightRow(locate);
            }
            return {};
        }
    }
    void addLine() {
        auto cursor=source->textCursor();
        cursor.movePosition(QTextCursor::EndOfBlock);
        cursor.beginEditBlock();
        if (!cursor.block().text().isEmpty()) cursor.insertBlock();
        cursor.insertText("opcode=0 a=0 b=0");
        cursor.endEditBlock();
        cursor.select(QTextCursor::LineUnderCursor);
        source->setTextCursor(cursor);
        source->setFocus();
    }
    void deleteLine() {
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
        : QDialog(owner),path(QDir(root.isEmpty()?QDir::homePath():root).filePath("demo_alu.stim")) {
        setObjectName("scenarioEditorDialog");
        setWindowTitle("场景编辑器  ·  demo_alu 示例[*]");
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
        bar->addWidget(new QLabel("位宽 W"));
        bar->addWidget(width);
        seed->setObjectName("scenarioSeed");
        seed->setMaximumWidth(seed->fontMetrics().horizontalAdvance(QString(20,'0'))+28);
        bar->addWidget(new QLabel("种子"));
        bar->addWidget(seed);
        rows->addLayout(tools);
        button(tools,"scenarioAdd","新增行",&ScenarioEditor::addLine);
        button(tools,"scenarioDelete","删除行",&ScenarioEditor::deleteLine);
        button(tools,"scenarioPaste","粘贴",[this]{source->setFocus(); source->paste();});
        auto undo=button(tools,"scenarioUndo","撤销",[this]{source->undo();});
        auto redo=button(tools,"scenarioRedo","重做",[this]{source->redo();});
        undo->setEnabled(false);
        redo->setEnabled(false);
        connect(source,&QPlainTextEdit::undoAvailable,undo,&QPushButton::setEnabled);
        connect(source,&QPlainTextEdit::redoAvailable,redo,&QPushButton::setEnabled);
        tools->addStretch();
        button(tools,"scenarioValidate","校验并定位",[this]{validate(true);});
        exportButton=button(tools,"scenarioExport","导出向量…",&ScenarioEditor::exportMemh);

        auto split=new QSplitter;
        split->setChildrenCollapsible(false);
        auto pane=[split](Lines* editor,const QString& title){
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
        };
        pane(source,"场景语句  ·  每行一条，# 后为注释");
        pane(preview,"打包预览  ·  每拍一行 HEX");
        split->setSizes({760,240});
        layout->addWidget(split,1);
        source->setPlaceholderText("例如 repeat=4 opcode=rand a=walk1 b=rand idle=1");
        preview->setReadOnly(true);
        preview->setPlaceholderText("校验通过后显示向量");
        buildFields(layout);
        layout->addLayout(footer);
        status->setObjectName("scenarioStatus");
        status->setTextFormat(Qt::PlainText);
        status->setTextInteractionFlags(Qt::TextSelectableByMouse);
        status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        footer->addWidget(status,1);
        button(footer,"scenarioClose","关闭",&ScenarioEditor::reject);
        debounce.setSingleShot(true);
        debounce.setInterval(180);
        connect(&debounce,&QTimer::timeout,this,[this]{validate(false);});
        connect(source->document(),&QTextDocument::modificationChanged,this,&QWidget::setWindowModified);
        connect(source,&QPlainTextEdit::textChanged,this,&ScenarioEditor::invalidate);
        connect(width,&QSpinBox::valueChanged,this,&ScenarioEditor::invalidate);
        connect(seed,&QLineEdit::textChanged,this,&ScenarioEditor::invalidate);
        loadSource(demo);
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
