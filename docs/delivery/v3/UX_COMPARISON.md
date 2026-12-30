# SVUT Studio v3 界面改版前后对比

本报告以已留存的 UX00 实跑和 UX01–UX04、ON01–ON05、GP01 和 GP02 验收材料为依据。旧版是 `036e99d` 原始交付包，新版各项以各自证据中的受测提交为准，并非同一次统一终版测试。截图为实际 Qt 窗口帧，使用离屏或 Xvfb 环境，并非设计稿或真人试点。完整环境、原始轨迹和版本见 [UX00 路径记录](evidence/UX00/UX00-02/README.md) 与 [验收登记](progress.psv)。本报告不重新运行测试。

## 关键画面

| 旧版 036e99d | 改版后 |
|---|---|
| 空工作台同时显示六阶段、旧页和展开的示例区。<br>![旧版空工作台](evidence/UX00/UX00-02/old/J1-normal/start.png) | 空态集中为导入 RTL、打开已有工程、体验示例。<br>![改版空工作台](evidence/UX03/UX03-01/attempt-2283bc7/screenshots/UX03-empty.png) |
| 自有 DUT 的旧用例页没有逐拍独立期望入口，实走到此中断。<br>![旧版用例页](evidence/UX00/UX00-02/old/J2/J2-cases.png) | ON02 的真实故障运行显示四行期望和首错，资格为 LIMITED。两图为不同阶段，不表示同一次运行。<br>![新表格故障结果](evidence/ON02/ON02-01/gui-on02-fault.png) |
| 从 F4 历史选择运行、子任务并定位。<br>![旧版首错](evidence/UX00/UX00-02/old/J3-F4/first-fail.png) | 从失败摘要一次进入第 38 笔的 dout 和波形。<br>![新首错页](evidence/ON05/ON05-02/xcb/on05-f4-evidence/A-wave.png) |
| F4 旧工程的当前复测未能关联原记录。<br>![旧版修复复测](evidence/UX00/UX00-02/old/J4-F4/hot.png) | F2 复测后的子记录给出父失败关联，可点回看父失败。两侧样本不同，F4 的同工程复跑另见 ON05-02。<br>![新版父子记录](evidence/ON05/ON05-01/xcb/on05-table-evidence/latest-child.png) |
| 旧版空工程接收方检查文件菜单。<br>![旧版接收端](evidence/UX00/UX00-02/old/J5-receiver/file-menu.png) | 新版接收方打开已解压目录，独立读取原判、完整性和工具条件。<br>![新版接收端](evidence/GP01/GP01-01/xcb/gp01-evidence/compact-xcb/expanded.png) |
| 旧版无工程时从菜单查找外部日志审计。<br>![旧版审计入口查找](evidence/UX00/UX00-02/old/J6-audit/verify-menu.png) | 外部日志可以单独打开，冒烟结果单列。[导出实测](evidence/GP02/GP02-01/xcb/gp02-evidence/actions.jsonl) 记录报告摘要。<br>![新版审计结果](evidence/GP02/GP02-01/xcb/gp02-evidence/quick.png) |

更多可审查画面包括 [四区](evidence/UX02/UX02-01/screenshots-final/UX02-F1-four-zones.png)、[运行策略](evidence/ON03/ON03-01/ON03-policy-explicit-allow-smoke-once.png)、[结果与过期状态](evidence/ON04/ON04-02/xcb/on04-f2-evidence/header-stale.png)。ON01 和 UX04 部分详细原始截图私下留存，公开包仅有对应验收记录，不以其他图替代。

## 操作路径和口径

UX00 点击数包含选行、导航和聚焦文本框，回退单列，不含按键及滚轮。自动化耗时从首屏录制至末步，包含截图、停顿和后端等待，不含启动前固定等待，不能当作人类完成时间。[原始记录与复跑方法](evidence/UX00/UX00-02/README.md) 包含点击轨迹与样本边界。[计划计数](PLAN.md) 另将进入所属区、数据输入、文件选择和执行确认单列，所属区内每次点击、展开、换页及菜单激活计一次导航。两种口径不可直接互换，也不推算速度提升。

| 任务 | 旧版实走 | 改版后已有证据 |
|---|---|---|
| 示例首跑 | 空工程 → 概览 Blueprint → 选目录 → 生成、预览、启动。ALU 正常 4 点击、0 回退，故障 6 点击、0 回退，均为 3 个业务动作 | 空态选体验示例，选择示例及变体后生成、预览、运行。ON01 记录五个示例正常与故障各三项业务操作，详细原始材料私下留存。[ON01](evidence/ON01/ON01-01/acceptance.md) |
| 自有 DUT | 创建 → 选双层 .f → 配模块、时钟、复位和目标 → 确认 → 测试用例。8 点击、0 回退，首个非零检查处中断 | 导入双层 .f → 确认绑定 → 用例与检查 → 输入与期望 → 输入四行独立期望 → 预览、保存 → 重开核对 → 运行。[ON02](evidence/ON02/ON02-01/acceptance.md) 实测正常应检/已检 4/4，故障差异 2，首错事务 2 第 3 拍期望 4095、实测 −4096。仅限单时钟定延迟，LIMITED |
| 失败定位 | Blueprint 历史无条目。另用真实 F4 失败历史，历史 → 运行 → 子任务 → 定位，4 点击、0 回退 | 选择失败摘要 → 查看首错与波形，1 次导航。F2 显示事务 2、第 3 拍、result、4095 与 −4096。F4 显示第 38 笔的 dout。[操作轨迹](evidence/ON05/ON05-01/xcb/on05-table-evidence/actions.jsonl) |
| 修复复测 | F4 修复后等待 4 秒仍提示没有已核验历史 FAIL，热复测中断。该特定锚点失败不推广到所有旧历史 | 在编辑器保存 RTL → 从当前提示点击复测 → 查看父失败与子结果。F2 修复后四笔全检，原始记录可重放。[每次感知与刷新时间](evidence/ON05/ON05-01/acceptance.md) 和 [F4 跨工程、波形边界](evidence/ON05/ON05-02/acceptance.md) |
| 移交和外部审计 | F4 发送端导出诊断 ZIP 7 点击。无工程接收端检查两个菜单后中断，外部日志审计同样未发现 GUI 入口 | 选中失败 → 移交预览 → 确认导出。接收方从文件菜单核验证据包，或审计外部日志。已有工程也可从结果工具进入相同窗口。[三档打包与接收](evidence/GP01/GP01-01/acceptance.md)、[只读审计](evidence/GP02/GP02-01/acceptance.md) |
| 回归判定 | 原版等价的“仅本次允许冒烟”入口未定位 | 运行方式 → 回归任务 → 判定要求，选严格或本次允许冒烟，查看摘要及历史。[ON03](evidence/ON03/ON03-01/acceptance.md) 中真实冒烟严格 GUI/CLI 退出 2/1，显式允许为 0/0，下次恢复严格。正式与冒烟混合为受控夹具，非真实正式资格 |

UX00 同时测试提前交付表格的 `c76e597`，F2 正常和故障各 13 点击，结果 4/4。它不是 `036e99d` 旧版，早期故障截图底部文字裁切，不能据此宣称可读性通过。[原记录](evidence/UX00/UX00-02/README.md) 保留两次驱动中断及重跑。

## 入口删减、合并与新增

旧版运行清点有六阶段、九个旧页和 14 个验证菜单动作。[UX01](evidence/UX01/UX01-02/acceptance.md) 对动作定义去重并核对菜单与搜索落点，[UX02](evidence/UX02/UX02-02/acceptance.md) 将旧页迁入工程、用例与检查、运行、结果四区。移除的是重复常驻控件与平铺入口，原能力和兼容快捷键应保留。下表为对应主归属，适用条件与负例见 [逐项路由](routes.psv)。

| 原入口 | 改版主归属与处置 |
|---|---|
| 运行与结果 | 运行，合并顶栏和菜单 |
| 场景编辑器 | 用例与检查 → 激励，复用编辑器 |
| 黄金模型与协议断言 | 用例与检查 → 期望和协议，按语义拆分 |
| C/C++ 参考模型 | 用例与检查 → 期望，按需显示 |
| AI 辅助分析 | 结果 → 更多，按需显示 |
| 参数矩阵扫描 | 运行 → 批量 |
| RTL 源码覆盖率 | 结果 → 覆盖 → 源码 |
| 激励漏斗与场景覆盖 | 结果 → 覆盖 → 场景 |
| 缺口定向激励草稿 | 结果 → 覆盖 → 生成草稿 |
| 回归覆盖汇总 | 结果 → 覆盖 → 汇总 |
| 多时钟观察 | 结果 → 波形 → 多时钟，明确非 CDC 签核 |
| 失败序列缩减 | 结果 → 失败 → 缩减 |
| 所选输入采样 | 工程 → 端口 → 设置采样 |
| 所选输入激励 | 用例与检查 → 激励 → 配置输入 |

侧栏 `rtl.f` 和 Makefile 常驻直写入口迁入工程高级编辑，保存仍需明确确认和冲突保护。回写审阅归工程变更审阅。空态增加导入 RTL、打开工程、体验示例三个清晰起点。自有 DUT 的输入与独立期望表格和仅本次允许冒烟策略分别由 ON02、ON03 验收。文件菜单中的接收核验和外部审计与结果工具共用实现，空工作台仍仅有三个起步任务。两个接收窗口对只读工程均无需写回。

## 证据范围与保留项

- [UX00 盘点](evidence/UX00/UX00-01/gui-baseline.md) 区分 92 项分类、16 个新增 ID 和 14 个实走菜单动作，分类不等于 92 项功能通过。[基线构建记录](evidence/UX00/UX00-03/baseline-report.md) 单列未注册项。
- [UX03](evidence/UX03/UX03-01/acceptance.md) 记录状态主动作、禁止重复启动及 LIMITED 边界，受影响测试跨候选版本映射，未全部在最终版本重跑。[UX04](evidence/UX04/UX04-01/regression-841ef327/old-matrix-archive.md) 的详细原始图像私下留存，公开摘要记录 17 档与键盘流程；[批量编辑](evidence/UX04/UX04-02/acceptance.md) 另行记录。
- [ON01 导入负例](evidence/ON01/ON01-02/acceptance.md)、[ON02 无效输入](evidence/ON02/ON02-02/acceptance.md)、[ON03 负例](evidence/ON03/ON03-02/acceptance.md) 和 [ON04 摘要](evidence/ON04/ON04-01/acceptance.md) 保留各自的测试边界和跳过项。ON04 的 36 项是定向回归，非全部测试；GUI 关闭配置另有 2 项权限测试跳过。[离线 Linux 客体](evidence/ON03/ON03-02/isolated-policy/README.md) 补测原命令，保留宿主机的跳过状态。
- 本报告止于 ON05、GP01 与 GP02。实测使用实验室 Qt、Icarus 及受控夹具。Xvfb 和 offscreen 无法代替物理显示器或设计师试点。GP03、VA 与 EV 尚未执行，暂不提供现场设计师数据、授权商用工具签核或完整 GUI 任务覆盖率结论。
