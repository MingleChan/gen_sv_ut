#include "gui/diagnostics.hpp"
#include "gui/studio.hpp"
#include "core/sv_text.hpp"
#include "core/trial.hpp"
#include "core/workbench.hpp"
#include <QtConcurrentRun>

namespace svut::desktop {
namespace {
class TrialDialog final : public QDialog {
public:
    using QDialog::QDialog;
    bool locked=true;
    void done(int result) override {
        if (!locked) QDialog::done(result);
    }
    void closeEvent(QCloseEvent* event) override {
        if (locked) event->ignore();
        else QDialog::closeEvent(event);
    }
};

struct Prepared {
    QJsonObject document;
    QString source, version, error;
};

Prepared prepare(const QString& root,const QJsonObject& draft,const QString& folder) {
    Prepared result;
    try {
        const auto destination=sv::path_from_utf8(folder.toStdString());
        const QJsonObject input{{"gui",draft["gui"]},{"_revision",draft["_revision"]}};
        const auto trial=prepare_trial(sv::path_from_utf8(root.toStdString()),
            QJsonDocument(input).toJson(QJsonDocument::Compact).toStdString(),destination);
        EditRequest request;
        request.include_case_identities=true;
        const auto data=edit_project(destination,request);
        result.document=QJsonDocument::fromJson(QByteArray::fromStdString(data.document)).object();
        result.source=QString::fromStdString(trial.source_revision);
        result.version=QString::fromStdString(trial.draft_revision);
        if (result.version.isEmpty() || result.version!=result.document["_revision"].toString() ||
            result.source!=draft["_revision"].toString() || result.document.value("gui")["draft"].toBool())
            result.error="无法核实草稿副本的回写状态";
    } catch (const std::exception& e) {
        result.error=QString::fromUtf8(e.what());
    }
    return result;
}
} // namespace

QString showDraftTrial(QWidget* owner,const QString& root,const QJsonObject& document,
                       const RunRecord* previous) {
    QTemporaryDir scratch(QDir::tempPath()+"/svut-trial-XXXXXX");
    if (!scratch.isValid()) return "无法创建试跑临时目录  "+scratch.errorString();
    const auto folder=scratch.filePath("project");
    QString error;
    {
        TrialDialog dialog(owner);
        dialog.setObjectName("draftTrialDialog");
        dialog.setWindowTitle("草稿试跑  ·  "+document["dut"]["module"].toString());
        sizeForScreen(dialog,1440,900);
        auto box=new QVBoxLayout(&dialog);
        auto summary=new QLabel("正在准备草稿副本并核对工程版本…");
        summary->setObjectName("trialSource");
        summary->setTextFormat(Qt::PlainText);
        summary->setWordWrap(true);
        summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto header=new QHBoxLayout;
        box->addLayout(header);
        header->addWidget(summary,1);
        auto compare=new QPushButton("核对激励");
        compare->setObjectName("trialCompare");
        compare->setAutoDefault(false);
        compare->setCheckable(true);
        compare->hide();
        header->addWidget(compare);
        auto values=new QTreeWidget;
        values->setObjectName("trialValues");
        values->setRootIsDecorated(false);
        values->setColumnCount(4);
        values->setHeaderLabels({"激励信号","草稿副本","正式磁盘","上次运行配置"});
        values->header()->setSectionResizeMode(QHeaderView::Stretch);
        values->setMaximumHeight(155);
        values->hide();
        box->addWidget(values);
        QObject::connect(compare,&QPushButton::toggled,values,&QWidget::setVisible);
        auto exit=new QPushButton("关闭并清理副本");
        exit->setObjectName("trialClose");
        exit->setAutoDefault(false);
        exit->setEnabled(false);
        box->addWidget(exit,0,Qt::AlignRight);
        QObject::connect(exit,&QPushButton::clicked,&dialog,&QDialog::reject);
        auto busy=[&dialog,exit](bool active){
            dialog.locked=active;
            exit->setEnabled(!active);
        };
        QFutureWatcher<Prepared> watcher;
        QObject::connect(&watcher,&QFutureWatcher<Prepared>::finished,&dialog,[&]{
            const auto ready=watcher.result();
            busy(false);
            if (!ready.error.isEmpty()) {
                error=ready.error;
                summary->setText("草稿副本准备失败  ·  "+error);
                return;
            }
            const auto condition=[summary](QJsonValue value){
                if (!value.isString()) return QStringLiteral("未采集");
                const auto text=value.toString().simplified();
                return text.isEmpty()?QStringLiteral("默认条件"):
                    summary->fontMetrics().elidedText(text,Qt::ElideMiddle,215);
            };
            const auto prior=previous && !previous->runId.isEmpty()
                ?previous->runId.left(12)+"  "+previous->testcase+"  seed "+previous->seed+
                  "  接受条件 "+(previous->sampledCondition.isEmpty()?"未采集":condition(previous->sampledCondition))
                :QStringLiteral("无本次会话记录");
            summary->setText("隔离试跑  ·  草稿 "+ready.version.left(12)+"  ·  接受条件 "+
                condition(ready.document["gui"]["in_cond"])+"\n正式工程 "+ready.source.left(12)+
                "  ·  原接受条件 "+condition(document["sync_meta"]["proto_snapshot"]["in_cond"])+
                "  ·  上次正式运行 "+prior+"\n仅运行可信工程。关闭将清理副本、日志和波形，不写入正式历史。");
            summary->setToolTip((ready.source+"\n"+ready.version+"\n"+folder).toHtmlEscaped());
            // These are rule values, not sampled transactions. Never substitute today's
            // configuration for unavailable historical settings.
            QMap<QString,QStringList> rules;
            const auto collect=[&rules](const QJsonArray& rows,int col){
                for (const QJsonValue row:rows) {
                    const auto key=row["sig"].toString();
                    if (key.isEmpty()) continue;
                    auto& fields=rules[key];
                    if (fields.isEmpty()) fields={key,"未配置","未配置","未采集"};
                    fields[col]=(row["typ"].toString()+"  "+row["val"].toString()).trimmed();
                }
            };
            collect(ready.document["gui"]["stim"].toArray(),1);
            collect(document["sync_meta"]["stim_snapshot"].toArray(),2);
            if (previous) collect(previous->diskStimulus,3);
            for (const auto& fields:rules) {
                auto item=new QTreeWidgetItem(values,fields);
                for (int i=0;i<4;++i) item->setToolTip(i,fields[i].toHtmlEscaped());
            }
            if (!rules.isEmpty()) {
                const auto rowHeight=qMax(values->sizeHintForRow(0),values->fontMetrics().height()+4);
                values->setMaximumHeight(values->header()->sizeHint().height()+
                    qMin(4,int(rules.size()))*rowHeight+6);
                compare->show();
            }
            const RunSnapshot copy{ready.document,false,false};
            auto page=createRunPage(&dialog,folder,{},[copy]{return copy;},{},busy,true);
            page->setProperty("trialRoot",folder);
            box->insertWidget(2,page,1);
            for (auto* button:page->findChildren<QPushButton*>()) button->setAutoDefault(false);
            page->show();
        });
        watcher.setFuture(QtConcurrent::run(prepare,root,document,folder));
        dialog.exec();
        watcher.waitForFinished();
    }
    if (!scratch.remove()) return "试跑临时目录清理失败  "+scratch.path();
    return error.isEmpty()?QStringLiteral("试跑副本已清理，正式运行记录保持不变。"):"试跑准备失败  "+error;
}
} // namespace svut::desktop
