#include "sim/edition.hpp"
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
                       "coverage.svh","tb.sv"};
    auto env=json(dir+"/protocol.json");
    auto archive=env["archive"].toObject();
    if(archive.isEmpty())names<<"source/"+QFileInfo(env["rtl"].toString()).fileName();
    else for(auto it=archive.begin();it!=archive.end();++it){
        if(!it.key().startsWith("source/")||QDir::cleanPath(it.key())!=it.key())return {};
        names<<it.key();
    }
    for(auto filename:{"uvs.json","report.json","failure.json","session/compile.log","session/runtime.log","session/result.json",
                       "session/manifest.json","session/snapshot.json","session/coverage.dat",
                       "session/four-argv.json","session/four-runtime.log","session/four-compile.log"})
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
// Never export simulator text, paths, signal data or user source. A
// checksum is for transport integrity, not a signed verification result.
QString signature(const QString& dir) {
    auto first=json(dir+"/failure.json")["first_error"].toString();
    for(auto [category,pattern]:{std::pair{"SKIP",R"(^SVUT_SKIP (\w+) )"},
                                std::pair{"XZ",R"(UNKNOWN (\w+) expected=)"},
                                std::pair{"RM",R"((\w+) expected=\S+ got=)"},
                                std::pair{"SVA",R"(\b(ap_\w+) t=\d+ assertion failed)"}}){
        auto m=QRegularExpression(pattern).match(first);
        if(m.hasMatch())return QString(category)+" "+m.captured(1);
    }
    return {};
}
QString checksum(const QJsonObject& obj){
    return QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(obj).toJson(QJsonDocument::Compact),
                                                       QCryptographicHash::Sha256).toHex());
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
    layout->addLayout(row);
    row=new QHBoxLayout;
    auto button=[&](const char* name,const char* label){
        auto* b=new QPushButton(label);b->setObjectName(name);b->setAutoDefault(false);row->addWidget(b);return b;
    };
    retry=button("retest","同种子复测");
    fill=button("fillGaps","预览补测");
    if(edition::uvs()){
        openWave=button("openUvdWave","UVD 波形");
        openCoverage=button("openUvdCoverage","UVD 代码覆盖");
        openWave->setEnabled(false);openCoverage->setEnabled(false);
        auto view=[this](bool code){
            const auto dir=current();
            if(!verified||fingerprint(dir)!=json(dir+"/studio.json")["artifacts"].toObject())return;
            QDir session(dir+"/session");
            QStringList args;
            if(code&&session.exists("uvs.cdb"))args<<"-ucdb"<<"uvs.cdb";
            if(!code&&session.exists("wave.usdb")){
                const auto db=session.entryList({"*.ddb","*.db"},QDir::Files|QDir::Dirs|QDir::NoSymLinks);
                if(db.size()==1)args<<"-d"<<db.first();
                args<<"-u"<<"wave.usdb";
            }
            const auto viewer=QStandardPaths::findExecutable("uvd");
            if(viewer.isEmpty()||args.isEmpty()||!QProcess::startDetached(viewer,args,session.absolutePath()))
                QMessageBox::warning(this,"UVD","请检查 uvd 环境和本次运行的波形或覆盖数据库。");
        };
        connect(openWave,&QPushButton::clicked,this,[view]{view(false);});
        connect(openCoverage,&QPushButton::clicked,this,[view]{view(true);});
    }
    auto* more=new QToolButton;
    more->setText("更多操作");
    more->setObjectName("moreProtocolActions");
    more->setCheckable(true);
    more->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    more->setArrowType(Qt::RightArrow);
    row->addWidget(more);
    layout->addLayout(row);
    auto* advanced=new QWidget;
    row=new QHBoxLayout(advanced);
    row->setContentsMargins(0,0,0,0);
    advanced->hide();
    connect(more,&QToolButton::toggled,advanced,[advanced,more](bool expanded){
        advanced->setVisible(expanded);
        more->setArrowType(expanded?Qt::DownArrow:Qt::RightArrow);
    });
    save=button("saveRegression","保存为回归");
    replay=button("replay","重放快照");
    reduce=button("reduceFailure","缩减复现");
    share=button("exportDiagnostic","导出诊断");
    moveInputs=button("relocate","重定位");
    moveInputs->setToolTip("显式指定移位后的工作区 RTL 和 RM，并按当前种子复测。历史记录不变。");
    layout->addWidget(advanced);
    target=new QComboBox;
    target->setObjectName("gapTarget");
    target->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    target->setToolTip("选择要优先补测的点。最终验收仍检查全部适用点。");
    layout->addWidget(target);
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
    audit=tablePage("逐字段检查","fieldAudit");
    audit->setColumnCount(5);audit->setHorizontalHeaderLabels({"输出","采样条件","应检","已检","漏检"});
    audit->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
    wave=tablePage("首错前采样","sampleWindow");
    auto* files=new QWidget;
    auto* view=new QVBoxLayout(files);view->setContentsMargins(0,0,0,0);
    sourceFile=new QComboBox;sourceFile->setObjectName("sourceFile");
    sourceFile->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    source=new QPlainTextEdit;source->setReadOnly(true);source->setObjectName("rtlSnapshot");
    source->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    view->addWidget(sourceFile);view->addWidget(source,1);tabs->addTab(files,"运行时源码");
    connect(sourceFile,&QComboBox::currentIndexChanged,this,[this](int index){
        if(index<0)return;
        auto name=sourceFile->currentData().toString();
        auto path=current()+"/"+name;
        auto hash=json(current()+"/studio.json")["artifacts"].toObject()[name].toString();
        if(hash.isEmpty()||digest(path)!=hash){source->setPlainText("快照已变更，请重新核验。");return;}
        source->setPlainText(QString::fromUtf8(readFile(path)));
    });
    wave->setToolTip("选择信号查看相邻采样变化，双击定位运行版驱动候选或顶层端口。");
    connect(wave,&QTableWidget::cellClicked,this,[this](int row,int column){
        if(!wave->item(row,column)||!wave->horizontalHeaderItem(column))return;
        auto* item=wave->item(row,column);
        auto prior=row?wave->item(row-1,column)->text():"—";
        QToolTip::showText(wave->viewport()->mapToGlobal(wave->visualItemRect(item).bottomLeft()),
            wave->horizontalHeaderItem(column)->text()+"    "+prior+"  →  "+item->text(),wave);
    });
    connect(wave,&QTableWidget::cellDoubleClicked,this,[this,files](int row,int column){
        if(!verified||!wave->item(row,column)||!wave->horizontalHeaderItem(column))return;
        auto role=wave->horizontalHeaderItem(column)->text();
        auto pin=config["bindings"].toObject()[role].toString();
        if(pin.isEmpty())return;
        const QRegularExpression drive("\\b"+QRegularExpression::escape(pin)+"\\s*(?:<=|=(?!=))");
        for(int i=0;i<sourceFile->count();++i){
            const auto path=sourceFile->itemData(i).toString();
            if(!path.startsWith("source/")||(!path.endsWith(".v")&&!path.endsWith(".sv")))continue;
            sourceFile->setCurrentIndex(i);
            source->moveCursor(QTextCursor::Start);
            if(source->find(drive)){
                tabs->setCurrentWidget(files);source->centerCursor();
                QToolTip::showText(source->mapToGlobal(QPoint(8,8)),"同名信号的赋值候选，请核对实例和层次。",source);
                return;
            }
        }
        sourceFile->setCurrentIndex(0);
        source->moveCursor(QTextCursor::Start);
        if(source->find(QRegularExpression("\\b"+QRegularExpression::escape(pin)+"\\b"))){
            tabs->setCurrentWidget(files);source->centerCursor();
        }
    });
    rawLog=textPage("仿真日志","runLog");
    connect(history,&QComboBox::activated,this,[this]{request(Action::View);});
    connect(retry,&QPushButton::clicked,this,[this]{request(Action::Retest);});
    connect(fill,&QPushButton::clicked,this,[this]{request(Action::Fill);});
    connect(replay,&QPushButton::clicked,this,[this]{request(Action::Replay);});
    connect(reduce,&QPushButton::clicked,this,[this]{request(Action::Reduce);});
    connect(share,&QPushButton::clicked,this,[this]{
        auto path=QFileDialog::getSaveFileName(this,"导出失败摘要（仅含协议、首错类别和字段、种子、摘要）",
                                               "diagnostic.json","JSON (*.json)");
        if(path.isEmpty())return;
        if(!exportDiagnostic(path))QMessageBox::warning(this,"未导出","请选择新文件，并确认失败记录可核验。");
    });
    connect(moveInputs,&QPushButton::clicked,this,[this]{
        auto entry=QFileDialog::getOpenFileName(this,"选择当前 RTL 或文件清单","", "RTL (*.v *.sv *.f)");
        if(entry.isEmpty())return;
        auto rm=QFileDialog::getOpenFileName(this,"选择可信检查器以启动复测",QFileInfo(entry).absolutePath(),"RM (*.sv *.v)");
        if(!rm.isEmpty())relocate(entry,rm);
    });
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
void ProtocolRuns::relocate(const QString& entry,const QString& checker){
    display();
    if(!verified||!onAction||!moveInputs->isEnabled())return;
    auto moved=config;
    moved["working_rtl"]=entry;moved["working_rm"]=checker;
    onAction(Action::Retest,current(),moved);
}
bool ProtocolRuns::exportDiagnostic(const QString& path){
    display();
    if(!verified||!share->isEnabled())return false;
    QJsonObject data{{"profile",config["profile"]},{"seed",config["config"].toObject()["seed"]},
        {"signature",signature(current())},{"input_sha256",config["input_sha256"]},
        {"rm_sha256",config["files"].toObject()["user_rm.sv"]},{"record_sha256",digest(current()+"/studio.json")}};
    return writeNew(path,{{"schema","svut.protocol.diagnostic.v1"},{"data",data},{"sha256",checksum(data)}});
}
QString ProtocolRuns::checkDiagnostic(const QString& path){
    auto packet=json(path);
    if(packet["schema"]!="svut.protocol.diagnostic.v1")return "无法核验，请检查文件和诊断包版本。";
    const auto data=packet["data"].toObject();
    if(checksum(data)!=packet["sha256"].toString())return "校验失败，诊断包内容已变更。";
    const QRegularExpression hash("^[a-f0-9]{64}$");
    for(auto key:{"input_sha256","rm_sha256","record_sha256"})
        if(!hash.match(data[key].toString()).hasMatch())return "校验失败，缺少有效摘要。";
    if(data.size()!=6||!QRegularExpression("^(RM|XZ|SVA|SKIP) [a-zA-Z0-9_]+$").match(data["signature"].toString()).hasMatch()||
       !QRegularExpression("^[a-z0-9_]+$").match(data["profile"].toString()).hasMatch()||!data["seed"].isDouble())
        return "校验失败，诊断字段缺失或格式错误。";
    return QString("仅供诊断 · 传输校验一致 · LIMITED\n协议 %1   ·   seed %2\n首错 %3\n输入 %4\n检查器 %5\n记录 %6\n未附源码和原始日志，无法复现或签核。")
        .arg(data["profile"].toString()).arg(data["seed"].toInteger()).arg(data["signature"].toString(),
             data["input_sha256"].toString(),data["rm_sha256"].toString(),data["record_sha256"].toString());
}
QString ProtocolRuns::current() const {return history->currentData().toString();}
QString ProtocolRuns::summary() const {return verdict->text();}
QString ProtocolRuns::next(const QString& dest) const {
    if(!QFileInfo::exists(dest))return dest;
    if(!QFileInfo::exists(dest+"/studio.json")||QFileInfo(dest+"/runs").isSymLink())return {};
    return dest+"/runs/"+QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss-zzz")+"-"+
           QUuid::createUuid().toString(QUuid::Id128).left(8);
}
bool ProtocolRuns::record(const QString& root,const QString& dir,const QString& parent,const QString& kind,const QJsonObject& timing) {
    auto hashes=fingerprint(dir);
    if(hashes.isEmpty())return false;
    QJsonObject receipt{{"schema","svut.protocol.studio.v1"},{"artifacts",hashes},{"kind",kind},
        {"created",QDateTime::currentDateTime().toString(Qt::ISODateWithMs)},
        {"parent",parent.isEmpty()?"":traceName(root,parent)}};
    if(!timing.isEmpty())receipt["timing_ms"]=timing;
    if(!parent.isEmpty()){
        receipt["parent_record"]=digest(parent+"/studio.json");
        if(kind=="快照重放"||(kind=="已取消"&&
           json(dir+"/protocol.json")["checker"]==QFileInfo(parent+"/user_rm.sv").canonicalFilePath())){
            // Keep the editable origin separate from the actual replayed files.
            auto old=json(parent+"/studio.json"),input=json(parent+"/protocol.json");
            if(old["kind"]=="快照重放"&&!old.contains("working_rtl"))return false;
            receipt["working_rtl"]=old.contains("working_rtl")?old["working_rtl"].toString():input.value("working_rtl").toString(input["rtl"].toString());
            receipt["working_rm"]=old.contains("working_rm")?old["working_rm"].toString():input.value("working_rm").toString(input["checker"].toString());
            receipt["working_links"]=old.contains("working_links")?old["working_links"]:input["links"];
            receipt["working_inputs"]=old.contains("working_inputs")?old["working_inputs"]:input["inputs"];
        }
        if(kind=="缩减复现"){
            auto before=json(parent+"/protocol.json"),after=json(dir+"/protocol.json");
            const auto first=signature(parent);
            bool same=!first.isEmpty()&&first==signature(dir)&&fingerprint(parent)==json(parent+"/studio.json")["artifacts"].toObject()
                &&before["files"].toObject()["user_rm.sv"]==after["files"].toObject()["user_rm.sv"];
            for(auto key:{"input_sha256","bindings","profile","reset","rv_mode","strict","pattern","access","base","steps","interfaces","plan_only","checks","slices"})
                same&=before.value(key)==after.value(key);
            auto old=before["config"].toObject(),now=after["config"].toObject();
            same&=now.take("count").toInt()<old.take("count").toInt();
            receipt["same_failure"]=same&&now==old;
            receipt["original_signature"]=first;
            receipt["new_signature"]=signature(dir);
        }
        if(kind=="覆盖补测"){
            auto before=json(parent+"/protocol.json"),after=json(dir+"/protocol.json");
            auto report=json(dir+"/report.json");
            const auto oldReport=json(parent+"/report.json");
            auto targets=oldReport["missing"].toArray();
            const auto oldIds=oldReport["missing_ids"].toArray();
            const auto newIds=report["missing_ids"].toArray();
            // Compare UVS protocol hits only within the same evidence scope.
            // A log-only run can never close an OPEN code-coverage target.
            const auto siteEvidence=[](const QJsonObject& result){
                return result["evidence"]=="UVS_LOG_ONLY" && result["scope"]=="PROTOCOL_ONLY" &&
                       result["qualification"]=="UVS_PROTOCOL_ONLY" && !result["strict_pass"].toBool(true);
            };
            const bool matchingEvidence=after["edition"]=="UVS" ?
                siteEvidence(report)&&siteEvidence(oldReport) :
                report["evidence"]=="VERIFIED"&&oldReport["evidence"]=="VERIFIED";
            bool comparable=!targets.empty() && matchingEvidence &&
                report["strict"].toBool() && report["four_state"]=="PASS" &&
                oldIds.size()==targets.size() && newIds.size()==report["missing"].toArray().size() &&
                report["comparisons"].toInt()>0 && report["transfers"].toInt()>0 &&
                before["files"].toObject()["user_rm.sv"]==after["files"].toObject()["user_rm.sv"] &&
                fingerprint(parent)==json(parent+"/studio.json")["artifacts"].toObject();
            for(auto key:{"edition","input_sha256","parameters","rtl_sha256","bindings","profile","reset","rv_mode","base","constants","require_raw","expected","obligations","interfaces","checks","slices"})
                comparable&=before.value(key)==after.value(key);
            for(auto key:{"depth","deadline","address"})
                comparable&=before["config"].toObject()[key]==after["config"].toObject()[key];
            receipt["targets"]=targets;
            receipt["target_ids"]=oldIds;
            if(target->currentIndex()>0)receipt["priority_id"]=target->currentData().toString();
            receipt["same_scope"]=comparable;
            if(comparable){
                QSet<QString> remaining;
                for(auto id:newIds)remaining.insert(id.toString());
                QJsonArray added,addedIds;
                for(qsizetype i=0;i<oldIds.size();++i)
                    if(!remaining.contains(oldIds.at(i).toString())){
                        added.append(targets.at(i));addedIds.append(oldIds.at(i));
                    }
                receipt["added_hits"]=added;
                receipt["added_ids"]=addedIds;
                receipt["remaining_ids"]=newIds;
                receipt["remaining"]=newIds.size();
                receipt["comparison_delta"]=report["comparisons"].toInt()-oldReport["comparisons"].toInt();
                QJsonObject fieldDelta;
                auto previous=oldReport["fields"].toObject(),current=report["fields"].toObject();
                for(auto it=current.begin();it!=current.end();++it)
                    fieldDelta[it.key()]=it.value().toObject()["checked"].toInt()-
                                         previous[it.key()].toObject()["checked"].toInt();
                receipt["checked_delta"]=fieldDelta;
            }
            QJsonArray closed;
            // Publish closure only from a full, independent run. Partial runs
            // remain inspectable but are never summed across versions/seeds.
            if(comparable && report["strict_pass"].toBool())closed=targets;
            receipt["closed"]=closed;
            receipt["closed_ids"]=closed.isEmpty()?QJsonArray{}:oldIds;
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
QStringList ProtocolRuns::uncovered() const {
    const int index=target->currentIndex()-1;
    return index>=0&&index<gaps.size()?QStringList{gaps.at(index)}:gaps;
}
QJsonArray ProtocolRuns::proposedSteps() const{
    if(!verified||target->currentIndex()<=0)return {};
    const auto report=json(current()+"/report.json");
    for(auto item:report["proposals"].toArray()){
        auto recipe=item.toObject();
        if(recipe["target"]==target->currentData().toString())return recipe["steps"].toArray();
    }
    return {};
}
void ProtocolRuns::request(Action action){
    auto selected=target->currentData();
    display();
    if(action==Action::Fill&&selected.isValid())target->setCurrentIndex(qMax(0,target->findData(selected)));
    if(onAction)onAction(verified?action:Action::View,current(),config);
}
void ProtocolRuns::inputsChanged(){
    if(!verified)return;
    if(json(current()+"/studio.json").contains("working_rtl")){
        if(!identity->text().contains("当前输入已变更"))identity->setText(identity->text()+"  ·  当前输入已变更");
        return;
    }
    verdict->setStyleSheet("font-weight:bold;color:#945305");
    if(!verdict->text().startsWith("历史记录"))
        verdict->setText("历史记录 · 当前输入已变更，需复测 ｜ "+verdict->text());
    fill->setEnabled(false);reduce->setEnabled(false);
}
void ProtocolRuns::samples(const QString& log) {
    wave->clear();wave->setRowCount(0);wave->setColumnCount(0);
    for(auto& line:log.split('\n')){
        if(line.startsWith("SVUT_PINS ")){
            auto headers=line.mid(10).split(' ',Qt::SkipEmptyParts);
            wave->setColumnCount(headers.size());wave->setHorizontalHeaderLabels(headers);
        } else if(line.startsWith("SVUT_SAMPLE ") && wave->rowCount()<32){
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
    target->clear();target->hide();sourceFile->clear();
    verified=false;config={};gaps.clear();details->clear();rawLog->clear();metrics->setRowCount(0);source->clear();
    audit->setRowCount(0);samples({});identity->clear();tabs->setCurrentIndex(0);
    for(auto* btn:{retry,fill,replay,save,reduce,share,moveInputs,openWave,openCoverage})if(btn)btn->setEnabled(false);
    verdict->setText("记录缺失或文件已变更 · 结论不可用");
    auto dir=current();
    if(dir.isEmpty())return;
    const auto receipt=json(dir+"/studio.json");
    const auto hashes=fingerprint(dir);
    if(hashes.isEmpty()||receipt["artifacts"].toObject()!=hashes)return;
    auto env=json(dir+"/protocol.json");
    if(QFileInfo::exists(dir+"/regression.json") &&
        json(dir+"/regression.json")["record_sha256"].toString()!=digest(dir+"/studio.json"))return;
    auto rtl=env["rtl"].toString();
    auto snapshot=dir+"/"+env["top_source"].toString("source/"+QFileInfo(rtl).fileName());
    if(env["schema"]!="svut.protocol.v1")return;
    const auto archive=env["archive"].toObject();
    if(archive.isEmpty()&&digest(snapshot)!=env["rtl_sha256"].toString())return;
    for(auto i=archive.begin();i!=archive.end();++i)if(hashes[i.key()]!=i.value())return;
    auto files=env["files"].toObject();
    for(auto i=files.begin();i!=files.end();++i)if(hashes[i.key()]!=i.value())return;
    const bool replayed=receipt["kind"]=="快照重放"||receipt.contains("working_rtl");
    if(replayed&&!receipt.contains("working_rtl")){
        verdict->setText("旧快照缺少工作区来源，请重新导入当前 RTL 和 RM。");return;
    }
    if(replayed)for(auto key:{"working_rtl","working_rm","working_inputs"})env[key]=receipt[key];
    const auto original=env["working_rtl"].toString(rtl);
    const auto checker=env["working_rm"].toString(env["checker"].toString());
    auto deps=(replayed?receipt["working_inputs"]:env["inputs"]).toObject();
    bool stale=digest(checker)!=files["user_rm.sv"].toString();
    const auto links=(replayed?receipt["working_links"]:env["links"]).toObject();
    for(auto it=links.begin();it!=links.end();++it)
        stale|=QFileInfo(it.key()).canonicalFilePath()!=it.value().toString();
    env["working_links"]=links;
    if(deps.isEmpty())stale|=digest(original)!=env["rtl_sha256"].toString();
    for(auto i=deps.begin();i!=deps.end();++i)
        stale|=digest(i.key())!=i.value().toObject()["sha256"].toString();
    env["working_inputs"]=deps;
    auto parent=receipt["parent"].toString();
    identity->setText(QString("%1   ·   %2   ·   seed %3   ·   %4%5")
        .arg(env["module"].toString(),env["pattern"].toString()).arg(env["config"].toObject()["seed"].toInt())
        .arg(traceName(project,dir),parent.isEmpty()?QString():"   ←   "+parent));
    identity->setText(identity->text()+"   ·   "+(replayed?"历史快照 ":"工作区 ")+
                      env["input_sha256"].toString(env["rtl_sha256"].toString()).left(10)+
                      (replayed&&stale?"  ·  当前输入已变更":""));
    identity->setToolTip("工作区  "+original+"\n检查器  "+checker+"\n实际执行  "+rtl);
    const auto time=receipt["timing_ms"].toObject();
    if(time.contains("total"))identity->setText(identity->text()+QString("   ·   %1 s").arg(time["total"].toDouble()/1000,0,'f',2));
    if(!time.isEmpty())identity->setToolTip(identity->toolTip()+
        "\nCLI 阶段累计耗时（ms）  "+QString::fromUtf8(QJsonDocument(time).toJson(QJsonDocument::Compact))+
        "\n每次重新仿真，编译缓存由本地工具链管理。");
    sourceFile->addItem("顶层   "+QFileInfo(snapshot).fileName(),QDir(dir).relativeFilePath(snapshot));
    for(auto it=archive.begin();it!=archive.end();++it)
        if(dir+"/"+it.key()!=snapshot)sourceFile->addItem(it.key(),it.key());
    for(auto name:{"user_rm.sv","assertions.sv","monitor.sv","driver.sv","stimulus.svh","tb.sv"})
        sourceFile->addItem(name,name);
    auto runtime=QString::fromUtf8(readFile(dir+"/session/runtime.log"));
    if(hashes.contains("session/four-runtime.log"))
        runtime+="\n--- Icarus · 四态 RM ---\n"+QString::fromUtf8(readFile(dir+"/session/four-runtime.log"));
    rawLog->setPlainText(runtime.isEmpty()?QString::fromUtf8(readFile(dir+"/session/compile.log")).right(20000):runtime);
    samples(runtime);
    // A lookup on a mutable QJsonObject would create an empty report field
    // and turn a generation-only record into an apparent run.
    const auto failure=json(dir+"/failure.json"),report=json(dir+"/report.json");
    QString result;
    if(receipt["kind"]=="覆盖补测"){
        const int n=receipt["targets"].toArray().size();
        const int done=receipt["closed"].toArray().size();
        if(receipt.contains("added_hits"))
            identity->setText(identity->text()+QString("   ·   新增命中 %1 / %2 · 剩余 %3")
                .arg(receipt["added_hits"].toArray().size()).arg(n).arg(receipt["remaining"].toInt()));
        else identity->setText(identity->text()+QString("   ·   补测 %1 / %2").arg(done).arg(n));
    }
    if(receipt.contains("comparison_delta")){
        auto delta=receipt["comparison_delta"].toInt();
        identity->setText(identity->text()+QString(" · RM 比对变化 %1%2").arg(delta>0?"+":"").arg(delta));
    }
    if(receipt["kind"]=="缩减复现")
        identity->setText(identity->text()+(receipt["same_failure"].toBool()?"   ·   首错签名一致":"   ·   未复现原首错"));
    auto fields=report["fields"].toObject();
    if(!failure.isEmpty()){
        QRegularExpression row("SVUT_FIELD (\\w+) required=(\\d+) checked=(\\d+)");
        auto m=row.globalMatch(runtime);
        while(m.hasNext()){
            const auto line=m.next();
            int n=line.captured(2).toInt(),k=line.captured(3).toInt();
            fields[line.captured(1)]=QJsonObject{{"required",n},{"checked",k},{"missed",n-k}};
        }
    }
    const auto obligations=env["obligations"].toObject();
    for(auto i=obligations.begin();i!=obligations.end();++i){
        auto f=fields[i.key()].toObject();
        int r=audit->rowCount();audit->insertRow(r);
        audit->setItem(r,0,new QTableWidgetItem(env["slices"].toObject().value(i.key()).toString(i.key())));audit->setItem(r,1,new QTableWidgetItem(i.value().toString()));
        int col=2;
        for(auto key:{"required","checked","missed"})
            audit->setItem(r,col++,new QTableWidgetItem(f.contains(key)?QString::number(f[key].toInt()):"未采集"));
    }
    if(receipt["kind"]=="已取消")result="已取消 · 未完成验证";
    else if(!failure.isEmpty()){
        const auto firstLine=failure["first_error"].toString();
        if(firstLine.startsWith("SVUT_SKIP"))result="FAIL · 必检输出漏检";
        else if(firstLine.contains("UNKNOWN"))result="FAIL · 四态检查发现 X/Z";
        else if(firstLine.contains("expected=")&&firstLine.contains("got="))result="FAIL · RM 功能比对失败";
        else if(firstLine.contains("ap_"))result="FAIL · SVA 断言失败";
        else if(firstLine.contains("CSR "))result="FAIL · 配置总线访问失败，已停止后续数据流";
        else result="FAIL · 编译、仿真或证据核验失败";
        auto first=failure["first_error"].toString();
        if(wave->rowCount()&&wave->columnCount()>=3&&wave->horizontalHeaderItem(1)->text()=="prior_cycles"){
            const int n=wave->rowCount()-1;
            first+=QString("\n采样前已完成 %1 个有效时钟周期，已观测 %2 次协议传输。")
                .arg(wave->item(n,1)->text(),wave->item(n,2)->text());
            wave->selectRow(n);
        }
        QRegularExpression step("SVUT_STEP (\\d+) (\\w+) t=(\\d+)");
        auto steps=step.globalMatch(runtime);
        QString latest;
        while(steps.hasNext()){
            const auto hit=steps.next();
            latest=QString("\n最近编排动作　接口 %1  ·  %2  ·  %3 ps").arg(hit.captured(1),hit.captured(2),hit.captured(3));
        }
        const auto diff=QRegularExpression("(\\w+) expected=([\\da-fA-F]+) got=([\\da-fA-F]+)").match(first);
        if(diff.hasMatch()){
            bool a=false,b=false;
            auto expected=diff.captured(2).toULongLong(&a,16),actual=diff.captured(3).toULongLong(&b,16);
            if(a&&b)first+=QString("\n%1　差异位掩码  0x%2").arg(diff.captured(1),QString::number(expected^actual,16));
        }
        details->setPlainText(first+latest+"\n"+failure["error"].toString()+
            (wave->rowCount()?"\n\n可查看首错前 32 拍内的采样，双击信号定位运行版端口。时间单位 ps，数据为十六进制，采样点为检查前的下降沿。":""));
    } else if(!report.isEmpty()){
        if(!env.contains("obligations")){
            verdict->setText("旧记录 · 未采集逐字段证据，请复测当前版本。");return;
        }
        for(auto i=obligations.begin();i!=obligations.end();++i){
            auto f=fields[i.key()].toObject();
            if(!f.contains("required")||f["required"]!=f["checked"]||f["missed"].toInt(-1)!=0)return;
        }
        const bool site=env["edition"]=="UVS";
        if(site){
            const auto receipt=json(dir+"/session/result.json");
            if(report["sva_execution"]!="UVS"||report["scope"]!="PROTOCOL_ONLY"||
               report["qualification"]!="UVS_PROTOCOL_ONLY"||report["evidence"]!="UVS_LOG_ONLY"||
               report["strict_pass"].toBool(true)||report["formal_signoff"].toBool(true)||
               report["four_state"]!="PASS"||receipt["four_state_probe"]!="OBSERVED"||report["activations"].toInt()<=0||
               report["comparisons"].toInt()<=0||report["transfers"].toInt()<=0||
               !hashes.contains("uvs.json")||!hashes.contains("session/result.json")||
               !hashes.contains("session/runtime.log")||!hashes.contains("session/compile.log")||
               receipt["input_sha256"]!=env["input_sha256"]||receipt["files"]!=env["files"]||
               receipt["runtime_sha256"]!=hashes["session/runtime.log"]||
               receipt["compile_sha256"]!=hashes["session/compile.log"])return;
        }else{
            if(report.contains("strict_pass")&&report["strict_pass"].toBool()!=
                (report["passed"].toBool()&&report["strict"].toBool()&&report["full"].toBool()&&report["four_state"]=="PASS"))return;
            if((report["strict"].toBool()||env["four_state_requested"].toBool())&&(!hashes.contains("session/four-runtime.log")||
                report["four_state"]!="PASS"))return;
            auto r=json(dir+"/session/result.json");
            if(!hashes.contains("session/result.json")||!hashes.contains("session/runtime.log")||
               !hashes.contains("session/coverage.dat")||!hashes.contains("session/snapshot.json")||report["evidence"]!="VERIFIED" ||
               report["snapshot_sha256"].toString().isEmpty() || report["snapshot_sha256"]!=r["snapshot_sha256"] ||
               r["raw_sha256"]!=hashes["session/coverage.dat"]||r["runtime_sha256"]!=hashes["session/runtime.log"]||
               report["comparisons"].toInt()<=0||report["transfers"].toInt()<=0||report["activations"].toInt()<=0)return;
        }
        for(const auto& v:report["missing"].toArray())gaps<<v.toString();
        bool full=report["full"].toBool()&&gaps.isEmpty();
        const bool incomplete=!report["unverified_outputs"].toArray().isEmpty();
        if(report["full"].toBool()!=gaps.isEmpty()||(full&&incomplete)||
           report["passed"].toBool()!=(full||(!report["strict"].toBool()&&!incomplete)))return;
        result=full?"PASS · 适用覆盖 100%":report["strict"].toBool()?"FAIL · 严格覆盖未满，功能检查通过":"功能检查通过 · 覆盖未满";
        result+=QString("   ·   比对 %1   ·   传输 %2   ·   断言触发 %3")
                .arg(report["comparisons"].toInt()).arg(report["transfers"].toInt()).arg(report["activations"].toInt());
        result+=report["four_state"]=="PASS"?"   ·   四态 RM 已核验":"   ·   X/Z 未核验";
        if(incomplete)result="FAIL · 有输出未触发必检条件 · 覆盖未满";
        else if(!report["strict"].toBool())result="定向诊断 · "+result.mid(result.startsWith("PASS")?7:0);
        if(site){
            if(full)result=QString("UVS 协议点全命中 · 比对 %1").arg(report["comparisons"].toInt());
            result+=" · 代码覆盖待 UVD 复核";
        }
        coverage(report);
        QStringList lines;
        if(report["reference_independence"]=="NOT_VERIFIED")
            lines<<"已检查直接自比和简单别名。参考算法独立性未核验。";
        const auto flows=report["flows"].toObject();
        for(auto it=flows.begin();it!=flows.end();++it){
            const auto stats=it.value().toObject();
            if(stats["accepted"].toInt()!=stats["delivered"].toInt()+stats["cancelled"].toInt())return;
            lines<<QString("%1 · %2   接受 %3   交付 %4   取消 %5")
                .arg(it.key(),stats["unit"]=="packet"?"帧":"数据字")
                .arg(stats["accepted"].toInt()).arg(stats["delivered"].toInt()).arg(stats["cancelled"].toInt());
        }
        if(!full){
            lines<<"适用缺口 · 点击「预览补测」查看建议，确认后重新仿真。";
            for(auto& point:gaps)lines<<"  "+point;
            target->addItem("全部缺口  ·  "+QString::number(gaps.size()));
            auto ids=report["missing_ids"].toArray();
            for(qsizetype i=0;i<gaps.size();++i)
                target->addItem(QString("#%1   ").arg(i+1)+gaps.at(i),i<ids.size()?ids.at(i).toString():gaps.at(i));
            target->show();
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
    if(openWave)openWave->setEnabled(env["edition"]=="UVS"&&QFileInfo::exists(dir+"/session/wave.usdb"));
    if(openCoverage)openCoverage->setEnabled(env["edition"]=="UVS"&&QFileInfo::exists(dir+"/session/uvs.cdb"));
    verdict->setStyleSheet(result.startsWith("FAIL")?"font-weight:bold;color:#bb4629":
        result.startsWith("PASS")&&!stale?"font-weight:bold;color:#117353":"font-weight:bold");
    verdict->setText(((stale&&!replayed)?"历史记录 · 当前输入已变更，需复测 ｜ ":"")+result+"   ·   LIMITED  非正式签核");
    bool executed=!report.isEmpty()||!failure.isEmpty();
    if(stale||replayed)fill->setEnabled(false);
    retry->setEnabled(executed);replay->setEnabled(executed);
    auto* primary=fill->isEnabled()?fill:retry;
    for(auto* btn:{fill,retry})btn->setStyleSheet(btn==primary&&btn->isEnabled()?
        "QPushButton{background:#087565;color:white;font-weight:bold;border-radius:5px;padding:6px 12px;}":"");
    const bool matched=receipt["kind"]!="缩减复现"||receipt["same_failure"].toBool();
    moveInputs->setEnabled(executed);
    share->setEnabled(!failure.isEmpty()&&!signature(dir).isEmpty()&&receipt["kind"]!="已取消");
    reduce->setEnabled(share->isEnabled()&&!stale&&!replayed&&env["config"].toObject()["count"].toInt()>1);
    save->setEnabled(executed&&matched&&receipt["kind"]!="已取消"&&!QFileInfo::exists(dir+"/regression.json"));
}
}
