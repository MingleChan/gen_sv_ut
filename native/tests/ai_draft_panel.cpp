#include "gui/ai_draft_panel.hpp"
#include "core/project.hpp"
#include <QtWidgets>
#include <QtTest>
#include <QFile>
#include <QTemporaryDir>
#include <filesystem>
#include <map>
using J=nlohmann::json;
using svut::desktop::AiDraftPanel;
namespace fs=std::filesystem;
#define CHECK(x) do{if(!(x)){qCritical()<<__LINE__<<#x;return 1;}}while(false)
namespace {
QString q(const J& x){return QString::fromStdString(x.get<std::string>());}
J load(const QString& path){QFile f(path);if(!f.open(QIODevice::ReadOnly))throw std::runtime_error("read fixture");auto b=f.readAll();return J::parse(b.constData(),b.constData()+b.size());}
bool click(QWidget* w){
    if(!w||!w->isVisible()||!w->isEnabled())return false;
    QTest::qWait(45);
    QPoint at=w->rect().center();
    if(auto* checkbox=qobject_cast<QCheckBox*>(w)){
        // Checkboxes have a small real indicator+label rather than a
        // full-width click target. Click the actual indicator region.
        QStyleOptionButton o;o.initFrom(checkbox);o.text=checkbox->text();
        at=checkbox->style()->subElementRect(QStyle::SE_CheckBoxIndicator,&o,checkbox).center();
    }
    auto* hit=QApplication::widgetAt(w->mapToGlobal(at));
    if(!w->visibleRegion().contains(at)||hit!=w){
        qCritical()<<"actual hit not target"<<w->objectName()<<w->rect()<<w->visibleRegion()<<at<<(hit?hit->objectName():QString("none"));return false;
    }
    QTest::mouseClick(w,Qt::LeftButton,{},at);return true;
}
bool input(QLineEdit* field,const QString& text){
    if(!click(field))return false;
    // Actual focus + keyboard paste supports UTF-8 paths and tools where
    // QTest::keyClicks cannot synthesize Chinese Unicode characters.
    QApplication::clipboard()->setText(text);
    QTest::keyClick(field,Qt::Key_A,Qt::ControlModifier);QTest::keyClick(field,Qt::Key_V,Qt::ControlModifier);
    return field->text()==text;
}
using Images=std::map<std::string,std::string>;
Images snapshot(const fs::path& path){
    Images images;for(const auto& e:fs::recursive_directory_iterator(path))if(e.is_regular_file())
        images[e.path().lexically_relative(path).generic_string()]=svut::sha256_file(e.path());
    return images;
}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);CHECK(argc==3);
    const auto fixture=load(QString::fromLocal8Bit(argv[2]));
    CHECK(fixture.at("schema")=="svut.ai.draft.fixture.v1");
    const auto project=q(fixture.at("project"));const auto projectPath=fs::path(fixture.at("project").get<std::string>());
    const auto original=snapshot(projectPath);CHECK(!original.empty());QTemporaryDir out;CHECK(out.isValid());
    AiDraftPanel panel;panel.resize(790,730);panel.setProject(project);panel.setCli(QFileInfo(QString::fromLocal8Bit(argv[1])).absoluteFilePath());
    bool ready=true,applied=false;QList<bool> busy;
    panel.setReadyHandler([&]{return ready;});panel.setBusyHandler([&](bool b){busy.push_back(b);panel.setBusy(b);});panel.setAppliedHandler([&]{applied=true;});
    panel.show();panel.activateWindow();CHECK(QTest::qWaitForWindowActive(&panel));
    auto* spec=panel.findChild<QLineEdit*>("aiDraftSpec");auto* session=panel.findChild<QLineEdit*>("aiDraftSession");
    auto* python=panel.findChild<QLineEdit*>("aiDraftPython");auto* pyslang=panel.findChild<QLineEdit*>("aiDraftPyslang");auto* iv=panel.findChild<QLineEdit*>("aiDraftIverilog");auto* vvp=panel.findChild<QLineEdit*>("aiDraftVvp");
    auto* dest=panel.findChild<QLineEdit*>("aiDraftDestination");auto* plan=panel.findChild<QPushButton*>("aiDraftPlan");
    auto* prepare=panel.findChild<QPushButton*>("aiDraftPrepare");auto* exportButton=panel.findChild<QPushButton*>("aiDraftExport");auto* apply=panel.findChild<QPushButton*>("aiDraftApply");
    auto* confirm=panel.findChild<QCheckBox*>("aiDraftConfirmSpec");auto* review=panel.findChild<QCheckBox*>("aiDraftConfirmReview");
    auto* state=panel.findChild<QLabel*>("aiDraftState");auto* facts=panel.findChild<QTableWidget*>("aiDraftTrajectories");
    auto* tabs=panel.findChild<QTabWidget*>("aiDraftResults");auto* diff=panel.findChild<QPlainTextEdit*>("aiDraftDiff");
    CHECK(spec&&session&&python&&pyslang&&iv&&vvp&&dest&&plan&&prepare&&exportButton&&apply&&confirm&&review&&state&&facts&&tabs&&diff);
    CHECK(!prepare->isEnabled()&&!apply->isEnabled()&&!exportButton->isEnabled()&&busy.isEmpty());
    CHECK(input(spec,q(fixture.at("spec")))&&input(session,out.filePath("session"))&&input(python,q(fixture.at("python")))&&input(pyslang,q(fixture.at("pyslang_dir")))&&
          input(iv,q(fixture.at("iverilog")))&&input(vvp,q(fixture.at("vvp"))));
    ready=false;CHECK(click(plan));CHECK(busy.isEmpty()&&snapshot(projectPath)==original&&!QFileInfo::exists(session->text()));
    ready=true;CHECK(click(plan));
    CHECK(QTest::qWaitFor([&]{return confirm->isEnabled()&&state->text().contains("等待独立规格确认");},20000));
    CHECK(snapshot(projectPath)==original&&!confirm->isChecked()&&!prepare->isEnabled()&&!apply->isEnabled());
    // Actual explicit confirmation; do not activate prepare via mere
    // selection, tab change, or existence of review files.
    CHECK(click(confirm)&&confirm->isChecked()&&prepare->isEnabled());
    CHECK(click(prepare));
    CHECK(QTest::qWaitFor([&]{return review->isEnabled()&&facts->rowCount()>=12&&state->text().contains("等候人工差异审阅");},60000));
    CHECK(snapshot(projectPath)==original&&!apply->isEnabled()&&!review->isChecked()&&tabs->currentIndex()==2);
    bool realViolation=false,realPositive=false;
    for(int row=0;row<facts->rowCount();++row){
        const auto expected=facts->item(row,3)->text();const auto applicable=facts->item(row,4)->text().toInt(),violations=facts->item(row,5)->text().toInt();
        if(expected=="FAIL"&&applicable>0&&violations>0)realViolation=true;
        if(expected=="PASS"&&applicable>0&&violations==0)realPositive=true;
    }
    CHECK(realViolation&&realPositive&&diff->toPlainText().contains("dut_sva.sv"));
    if(const auto shot=qEnvironmentVariable("SVUT_M03_SCREENSHOT");!shot.isEmpty())CHECK(panel.grab().save(shot+".review.png"));
    // Open exact reviewed diff via real tab click; new output path clears
    // any previously acknowledged review so export is a separate action.
    auto* bar=tabs->tabBar();auto rect=bar->tabRect(3);CHECK(QApplication::widgetAt(bar->mapToGlobal(rect.center()))==bar);
    QTest::mouseClick(bar,Qt::LeftButton,{},rect.center());CHECK(tabs->currentIndex()==3);
    CHECK(input(dest,out.filePath("vectors"))&&!exportButton->isEnabled());
    CHECK(click(review)&&review->isChecked()&&exportButton->isEnabled());
    CHECK(click(exportButton));CHECK(QTest::qWaitFor([&]{return state->text().contains("已导出独立 S13")&&review->isEnabled();},60000));
    CHECK(!review->isChecked()&&!apply->isEnabled()&&snapshot(projectPath)==original);
    CHECK(QFileInfo::exists(out.filePath("vectors/scenario.program.memh"))&&load(out.filePath("vectors/draft.expected.json")).at("formal_signoff")==false);
    // New ready check and explicit approval for apply, not a consequence
    // of previous vector export; same exact I05 source, RM unaffected.
    CHECK(click(review)&&apply->isEnabled());CHECK(click(apply));
    CHECK(QTest::qWaitFor([&]{return applied&&state->text().contains("已应用审核过的受管断言");},60000));
    const auto updated=snapshot(projectPath);CHECK(updated!=original&&updated.at("tb/env/dut_rm.sv")==original.at("tb/env/dut_rm.sv"));
    CHECK(load(project+"/svut.project.json").at("dut").at("compile_identity")!=fixture.at("original_compile_identity"));
    CHECK(!apply->isEnabled()&&!exportButton->isEnabled()&&facts->rowCount()==0);
    CHECK(busy==QList<bool>({true,false,true,false,true,false,true,false}));
    return 0;
}
