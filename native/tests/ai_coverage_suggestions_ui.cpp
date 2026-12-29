// M04 mounted AI assist tab, real prior C02/C03 evidence, real local
// suggestion/preview and explicit handoff into the existing C03 apply UI.
// No fabricated positive report and no direct button-handler invocation.
#include "gui/window.hpp"
#include "gui/coverage_suggestions_panel.hpp"
#include "gui/coverage_gap_panel.hpp"
#include <QtWidgets>
#include <QtTest>
using namespace svut::desktop;
using J=nlohmann::json;
#define CHECK(x) do{if(!(x))qFatal("M04 UI line %d: %s",__LINE__,#x);}while(false)
namespace {
QByteArray bytes(const QString& p){QFile f(p);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();}
void put(const QString& p,const QByteArray& b){QFile f(p);CHECK(f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write(b)==b.size());}
QString s(const J& j,const char* key){return QString::fromStdString(j.at(key).get<std::string>());}
bool visibleHit(QWidget* w,const QPoint& p){
    auto* actual=QApplication::widgetAt(w->mapToGlobal(p));
    return w->isVisible()&&w->isEnabled()&&w->visibleRegion().contains(p)&&actual&&(actual==w||w->isAncestorOf(actual));
}
bool scrollPage(QScrollArea* area,QWidget* target,const QPoint& point){
    auto* viewport=area->viewport();auto* bar=area->verticalScrollBar();
    if(!viewport||!bar||!bar->isVisible()||bar->maximum()<=bar->minimum())return false;
    const auto visible=viewport->visibleRegion().boundingRect();if(visible.isEmpty())return false;
    const auto y=target->mapTo(viewport,point).y();
    if(y>=visible.top()&&y<=visible.bottom())return false;
    const bool down=y>visible.bottom();
    if((down&&bar->value()==bar->maximum())||(!down&&bar->value()==bar->minimum()))return false;
    // Click the actual visible scrollbar page track like a user, using
    // the style's geometry rather than guessing coordinates, changing
    // values directly or dispatching a click to an obstructed target.
    QStyleOptionSlider style;style.initFrom(bar);style.orientation=Qt::Vertical;
    style.minimum=bar->minimum();style.maximum=bar->maximum();
    style.sliderPosition=bar->sliderPosition();style.sliderValue=bar->value();
    style.pageStep=bar->pageStep();style.singleStep=bar->singleStep();
    style.upsideDown=bar->invertedAppearance();
    const auto control=down?QStyle::SC_ScrollBarAddPage:QStyle::SC_ScrollBarSubPage;
    const auto track=bar->style()->subControlRect(QStyle::CC_ScrollBar,&style,control,bar)
        .intersected(bar->rect()).intersected(bar->visibleRegion().boundingRect());
    if(track.isEmpty())return false;
    const auto click=track.center();if(!visibleHit(bar,click)||
       bar->style()->hitTestComplexControl(QStyle::CC_ScrollBar,&style,click,bar)!=control)return false;
    const auto old=bar->value();QTest::mouseClick(bar,Qt::LeftButton,{},click);QTest::qWait(100);
    return bar->value()!=old;
}
bool scrollToVisible(QWidget* w,const QPoint& p){
    QTest::qWait(50); // allow the newly selected tab and form height to settle
    for(int attempt=0;attempt<14&&!visibleHit(w,p);++attempt){
        bool moved=false;
        for(auto* parent=w->parentWidget();parent;parent=parent->parentWidget())
            if(auto* area=qobject_cast<QScrollArea*>(parent);area&&scrollPage(area,w,p)){moved=true;break;}
        if(!moved)break;
    }
    return visibleHit(w,p);
}
void hit(QWidget* w,const QPoint& p){
    CHECK(w);QTest::qWait(40);
    // Try genuine scrollbar navigation first after a workspace switch.
    // Nested and dynamically resized forms may still need Qt's standard
    // ensure-visible operation before a subsequent real mouse click.
    if(!scrollToVisible(w,p))for(auto* parent=w->parentWidget();parent;parent=parent->parentWidget())if(auto* area=qobject_cast<QScrollArea*>(parent)){
        if(area->widget()&&!visibleHit(w,p)){
            area->ensureWidgetVisible(w,12,28);QTest::qWait(35);
            if(!visibleHit(w,p)){
                auto point=w->mapTo(area->widget(),p);area->ensureVisible(point.x(),point.y(),12,30);QTest::qWait(35);
            }
        }
    }
    QTest::qWait(40);(void)scrollToVisible(w,p);
    auto exact=[&]{return visibleHit(w,p);};
    if(!QTest::qWaitFor(exact,1200)){
        auto* actual=QApplication::widgetAt(w->mapToGlobal(p));qCritical()<<"M04 blocked actual mouse hit"<<w->objectName()<<w->rect()<<w->visibleRegion()
            <<p<<w->mapToGlobal(p)<<(actual?actual->objectName():"null");
        if(auto shot=qEnvironmentVariable("SVUT_M04_RED_SHOT");!shot.isEmpty())w->window()->grab().save(shot);
        CHECK(false);
    }
}
void mouse(QWidget* w){CHECK(w&&!w->rect().isEmpty());auto p=w->rect().center();hit(w,p);QTest::mouseClick(w,Qt::LeftButton,{},p);}
void type(QLineEdit* p,const QString& value){mouse(p);QTest::keyClick(p,Qt::Key_A,Qt::ControlModifier);QApplication::clipboard()->setText(value);QTest::keyClick(p,Qt::Key_V,Qt::ControlModifier);CHECK(p->text()==value);}
void tab(QTabWidget* w,int r){auto* b=w->tabBar();auto rect=b->tabRect(r).intersected(b->rect());CHECK(!rect.isEmpty());auto p=rect.center();hit(b,p);CHECK(b->tabAt(p)==r);QTest::mouseClick(b,Qt::LeftButton,{},p);CHECK(w->currentIndex()==r);}
void pick(QTableWidget* t,int r){
    auto* i=t->item(r,0);CHECK(i);t->scrollToItem(i,QAbstractItemView::PositionAtCenter);QTest::qWait(40);
    auto rect=t->visualItemRect(i).intersected(t->viewport()->rect());CHECK(!rect.isEmpty());auto p=rect.center();hit(t->viewport(),p);
    CHECK(t->itemAt(p)==i&&QApplication::widgetAt(t->viewport()->mapToGlobal(p))==t->viewport());
    QTest::mouseClick(t->viewport(),Qt::LeftButton,{},p);CHECK(t->currentRow()==r);
}
}
int main(int argc,char** argv){
    CHECK(argc==2);QTemporaryDir temp;CHECK(temp.isValid());
#ifdef Q_OS_UNIX
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(temp.filePath("config")));
    qputenv("XDG_DATA_HOME",QFile::encodeName(temp.filePath("data")));
#endif
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.filePath("settings"));
    QApplication app(argc,argv);app.setApplicationName("svut-studio");
    const auto f=J::parse(bytes(QString::fromUtf8(argv[1])).toStdString());
    const auto project=s(f,"project"),request=temp.filePath("明确选择的缺口请求.json"),covered=s(f,"covered_request");
    const auto original=bytes(s(f,"request"));put(request,original);
    const auto sourceBefore=bytes(project+"/svut.project.json"),stateBefore=bytes(project+"/.ut-state.json");
    const auto screen=QApplication::primaryScreen()->availableGeometry();Window window;window.move(screen.topLeft());
    window.resize(std::min(1100,screen.width()),std::min(760,screen.height()));window.show();window.openProject(project);
    CHECK(QTest::qWaitFor([&]{return !window.loading()&&window.project()==project;},15000));
    auto* action=window.findChild<QAction*>("aiAssistAction");CHECK(action&&action->isEnabled());
    QMenu* menu=nullptr;for(auto* m:window.findChildren<QMenu*>())if(m->actions().contains(action)){menu=m;break;}
    auto* bar=window.findChild<QMenuBar*>("studioMenu");CHECK(menu&&bar&&bar->actions().contains(menu->menuAction()));
    auto mp=bar->actionGeometry(menu->menuAction()).center();hit(bar,mp);QTest::mouseClick(bar,Qt::LeftButton,{},mp);
    CHECK(QTest::qWaitFor([&]{return menu->isVisible();},3000));QTest::qWait(QApplication::doubleClickInterval()+50);
    auto point=menu->actionGeometry(action).center();CHECK(menu->visibleRegion().contains(point)&&menu->actionAt(point)==action&&
        QApplication::activePopupWidget()==menu&&QApplication::widgetAt(menu->mapToGlobal(point))==menu);
    QTest::keyClick(menu,Qt::Key_Home);for(int i=0;i<=menu->actions().size()&&menu->activeAction()!=action;i++)QTest::keyClick(menu,Qt::Key_Down);
    CHECK(menu->activeAction()==action);QTest::keyClick(menu,Qt::Key_Return);
    auto* tabs=window.findChild<QTabWidget*>("aiAssistTabs");CHECK(tabs&&QTest::qWaitFor([&]{return tabs->isVisible();},6000));
    auto* panel=dynamic_cast<CoverageSuggestionsPanel*>(tabs->findChild<QWidget*>("coverageSuggestionsPanel"));CHECK(panel);
    auto tabIndex=tabs->indexOf(panel);CHECK(tabIndex>=0);tab(tabs,tabIndex);
    auto* path=panel->findChild<QLineEdit*>("coverageSuggestionsRequest");
    auto* inspect=panel->findChild<QPushButton*>("coverageSuggestionsInspect");
    auto* rows=panel->findChild<QTableWidget*>("coverageSuggestionsRows");
    auto* detail=panel->findChild<QPlainTextEdit*>("coverageSuggestionsDetail");
    auto* preview=panel->findChild<QPushButton*>("coverageSuggestionsPreview");
    auto* handoff=panel->findChild<QPushButton*>("coverageSuggestionsHandoff");
    auto* status=panel->findChild<QLabel*>("coverageSuggestionsStatus");
    CHECK(path&&inspect&&rows&&detail&&preview&&handoff&&status);
    CHECK(!preview->isEnabled()&&!handoff->isEnabled());
    auto read=[&](const QString& p){
        type(path,p);mouse(inspect);
        CHECK(QTest::qWaitFor([&]{return inspect->isEnabled()&&rows->rowCount()>0&&panel->lastResult().is_object();},20000));
    };
    auto targetRow=[&]{
        for(int r=0;r<rows->rowCount();++r)if(rows->item(r,0)->data(Qt::UserRole).toString()==s(f,"target_id"))return r;
        return -1;
    };
    // Actual covered receipt suppresses that exact candidate. It is not an
    // application attribution and cannot open a new C03 draft.
    read(covered);int r=targetRow();CHECK(r>=0);pick(rows,r);
    CHECK(detail->toPlainText().contains("ALREADY_COVERED")&&!preview->isEnabled()&&!handoff->isEnabled());
    read(request);r=targetRow();CHECK(r>=0);pick(rows,r);
    CHECK(detail->toPlainText().contains("CANDIDATE")&&detail->toPlainText().contains(s(f,"source_id"))&&
        detail->toPlainText().contains("wait_count>=3")&&preview->isEnabled()&&!handoff->isEnabled());
    window.move(screen.topLeft());window.resize(std::min(800,screen.width()),std::min(560,screen.height()));QTest::qWait(80);pick(rows,r);
    if(auto shot=qEnvironmentVariable("SVUT_M04_SUGGESTION_SHOT");!shot.isEmpty())CHECK(window.grab().save(shot));
    // On-disk request changed after inspection: preview must recheck
    // report identity instead of silently applying the old selection.
    auto stale=J::parse(original.toStdString());stale["seed"]="00044";put(request,QByteArray::fromStdString(stale.dump()));
    mouse(preview);
    CHECK(QTest::qWaitFor([&]{return inspect->isEnabled()&&!handoff->isEnabled()&&status->text().contains("核验未通过");},20000));
    put(request,original);
    read(request);r=targetRow();CHECK(r>=0);pick(rows,r);
    auto output=temp.filePath("用户明确批准的C03");CHECK(!QFileInfo::exists(output));
    mouse(preview);
    CHECK(QTest::qWaitFor([&]{return handoff->isEnabled()&&detail->toPlainText().contains("READY")&&detail->toPlainText().contains(s(f,"draft_digest"));},20000));
    CHECK(!QFileInfo::exists(output)&&bytes(project+"/svut.project.json")==sourceBefore);
    if(auto shot=qEnvironmentVariable("SVUT_M04_PREVIEW_SHOT");!shot.isEmpty())CHECK(window.grab().save(shot));
    // Actual user handoff switches the existing C03 workspace. It must
    // receive the exact reviewed request/digest and no automatic write/run.
    mouse(handoff);
    auto* gap=window.findChild<QWidget*>("coverageGapPanel");
    CHECK(QTest::qWaitFor([&]{gap=window.findChild<QWidget*>("coverageGapPanel");return gap&&gap->isVisible();},8000));
    auto* review=gap->findChild<QPlainTextEdit*>("coverageGapReview");auto* seed=gap->findChild<QLineEdit*>("coverageGapSeed");
    auto* destination=gap->findChild<QLineEdit*>("coverageGapDestination");auto* apply=gap->findChild<QPushButton*>("coverageGapApply");
    auto* execute=gap->findChild<QPushButton*>("coverageGapRun");auto* verify=gap->findChild<QPushButton*>("coverageGapVerify");
    auto* gapStatus=gap->findChild<QLabel*>("coverageGapStatus");
    CHECK(review&&seed&&destination&&apply&&execute&&verify&&gapStatus);
    CHECK(review->toPlainText().contains("disjoint_cross")&&seed->text()==s(f,"seed")&&destination->text().isEmpty());
    CHECK(!apply->isEnabled()&&!execute->isEnabled()&&!verify->isEnabled()&&!QFileInfo::exists(output));
    // The 800x560 handoff must allow real user scrolling to the save
    // destination. This check intentionally allows no programmatic
    // ensureVisible fallback for this exact primary user control.
    CHECK(scrollToVisible(destination,destination->rect().center()));
    if(auto shot=qEnvironmentVariable("SVUT_M04_HANDOFF_READY_SHOT");!shot.isEmpty())CHECK(window.grab().save(shot));
    type(destination,output);CHECK(apply->isEnabled()&&!QFileInfo::exists(output));
    mouse(apply);CHECK(QTest::qWaitFor([&]{return QFileInfo(output+"/gap.applied.json").isFile()&&gapStatus->text().contains("APPLIED");},20000));
    const auto approve=J::parse(bytes(output+"/gap.applied.json").toStdString());
    CHECK(approve.at("review_digest")==f.at("draft_digest")&&approve.at("seed")==f.at("seed"));
    CHECK(!QFileInfo::exists(output+"/actual-gap-run.json")&&!verify->isEnabled());
    CHECK(bytes(project+"/svut.project.json")==sourceBefore&&bytes(project+"/.ut-state.json")==stateBefore);
    if(auto shot=qEnvironmentVariable("SVUT_M04_HANDOFF_SHOT");!shot.isEmpty())CHECK(window.grab().save(shot));
    qInfo()<<"M04 mounted real AI menu/current point+diff/covered suppression/stale report/refused automatic apply/explicit C03 applied-only handoff PASS";
}
