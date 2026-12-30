#pragma once
#include <QtWidgets>
#include <QPointer>
#include <array>
#include <functional>
#include "gui/port_details.hpp"
#include "gui/workspace_split.hpp"
namespace svut::desktop {
// Decorative timing diagram, drawn at device resolution in both themes.
class TimingMark final : public QWidget {
public:
    TimingMark() {
        setMinimumHeight(104);
        setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    void paintEvent(QPaintEvent*) override {
        if (width()<120) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(8,height()/2-42);
        const qreal beat=(width()-18)/10.;
        const bool dark=window()->property("studioDark").toBool();
        const QColor accent(dark?"#3B82F6":"#1D4ED8");
        const QColor emerald(dark?"#34D399":"#047857");
        auto faint=accent;
        faint.setAlpha(dark?38:28);
        p.setPen(faint);
        for (int i=0;i<=10;++i) p.drawLine(QPointF(i*beat,0),QPointF(i*beat,84));
        p.fillRect(QRectF(beat*4,0,2*beat,84),faint);
        for (int row=0;row<3;++row) {
            const auto bits=std::array<int,3>{0x155,0x0cc,0x038}[row];
            QPainterPath path;
            for (int n=0;n<10;++n) {
                const int y=30*row+((bits>>n)&1?5:19);
                if (n==0) path.moveTo(0,y);
                else path.lineTo(n*beat,y);
                path.lineTo((n+1)*beat,y);
            }
            p.setPen(QPen(row==1?emerald:accent,2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            p.drawPath(path);
        }
    }
};

class OverviewPane final : public QScrollArea {
    QWidget *empty,*body,*startCard,*exampleFlow;
    bool exampleMode=false,exampleBusy=false;
    WorkspaceSplit* lower;
    QVBoxLayout *homeLayout=nullptr,*bannerCaptions=nullptr;
    bool wasLoaded=true;
    QString currentProject;
    QFrame* banner;
    QLabel *leadTitle,*leadDetail,*bannerMark;
    QPushButton *primary,*openHistory,*secondary,*backToStart;
    std::array<QLabel*,4> metrics{},metricMeta{},configStates{},configBadges{};
    std::array<QLabel*,4> projectValues{};
    QLabel *projectFile,*projectWarning;
    static QFrame* card(const QString& id="studioCard") {
        auto out=new QFrame;
        out->setObjectName(id);
        return out;
    }
public:
    struct Data {
        QString state,title,note,action,secondaryAction,projectFile,projectWarning,risk,root;
        std::array<QString,4> counts,countDetails,states,badges;
        std::array<QString,4> project;
        bool loaded=false,failed=false,history=false,primaryEnabled=true,startEnabled=true;
    };
    QPushButton *openButton,*createButton,*examplesButton;
    OverviewPane() {
        setObjectName("overviewPane");
        setWidgetResizable(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto content=new QWidget;
        content->setObjectName("overviewContent");
        auto vertical=new QVBoxLayout(content);
        vertical->setContentsMargins(0,0,0,0); vertical->setSpacing(0);
        setWidget(content);
        empty=new QWidget;
        empty->setObjectName("welcome");
        auto home=homeLayout=new QVBoxLayout(empty);
        home->setContentsMargins(0,0,0,0);
        home->setSpacing(16);
        auto hero=startCard=card();
        auto strip=new QHBoxLayout(hero);
        strip->setContentsMargins(28,26,28,26);
        auto layout=new QVBoxLayout;
        layout->setSpacing(10);
        layout->addWidget(studioLabel("welcomeTitle","开始验证"));
        auto hint=studioLabel("studioMuted","导入你的 RTL，打开已有工程，或用经典示例体验独立检查。");
        hint->setWordWrap(true);
        layout->addWidget(hint);
        layout->addSpacing(10);
        auto start=new QHBoxLayout;
        openButton=new QPushButton("打开已有工程");
        openButton->setObjectName("overviewOpen");
        createButton=new QPushButton("导入 RTL");
        createButton->setObjectName("overviewCreate");
        createButton->setProperty("taskPrimary",true);
        examplesButton=new QPushButton("体验示例");
        examplesButton->setObjectName("overviewExamples");
        examplesButton->setToolTip("选择经典模块 · 生成、预览、首跑 · L1 非正式签核");
        openButton->setToolTip("选择 UT 工程目录   Ctrl+O");
        createButton->setToolTip("选择顶层 RTL   Ctrl+N");
        start->addWidget(createButton);
        start->addWidget(openButton);
        start->addWidget(examplesButton);
        start->addStretch();
        layout->addLayout(start);
        strip->addLayout(layout,3);
        strip->addWidget(new TimingMark,2);
        home->addWidget(hero);
        exampleFlow=new QWidget;
        exampleFlow->setObjectName("overviewExampleFlow");
        auto exampleLayout=new QVBoxLayout(exampleFlow);
        exampleLayout->setContentsMargins(0,0,0,0);
        backToStart=new QPushButton("← 返回起步选择");
        backToStart->setObjectName("overviewBackToStart");
        backToStart->setAutoDefault(false);
        connect(backToStart,&QPushButton::clicked,this,[this]{setExampleMode(false);});
        exampleLayout->addWidget(backToStart,0,Qt::AlignLeft);
        home->addWidget(exampleFlow);
        exampleFlow->hide();
        home->addStretch();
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
        auto captions=bannerCaptions=new QVBoxLayout; captions->setSpacing(5);
        leadTitle=studioLabel("cardTitle");
        leadTitle->setObjectName("overviewState");
        leadDetail=studioLabel("studioMuted"); leadDetail->setWordWrap(true);
        leadDetail->setObjectName("overviewRisk");
        leadDetail->setTextFormat(Qt::PlainText);
        leadDetail->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
        captions->addWidget(leadTitle); captions->addWidget(leadDetail);
        bannerLine->addLayout(captions,1);
        // At narrow widths the state text stays above the actions, so long
        // risk/identity text never forces either action off-screen.
        auto actionRow=new QHBoxLayout;
        actionRow->setSpacing(8);
        openHistory=new QPushButton("查看原始历史"); openHistory->setObjectName("overviewHistory");
        secondary=new QPushButton;secondary->setObjectName("overviewSecondary");
        primary=new QPushButton;
        primary->setObjectName("overviewPrimary");
        primary->setProperty("taskPrimary",true);
        actionRow->addStretch(1);
        actionRow->addWidget(openHistory);actionRow->addWidget(secondary);actionRow->addWidget(primary);
        captions->addLayout(actionRow);
        rows->addWidget(banner);

        auto totals=card();
        totals->setFixedHeight(99);
        auto metricsLayout=new QHBoxLayout(totals);
        metricsLayout->setContentsMargins(22,17,22,17); metricsLayout->setSpacing(21);
        const QStringList metricTitles{"DUT 端口","指令","业务用例","最近运行"};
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
        lower=new WorkspaceSplit("overviewLower");
        lower->setHandleWidth(16);
        auto checklist=card();
        auto left=new QVBoxLayout(checklist);
        left->setContentsMargins(0,0,0,0); left->setSpacing(0);
        auto heading=new QWidget;
        auto h=new QHBoxLayout(heading); h->setContentsMargins(16,0,16,0);
        heading->setFixedHeight(54);
        h->addWidget(studioLabel("cardTitle","验证准备"),1);
        h->addWidget(studioLabel("studioMuted","核对磁盘与工作区配置"));
        left->addWidget(heading);
        const QStringList list{"DUT 端口","指令与采样","随机激励","测试用例"};
        const QStringList titles{"任务","当前配置","状态"};
        for (int row=-1;row<4;++row) {
            auto band=new QFrame;
            band->setObjectName(row<0?"overviewTableHeader":row<3?"studioPropertyRow":"overviewTableLast");
            band->setFixedHeight(row<0?37:45);
            auto grid=new QGridLayout(band); grid->setHorizontalSpacing(8);
            grid->setContentsMargins(13,0,13,0);
            grid->setColumnStretch(0,25);grid->setColumnStretch(1,51);
            grid->setColumnStretch(2,24);
            if(row<0) for(int i=0;i<3;++i) grid->addWidget(studioLabel("studioMuted",titles.at(i)),0,i);
            else {
                grid->addWidget(studioLabel("overviewTask",list.at(row)),0,0);
                configStates[row]=studioLabel("overviewConfigState");
                configStates[row]->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
                grid->addWidget(configStates[row],0,1);
                configBadges[row]=studioLabel("overviewBadge"); grid->addWidget(configBadges[row],0,2,Qt::AlignLeft|Qt::AlignVCenter);
            }
            left->addWidget(band);
        }
        auto explanation=studioLabel("studioMuted","ⓘ   用例数不含示例 tc_sanity。运行前会核对磁盘 SV。");
        explanation->setWordWrap(true);
        explanation->setContentsMargins(16,18,16,0);
        left->addWidget(explanation);
        left->addStretch();
        lower->addWidget(checklist);
        auto project=card();
        auto right=new QVBoxLayout(project); right->setContentsMargins(18,18,18,16); right->setSpacing(0);
        right->addWidget(studioLabel("cardTitle","工程信息"));
        right->addSpacing(12);
        const QStringList propertyNames{"顶层","RTL","文件组织","仿真工具"};
        for (int i=0;i<4;++i) {
            auto row=new QFrame; row->setObjectName(i<3?"studioPropertyRow":"overviewTableLast");
            row->setFixedHeight(45);
            auto l=new QHBoxLayout(row); l->setContentsMargins(0,0,0,0); l->setSpacing(10);
            l->addWidget(studioLabel("studioMuted",propertyNames.at(i)));
            projectValues[i]=studioLabel(i==0 || i==1?"portValue":"overviewProjectValue");
            projectValues[i]->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
            projectValues[i]->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
            projectValues[i]->setTextInteractionFlags(Qt::TextSelectableByMouse);
            l->addWidget(projectValues[i],1);
            right->addWidget(row);
        }
        right->addSpacing(12);
        projectFile=studioLabel("overviewFile");
        projectFile->setTextInteractionFlags(Qt::TextSelectableByMouse);
        right->addWidget(projectFile);
        projectWarning=studioLabel("projectActionableWarning");
        projectWarning->setWordWrap(true);
        projectWarning->setTextFormat(Qt::PlainText);
        projectWarning->setTextInteractionFlags(Qt::TextSelectableByMouse);
        projectWarning->setContentsMargins(0,12,0,0);
        projectWarning->hide();
        right->addWidget(projectWarning); right->addStretch();
        lower->addWidget(project);
        rows->addWidget(lower,1);
        vertical->addWidget(body,1);
    }
    // Example workflow is a separate active task, not a wall of disabled
    // Generate/Preview/Run/Open buttons on the default start screen.
    void mountBlueprint(QWidget* panel) {
        if(panel&&exampleFlow->layout())exampleFlow->layout()->addWidget(panel);
    }
    void setExampleMode(bool on){
        if(exampleBusy&&!on)return;
        exampleMode=on;
        empty->setVisible(!wasLoaded||on);
        body->setVisible(wasLoaded&&!on);
        backToStart->setText(wasLoaded?"← 返回当前工程":"← 返回起步选择");
        verticalScrollBar()->setValue(0);
        startCard->setVisible(!on);
        exampleFlow->setVisible(on);
        setProperty("exampleMode",on);
    }
    bool exampleOpen()const{return exampleMode;}
    void setExampleBusy(bool active){
        exampleBusy=active;backToStart->setEnabled(!active);
    }
    void mountValidationTools(QWidget* panel) {
        if(!panel)return;
        if(auto* rows=qobject_cast<QVBoxLayout*>(body->layout()))rows->insertWidget(1,panel);
        panel->hide();
    }
    void revealValidationTools(QWidget* panel) {
        if(!panel||!body->isVisible())return;
        panel->show();
        QPointer<QWidget> safe(panel);
        QTimer::singleShot(0,this,[this,safe]{
            if(safe&&safe->isVisible()){
                auto* content=widget();
                if(content)verticalScrollBar()->setValue(safe->mapTo(content,QPoint()).y());
            }
        });
    }
    QPushButton* primaryAction() const {return primary;}
    QPushButton* historyAction() const {return openHistory;}
    QPushButton* secondaryAction() const {return secondary;}
    void compact(bool narrow) {
        lower->configure("overview/cards",narrow?Qt::Vertical:Qt::Horizontal,narrow,narrow?5400:6500);
    }
    void updateSession(const Data& d) {
        if(d.root!=currentProject&&exampleMode)setExampleMode(false);
        currentProject=d.root;
        if(wasLoaded!=d.loaded){
            // This is the same accessible risk label on both forms. It is
            // moved, not cloned into a second status that can disagree.
            if(d.loaded)bannerCaptions->insertWidget(1,leadDetail);
            else homeLayout->insertWidget(0,leadDetail);
            wasLoaded=d.loaded;
        }
        empty->setVisible(!d.loaded||exampleMode);
        body->setVisible(d.loaded&&!exampleMode);
        createButton->setEnabled(d.startEnabled);
        openButton->setEnabled(d.startEnabled);
        examplesButton->setEnabled(d.startEnabled);
        leadDetail->setVisible(d.loaded||!d.startEnabled);
        setProperty("overviewState",d.state);
        leadTitle->setProperty("overviewState",d.state);
        const auto visualize=[&](QWidget* w, const char* key, bool value) {
            if (!w->property(key).isValid() || w->property(key).toBool()!=value) {
                w->setProperty(key,value); w->style()->unpolish(w); w->style()->polish(w);
            }
        };
        visualize(banner,"failed",d.failed); visualize(bannerMark,"failed",d.failed);
        bannerMark->setText(d.failed?"×":"ⓘ");
        leadTitle->setText(d.title);
        leadDetail->setText(d.note+(d.risk.isEmpty()?QString{}:"\n"+d.risk));
        leadDetail->setToolTip(leadDetail->text().toHtmlEscaped());
        primary->setText(d.action);
        primary->setVisible(!d.action.isEmpty());
        primary->setEnabled(d.primaryEnabled&&!d.action.isEmpty());
        secondary->setText(d.secondaryAction);
        secondary->setVisible(!d.secondaryAction.isEmpty());
        openHistory->setEnabled(d.history);
        openHistory->setVisible(d.history);
        for (int i=0;i<4;++i) {
            metrics[i]->setText(d.counts[i]);
            metricMeta[i]->setText(d.countDetails[i]);
            metricMeta[i]->setToolTip(d.countDetails[i]);
            metrics[i]->setToolTip(d.countDetails[i]);
            configStates[i]->setText(d.states[i]);
            configBadges[i]->setText(d.badges[i]);
            visualize(configBadges[i],"ready",d.badges[i].startsWith(u'✓'));
        }
        for(int i=0;i<4;++i){
            projectValues[i]->setText(d.project[i]);
            projectValues[i]->setAccessibleDescription(d.project[i]);
            projectValues[i]->setToolTip(d.project[i].toHtmlEscaped());
        }
        projectFile->setText(d.projectFile);
        projectWarning->setText(d.projectWarning);
        projectWarning->setVisible(!d.projectWarning.isEmpty());
    }
};
}
