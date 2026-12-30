#include "gui/evidence_bundle_panel.hpp"
#include "gui/trust_hud.hpp"
#include "sim/evidence_bundle.hpp"
#include "core/sv_text.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <optional>

namespace svut::desktop {
namespace {
namespace eb=svut::evidence_bundle;using J=nlohmann::json;
QString q(const std::string& s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
std::string s(const QString& t){return t.toUtf8().toStdString();}
QString gradeLabel(const std::string& g){return g=="diagnostic"?"诊断包":g=="reproduction"?"复现包":"完整工程包";}
}
class EvidenceBundlePanel::Impl {
public:
    EvidenceBundlePanel* owner;
    QLabel* heading=new QLabel("团队失败证据包");
    QLabel* identity=new QLabel, *status=new QLabel,*entries=new QLabel;
    QComboBox* grade=new QComboBox;
    QTableWidget* table=new QTableWidget;
    QLineEdit* destination=new QLineEdit;
    QPushButton* browse=new QPushButton("选择…"),*preview=new QPushButton("生成预览"),*exporter=new QPushButton("导出本地 ZIP");
    QCheckBox* approval=new QCheckBox("我授权仅将已勾选且已核对摘要的文件写入此本地 ZIP");
    std::optional<eb::Request> selection;
    J draft;
    bool populating=false,busy=false;
    std::uint64_t generation=0;
    explicit Impl(EvidenceBundlePanel* panel):owner(panel){
        auto layout=new QVBoxLayout(panel);layout->setContentsMargins(0,4,0,4);
        auto title=heading->font();title.setBold(true);heading->setFont(title);layout->addWidget(heading);
        identity->setWordWrap(true);identity->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);identity->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(identity);
        auto actions=new QHBoxLayout;grade->setObjectName("evidenceGrade");
        grade->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);grade->setMinimumContentsLength(12);
        grade->addItem("诊断包 · 摘要/首错/脱敏日志","diagnostic");
        grade->addItem("复现包 · 追加已证向量/配置","reproduction");
        grade->addItem("完整工程包 · 逐项授权","full");
        preview->setObjectName("evidencePreview");actions->addWidget(grade,1);actions->addWidget(preview);layout->addLayout(actions);
        table->setObjectName("evidenceFiles");table->setColumnCount(4);table->setHorizontalHeaderLabels({"授权","内容类别 / 目标","原文件 SHA-256","本机审核路径"});
        table->verticalHeader()->hide();table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setMinimumHeight(100);table->setMaximumHeight(220);
        table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
        table->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Interactive);
        table->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Interactive);
        table->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Stretch);
        table->setColumnWidth(1,180);table->setColumnWidth(2,130);
        layout->addWidget(table);
        entries->setObjectName("evidenceEntries");entries->setWordWrap(true);entries->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);entries->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(entries);
        approval->setObjectName("evidenceApproval");layout->addWidget(approval);
        auto output=new QHBoxLayout;
        destination->setObjectName("evidenceDestination");destination->setPlaceholderText("本机新 ZIP 文件路径（不上传、不覆盖）");
        browse->setObjectName("evidenceBrowse");exporter->setObjectName("evidenceExport");output->addWidget(destination,1);output->addWidget(browse);output->addWidget(exporter);layout->addLayout(output);
        status->setObjectName("evidenceStatus");status->setWordWrap(true);status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);status->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(status);
        QObject::connect(grade,&QComboBox::currentIndexChanged,owner,[this]{invalidate();table->setRowCount(0);sync();});
        QObject::connect(table,&QTableWidget::itemChanged,owner,[this](QTableWidgetItem* item){if(!populating&&item->column()==0){invalidate();sync();}});
        QObject::connect(approval,&QCheckBox::toggled,owner,[this]{sync();});
        QObject::connect(destination,&QLineEdit::textChanged,owner,[this]{sync();});
        QObject::connect(browse,&QPushButton::clicked,owner,[this]{
            auto path=QFileDialog::getSaveFileName(owner,"新建本地证据 ZIP",destination->text(),"证据 ZIP (*.zip)",nullptr,QFileDialog::DontConfirmOverwrite);
            if(!path.isEmpty())destination->setText(path);
        });
        QObject::connect(preview,&QPushButton::clicked,owner,[this]{begin(false);});
        QObject::connect(exporter,&QPushButton::clicked,owner,[this]{begin(true);});
        reset();
    }
    bool full()const{return grade->currentData()=="full";}
    std::vector<std::string> picked()const{
        std::vector<std::string> ids;
        for(int n=0;n<table->rowCount();++n)if(auto item=table->item(n,0);item&&item->checkState()==Qt::Checked)
            ids.push_back(s(item->data(Qt::UserRole).toString()));
        return ids;
    }
    void invalidate(){
        ++generation;draft=nullptr;approval->setChecked(false);entries->clear();
        status->setText(selection?"预览已失效，请重新生成。仅本地操作；原历史判定保持。":"请选择具体历史运行的用例与原始种子。");
    }
    void reset(){
        busy=false;invalidate();selection.reset();table->setRowCount(0);destination->clear();
        identity->setText("未选择历史任务");grade->setCurrentIndex(0);sync();
    }
    void sync(){
        const bool active=selection.has_value(),ready=active&&!busy;
        grade->setEnabled(ready);preview->setEnabled(ready);table->setVisible(full());table->setEnabled(ready);
        approval->setVisible(full());approval->setEnabled(ready&&draft.is_object()&&!picked().empty());
        destination->setEnabled(ready);browse->setEnabled(ready);
        bool exact=draft.is_object()&&draft.contains("plan_sha256");
        if(full())exact=exact&&!picked().empty()&&approval->isChecked();
        exporter->setEnabled(ready&&exact&&!destination->text().trimmed().isEmpty());
    }
    void display(const J& j){
        populating=true;table->setRowCount(0);
        for(const auto& c:j.at("candidates")){
            int row=table->rowCount();table->insertRow(row);auto check=new QTableWidgetItem;
            check->setData(Qt::UserRole,q(c.at("id").get<std::string>()));
            check->setFlags(c.at("available").get<bool>()?Qt::ItemIsEnabled|Qt::ItemIsUserCheckable:Qt::NoItemFlags);
            check->setCheckState(c.at("selected").get<bool>()?Qt::Checked:Qt::Unchecked);
            check->setToolTip(q(c.value("reason",std::string{})));table->setItem(row,0,check);
            auto name=q(c.at("group").get<std::string>())+" · "+q(c.at("destination").get<std::string>());
            auto sha=q(c.at("sha256").get<std::string>()),path=q(c.at("local_source").get<std::string>());
            for(const auto& [col,text]:{std::pair<int,QString>{1,name},{2,sha},{3,path}}){
                auto item=new QTableWidgetItem(text);item->setToolTip(text);table->setItem(row,col,item);
            }
        }
        populating=false;
    }
    struct Outcome{J j;bool ok=false;};
    void begin(bool writing){
        if(!selection||busy||(!preview->isEnabled()&&!writing)||(writing&&!exporter->isEnabled()))return;
        auto req=*selection;req.grade=s(grade->currentData().toString());req.include=full()?picked():std::vector<std::string>{};
        auto env=studioRunEnvironment();
        // Studio fixes this flag at launch. Recheck the same identity even
        // when the ambient environment has no smoke policy or requests one.
        env.insert("SVUT_SMOKE","0");
        req.local_cli=s(env.value("SVUT","svut"));
        for(const auto& key:env.keys())req.environment[s(key)]=s(env.value(key));
        const auto out=destination->text().trimmed();
        std::string sha;if(writing&&full())sha=draft.at("plan_sha256").get<std::string>();
        const auto epoch=++generation;busy=true;sync();
        status->setText(writing?"正在生成独占本地 ZIP，核对原始摘要和授权…":"正在只读核对选中任务及可移交素材…");
        auto* watcher=new QFutureWatcher<Outcome>(owner);
        QObject::connect(watcher,&QFutureWatcher<Outcome>::finished,owner,[this,watcher,epoch,writing]{
            const auto result=watcher->result();watcher->deleteLater();
            if(epoch!=generation)return;busy=false;
            if(!result.ok){draft=nullptr;approval->setChecked(false);status->setText("证据操作未完成：请检查原始归档、授权、依赖、私有信息和新文件路径。");sync();return;}
            if(writing){
                auto j=result.j;draft=nullptr;approval->setChecked(false);
                status->setText(gradeLabel(j.at("grade").get<std::string>())+"已生成本地 ZIP · "+
                    q(j.at("self_containment").get<std::string>())+" · "+q(j.at("replay_qualification").get<std::string>())+
                    "；原历史判定 "+q(j.at("historical").at("judgment").at("audit").get<std::string>())+
                    " 保持不变。未上传或执行。");
            }else{
                draft=result.j;display(draft);approval->setChecked(false);
                QStringList names;for(const auto& n:draft.value("preview_entries",J::array()))names<<q(n.get<std::string>());
                entries->setText("生成内容："+names.join("，")+"\n自包含："+q(draft.at("self_containment").get<std::string>())+
                    " · 当前复现："+q(draft.at("replay_qualification").get<std::string>()));
                auto blocks=draft.value("blockers",J::array());
                QString msg="预览摘要 "+q(draft.at("plan_sha256").get<std::string>())+" · 原历史判定 "+
                    q(draft.at("historical").at("judgment").at("audit").get<std::string>());
                if(!blocks.empty())msg+=" · 外部/未核验条件 "+QString::number(blocks.size());
                if(full())msg+=picked().empty()?" · 勾选所需文件后重新预览":" · 核对逐项摘要后显式授权";
                status->setText(msg);
            }sync();
        });
        watcher->setFuture(QtConcurrent::run([req=std::move(req),out,sha,writing]{
            try{return Outcome{writing?eb::export_bundle(req,svut::sv::path_from_utf8(s(out)),sha):eb::plan(req),true};}
            catch(...){return Outcome{};}
        }));
    }
};
EvidenceBundlePanel::EvidenceBundlePanel(QWidget* parent):QWidget(parent),d(new Impl(this)){}
EvidenceBundlePanel::~EvidenceBundlePanel(){delete d;}
void EvidenceBundlePanel::setHistory(const QString& project,const J& history,const QString& tc,const QString& seed){
    d->reset();eb::Request r;r.project=svut::sv::path_from_utf8(s(project));r.history=history;r.testcase=s(tc);r.seed=s(seed);
    d->selection=std::move(r);d->identity->setText("原始运行 "+q(history.value("runId",std::string{}))+" · "+tc+" · Seed "+seed);
    d->status->setText("默认脱敏诊断。完整工程仅在逐项授权后写本地 ZIP；不自动共享。");d->sync();
}
void EvidenceBundlePanel::clearSelection(){d->reset();}
}
