#include "gui/protocol_runs.hpp"
#include <QtWidgets>

namespace svut::desktop {
namespace {
QByteArray readFile(const QString& path) {
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly)||f.size()>16*1024*1024)return {};
    return f.readAll();
}
QJsonObject json(const QString& file) {
    return QJsonDocument::fromJson(readFile(file)).object();
}
bool writeNew(const QString& path,const QJsonObject& obj) {
    QFile f(path);
    auto bytes=QJsonDocument(obj).toJson();
    return f.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&f.write(bytes)==bytes.size()&&f.flush();
}
QString ratio(QJsonValue counts) {
    auto a=counts.toArray();
    if(a.size()!=2||a[1].toInt()<=0)return "—";
    return QString("%1 / %2").arg(a[0].toInt()).arg(a[1].toInt());
}
QStringList runFiles(const QString& dir) {
    QStringList names={"protocol.json","user_rm.sv","driver.sv","monitor.sv","stimulus.svh","assertions.sv",
                       "coverage.svh","tb.sv","source/"+QFileInfo(json(dir+"/protocol.json")["rtl"].toString()).fileName()};
    for(auto filename:{"report.json","failure.json","session/compile.log","session/runtime.log","session/result.json",
                       "session/manifest.json","session/snapshot.json","session/coverage.dat"})
        if(QFileInfo::exists(dir+"/"+filename))names<<filename;
    return names;
}
QJsonObject fingerprint(const QString& dir) {
    QJsonObject hashes;
    for(const auto& name:runFiles(dir)){
        auto sha=ProtocolRuns::digest(dir+"/"+name);
        if(sha.isEmpty())return {};
        hashes[name]=sha;
    }
    return hashes;
}
QString traceName(const QString& root,const QString& dir){
    return root==dir?"初次运行":QFileInfo(dir).fileName();
}
constexpr auto recentKey="protocol/workspaces";
}

QString ProtocolRuns::digest(const QString& path) {
    QFile f(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if(!QFileInfo(path).isFile()||!f.open(QIODevice::ReadOnly)||!hash.addData(&f))return {};
    return QString::fromLatin1(hash.result().toHex());
}
QStringList ProtocolRuns::recent() { return QSettings().value(recentKey).toStringList(); }

ProtocolRuns::ProtocolRuns(QWidget* parent):QWidget(parent) {
    auto* layout=new QVBoxLayout(this);
    auto* row=new QHBoxLayout;
    history=new QComboBox;history->setObjectName("protocolHistory");
    history->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    row->addWidget(new QLabel("运行记录"));row->addWidget(history,1);
    auto button=[&](const char* name,const char* label){
        auto* b=new QPushButton(label);b->setObjectName(name);b->setAutoDefault(false);row->addWidget(b);return b;
    };
    retry=button("retest","同种子复测");
    fill=button("fillGaps","预览补测");
    save=button("saveRegression","保存为回归");
    replay=button("replay","重放快照");
    layout->addLayout(row);
    identity=new QLabel;verdict=new QLabel;
    for(auto* l:{identity,verdict}){
        l->setWordWrap(true);l->setTextFormat(Qt::PlainText);l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(l);
    }
    verdict->setObjectName("runVerdict");
    tabs=new QTabWidget;tabs->setObjectName("protocolEvidence");
    layout->addWidget(tabs,1);
    auto textPage=[&](const QString& title,const QString& name){
        auto* w=new QPlainTextEdit;w->setReadOnly(true);w->setObjectName(name);
        w->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));tabs->addTab(w,title);return w;
    };
    auto tablePage=[&](QString title,QString name){
        auto* t=new QTableWidget;t->setObjectName(name);
        t->setEditTriggers(QAbstractItemView::NoEditTriggers);t->setAlternatingRowColors(true);
        t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        tabs->addTab(t,title);return t;
    };
    details=textPage("首错与缺口","firstError");
    metrics=tablePage("覆盖明细","coverageMetrics");
    metrics->setColumnCount(4);metrics->setHorizontalHeaderLabels({"指标","适用命中 / 总数","原始命中 / 总数","不适用"});
    metrics->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    wave=tablePage("首错前采样","sampleWindow");
    source=textPage("运行时 RTL","rtlSnapshot");
    rawLog=textPage("仿真日志","runLog");
    connect(history,&QComboBox::activated,this,[this]{request(Action::View);});
    connect(retry,&QPushButton::clicked,this,[this]{request(Action::Retest);});
    connect(fill,&QPushButton::clicked,this,[this]{request(Action::Fill);});
    connect(replay,&QPushButton::clicked,this,[this]{request(Action::Replay);});
    connect(save,&QPushButton::clicked,this,[this]{
        display();
        if(!verified)return;
        auto dir=current();
        if(!writeNew(dir+"/regression.json",{{"schema","svut.protocol.regression.v1"},
            {"record_sha256",digest(dir+"/studio.json")},{"seed",config["config"].toObject()["seed"]}})){
            verdict->setText("回归未保存，请检查目录权限或是否已经保存。");return;
        }
        load(project,dir);
    });
}
QString ProtocolRuns::current() const {return history->currentData().toString();}
QString ProtocolRuns::summary() const {return verdict->text();}
QString ProtocolRuns::next(const QString& dest) const {
    if(!QFileInfo::exists(dest))return dest;
    if(!QFileInfo::exists(dest+"/studio.json")||QFileInfo(dest+"/runs").isSymLink())return {};
    return dest+"/runs/"+QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss-zzz")+"-"+
           QUuid::createUuid().toString(QUuid::Id128).left(8);
}
bool ProtocolRuns::record(const QString& root,const QString& dir,const QString& parent,const QString& kind) {
    auto hashes=fingerprint(dir);
    if(hashes.isEmpty())return false;
    QJsonObject receipt{{"schema","svut.protocol.studio.v1"},{"artifacts",hashes},{"kind",kind},
        {"created",QDateTime::currentDateTime().toString(Qt::ISODateWithMs)},
        {"parent",parent.isEmpty()?"":traceName(root,parent)}};
    if(!parent.isEmpty()){
        receipt["parent_record"]=digest(parent+"/studio.json");
        if(kind=="覆盖补测"){
            auto before=json(parent+"/protocol.json"),after=json(dir+"/protocol.json");
            auto report=json(dir+"/report.json");
            auto targets=json(parent+"/report.json")["missing"].toArray();
            bool comparable=!targets.empty() && report["evidence"]=="VERIFIED" &&
                report["comparisons"].toInt()>0 && report["transfers"].toInt()>0 &&
                before["files"].toObject()["user_rm.sv"]==after["files"].toObject()["user_rm.sv"] &&
                fingerprint(parent)==json(parent+"/studio.json")["artifacts"].toObject();
            for(auto key:{"rtl_sha256","bindings","profile","reset","rv_mode","constants","require_raw","expected"})
                comparable&=before.value(key)==after.value(key);
            for(auto key:{"depth","deadline","address"})
                comparable&=before["config"].toObject()[key]==after["config"].toObject()[key];
            receipt["targets"]=targets;
            receipt["same_scope"]=comparable;
            QJsonArray closed;
            // Publish closure only from a full, independent run. Partial runs
            // remain inspectable but are never summed across versions/seeds.
            if(comparable && report["full"].toBool() && report["passed"].toBool())closed=targets;
            receipt["closed"]=closed;
        }
    }
    if(!writeNew(dir+"/studio.json",receipt))return false;
    auto paths=recent();
    paths.removeAll(root);paths.prepend(root);QSettings().setValue(recentKey,paths.mid(0,12));
    load(root,dir);
    return verified;
}
void ProtocolRuns::load(const QString& root,const QString& dir) {
    project=root;
    history->clear();
    QStringList runs;
    QDir tree(root+"/runs");
    for(auto& leaf:tree.entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks,QDir::Name|QDir::Reversed))
        runs<<tree.filePath(leaf);
    runs<<root;
    for(auto& path:runs){
        auto r=json(path+"/studio.json");
        if(r["schema"]!="svut.protocol.studio.v1")continue;
        auto pinned=QFileInfo::exists(path+"/regression.json");
        history->addItem((pinned?"★ ":"")+r["created"].toString()+"   "+r["kind"].toString(),path);
    }
    if(!dir.isEmpty())history->setCurrentIndex(history->findData(dir));
    display();
}
void ProtocolRuns::request(Action action){
    display();
    if(onAction)onAction(verified?action:Action::View,current(),config);
}
void ProtocolRuns::inputsChanged(){
    if(!verified)return;
    if(!verdict->text().startsWith("历史记录"))
        verdict->setText("历史记录 · 当前输入已变更，需复测 ｜ "+verdict->text());
    fill->setEnabled(false);
}
void ProtocolRuns::samples(const QString& log) {
    wave->clear();wave->setRowCount(0);wave->setColumnCount(0);
    for(auto& line:log.split('\n')){
        if(line.startsWith("SVUT_PINS ")){
            auto headers=line.mid(10).split(' ',Qt::SkipEmptyParts);
            wave->setColumnCount(headers.size());wave->setHorizontalHeaderLabels(headers);
        } else if(line.startsWith("SVUT_SAMPLE ") && wave->rowCount()<12){
            auto cells=line.mid(12).split(' ',Qt::SkipEmptyParts);
            if(cells.size()!=wave->columnCount())continue;
            int i=wave->rowCount();wave->insertRow(i);
            for(int j=0;j<cells.size();j++)wave->setItem(i,j,new QTableWidgetItem(cells[j]));
        }
    }
    tabs->setTabEnabled(tabs->indexOf(wave),wave->rowCount()>0);
}
void ProtocolRuns::coverage(const QJsonObject& report){
    auto applicable=report["coverage"].toObject(),raw=report["raw_coverage"].toObject();
    metrics->setRowCount(0);
    for(auto key:{"functional","sva","line","branch","toggle","fsm"}){
        int i=metrics->rowCount();metrics->insertRow(i);
        int n=0;
        for(auto item:report["not_applicable"].toArray())if(item.toObject()["metric"]==key)++n;
        QStringList cells{key,ratio(applicable[key]),ratio(raw[key]),QString::number(n)};
        for(int j=0;j<cells.size();j++)metrics->setItem(i,j,new QTableWidgetItem(cells[j]));
    }
}
void ProtocolRuns::display() {
    verified=false;config={};gaps.clear();details->clear();rawLog->clear();metrics->setRowCount(0);source->clear();
    samples({});identity->clear();tabs->setCurrentIndex(0);
    for(auto* btn:{retry,fill,replay,save})btn->setEnabled(false);
    verdict->setText("记录缺失或文件已变更 · 结论不可用");
    auto dir=current();
    if(dir.isEmpty())return;
    auto receipt=json(dir+"/studio.json");
    auto hashes=fingerprint(dir);
    if(hashes.isEmpty()||receipt["artifacts"].toObject()!=hashes)return;
    auto env=json(dir+"/protocol.json");
    if(QFileInfo::exists(dir+"/regression.json") &&
        json(dir+"/regression.json")["record_sha256"].toString()!=digest(dir+"/studio.json"))return;
    auto rtl=env["rtl"].toString();
    auto snapshot=dir+"/source/"+QFileInfo(rtl).fileName();
    if(env["schema"]!="svut.protocol.v1"||digest(snapshot)!=env["rtl_sha256"].toString())return;
    auto files=env["files"].toObject();
    for(auto i=files.begin();i!=files.end();++i)if(hashes[i.key()]!=i.value())return;
    const bool stale=digest(rtl)!=env["rtl_sha256"].toString() ||
        digest(env["checker"].toString())!=files["user_rm.sv"].toString();
    auto parent=receipt["parent"].toString();
    identity->setText(QString("%1   ·   %2   ·   seed %3   ·   %4%5")
        .arg(env["module"].toString(),env["pattern"].toString()).arg(env["config"].toObject()["seed"].toInt())
        .arg(traceName(project,dir),parent.isEmpty()?QString():"   ←   "+parent));
    source->setPlainText(QString::fromUtf8(readFile(snapshot)));
    auto runtime=QString::fromUtf8(readFile(dir+"/session/runtime.log"));
    rawLog->setPlainText(runtime.isEmpty()?QString::fromUtf8(readFile(dir+"/session/compile.log")).right(20000):runtime);
    samples(runtime);
    auto failure=json(dir+"/failure.json"),report=json(dir+"/report.json");
    QString result;
    if(receipt["kind"]=="覆盖补测"){
        const int n=receipt["targets"].toArray().size();
        const int done=receipt["closed"].toArray().size();
        identity->setText(identity->text()+QString("   ·   补测 %1 / %2").arg(done).arg(n));
    }
    if(!failure.isEmpty()){
        const auto firstLine=failure["first_error"].toString();
        if(firstLine.contains("expected=")&&firstLine.contains("got="))result="FAIL · RM 功能比对失败";
        else if(firstLine.contains("ap_"))result="FAIL · SVA 断言失败";
        else result="FAIL · 编译、仿真或证据核验失败";
        auto first=failure["first_error"].toString();
        details->setPlainText(first+"\n"+failure["error"].toString()+
            (wave->rowCount()?"\n\n可查看首错前 12 拍内的采样。时间单位 ps，数据为十六进制，采样点为检查前的下降沿。":""));
    } else if(!report.isEmpty()){
        auto r=json(dir+"/session/result.json");
        if(!hashes.contains("session/result.json")||!hashes.contains("session/runtime.log")||
           !hashes.contains("session/coverage.dat")||!hashes.contains("session/snapshot.json")||report["evidence"]!="VERIFIED" ||
           report["snapshot_sha256"].toString().isEmpty() || report["snapshot_sha256"]!=r["snapshot_sha256"] ||
           r["raw_sha256"]!=hashes["session/coverage.dat"]||r["runtime_sha256"]!=hashes["session/runtime.log"]||
           report["comparisons"].toInt()<=0||report["transfers"].toInt()<=0||report["activations"].toInt()<=0)return;
        for(const auto& v:report["missing"].toArray())gaps<<v.toString();
        bool full=report["full"].toBool()&&gaps.isEmpty();
        if(report["full"].toBool()!=gaps.isEmpty()||report["passed"].toBool()!=(full||!report["strict"].toBool()))return;
        result=full?"PASS · 适用覆盖 100%":report["strict"].toBool()?"FAIL · 严格覆盖未满，功能检查通过":"功能检查通过 · 覆盖未满";
        result+=QString("   ·   比对 %1   ·   传输 %2   ·   断言触发 %3")
                .arg(report["comparisons"].toInt()).arg(report["transfers"].toInt()).arg(report["activations"].toInt());
        coverage(report);
        QStringList lines;
        if(!full){
            lines<<"适用缺口 · 点击「预览补测」查看建议，确认后重新仿真。";
            for(auto& point:gaps)lines<<"  "+point;
            fill->setEnabled(true);
        } else lines<<"本次运行的全部适用检查已完成。";
        auto na=report["not_applicable"].toArray();
        if(!na.isEmpty()){
            lines<<""<<"不适用 · 保留原始计数，依据本次 RTL 中的常量驱动";
            for(auto v:na)lines<<v.toObject()["point"].toString()+"    "+v.toObject()["proof"].toString();
        }
        lines<<""<<"断言触发和功能点";
        auto hits=report["hits"].toObject();
        for(auto i=hits.begin();i!=hits.end();++i)lines<<i.key()+"    "+QString::number(i.value().toInteger());
        details->setPlainText(lines.join('\n'));
        if(full&&na.isEmpty())tabs->setCurrentWidget(metrics);
    } else if(receipt["kind"]=="仅生成")result="未执行 · 仅生成环境";
    else return;
    config=env;verified=true;
    verdict->setStyleSheet(result.startsWith("FAIL")?"font-weight:bold;color:#bb4629":
        result.startsWith("PASS")&&!stale?"font-weight:bold;color:#117353":"font-weight:bold");
    verdict->setText((stale?"历史记录 · 当前输入已变更，需复测 ｜ ":"")+result+"   ·   LIMITED  非正式签核");
    bool executed=!report.isEmpty()||!failure.isEmpty();
    retry->setEnabled(executed);replay->setEnabled(executed);
    save->setEnabled(executed&&!QFileInfo::exists(dir+"/regression.json"));
}
}
