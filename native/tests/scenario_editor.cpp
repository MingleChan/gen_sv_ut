#include "gui/scenario_editor.hpp"

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTimer>

#define CHECK(x) do { if (!(x)) qFatal("S08 line %d: %s",__LINE__,#x); } while(false)

namespace {
QByteArray read(const QString& name) {
    QFile file(name);
    CHECK(file.open(QIODevice::ReadOnly));
    const auto data=file.readAll();
    CHECK(file.error()==QFileDevice::NoError);
    return data;
}

void write(const QString& name,const QByteArray& data) {
    QFile file(name);
    CHECK(file.open(QIODevice::WriteOnly|QIODevice::NewOnly));
    CHECK(file.write(data)==data.size() && file.flush());
}

// Drive the actual open/save buttons. No test-specific paths in the editor.
void choose(QPushButton* button,const QString& path) {
    CHECK(button && button->isEnabled());
    bool chosen=false;
    QTimer::singleShot(20,button,[&]{
        auto dialog=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        CHECK(dialog);
        dialog->setDirectory(QFileInfo(path).absolutePath());
        auto name=dialog->findChild<QLineEdit*>("fileNameEdit");
        CHECK(name);
        name->setText(QFileInfo(path).fileName());
        chosen=true;
        QMetaObject::invokeMethod(dialog,"accept",Qt::QueuedConnection);
    });
    button->click();
    CHECK(chosen);
}

void inspect(QDialog* dialog,const QString& cli,const QString& repo,const QTemporaryDir& tmp) {
    auto button=[dialog](const char* name) {
        auto b=dialog->findChild<QPushButton*>(name);
        CHECK(b && b->isVisible());
        return b;
    };
    auto source=dialog->findChild<QPlainTextEdit*>("scenarioSource");
    auto preview=dialog->findChild<QPlainTextEdit*>("scenarioPreview");
    auto status=dialog->findChild<QLabel*>("scenarioStatus");
    auto width=dialog->findChild<QSpinBox*>("scenarioWidth");
    auto seed=dialog->findChild<QLineEdit*>("scenarioSeed");
    auto validate=button("scenarioValidate");
    auto exportButton=button("scenarioExport");
    CHECK(source && preview && preview->isReadOnly() && status && width && seed);
    CHECK(width->value()==16 && seed->text()=="1");
    const auto example=repo+"/examples/scenarios/demo_alu";
    const auto golden=read(example+".memh").replace("\r\n","\n");
    CHECK(golden.count('\n')==25 && preview->toPlainText().toLatin1()==golden);
    CHECK(!dialog->isWindowModified() && exportButton->isEnabled());
    choose(button("scenarioOpen"),example+".stim");
    const auto original=QString::fromUtf8(read(example+".stim")).replace("\r\n","\n");
    CHECK(source->toPlainText()==original && preview->toPlainText().toLatin1()==golden);
    const auto reference=tmp.filePath("cli.memh");
    CHECK(QProcess::execute(cli,{"scenario",example+".stim","--width","16","--seed","1","-o",reference})==0);
    if (const auto shot=qEnvironmentVariable("SVUT_EDITOR_SHOT");!shot.isEmpty()) {
        const auto walking=source->document()->find("repeat=4");
        CHECK(!walking.isNull());
        source->setTextCursor(QTextCursor(walking.block()));
        QTest::qWait(50);
        CHECK(dialog->grab().save(shot));
    }
    const auto output=tmp.filePath("实际 导出.memh");
    choose(exportButton,output);
    CHECK(read(output)==read(reference) && read(output)==golden);
    if (const auto copy=qEnvironmentVariable("SVUT_EDITOR_MEMH");!copy.isEmpty())
        CHECK(QFile::copy(output,copy));
    qInfo()<<"S08 25 cycles: preview, GUI export, CLI and golden match";
    write(tmp.filePath("existing.memh"),"keep");
    choose(exportButton,tmp.filePath("existing.memh"));
    CHECK(read(tmp.filePath("existing.memh"))=="keep" && status->text().contains("不覆盖"));

    auto undo=button("scenarioUndo");
    auto redo=button("scenarioRedo");
    CHECK(!undo->isEnabled());
    source->setTextCursor(QTextCursor(source->document()->findBlockByNumber(1)));
    button("scenarioAdd")->click();
    CHECK(source->blockCount()==original.count('\n')+2);
    CHECK(source->textCursor().blockNumber()==2 && source->textCursor().hasSelection());
    const auto added=source->toPlainText();
    button("scenarioDelete")->click();
    CHECK(source->toPlainText()==original);
    undo->click();
    CHECK(source->toPlainText()==added);
    undo->click();
    CHECK(source->toPlainText()==original && !dialog->isWindowModified());
    validate->click();
    CHECK(preview->toPlainText().toLatin1()==golden);

    source->setTextCursor(QTextCursor(source->document()->findBlockByNumber(3)));
    QApplication::clipboard()->setText("# 新增\na=0x10000\nidle=1\n");
    button("scenarioPaste")->click();
    CHECK(dialog->isWindowModified() && !exportButton->isEnabled() && preview->toPlainText().isEmpty());
    validate->click();
    CHECK(!exportButton->isEnabled() && preview->toPlainText().isEmpty());
    CHECK(status->text().contains("line 5: operand exceeds width"));
    CHECK(source->textCursor().blockNumber()==4 && source->extraSelections().size()==1);
    CHECK(source->extraSelections().first().cursor.blockNumber()==4);
    undo->click();
    CHECK(source->toPlainText()==original && !dialog->isWindowModified());
    CHECK(QTest::qWaitFor([&]{return exportButton->isEnabled();}));
    CHECK(preview->toPlainText().toLatin1()==golden && status->text().contains("校验通过"));
    redo->click();
    validate->click();
    CHECK(!exportButton->isEnabled() && source->textCursor().blockNumber()==4);
    QTest::keySequence(source,QKeySequence::Undo);
    CHECK(source->toPlainText()==original);
    qInfo()<<"S08 row insertion/deletion, paste, line 5, undo and redo PASS";

    const auto fields=tmp.filePath("fields.stim");
    const QString annotated="# 标题\n  b=1\ta=0x2 valid=1  # 保留注释\nidle=1\n";
    write(fields,annotated.toUtf8());
    choose(button("scenarioOpen"),fields);
    auto field=[dialog](const QString& key) {
        auto edit=dialog->findChild<QLineEdit*>("scenarioField_"+key);
        CHECK(edit && edit->isVisible());
        return edit;
    };
    auto apply=button("scenarioApply");
    CHECK(field("reset")->text().isEmpty() && field("valid")->text()=="1");
    CHECK(field("a")->text()=="0x2" && field("b")->text()=="1");
    field("valid")->clear();
    field("a")->setText("ones");
    field("opcode")->setText("1");
    field("repeat")->setText("2");
    CHECK(source->toPlainText()==annotated && apply->isEnabled() && !exportButton->isEnabled());
    apply->click();
    CHECK(source->toPlainText()=="# 标题\n  b=1\ta=ones  opcode=1 repeat=2  # 保留注释\nidle=1\n");
    CHECK(preview->toPlainText()=="3ffff0001\n3ffff0001\n000000000\n");
    CHECK(undo->isEnabled());
    undo->click();
    CHECK(source->toPlainText()==annotated && !undo->isEnabled());
    source->setTextCursor(QTextCursor(source->document()->findBlockByNumber(1)));
    field("idle")->setText("2 # hidden");
    apply->click();
    CHECK(!exportButton->isEnabled() && status->text().contains("idle") && source->toPlainText()==annotated);
    button("scenarioDiscard")->click();
    CHECK(exportButton->isEnabled() && field("idle")->text().isEmpty());
    field("reset")->setText("2");
    apply->click();
    CHECK(source->toPlainText().contains("reset=2") && source->textCursor().blockNumber()==1);
    CHECK(!exportButton->isEnabled() && status->text().contains("line 2: reset"));
    undo->click();
    CHECK(source->toPlainText()==annotated);
    for (const QString& row:QStringList{"a=1 a=2","a=1 mystery=0","a=","a=1=2","bad"}) {
        source->selectAll();
        QApplication::clipboard()->setText(row);
        button("scenarioPaste")->click();
        validate->click();
        CHECK(!apply->isEnabled() && !field("a")->isEnabled() && !exportButton->isEnabled());
        CHECK(source->toPlainText()==row && status->text().contains("line 1:"));
        undo->click();
        CHECK(source->toPlainText()==annotated);
    }
    source->setTextCursor(QTextCursor(source->document()->findBlockByNumber(2)));
    field("idle")->clear();
    apply->click();
    CHECK(source->toPlainText()=="# 标题\n  b=1\ta=0x2 valid=1  # 保留注释\n\n");
    undo->click();
    CHECK(source->toPlainText()==annotated && !undo->isEnabled());
    qInfo()<<"S08 current-line fields, comments, single undo and malformed tokens PASS";

    source->selectAll();
    QApplication::clipboard()->setText("# 批次\r\na=1\r\nidle=2\r\n");
    QTest::keySequence(source,QKeySequence::Paste);
    validate->click();
    CHECK(preview->toPlainText()=="200010000\n000000000\n000000000\n");
    QApplication::clipboard()->setText("repeat=3 opcode=rand a=rand b=rand\n");
    button("scenarioPaste")->click();
    const auto batch=source->toPlainText();
    CHECK(batch=="# 批次\na=1\nidle=2\nrepeat=3 opcode=rand a=rand b=rand\n");
    undo->click();
    CHECK(source->toPlainText()=="# 批次\na=1\nidle=2\n");
    redo->click();
    CHECK(source->toPlainText()==batch);
    const auto saved=tmp.filePath("中文 草稿.stim");
    choose(button("scenarioSave"),saved);
    CHECK(!dialog->isWindowModified() && read(saved)==batch.toUtf8());
    choose(button("scenarioOpen"),example+".stim");
    CHECK(source->toPlainText()==original && !undo->isEnabled());
    choose(button("scenarioOpen"),saved);
    CHECK(source->toPlainText()==batch && !undo->isEnabled());
    seed->setText("18446744073709551616");
    validate->click();
    CHECK(!exportButton->isEnabled() && preview->toPlainText().isEmpty() && status->text().contains("种子"));
    seed->setText("18446744073709551615");
    width->setValue(65);
    validate->click();
    const auto wide=tmp.filePath("wide.memh");
    CHECK(QProcess::execute(cli,{"scenario",saved,"--width","65","--seed",seed->text(),"-o",wide})==0);
    CHECK(read(wide).count('\n')==6 && preview->toPlainText().toLatin1()==read(wide));
    choose(exportButton,tmp.filePath("wide GUI.memh"));
    CHECK(read(tmp.filePath("wide GUI.memh"))==read(wide));

    for (const auto& bad:{QByteArray("a=1\0",4),QByteArray(1,'\xff'),QByteArray((1<<20)+1,' ')}) {
        const auto name=tmp.filePath(QString::number(bad.size())+".stim");
        write(name,bad);
        choose(button("scenarioOpen"),name);
        CHECK(source->toPlainText()==batch && preview->toPlainText().toLatin1()==read(wide));
    }
    write(tmp.filePath("bad.stim"),"reset=1\r\n# note\r\n\r\nvalid=2");
    choose(button("scenarioOpen"),tmp.filePath("bad.stim"));
    CHECK(source->textCursor().blockNumber()==3 && !exportButton->isEnabled());
    choose(button("scenarioSave"),tmp.filePath("copy.stim"));
    CHECK(read(tmp.filePath("copy.stim"))==read(tmp.filePath("bad.stim")));
    button("scenarioDelete")->click();
    CHECK(source->toPlainText()=="reset=1\n# note\n");
    QTimer::singleShot(0,dialog,[]{
        auto prompt=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        CHECK(prompt);
        prompt->button(QMessageBox::Cancel)->click();
    });
    dialog->reject();
    CHECK(dialog->isVisible());
    undo->click();
    CHECK(source->toPlainText()=="reset=1\n# note\n\nvalid=2" && !dialog->isWindowModified());
    qInfo()<<"S08 save/reopen, W=65 UINT64_MAX, invalid files and discard guard PASS";
    button("scenarioClose")->click();
}
} // namespace

int main(int argc,char** argv) {
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    CHECK(argc==3);
    QTimer::singleShot(30000,&app,[]{qFatal("S08 dialog timeout");});
    QWidget owner;
    bool checked=false;
    QTimer::singleShot(0,&owner,[&]{
        auto dialog=qobject_cast<QDialog*>(app.activeModalWidget());
        CHECK(dialog && dialog->objectName()=="scenarioEditorDialog" && dialog->parentWidget()==&owner);
        inspect(dialog,app.arguments()[1],app.arguments()[2],tmp);
        checked=true;
    });
    svut::desktop::showScenarioEditor(&owner,{});
    CHECK(checked && !owner.findChild<QDialog*>("scenarioEditorDialog"));
    return 0;
}
