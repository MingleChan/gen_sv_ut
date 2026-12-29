// Passive baseline instrumentation + QtTest pointer/keyboard input. Compile separately
// against the tested Studio's own Qt. No SVUT headers, handlers or product APIs.
#include <QtWidgets>
#include <QtTest>
#include <functional>
#include <memory>
#include <stdexcept>
namespace {
using S=QString; using Fn=std::function<void()>;
QWidget *mainw; QString scenario,out,work; QElapsedTimer timer; int clicks=0,backs=0,waitMs=0;
S var(const char* n){return qEnvironmentVariable(n);}
void need(bool v,S why){if(!v)throw std::runtime_error(why.toStdString());}
void report(S event,S detail){
    auto clean=[](S s){return s.replace(var("SVUT_UX_SCRATCH"),"<fixture>").replace(QRegularExpression("[\\r\\n]+")," ");};
    QFile f(out+"/trace.jsonl");need(f.open(QIODevice::Append),"trace");
    f.write(QJsonDocument(QJsonObject{{"t_ms",timer.elapsed()},{"event",event},{"detail",clean(detail)},
        {"clicks",clicks},{"backs",backs},{"explicit_wait_ms",waitMs}}).toJson(QJsonDocument::Compact)+"\n");}
template<class T> T* find(const char* n,QWidget* parent=nullptr){return (parent?parent:mainw)->findChild<T*>(n);}
void snap(S id,QWidget* w=nullptr){auto target=w?w:mainw;
    auto img=target->grab();need(!img.isNull()&&img.save(out+"/"+id+".png"),"screenshot "+id);report("screenshot",id);}
void waitFor(std::function<bool()> pred,S why,int ms=15000){QElapsedTimer t;t.start();bool ok=QTest::qWaitFor(pred,ms);waitMs+=int(t.elapsed());need(ok,why);}
void onScreen(QWidget* w,QPoint p){need(w&&w->isVisible()&&w->isEnabled(),"absent/disabled "+(w?w->objectName():"null"));
    auto g=w->mapToGlobal(p);auto hit=QApplication::widgetAt(g);
    need(w->visibleRegion().contains(p)&&QGuiApplication::screenAt(g)&&(hit==w||w->isAncestorOf(hit)),
         "not hittable "+w->objectName()+" hit="+(hit?hit->objectName():"<none>"));}
void clickPos(QWidget* w,QPoint p,S label){onScreen(w,p);++clicks;report("click",label);QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,p);}
void reveal(QWidget* w){need(w&&w->isVisible(),"not rendered "+(w?w->objectName():"null"));
    // A scroll area may clip a rendered child. Use actual wheel input and count
    // each notch, rather than moving a hidden control or invoking its handler.
    for(QWidget* p=w->parentWidget();p;p=p->parentWidget())if(auto a=qobject_cast<QScrollArea*>(p)){
        auto vp=a->viewport();for(int n=0;n<90;++n){
            auto rel=vp->mapFromGlobal(w->mapToGlobal(w->rect().center()));
            if(rel.y()>=0&&rel.y()<vp->height())break;
            const int delta=rel.y()<0?120:-120;
            auto local=vp->rect().center();
            QWheelEvent wheel(QPointF(local),QPointF(vp->mapToGlobal(local)),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
            auto prev=a->verticalScrollBar()->value();QApplication::sendEvent(vp,&wheel);QTest::qWait(10);
            report("wheel",QString("%1 %2").arg(w->objectName()).arg(delta));
            if(a->verticalScrollBar()->value()==prev)break;
        }
    }}
void click(QWidget* w,S label={}){need(w,"missing "+label);reveal(w);clickPos(w,w->rect().center(),label.isEmpty()?w->objectName():label);}
void paste(QLineEdit* w,S data,S label){click(w,label);QTest::keyClick(w,Qt::Key_A,Qt::ControlModifier);
    QApplication::clipboard()->setText(data);QTest::keyClick(w,Qt::Key_V,Qt::ControlModifier);need(w->text()==data,"input rejected "+label);report("data",label);}
void closeBack(QWidget* w){need(w&&w->isVisible(),"back unavailable");++backs;report("back","Escape "+w->objectName());QTest::keyClick(w,Qt::Key_Escape);QTest::qWait(50);}
template<class F> void deferred(int ms,F fn){
    QTimer::singleShot(ms,qApp,[fn]{try{fn();}catch(const std::exception& e){
        report("driver_error",QString::fromStdString(e.what()));qCritical()<<e.what();qApp->exit(2);}});}
QMenu* menu(const char* name){auto bar=find<QMenuBar>("studioMenu");auto m=find<QMenu>(name);need(m&&bar,"menu");
    clickPos(bar,bar->actionGeometry(m->menuAction()).center(),m->title());QTest::qWait(100);need(m->isVisible(),"failed to open "+m->title());return m;}
void menuAction(QMenu* m,S text){for(auto a:m->actions())if(a->text().contains(text)&&a->isVisible()){
    need(a->isEnabled(),"disabled "+a->text());clickPos(m,m->actionGeometry(a).center(),a->text());return;}
    need(false,"missing menu "+text);}
void menuList(QMenu* m){QStringList names;for(auto a:m->actions())if(a->isVisible()&&!a->isSeparator())names<<a->text()+(a->isEnabled()?"":" [disabled]");
    report("menu_items",m->title()+": "+names.join(" / "));}
void nav(S text){auto list=find<QListWidget>("navigation");need(list,"no nav");if(!list->isVisible())click(find<QPushButton>("navFold"));
    for(int i=0;i<list->count();i++){auto it=list->item(i);
        if(it->text().contains(text)|| it->data(Qt::AccessibleTextRole).toString().contains(text) ||
           it->data(Qt::UserRole+1).toString().contains(text)||it->toolTip().contains(text)){
            clickPos(list->viewport(),list->visualItemRect(it).center(),text);QTest::qWait(160);return;}}
    QStringList items;for(int i=0;i<list->count();i++)items<<list->item(i)->text()+"("+list->item(i)->toolTip()+")";
    need(false,"navigation not found "+text+": "+items.join(";"));}
void visible(S context,QWidget* parent=nullptr){
    QStringList items;auto p=parent?parent:mainw;for(auto* b:p->findChildren<QAbstractButton*>())
        if(b->isVisible()&& !b->text().isEmpty())items<<b->text()+(b->isEnabled()?"":" [disabled]");
    report("visible_buttons",context+": "+items.join(" / "));}
void finish(S state,S why){report(state,why);qInfo()<<scenario<<state<<why;QTimer::singleShot(0,qApp,[]{qApp->exit(0);});}
void bp(){
    auto p=find<QWidget>("blueprintPanel");need(p&&p->isVisible(),"Blueprint missing");
    const bool fault=scenario.contains("fault");
    if(fault){auto box=find<QComboBox>("blueprintVariant");click(box);QTest::qWait(QApplication::doubleClickInterval()+80);
        auto v=box->view();auto idx=box->model()->index(1,0);clickPos(v->viewport(),v->visualRect(idx).center(),"内置故障 RTL");need(box->currentIndex()==1,"variant selection");}
    paste(find<QLineEdit>("blueprintDestination"),work+"/blueprint", "示例新目录");
    int business=0;for(auto [id,state]:{std::pair{"blueprintGenerate","generated"}, {"blueprintPreview","previewed"},
                    {"blueprintRun",fault?"fault_reproduced":"smoke_pass"}}){
        click(find<QPushButton>(id));++business;waitFor([&]{return p->property("blueprintState")!="working";},QString(id)+" subprocess timeout",90000);
        S observed=p->property("blueprintState").toString();auto reportbox=find<QPlainTextEdit>("blueprintResult");
        auto raw=QJsonDocument::fromJson(reportbox->toPlainText().toUtf8());auto j=raw.object();S extract=QString::fromUtf8(QJsonDocument(QJsonObject{
            {"state",observed},{"id",j.value("id")},{"status",j.value("status")},{"formal_signoff",j.value("formal_signoff")},
            {"judgment",j.value("backend_result").toObject().value("judgment")}}).toJson(QJsonDocument::Compact));
        report("actual_output",extract);if(observed!=state){snap("J1-interruption");finish("interrupted",find<QLabel>("blueprintStatus")->text()+" / "+reportbox->toPlainText().left(1200));return;}
    }
    snap("J1-result");finish("completed",QString("3 business actions; %1; nonformal; see raw generated report").arg(fault?"RTL fault reproduced":"L1 normal smoke"));}
void choose(QComboBox* box,S text){need(box,"missing combo");auto n=box->findText(text);need(n>=0,"missing combo choice "+text);
    if(box->currentIndex()==n){report("current_choice",text);return;}
    click(box);QTest::qWait(QApplication::doubleClickInterval()+75);auto view=box->view();auto ix=box->model()->index(n,box->modelColumn());
    clickPos(view->viewport(),view->visualRect(ix).center(),text);need(box->currentIndex()==n,"choice failed "+text);}
void prepareFailure(){
    nav("运行与结果");auto run=find<QWidget>("runPage");need(run&&run->isVisible(),"run page");
    choose(find<QComboBox>("testcase",run),"tc_sanity");
    paste(find<QLineEdit>("seed",run),"00041","固定 seed");auto count=find<QLineEdit>("count",run);
    if(count&&count->isVisible())paste(count,"50","50 个采样拍");
    auto start=find<QPushButton>("start",run);click(start);
    waitFor([]{return !QDir(var("SVUT_F4")+"/project/sim/log").entryList({"run-*"},QDir::Dirs|QDir::NoDotAndDotDot).isEmpty();},"no run directory",12000);
    QTest::qWait(1600);
    snap("F4-result");report("result",QString("实际 Icarus 50 拍样本；产生日志 %1").arg(QDir(var("SVUT_F4")+"/project/sim/log").entryList().join(" ")));
    finish("observed","用实际生成的历史和原始日志确认失败后再用作 J3/J4/J5 的前置。");}
void createF2(){
    deferred(260,[]{auto dlg=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());need(dlg,"file picker missing");
        auto edit=dlg->findChild<QLineEdit*>("fileNameEdit");paste(edit,work+"/fixture/top.f","选择双层 F2 filelist");
        QTest::keyClick(edit,Qt::Key_Return);report("file_accepted","top.f");});
    deferred(630,[]{auto dlg=QApplication::activeModalWidget();need(dlg&&dlg->objectName()=="newProjectSetup","setup missing");
        snap("J2-setup",dlg);paste(find<QLineEdit>("newProjectModule",dlg),"sat_add13","顶层模块");
        paste(find<QLineEdit>("newProjectClock",dlg),"clk","时钟");paste(find<QLineEdit>("newProjectReset",dlg),"rst_n","复位");
        paste(find<QLineEdit>("newProjectPath",dlg),work+"/project","新工程目录");
        auto buttons=dlg->findChild<QDialogButtonBox*>();need(buttons,"buttons");click(buttons->button(QDialogButtonBox::Ok),"确认创建工程");});
    click(find<QPushButton>("overviewCreate"));waitFor([]{return QFileInfo::exists(work+"/project/svut.project.json");},"真实文件未生成",30000);QTest::qWait(800);
    nav("测试用例");visible("测试用例");snap("J2-cases");auto b=find<QPushButton>("tableCheckOpen");
    if(!b||!b->isVisible()){finish("interrupted","已从 F2 双层 .f 生成工程并进入测试用例；没有逐拍独立输入与期望表，未达到功能检查。");return;}
    click(b);auto dlg=find<QDialog>("tableCheckDialog");need(dlg&&dlg->isVisible(),"table dialog not opened");
    need(QTest::qWaitForWindowExposed(dlg),"dialog expose");QTest::qWait(140);auto grid=find<QTableWidget>("tableVectors",dlg);need(grid&&grid->rowCount()>=5,"table shape");
    clickPos(grid->viewport(),grid->visualItemRect(grid->item(1,0)).center(),"逐拍输入与期望首格");
    QApplication::clipboard()->setText("1\t1\t2\t3\n1\t4095\t1\t4095\n1\t-4096\t-1\t-4096\n1\t-3\t2\t-1");QTest::keyClick(grid,Qt::Key_V,Qt::ControlModifier);
    QTest::qWait(100);report("paste_readback",QString("focus=%1; row=%2; col=%3; last=%4").arg(qApp->focusWidget()?qApp->focusWidget()->objectName():"none").arg(grid->currentRow()).arg(grid->currentColumn()).arg(grid->item(4,4)->text()));need(grid->item(4,4)->text()=="-1","independent data not pasted");report("data","4 fixed independent expected rows: 3,4095,-4096,-1");
    click(find<QPushButton>("tableSave",dlg));need(QFileInfo::exists(work+"/project/svut.table.json"),"table not saved");
    click(find<QPushButton>("tablePreview",dlg));auto run=find<QPushButton>("tableRun",dlg);click(run);waitFor([&]{return run->isEnabled();},"table run timeout",90000);
    auto s=find<QLabel>("tableStatus",dlg)->text();snap("J2-table-result",dlg);report("observed",s);finish(s.contains("应检 4，已检 4")?"completed":"interrupted",s);}
void readonlyMenus(){
    auto file=menu("fileMenu");menuList(file);snap("file-menu",file);closeBack(file);
    auto verify=menu("verifyMenu");menuList(verify);snap("verify-menu",verify);closeBack(verify);}
void execute(){
    for(auto w:QApplication::topLevelWidgets())if(w->findChild<QMenuBar*>("studioMenu")&&w->isVisible()){mainw=w;break;}
    need(mainw,"no visible window");mainw->resize(1440,920);mainw->move(6,6);QTest::qWait(200);
    timer.start();report("context",QString("Qt %1; platform %2; screen %3x%4; window %5x%6").arg(qVersion(),QGuiApplication::platformName()).arg(qApp->primaryScreen()->size().width()).arg(qApp->primaryScreen()->size().height()).arg(mainw->width()).arg(mainw->height()));
    snap("start");if(scenario.startsWith("J1"))bp();
    else if(scenario.startsWith("J2"))createF2();
    else if(scenario=="F4-prepare")prepareFailure();
    else if(scenario=="J5-receiver"){readonlyMenus();finish("interrupted","接收者无工程；实际文件及验证菜单无核验证据包的本地入口。未执行导入文件。");}
    else if(scenario=="J6-audit"){readonlyMenus();finish("interrupted","无工程接收外部日志；实际菜单无独立审计操作，未调用 CLI 补算 GUI。");}
    else if(scenario=="J6-sweep"){auto m=menu("verifyMenu");menuAction(m,"参数矩阵");QTest::qWait(200);
        auto d=find<QDialog>("parameterSweepDialog");need(d&&d->isVisible(),"sweep dialog");snap("J6-sweep",d);finish("completed","已进入参数矩阵预估；未运行付费后端。");}
    else if(scenario=="J6-assert"){auto m=menu("verifyMenu");menuAction(m,"黄金模型与协议断言");QTest::qWait(160);
        auto tabs=find<QTabWidget>("validationToolsTabs");need(tabs,"assertion tabs");auto t=tabs->tabBar();reveal(t);
        for(int i=0;i<t->count();++i)if((t->tabText(i).contains("断言")||t->tabText(i).contains("SVA"))){clickPos(t,t->tabRect(i).center(),t->tabText(i));break;}
        auto table=find<QTableWidget>("assertionsRules");need(table&&table->isVisible(),"rules hidden");snap("J6-assert");finish("completed","真实可见断言表；未自动授权执行。");}
    else if(scenario.startsWith("J3")||scenario.startsWith("J4")||scenario.startsWith("J5-sender")){nav("回归历史");auto r=find<QTreeWidget>("runHistoryList");need(r&&r->isVisible(),"history list inaccessible");
        report("history_rows",QString::number(r->topLevelItemCount()));visible("历史");snap("history");
        if(r->topLevelItemCount()==0){finish("interrupted","上一段真实 Blueprint 故障的报告已生成，但打开其工程后 Studio 回归历史无条目；不可从该报告选择失败首因、原失败热复测或证据导出。");return;}
        auto rec=r->topLevelItem(0);clickPos(r->viewport(),r->visualItemRect(rec).center(),"选定真实失败历史");
        auto tasks=find<QTreeWidget>("runHistoryTasks");need(tasks&&tasks->topLevelItemCount()>0,"no recorded tasks");auto it=tasks->topLevelItem(0);clickPos(tasks->viewport(),tasks->visualItemRect(it).center(),"选择失败任务");
        auto e=find<QPlainTextEdit>("runHistoryEvidence");report("history_evidence",e?e->toPlainText().left(1800):"none");snap("selected-failure");
        if(scenario.startsWith("J3")){auto b=find<QPushButton>("runHistoryNextFailure");if(b&&b->isEnabled())click(b);snap("first-fail");finish("observed","首错路径实测，详见证据与截图。");}
        else if(scenario.startsWith("J5-sender")){
            auto b=find<QPushButton>("runHistoryExportEvidence");if(!b||!b->isEnabled()){finish("interrupted","选定原始任务后证据导出不可用。");return;}click(b);QTest::qWait(150);
            auto dst=find<QLineEdit>("evidenceDestination");if(!dst){finish("interrupted","导出面板未呈现");return;}
            paste(dst,work+"/diagnostic.zip","诊断包路径");auto preview=find<QPushButton>("evidencePreview");click(preview);QTest::qWait(250);
            auto exp=find<QPushButton>("evidenceExport");if(exp&&exp->isEnabled())click(exp);QTest::qWait(400);snap("export");
            finish(QFileInfo::exists(work+"/diagnostic.zip")?"completed":"interrupted","诊断包是否可用以实际生成的 ZIP 为准。");}
        else {auto toggle=find<QPushButton>("hotReverifyToggle");if(toggle&&toggle->isVisible()&&!toggle->isChecked())click(toggle);
            auto go=find<QPushButton>("hotReverifyRun");auto hot=find<QWidget>("hotReverify");auto status=find<QLabel>("hotStatus");auto badge=find<QLabel>("hotBadge");
            need(hot&&status&&badge&&go,"hot views");if(!scenario.contains("F4")){finish("interrupted","找不到 F4 原始工程");return;}
            QTest::qWaitFor([&]{return hot->property("hotState").toString()=="UNCHANGED";},4000);
            report("before_fix",hot->property("hotState").toString()+" / "+status->text());auto src=var("SVUT_F4")+"/increment.sv";
            QFile raw(src);need(raw.open(QIODevice::ReadOnly),"fixture source");auto bytes=raw.readAll();raw.close();
            need(bytes.contains("16'd2"),"must start with actual faulty fixture");bytes.replace("16'd2","16'd1");QSaveFile corrected(src);
            need(corrected.open(QIODevice::WriteOnly)&&corrected.write(bytes)==bytes.size()&&corrected.commit(),"fixture save");
            auto hist=[&](){return QDir(var("SVUT_F4")+"/project/sim/log").entryList({"run-*"},QDir::Dirs|QDir::NoDotAndDotDot);};
            auto previous=hist();QElapsedTimer since;since.start();report("external_save","test DUT 37+1 correction committed");
            bool ready=QTest::qWaitFor([&]{return hot->property("hotState").toString()=="READY"&&go->isEnabled();},4000);
            report("save_to_badge",S("%1ms %2 / %3 / %4").arg(since.elapsed()).arg(hot->property("hotState").toString(),badge->text(),status->text()));
            snap("hot");if(!ready){finish("interrupted","未在 4 秒上限观察到可复测提示；原历史保留");return;}
            click(go);since.restart();
            auto after=find<QLabel>("hotAfter");bool updated=QTest::qWaitFor([&]{return hist().size()>previous.size() && after&&after->text().contains("COMPLETE");},11000);
            report("click_to_result",S("%1ms / old dirs %2, now %3 / %4 / %5").arg(since.elapsed()).arg(previous.size()).arg(hist().size()).arg(status->text(),after?after->text():"none"));
            snap("hot-result");finish(updated?"completed":"interrupted",updated?"同一失败用例修复后真实运行并保留原记录；资格以原日志为准。":"等待 11 秒，未见可确认的 COMPLETE 对照，保留原记录。");}}
    else need(false,"unknown scenario");}
void boot(){if(!qEnvironmentVariableIsSet("SVUT_UX_SCENARIO"))return;
    scenario=var("SVUT_UX_SCENARIO");out=var("SVUT_UX_OUT");work=var("SVUT_UX_WORK");qunsetenv("LD_PRELOAD");qunsetenv("SVUT_UX_SCENARIO");
    QTimer::singleShot(1800,[]{try{execute();}catch(const std::exception& e){auto s=QString::fromUtf8(e.what());
        if(mainw){auto w=QApplication::activeModalWidget();if(!w)w=QApplication::activePopupWidget();snap("driver-stop",w?w:mainw);}
        report("driver_error",s);qWarning()<<s;qApp->exit(2);}});}
}
Q_COREAPP_STARTUP_FUNCTION(boot)
