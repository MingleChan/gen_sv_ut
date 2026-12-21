#include "gui/pages/conditions.hpp"
#include <QtTest>
#include <QtWidgets>

using namespace svut::desktop;
namespace {
class StructuralEdit final : public QUndoCommand {
public:
    explicit StructuralEdit(std::function<void(bool)> apply):apply_(std::move(apply)) {}
    void redo() override {apply_(true);}
    void undo() override {apply_(false);}
private:
    std::function<void(bool)> apply_;
};
bool click(QWidget* target) {
    if (!target || !target->isVisible() || !target->isEnabled()) return false;
    const auto point=target->rect().center();
    if (!target->visibleRegion().contains(point) ||
        target->window()->childAt(target->mapTo(target->window(),point))!=target) return false;
    QTest::mouseClick(target,Qt::LeftButton,Qt::NoModifier,point);
    return true;
}
}
#define CHECK(test) do { if (!(test)) { qCritical()<<__LINE__<<#test; return 1; } } while (false)
int main(int argc,char** argv) {
    QApplication app(argc,argv);
    ConditionsPage page;
    QStandardItemModel instructions(2,4);
    instructions.setItem(0,0,new QStandardItem("ADD"));
    instructions.setItem(1,0,new QStandardItem("XOR"));
    instructions.setItem(0,3,new QStandardItem("valid_i == 1"));
    instructions.setItem(1,3,new QStandardItem("opcode_i == 1"));
    QJsonObject doc{{"_revision","initial"},
        {"gui",QJsonObject{{"in_cond","valid_i"},{"instrs",QJsonArray{
            QJsonObject{{"name","ADD"},{"cond","valid_i == 1"}},
            QJsonObject{{"name","XOR"},{"cond","opcode_i == 1"}}}}}}};
    int headChanges=0,sampleChanges=0;
    auto sync=[&](int row){page.sync("fixture",doc,instructions.index(row,3));};
    int selected=0;
    page.applyCondition=[&](const ConditionsPage::EditBase& base,const QString& value)->bool{
        if (base.project!="fixture" || base.revision!="initial") return false;
        auto gui=doc.value("gui").toObject();
        if (base.instruction.isEmpty()) {
            if (base.original!=gui.value("in_cond").toString()) return false;
            ++sampleChanges;
            gui["in_cond"]=value;
        } else {
            const int row=base.instruction=="ADD"?0:1;
            if (base.original!=instructions.index(row,3).data().toString()) return false;
            ++headChanges;
            instructions.setData(instructions.index(row,3),value);
        }
        doc["gui"]=gui;
        sync(selected);
        return true;
    };
    page.resize(760,660);
    page.show();
    CHECK(QTest::qWaitForWindowExposed(&page));
    sync(0);
    auto head=page.findChild<QLineEdit*>("expression");
    auto sample=page.findChild<QLineEdit*>("sampling");
    CHECK(head && sample);
    CHECK(click(head));
    QTest::keyClick(head,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(head,"valid_i == 0");
    CHECK(click(sample));
    QTest::keyClick(sample,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(sample,"valid_i && opcode_i");
    if (const auto shots=qEnvironmentVariable("SVUT_S4_CONDITION_SHOTS");!shots.isEmpty()) {
        CHECK(QDir().mkpath(shots));
        QApplication::processEvents();
        CHECK(page.grab().save(QDir(shots).filePath("S4-separate-head-sampling-drafts.png")));
    }
    QTest::keyClick(sample,Qt::Key_Return);
    CHECK(sampleChanges==1 && headChanges==0);
    selected=1;sync(1);
    CHECK(click(head));
    QTest::keyClick(head,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(head,"opcode_i == 0");
    CHECK(click(page.findChild<QPushButton*>("conditionCancel")));
    CHECK(head->text()=="opcode_i == 1");
    selected=0;sync(0);
    CHECK(head->text()=="valid_i == 0");
    CHECK(click(page.findChild<QPushButton*>("conditionCancel")));
    CHECK(head->text()=="valid_i == 1" && headChanges==0);
    CHECK(sample->text()=="valid_i && opcode_i");
    CHECK(click(head));
    QTest::keyClick(head,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(head,"valid_i == 0");
    CHECK(click(sample));
    QTest::keyClick(sample,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(sample,"opcode_i");
    CHECK(click(page.findChild<QPushButton*>("conditionCancelSampling")));
    CHECK(head->text()=="valid_i == 0" && sample->text()=="valid_i && opcode_i");
    CHECK(click(head));
    QTest::keyClick(head,Qt::Key_Return);
    CHECK(headChanges==1 && sampleChanges==1);
    CHECK(instructions.item(0,3)->text()=="valid_i == 0" && instructions.item(1,3)->text()=="opcode_i == 1");
    selected=1;sync(1);
    CHECK(click(head));
    QTest::keyClick(head,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(head,"opcode_i == 0");
    CHECK(click(page.findChild<QPushButton*>("conditionApply")));
    CHECK(headChanges==2 && sampleChanges==1);
    CHECK(instructions.item(0,3)->text()=="valid_i == 0" && instructions.item(1,3)->text()=="opcode_i == 0");
    selected=-1;sync(-1);
    CHECK(!head->isEnabled() && sample->isEnabled() && click(sample));
    QTest::keyClick(sample,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(sample,"opcode_i");
    QTest::keyClick(sample,Qt::Key_Return);
    CHECK(headChanges==2 && sampleChanges==2);
    CHECK(click(sample));
    QTest::keyClick(sample,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(sample,"draft_on_old_revision");
    doc["_revision"]="changed";
    sync(-1);
    CHECK(sample->text()=="draft_on_old_revision" && page.editing());
    CHECK(!page.findChild<QPushButton*>("conditionApplySampling")->isEnabled());
    CHECK(click(page.findChild<QPushButton*>("conditionCancelSampling")));
    CHECK(sample->text()=="opcode_i" && !page.editing());
    // An undo of a structural instruction edit can remove the owner even
    // though un-applied field buffers are not themselves on that undo stack.
    // It must not apply to a new instruction of the same name after redo.
    doc["_revision"]="initial";
    const auto withXor=doc.value("gui").toObject();
    auto withoutXor=withXor;
    auto names=withoutXor.value("instrs").toArray();
    names.removeAt(1);
    withoutXor["instrs"]=names;
    QUndoStack undo;
    auto* structuralUndo=new QShortcut(QKeySequence::Undo,&page);
    QObject::connect(structuralUndo,&QShortcut::activated,&undo,&QUndoStack::undo);
    undo.push(new StructuralEdit([&](bool keep){
        doc["gui"]=keep?withXor:withoutXor;
        instructions.item(1,0)->setText(keep?"XOR":"");
        sync(1);
    }));
    CHECK(head->isEnabled() && click(head));
    QTest::keyClick(head,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClicks(head,"opcode_i == 2");
    page.setFocusPolicy(Qt::StrongFocus);page.setFocus();
    QTest::keyClick(&page,Qt::Key_Z,Qt::ControlModifier);
    CHECK(QTest::qWaitFor([&]{return undo.index()==0;},750));
    auto* orphan=page.findChild<QWidget*>("conditionOrphans");
    CHECK(orphan && orphan->isVisible() && !head->isEnabled() && page.editing());
    CHECK(page.pendingEntries().join(',').contains("XOR"));
    CHECK(page.firstPendingInstruction().isEmpty());
    undo.redo();
    CHECK(!head->isEnabled() && head->text()!="opcode_i == 2");
    CHECK(click(page.findChild<QPushButton*>("conditionCopyOrphan")));
    CHECK(QApplication::clipboard()->text()=="opcode_i == 2" && page.editing());
    CHECK(click(page.findChild<QPushButton*>("conditionDiscardOrphan")) && !page.editing() &&
          head->isEnabled() && !orphan->isVisible());
    // A duplicate name must not be treated as an editable owner.
    auto duplicates=withXor;
    names=duplicates.value("instrs").toArray();
    names<<QJsonObject{{"name","XOR"},{"cond","other"}};
    duplicates["instrs"]=names;
    doc["gui"]=duplicates;sync(1);
    CHECK(!head->isEnabled() && !page.findChild<QPushButton*>("conditionApply")->isEnabled());
    return 0;
}
