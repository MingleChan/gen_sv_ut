#pragma once
#include <QtWidgets>
#include <array>
#include "gui/port_details.hpp"
namespace svut::desktop {
class OverviewPane final : public QScrollArea {
    QWidget *empty,*body,*lower;
    QFrame* banner;
    QLabel *leadTitle,*leadDetail,*bannerMark;
    QPushButton *primary,*recent,*openHistory;
    std::array<QLabel*,4> metrics{},metricMeta{},configStates{},configBadges{};
    std::array<QLabel*,5> projectValues{};
    QLabel* projectFile;
    std::array<QPushButton*,4> steps{};
    static QFrame* card(const QString& id="studioCard") {
        auto out=new QFrame;
        out->setObjectName(id);
        return out;
    }
public:
    struct Data {
        QString title,note,action,failureStatus,projectFile;
        std::array<QString,4> counts,countDetails,states,badges;
        std::array<QString,5> project;
        bool loaded=false,failed=false,warnings=false,history=false;
    };
    QPushButton *openButton,*createButton,*syncHints;
    OverviewPane() {
        setObjectName("overviewPane");
        setWidgetResizable(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto content=new QWidget;
        content->setObjectName("overviewContent");
        auto vertical=new QVBoxLayout(content);
        vertical->setContentsMargins(0,0,0,0); vertical->setSpacing(0);
        setWidget(content);
        empty=card();
        auto layout=new QVBoxLayout(empty);
        layout->setContentsMargins(18,16,18,16); layout->setSpacing(9);
        layout->addWidget(studioLabel("cardTitle","打开验证工程"));
        auto hint=studioLabel("studioMuted","打开已有的 UT 目录，或从 RTL 生成新的工程。未打开工程时不会改动任何文件。");
        hint->setWordWrap(true); layout->addWidget(hint);
        auto start=new QHBoxLayout;
        openButton=new QPushButton("打开工程…");
        openButton->setObjectName("overviewOpen");
        createButton=new QPushButton("从 DUT 新建…");
        createButton->setObjectName("overviewCreate");
        recent=new QPushButton("最近工程");
        recent->setObjectName("overviewRecent");
        start->addWidget(openButton); start->addWidget(createButton); start->addWidget(recent); start->addStretch();
        layout->addLayout(start);
        vertical->addWidget(empty);

        body=new QWidget;
        body->setObjectName("overviewBody");
        auto rows=new QVBoxLayout(body);
        rows->setContentsMargins(0,0,0,0); rows->setSpacing(15);
        banner=card("overviewBanner");
        banner->setMinimumHeight(92);
        auto bannerLine=new QHBoxLayout(banner);
        bannerLine->setContentsMargins(18,12,18,12); bannerLine->setSpacing(10);
        bannerMark=studioLabel("overviewBannerMark"); bannerMark->setAlignment(Qt::AlignCenter);
        bannerMark->setFixedSize(32,32);
        bannerLine->addWidget(bannerMark);
        auto captions=new QVBoxLayout; captions->setSpacing(5);
        leadTitle=studioLabel("cardTitle");
        leadDetail=studioLabel("studioMuted"); leadDetail->setWordWrap(true);
        captions->addWidget(leadTitle); captions->addWidget(leadDetail);
        bannerLine->addLayout(captions,1);
        openHistory=new QPushButton("查看回归历史"); openHistory->setObjectName("overviewHistory");
        bannerLine->addWidget(openHistory);
        primary=new QPushButton;
        primary->setObjectName("overviewPrimary");
        bannerLine->addWidget(primary);
        rows->addWidget(banner);

        auto totals=card();
        totals->setFixedHeight(99);
        auto metricsLayout=new QHBoxLayout(totals);
        metricsLayout->setContentsMargins(22,17,22,17); metricsLayout->setSpacing(21);
        const QStringList metricTitles{"DUT 端口","指令","业务用例","上次回归"};
        for (int i=0;i<4;++i) {
            if (i) {
                auto divider=new QFrame; divider->setObjectName("topDivider"); divider->setFixedWidth(1);
                metricsLayout->addWidget(divider);
            }
            auto item=new QVBoxLayout; item->setSpacing(7);
            item->addWidget(studioLabel("studioMuted",metricTitles.at(i)));
            auto value=new QHBoxLayout; value->setSpacing(7);
            metrics[i]=studioLabel("overviewMetric"); value->addWidget(metrics[i],0,Qt::AlignBaseline);
            metricMeta[i]=studioLabel("studioMuted"); value->addWidget(metricMeta[i],1,Qt::AlignBaseline);
            metricMeta[i]->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
            item->addLayout(value); metricsLayout->addLayout(item,1);
        }
        rows->addWidget(totals);
        lower=new QWidget; lower->setObjectName("overviewLower");
        auto columns=new QBoxLayout(QBoxLayout::LeftToRight,lower);
        columns->setContentsMargins(0,0,0,0); columns->setSpacing(16);
        auto checklist=card();
        auto left=new QVBoxLayout(checklist);
        left->setContentsMargins(0,0,0,0); left->setSpacing(0);
        auto heading=new QWidget;
        auto h=new QHBoxLayout(heading); h->setContentsMargins(16,0,16,0);
        heading->setFixedHeight(54);
        h->addWidget(studioLabel("cardTitle","验证准备"),1);
        h->addWidget(studioLabel("studioMuted","核对磁盘与工作区配置"));
        left->addWidget(heading);
        const QStringList list{"DUT 端口","指令与首拍","随机激励","测试用例"};
        const QStringList actions{"检查端口","查看条件","编辑激励","选择用例"};
        const QStringList titles{"任务","当前配置","状态","操作"};
        for (int row=-1;row<4;++row) {
            auto band=new QFrame;
            band->setObjectName(row<0?"overviewTableHeader":row<3?"studioPropertyRow":"overviewTableLast");
            band->setFixedHeight(row<0?37:45);
            auto grid=new QGridLayout(band); grid->setHorizontalSpacing(8);
            grid->setContentsMargins(13,0,13,0);
            grid->setColumnStretch(0,21);grid->setColumnStretch(1,46);
            grid->setColumnStretch(2,22);grid->setColumnStretch(3,14);
            if(row<0) for(int i=0;i<4;++i) grid->addWidget(studioLabel("studioMuted",titles.at(i)),0,i);
            else {
                grid->addWidget(studioLabel("overviewTask",list.at(row)),0,0);
                configStates[row]=studioLabel("overviewConfigState");
                configStates[row]->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
                grid->addWidget(configStates[row],0,1);
                configBadges[row]=studioLabel("overviewBadge"); grid->addWidget(configBadges[row],0,2,Qt::AlignLeft|Qt::AlignVCenter);
                steps[row]=new QPushButton(actions.at(row));
                steps[row]->setObjectName(QString("overviewStep%1").arg(row)); steps[row]->setProperty("studioLink",true);
                grid->addWidget(steps[row],0,3,Qt::AlignLeft|Qt::AlignVCenter);
            }
            left->addWidget(band);
        }
        auto explanation=studioLabel("studioMuted","ⓘ   用例数不含示例 tc_sanity。运行前会核对磁盘 SV。");
        explanation->setContentsMargins(16,18,16,0);
        left->addWidget(explanation);
        left->addStretch();
        columns->addWidget(checklist,712);
        auto project=card();
        auto right=new QVBoxLayout(project); right->setContentsMargins(18,18,18,16); right->setSpacing(0);
        right->addWidget(studioLabel("cardTitle","工程信息"));
        right->addSpacing(12);
        const QStringList propertyNames{"顶层","RTL","文件组织","仿真工具","同步提示"};
        for (int i=0;i<5;++i) {
            auto row=new QFrame; row->setObjectName(i<4?"studioPropertyRow":"overviewTableLast");
            row->setFixedHeight(45);
            auto l=new QHBoxLayout(row); l->setContentsMargins(0,0,0,0);
            l->addWidget(studioLabel("studioMuted",propertyNames.at(i)));
            l->addStretch();
            projectValues[i]=studioLabel(i==0 || i==1?"portValue":"overviewProjectValue");
            projectValues[i]->setTextInteractionFlags(Qt::TextSelectableByMouse);
            l->addWidget(projectValues[i]);
            if(i==4) {
                syncHints=new QPushButton;
                syncHints->setObjectName("studioLink");
                l->addWidget(syncHints);
                projectValues[i]->hide();
            }
            right->addWidget(row);
        }
        right->addSpacing(12);
        projectFile=studioLabel("overviewFile");
        projectFile->setTextInteractionFlags(Qt::TextSelectableByMouse);
        right->addWidget(projectFile); right->addStretch();
        columns->addWidget(project,352);
        rows->addWidget(lower,1);
        vertical->addWidget(body,1);
    }
    QPushButton* step(int i) const {return steps[i];}
    QPushButton* primaryAction() const {return primary;}
    QPushButton* historyAction() const {return openHistory;}
    void setRecentMenu(QMenu* menu) {recent->setMenu(menu);}
    void compact(bool narrow) {
        auto l=static_cast<QBoxLayout*>(lower->layout());
        l->setDirection(narrow?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
        l->setSpacing(narrow?12:16);
    }
    void updateSession(const Data& d) {
        empty->setVisible(!d.loaded);
        body->setVisible(d.loaded);
        const auto visualize=[&](QWidget* w, const char* key, bool value) {
            if (!w->property(key).isValid() || w->property(key).toBool()!=value) {
                w->setProperty(key,value); w->style()->unpolish(w); w->style()->polish(w);
            }
        };
        visualize(banner,"failed",d.failed); visualize(bannerMark,"failed",d.failed);
        bannerMark->setText(d.failed?"×":"ⓘ");
        leadTitle->setText(d.title); leadDetail->setText(d.note); primary->setText(d.action);
        openHistory->setEnabled(d.history); openHistory->setVisible(d.history);
        for (int i=0;i<4;++i) {
            metrics[i]->setText(d.counts[i]);
            metricMeta[i]->setText(d.countDetails[i]);
            configStates[i]->setText(d.states[i]);
            configBadges[i]->setText(d.badges[i]);
            visualize(configBadges[i],"ready",d.badges[i].startsWith(u'✓'));
        }
        for(int i=0;i<5;++i) projectValues[i]->setText(d.project[i]);
        projectFile->setText(d.projectFile);
        syncHints->setText(d.warnings?d.project[4]:QString("无待处理项"));
        syncHints->setEnabled(d.warnings);
    }
};
}
