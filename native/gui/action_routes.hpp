#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QHash>
#include <QRegularExpression>

// Stable, presentation-independent identities for designer tasks. This is
// the route catalog, NOT a catalog of enabled actions or verified GUI tests.
// A Window binds each target to its actual interactive surface and checks its
// current context again on activation, including the existing risk-specific
// review/approval boundary. No metadata row is an execution permission.
namespace svut::desktop {
struct ActionRoute {
    QString id,label,primary,target,owner,risk,context;
    QStringList aliases,v2Ids;
    bool requiresGui=true,delivered=false,planned=true;
};

inline const QList<ActionRoute>& actionRoutes() {
    static const QList<ActionRoute> rows=[] {
        QList<ActionRoute> r;
        auto add=[&](QString id, QString label, QString primary, QString owner, QString risk,
                     QString context, QStringList aliases, QStringList v2Ids, bool planned=true) {
            // A pending destination is identified by the same stable ID, but
            // does not become live merely by being listed here.
            r.append({id,label,primary,id,owner,risk,context,aliases,v2Ids,true,false,planned});
        };
        // Frozen 28-route migration map (docs/delivery/v3/routes.psv).
        // Preserve exact old Chinese labels, including compound names, in
        // aliases; independent child views below have their own task IDs.
        add("run.open","查看运行任务","运行 › 任务","UX02","navigate","已打开工程",
            {"运行与结果","仿真与回归","Ctrl+J"},{"U01","E01"});
        add("case.scene","编辑激励场景","用例与检查 › 激励 › 场景","UX02","review-edit","可编辑场景",
            {"场景编辑器…","场景编辑器","scenario"},{"S05","S07","S13","S14"});
        add("check.models","选择期望模型","用例与检查 › 期望 › 更多方式","UX02","navigate","已打开工程",
            {"黄金模型与协议断言…","黄金模型与协议断言","黄金模型","更多期望方式"},{"F07","F08","F10","F11"});
        add("check.dpi","配置 C/C++ 参考模型","用例与检查 › 期望 › C/C++","UX02","approved-execution","已打开工程；ABI 和绑定满足才可实际运行",
            {"C/C++ 参考模型 (DPI)…","C/C++ 参考模型 (DPI)","DPI"},{"F09"});
        add("result.assist","查看离线辅助分析","结果 › 更多 › 辅助分析","UX02","read-only","已打开工程，仅本地分析",
            {"本地诊断与覆盖建议…","本地诊断与覆盖建议","辅助分析","AI 辅助分析 · 默认离线…","AI 辅助分析 · 默认离线","AI 辅助分析"},{"M01","M02","M03","M04"});
        add("run.sweep","配置参数矩阵扫描","运行 › 批量 › 参数扫描","UX02","approved-execution","工程干净且空闲；先估算再确认",
            {"参数矩阵扫描…","参数矩阵扫描","扫参"},{"E07"});
        add("result.rtlcov","查看 RTL 源码覆盖率","结果 › 覆盖 › 源码","UX02","read-only","已打开工程；匹配真实采集与版本",
            {"RTL 源码覆盖率","源码覆盖率"},{"C05"});
        add("result.scenes","查看激励与场景覆盖","结果 › 覆盖 › 场景","UX02","read-only","已打开工程；基于所选任务真实证据",
            {"激励漏斗与场景覆盖","激励漏斗","场景覆盖"},{"C01","C02"});
        add("result.gap","生成覆盖缺口草稿","结果 › 覆盖 › 生成草稿","UX02","review-edit","可核验缺口；无证据时说明原因",
            {"缺口定向激励草稿","缺口定向用例"},{"C03"});
        add("result.merge","汇总回归覆盖率","结果 › 覆盖 › 汇总","UX02","read-only","有回归记录；按相容配置分组",
            {"回归覆盖汇总","覆盖合并"},{"C04"});
        add("result.clocks","观察多时钟波形","结果 › 波形 › 多时钟","UX02","read-only","可观察工程；非 CDC 签核",
            {"多时钟观察（非 CDC 签核）","多时钟观察","非 CDC 签核"},{"P07"});
        add("result.shrink","缩减失败序列","结果 › 失败 › 缩减","UX02","approved-execution","选中稳定失败且工程空闲；审阅预算和授权",
            {"失败序列缩减…","失败序列缩减"},{"R04"});
        add("input.sample","设置输入采样","工程 › 端口 › 设置采样","UX02","review-edit","已选择合法输入；排除输出、时钟、复位",
            {"为所选输入设置采样","设置采样条件","配置采样条件"},{"P01","P02","F06"});
        add("input.drive","配置输入激励","用例与检查 › 激励 › 配置输入","UX02","review-edit","选中可驱动的输入；拒绝保护和只读项",
            {"为所选输入配置激励","配置随机激励","批量配置激励"},{"S01","S02","S03","S04"});
        add("check.sva","配置协议断言","用例与检查 › 协议 › 断言","UX02","review-edit","当前工程；预览与确认后才可回写",
            {"协议断言（原合并面板内）","协议断言","断言配置","SVA"},{"F10"});
        add("project.filelist","编辑 RTL 文件列表","工程 › 高级 › 编辑 rtl.f","UX02","direct-write","无冲突且空闲；明确直接保存",
            {"侧栏 rtl.f / 编辑菜单","编辑 rtl.f","编辑 rtl/rtl.f（直接保存落盘）","rtl.f","filelist"},{"I01","I05"});
        add("project.makefile","编辑仿真 Makefile","工程 › 高级 › 编辑 Makefile","UX02","direct-write","无冲突且空闲；明确直接保存",
            {"侧栏 Makefile / 编辑菜单","编辑 Makefile","编辑 sim/Makefile（直接保存落盘）","Makefile"},{"I05","E04"});
        add("project.review","审阅工程变更","工程 › 变更审阅","UX02","review-edit","有差异或可预览；确认后才写入",
            {"审阅回写","审阅回写…","审阅回写差异  (Ctrl+Enter)","回写差异","Ctrl+Enter"},{"I05","I04"});
        add("project.examples","体验内置示例","工程 › 体验示例","ON01","review-edit","无写冲突；选择独立空目录",
            {"概览 Blueprint","Blueprint","从经典模块开始","示例工程"},{"U05"});
        add("project.import","导入 RTL 工程","工程 › 导入 RTL","ON01","review-edit","空闲；预检和确认后创建",
            {"新建工程…","新建工程","从 DUT 新建工程…","导入 RTL","Ctrl+N"},{"I01","I02","I03","E06"});
        add("run.quick","配置本地快跑","运行 › 本地快跑","ON03","local-execution","已满足快跑能力；限制资格显式显示",
            {"运行页开源轻跑","开源轻跑 · L1","开源轻跑","本地快跑"},{"E04","E01"});
        add("run.policy","选择回归判定要求","运行 › 批量 › 判定要求","ON03","navigate","批量回归；严格默认，允许冒烟仅限本次",
            {"回归策略（待核实）","回归策略","判定要求","严格回归"},{"E01","A04"});
        add("result.audit","审计外部日志","结果 › 外部日志 › 审计","GP02","read-only","有本地日志；不依赖当前工程",
            {"独立审计（待核实）","独立审计","日志审计"},{"A01","A02","A03","A04","E01","E04"});
        add("result.export","导出运行证据包","结果 › 移交 › 导出证据包","GP01","review-export","有历史任务；完整包须逐项确认",
            {"运行补充页证据导出","证据导出","导出证据包","导出团队证据包"},{"E05","R01","R02"});
        add("result.verify","核验证据包","结果 › 移交 › 核验证据包","GP01","read-only","有已解压目录；不依赖当前工程",
            {"接收方核验（待核实）","接收方核验","核验证据包"},{"E05","R01","R02","A02"});
        add("check.table","编辑表格输入与期望","用例与检查 › 输入与期望","ON02","review-edit","支持的定延迟工程；用户独立声明期望",
            {"用例表格期望（待补）","用例表格期望","输入与期望","表格功能检查"},{"F01","F02","F03","F06","F08","S13","U03"});
        add("result.first","查看首错与波形","结果 › 首错","ON05","read-only","有可核验失败；定位实际事务和字段",
            {"查看首错、波形","查看首错","波形","问题定位"},{"D01","D02","D03","D04","D05","D09","D10"});
        add("result.retest","复测失败用例","结果 › 首错 › 复测","ON05","approved-execution","变更可核验；区分当前复测与原样重放",
            {"热重验","热复测","复测"},{"E08","R03","D08"});

        // Additional independently completable user tasks at the underlying
        // subview boundaries. They do not alter the fixed 28 migration count.
        add("check.fixed","编辑定点参考计算","用例与检查 › 期望 › 更多方式 › 定点","UX02","review-edit","已打开工程；位宽与输入明确",
            {"定点黄金计算","定点计算","定点"},{"F07"},false);
        add("check.golden","配置离线黄金向量","用例与检查 › 期望 › 更多方式 › 离线向量","UX02","review-edit","已打开工程；绑定独立预期向量",
            {"离线黄金向量","离线黄金","离线向量"},{"F08"},false);
        add("check.python","配置 Python 黄金模型","用例与检查 › 期望 › Python","UX02","approved-execution","已打开工程；逐次授权脚本与输入",
            {"外部脚本黄金模型","Python 黄金模型","脚本黄金","Python"},{"F11"},false);
        add("run.source","选择正式或草稿来源","运行 › 来源 › 草稿","ON03","navigate","已打开工程；草稿使用隔离副本",
            {"草稿试跑","运行来源","选择草稿"},{"I06"},false);
        add("result.history","查看历史聚类与对比","结果 › 历史 › 聚类与对比","ON05","read-only","有历史记录；选择原始运行",
            {"回归历史","历史聚类","历史差异"},{"D06","D07","D08"},false);
        return r;
    }();
    return rows;
}

inline QString normalizedRouteText(QString text) {
    // Old labels use Unicode or ASCII ellipses; old menus also had varying
    // inter-word spacing. Strip trailing ellipses only, not semantic text.
    text=text.trimmed().toCaseFolded();
    text.replace(QStringLiteral("…"),QStringLiteral("..."));
    while(text.endsWith(QStringLiteral("..."))) text.chop(3);
    return text.simplified();
}

// Lower is better; exact aliases and complete paths must rank ahead of
// substring hits. Sorting ties stably in the palette preserves one row/ID.
inline int routeMatch(const ActionRoute& route,const QString& query) {
    const auto needle=normalizedRouteText(query);
    if(needle.isEmpty()) return 2;
    QStringList options{route.id,route.label,route.primary};
    options.append(route.aliases);
    int best=3;
    for(const auto& option:options){
        const auto candidate=normalizedRouteText(option);
        if(candidate==needle)return 0;
        if(candidate.startsWith(needle))best=qMin(best,1);
        else if(candidate.contains(needle))best=qMin(best,2);
    }
    return best==3?-1:best;
}

// PLAN §6.5 canonical fields: expected coverage/ownership and actual runtime
// binding/evidence are distinct. Future acceptance updates populate the
// explicit evidence fields, rather than inheriting a PASS from this template.
inline QJsonObject actionRouteJson(const ActionRoute& route) {
    return {{"task_id",route.id},{"label",route.label},{"v2_ids",QJsonArray::fromStringList(route.v2Ids)},
        {"owner",route.owner},{"old_aliases",QJsonArray::fromStringList(route.aliases)},
        {"primary_path",route.primary},{"objectName",QString{}},{"precondition",route.context},
        {"disabled_reason",QString{}},{"next_step",QString{}},{"risk",route.risk},
        {"positive_test",QString{}},{"restricted_test",QString{}},{"evidence",QString{}},
        {"status","pending"},{"exclusion_reason",QString{}},{"target",route.target},
        {"surface",QString{}},{"requires_gui",route.requiresGui},{"delivered",route.delivered},{"planned",route.planned}};
}

inline QStringList validateActionInventory(const QJsonArray& inventory,const QSet<QString>& liveTargets) {
    QStringList errors;
    QHash<QString,const ActionRoute*> canonical;
    QSet<QString> seen;
    QHash<QString,QString> primaryOwners, targetOwners;
    for(const auto& route:actionRoutes())canonical.insert(route.id,&route);
    const auto cliOnly=[](const QString& raw) {
        const auto s=raw.trimmed().toCaseFolded();
        return s.startsWith("cli")||s.startsWith("svut ")||s.startsWith("terminal")||
               s.contains("仅 cli")||s.contains("仅cli")||s.contains("仅命令行")||
               s.startsWith("ctrl+k")||s.startsWith("palette:")||s.startsWith("command-palette")||
               s.startsWith("search:")||s.startsWith("search-only")||s.startsWith("shortcut-only")||
               s.startsWith("context-menu")||s.startsWith("right-click")||s.startsWith("右键")||
               s.startsWith("仅命令面板")||s.startsWith("仅搜索")||s.startsWith("仅快捷键");
    };
    static const QRegularExpression validId(QStringLiteral("^[a-z][a-z0-9]*(?:[._-][a-z0-9]+)*$"));
    auto addError=[&](const QString& id,const QString& detail){errors.append(id+": "+detail);};
    for(qsizetype i=0;i<inventory.size();++i) {
        if(!inventory[i].isObject()){addError(QString("<row %1>").arg(i),"expected task object");continue;}
        const auto row=inventory[i].toObject();
        const auto id=row.value("task_id").toString();
        if(!validId.match(id).hasMatch()){addError(id.isEmpty()?QString("<row %1>").arg(i):id,"invalid task_id");continue;}
        if(seen.contains(id)){addError(id,"duplicate task_id");continue;}
        seen.insert(id);
        const auto* known=canonical.value(id,nullptr);
        if(!row.value("requires_gui").isBool()||!row.value("delivered").isBool()) {
            addError(id,"requires_gui and delivered must be explicit booleans");continue;
        }
        const bool gui=row.value("requires_gui").toBool();
        const bool delivered=row.value("delivered").toBool();
        if(known&&known->requiresGui&&!gui)addError(id,"cannot reclassify a frozen designer task as internal/CLI");
        if(!gui){
            if(row.value("exclusion_reason").toString().trimmed().isEmpty())addError(id,"non-GUI task lacks exclusion reason");
            continue;
        }
        const auto path=row.value("primary_path").toString().trimmed();
        if(path.isEmpty()||cliOnly(path)) addError(id,"missing, multiple, or CLI-only primary_path");
        else{
            const auto key=normalizedRouteText(path);
            if(primaryOwners.contains(key))addError(id,"duplicate primary_path with "+primaryOwners.value(key));
            else primaryOwners.insert(key,id);
        }
        if(!delivered){
            if(row.value("status").toString()!="pending"&&row.value("status").toString()!="BLOCKED")
                addError(id,"an unbound task must stay explicitly pending or BLOCKED");
            continue;
        }
        const auto target=row.value("target").toString().trimmed();
        const auto surface=row.value("surface").toString().trimmed();
        const auto object=row.value("objectName").toString().trimmed();
        if(target.isEmpty()||!liveTargets.contains(target)||(known&&target!=known->target))
            addError(id,"unbound or mismatched target");
        else if(targetOwners.contains(target))addError(id,"target already belongs to "+targetOwners.value(target));
        else targetOwners.insert(target,id);
        if(surface.isEmpty()||cliOnly(surface)||object.isEmpty()||cliOnly(object))
            addError(id,"GUI task lacks a real non-CLI mouse surface/objectName");
    }
    // Inventory omission is a failure even when the build is not ready to
    // bind the action. Pending rows keep the denominator visible.
    for(const auto& route:actionRoutes()){
        if(!seen.contains(route.id))addError(route.id,"missing catalog task");
    }
    return errors;
}
} // namespace svut::desktop
