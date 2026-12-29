// F3 expressly allows a controlled formal+smoke judgment fixture for
// aggregation and GUI presentation ONLY. No DUT process, protected registry,
// actual site authority, or judged formal Outcome is created by this test.
#include "gui/diagnostics.hpp"
#include "sim/regression_policy.hpp"
#include "ux02_visible_routes.hpp"
#include <QtTest>
#include <QtWidgets>
using namespace svut::desktop;
using svut::sim::RegressionPolicy;
#define CHECK(x) do{if(!(x))qFatal("Controlled F3 mixed UI line %d: %s",__LINE__,#x);}while(false)
namespace {
const QString run="e4cdf55a-1cf9-4514-a0f5-3dc61b2aa8db";
void trace(QJsonObject row){qInfo().noquote()<<QJsonDocument(row).toJson(QJsonDocument::Compact);}
void shot(QWidget& window,const QString& name){
    const auto dir=qEnvironmentVariable("SVUT_ON03_MIXED_UI_SHOTS");
    if(dir.isEmpty())return;
    CHECK(QDir().mkpath(dir)&&window.grab().save(QDir(dir).filePath(name+".png")));
    trace({{"phase","controlled-actual-ui-screenshot"},{"id",name},{"not-site-proof",true}});
}
void cases(const QString& project,RegressionPolicy policy,bool addError) {
    QSettings("SVUT","Studio").remove("layout/v3/run/results-diagnostics");
    RunRecord record;
    auto request=RunRequest{};request.kind=RunKind::Regression;request.target="regress";request.runId=run;
    request.regressionPolicy=policy;request.authoritativeEvents=true;request.requestedJobs=request.effectiveJobs=2;
    request.pairs={{"tc_controlled_formal","0009"},{"tc_controlled_smoke","0010"}};
    if(addError)request.pairs.append(RunPair{"tc_controlled_error","0011"});
    // Existing legacy transport fixture-only decoder: exercise the actual
    // ledger's display projection, not an invented product permission.
    request.requireAudit=false;
    record.ledger.begin(request);record.ledger.beginSegment(true);
    const QStringList labels=addError?QStringList{"PASS","SMOKE_PASS","ERROR"}:QStringList{"PASS","SMOKE_PASS"};
    for(qsizetype i=0;i<request.pairs.size();++i){
        const auto& pair=request.pairs[i];
        record.ledger.observeLine("[SVUT_RUN_V1] "+run+" START "+pair.first+" "+pair.second);
        record.ledger.observeLine("[SVUT_RUN_V1] "+run+" END "+pair.first+" "+pair.second+" "+labels[i]);
        record.ledger.observeLine(pair.first+" SEED="+pair.second+" : "+labels[i]);
    }
    const auto pure=svut::sim::regression_policy_accepts(policy,request.pairs.size(),1,1);
    CHECK(pure==(policy==RegressionPolicy::AllowSmoke&&!addError));
    record.finishSummary(pure?ProcessDisposition::Success:ProcessDisposition::Nonzero,"CONTROLLED PRESENTATION ONLY — no execution",0);
    const auto& decoded=record.ledger.summary();
    CHECK(decoded.counts.collected&&decoded.counts.tasks==request.pairs.size()&&decoded.counts.completed==request.pairs.size()&&
        decoded.counts.passed==1&&decoded.counts.smokePassed==1&&decoded.counts.errored==(addError?1:0)&&
        decoded.counts.unchecked==0&&decoded.counts.failed==0&&decoded.counts.timedOut==0);
    // Even "successful" fixture transport cannot mint a real acceptance:
    // no independent, site-authorized per-task judgment exists here.
    CHECK(!decoded.regressionAccepted());
    for(const auto& task:decoded.tasks)CHECK(!task.judgment);
    record.regression.requested=true;record.regression.runId=run;
    const auto key=QString::fromLatin1(svut::sim::regression_policy_key(policy).data())+(addError?"-plus-error":"-mixed");
    QWidget window;window.setWindowTitle("Controlled F3 display fixture — NOT a simulation or formal qualification");
    auto* layout=new QVBoxLayout(&window);
    auto* banner=new QLabel("受控分桶与界面夹具 · 非真实运行 · 无站点授权 · 不作正式验收证据");
    banner->setWordWrap(true);banner->setStyleSheet("font-weight: bold; color: #9b1c1c; background:#fff2d5; padding:8px;");
    layout->addWidget(banner);
    auto* view=new Diagnostics(project,record,true);layout->addWidget(view,1);
    window.resize(1260,760);window.show();CHECK(QTest::qWaitForWindowExposed(&window,3000));view->refreshSummary();
    auto* totals=view->findChild<QLabel*>("regressionBuckets");
    auto* rows=view->findChild<QTreeWidget*>("results");
    auto* filter=view->findChild<QCheckBox*>("failures");
    CHECK(totals&&rows&&filter);
    CHECK(QTest::qWaitFor([&]{return totals->isVisible()&&!totals->visibleRegion().isEmpty()&&rows->isVisible()&&
        rows->topLevelItemCount()==request.pairs.size()&&filter->isVisible()&&filter->isEnabled();},3000));
    // The first real default presentation is retained even if the result
    // columns are clipped. Verify actual user-adjustable splitter access;
    // metadata/theme colors cannot establish readable mixed-status UI.
    const auto statusCellsReadable=[&]{
        auto bold=rows->font();bold.setBold(true);const QFontMetrics fm(bold);
        for(qsizetype i=0;i<request.pairs.size();++i){
            const auto model=rows->model()->index(int(i),2);
            const auto cell=rows->visualRect(model);
            const auto text=labels[i]=="PASS"?QString("✓ 通过"):labels[i]=="SMOKE_PASS"?QString("冒烟通过"):labels[i];
            if(!cell.isValid()||cell.width()<fm.horizontalAdvance(text)+24||
               !rows->viewport()->visibleRegion().contains(cell)||!ux02_routes::hit(rows->viewport(),cell.center()))return false;
        }
        return true;
    };
    QTest::qWait(100);
    const bool defaultReadable=statusCellsReadable();
    shot(window,"F3-"+key+"-default");
    auto* split=view->findChild<QSplitter*>("runPresentationCanvas");CHECK(split&&split->isVisible());
    const auto initial=split->sizes();
    if(!defaultReadable){
        QList<int> shown;for(int i=0;i<split->count();++i)if(split->widget(i)->isVisible())shown<<i;
        CHECK(shown.size()==2&&split->orientation()==Qt::Horizontal);
        auto* handle=split->handle(shown.last());CHECK(handle&&handle->isVisible());const auto point=handle->rect().center();
        CHECK(ux02_routes::hit(handle,point));
        QTest::mousePress(handle,Qt::LeftButton,Qt::NoModifier,point);
        QTest::mouseMove(handle,point+QPoint(260,0));
        QTest::mouseRelease(handle,Qt::LeftButton,Qt::NoModifier,point);
    }
    const bool readable=QTest::qWaitFor(statusCellsReadable,2000);
    trace({{"phase","actual-status-cell-geometry"},{"policy",QString::fromLatin1(svut::sim::regression_policy_key(policy).data())},
        {"extra-error",addError},{"default-readable",defaultReadable},{"user-dragged",!defaultReadable},
        {"default-left-width",initial.first()},{"final-left-width",split->sizes().first()},{"full-status-cell-readable",readable}});
    if(!readable)shot(window,"F3-"+key+"-adjustment-red");
    CHECK(readable&&(defaultReadable||split->sizes().first()>initial.first()));
    const auto visible=totals->text();
    CHECK(totals->visibleRegion().boundingRect().contains(totals->contentsRect())&&
        (!totals->wordWrap()||totals->heightForWidth(totals->width())<=totals->height()+2));
    for(const auto& word:QStringList({"正式通过 1","冒烟通过 1","未检查 0","失败 0","超时 0",addError?"错误 1":"错误 0"}))CHECK(visible.contains(word));
    CHECK(visible.contains(policy==RegressionPolicy::Strict?"严格判定（冒烟不计成功）":"本次允许冒烟（不授予正式通过）"));
    for(qsizetype i=0;i<request.pairs.size();++i){
        auto* item=rows->topLevelItem(i);CHECK(item&&item->text(0)==request.pairs[i].first&&item->text(1)==request.pairs[i].second&&item->text(2)==labels[i]&&!item->isHidden());
        const auto rect=rows->visualItemRect(item).intersected(rows->viewport()->visibleRegion().boundingRect());
        CHECK(rect.isValid()&&rows->itemAt(rect.center())==item&&ux02_routes::hit(rows->viewport(),rect.center()));
        if(labels[i]=="SMOKE_PASS")CHECK(item->toolTip(2).contains("非正式签核"));
    }
    CHECK(banner->isVisible()&&!banner->visibleRegion().isEmpty()&&banner->text().contains("非真实运行"));
    shot(window,"F3-"+key+"-all");
    CHECK(!filter->isChecked());CHECK(ux02_routes::mouse(filter));
    CHECK(QTest::qWaitFor([&]{return filter->isChecked()&&rows->topLevelItem(0)->isHidden()&&rows->topLevelItem(1)->isHidden()==(policy==RegressionPolicy::AllowSmoke);},2000));
    if(addError)CHECK(!rows->topLevelItem(2)->isHidden());
    shot(window,"F3-"+key+"-filtered");
    trace({{"phase","actual-controlled-mixed-presentation"},{"policy",QString::fromLatin1(svut::sim::regression_policy_key(policy).data())},{"extra-error",addError},
        {"pure-aggregate-accept",pure},{"displayed",visible},{"formal-row-hidden-on-only-unpassed",true},
        {"smoke-row-hidden-on-only-unpassed",rows->topLevelItem(1)->isHidden()},{"error-row-visible",addError&&!rows->topLevelItem(2)->isHidden()},
        {"actual-process",false},{"site-authority",false},{"trusted-regression-accepted",decoded.regressionAccepted()}});
    CHECK(QDir(project).entryList(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System).isEmpty());
}
}
int main(int argc,char** argv){
    QTemporaryDir t;CHECK(t.isValid());
    for(auto key:{"XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","XDG_RUNTIME_DIR"}){
        const auto path=t.filePath(key);CHECK(QDir().mkpath(path)&&QFile::setPermissions(path,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));qputenv(key,QFile::encodeName(path));
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,t.filePath("prefs"));
    if(qgetenv("QT_QPA_PLATFORM")=="offscreen"){
        const auto screen=t.filePath("screen.json");QFile f(screen);CHECK(f.open(QIODevice::WriteOnly));
        const auto bytes=QByteArray(R"json({"synchronousWindowSystemEvents":true,"windowFrameMargins":false,"screens":[{"name":"F3-controlled-display","x":0,"y":0,"width":1920,"height":1080,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json");
        CHECK(f.write(bytes)==bytes.size());f.close();qputenv("QT_QPA_PLATFORM",QByteArray("offscreen:configfile=")+QFile::encodeName(screen));
    }
    QApplication app(argc,argv);const auto root=t.filePath("controlled-no-project-no-process");CHECK(QDir().mkpath(root));
    cases(root,RegressionPolicy::Strict,false);cases(root,RegressionPolicy::AllowSmoke,false);cases(root,RegressionPolicy::AllowSmoke,true);
    qInfo()<<"Controlled F3 mixed PASS + SMOKE_PASS UI rendering only; real execution and commercial authorization are NOT asserted.";
}
