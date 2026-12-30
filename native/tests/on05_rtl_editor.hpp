#pragma once
#include "on04_f2_ui_driver.hpp"

namespace on04_f2 {
// Studio opens the imported DUT read-only. Exercise the permitted external
// editor workflow in an independent top-level text editor. All edits and
// Save go through visible controls and ordinary Qt keyboard events.
inline void repairInEditor(const QString& path,const QByteArray& contents,QElapsedTimer& saved,Evidence& evidence,
                           const QByteArray& expression,const QString& replacement){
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
    ON04_CHECK(original.count(expression)==1);
    const auto line=original.left(original.indexOf(expression)).count('\n');
    QTest::keyClick(editor,Qt::Key_Home,Qt::ControlModifier);
    for(int i=0;i<line;++i)QTest::keyClick(editor,Qt::Key_Down);
    QTest::keyClick(editor,Qt::Key_End);
    QTest::keyClick(editor,Qt::Key_Left);
    for(int i=0;i<expression.size();++i)QTest::keyClick(editor,Qt::Key_Left,Qt::ShiftModifier);
    ON04_CHECK(editor->textCursor().selectedText()==QString::fromUtf8(expression));
    evidence.capture(window,"editor-before");
    QTest::keyClicks(editor,replacement);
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
} // namespace on04_f2
